#!/usr/bin/env python3
"""AKSUM OS 0.9 — Automated Installer Safety, Verification & Recovery Test Suite."""

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INSTALLER = ROOT / "os" / "scripts" / "install_aksum_os.py"
ISO = ROOT / "os" / "target" / "aksum-os.iso"


def run_inst(args):
    return subprocess.run([sys.executable, str(INSTALLER), *args], text=True, capture_output=True)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    passed = 0
    failed = 0

    def check(name, cond, detail=""):
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"[PASS] {name}")
        else:
            failed += 1
            print(f"[FAIL] {name}: {detail}")

    with tempfile.TemporaryDirectory(prefix="aksum_inst_test_") as td:
        td_path = Path(td)

        # 1. Device discovery distinguishes boot ISO from virtual disk target
        r = run_inst(["list", "--dir", str(ROOT / "os" / "target"), "--iso", str(ISO), "--json"])
        devs = json.loads(r.stdout) if r.returncode == 0 else []
        iso_entry = [d for d in devs if d["is_boot_media"]]
        img_entry = [d for d in devs if not d["is_boot_media"]]
        check("discover-separates-boot-media", r.returncode == 0 and len(iso_entry) == 1 and len(img_entry) >= 1, r.stderr)

        # 2. Safety: refuse host block device /dev/sda
        r = run_inst(["install", "--target", "/dev/sda", "--confirm", "INSTALL AKSUM ON sda"])
        check("refuse-host-block-device", r.returncode != 0 and "SAFETY REFUSAL" in r.stderr, r.stderr)

        # 3. Safety: refuse boot ISO overwrite
        r = run_inst(["install", "--target", str(ISO), "--overwrite", "--confirm", f"INSTALL AKSUM ON {ISO.name}"])
        check("refuse-boot-iso-overwrite", r.returncode != 0 and "SAFETY REFUSAL" in r.stderr, r.stderr)

        # 4. Safety: refuse missing confirmation token
        t_noconfirm = td_path / "noconfirm.img"
        r = run_inst(["install", "--target", str(t_noconfirm), "--size-mb", "64"])
        check("refuse-missing-confirmation", r.returncode != 0 and not t_noconfirm.exists(), r.stderr)

        # 5. Safety: refuse wrong confirmation token
        r = run_inst(["install", "--target", str(t_noconfirm), "--size-mb", "64", "--confirm", "YES"])
        check("refuse-wrong-confirmation", r.returncode != 0 and not t_noconfirm.exists(), r.stderr)

        # 6. Safety: refuse undersized target disk
        t_small = td_path / "small.img"
        r = run_inst(["install", "--target", str(t_small), "--size-mb", "8", "--confirm", "INSTALL AKSUM ON small.img"])
        check("refuse-undersized-disk", r.returncode != 0 and not t_small.exists(), r.stderr)

        # 7. Clean install: UEFI mode (GPT + ESP + examples + SHA-256 verification)
        t_uefi = td_path / "uefi.img"
        r = run_inst(["install", "--target", str(t_uefi), "--size-mb", "48", "--mode", "uefi",
                      "--confirm", "INSTALL AKSUM ON uefi.img", "--json"])
        j_uefi = json.loads(r.stdout) if r.returncode == 0 else {}
        paths_uefi = [f["path"] for f in j_uefi.get("verified_files", [])]
        check(
            "install-uefi-gpt-verify",
            r.returncode == 0 and j_uefi.get("gpt_verified") and j_uefi.get("fat32_verified")
            and "/EFI/BOOT/BOOTX64.EFI" in paths_uefi and "/boot/aksum-kernel.elf" in paths_uefi
            and "/examples/selam.ኣክ" in paths_uefi and "/etc/MANIFEST.SHA256" in paths_uefi,
            r.stderr or r.stdout,
        )

        # 8. Clean install: BIOS mode
        t_bios = td_path / "bios.img"
        r = run_inst(["install", "--target", str(t_bios), "--size-mb", "32", "--mode", "bios",
                      "--confirm", "INSTALL AKSUM ON bios.img", "--json"])
        j_bios = json.loads(r.stdout) if r.returncode == 0 else {}
        paths_bios = [f["path"] for f in j_bios.get("verified_files", [])]
        check(
            "install-bios-gpt-verify",
            r.returncode == 0 and "/boot/limine/limine-bios.sys" in paths_bios
            and "/EFI/BOOT/BOOTX64.EFI" not in paths_bios,
            r.stderr or r.stdout,
        )

        # 9. Clean install: Hybrid BIOS+UEFI with 2 GPT partitions (AKSUM_EFI + AKSUM_DATA)
        t_hyb = td_path / "hybrid.img"
        r = run_inst(["install", "--target", str(t_hyb), "--size-mb", "64", "--mode", "hybrid",
                      "--confirm", "INSTALL AKSUM ON hybrid.img", "--json"])
        j_hyb = json.loads(r.stdout) if r.returncode == 0 else {}
        part_names = [p["name"] for p in j_hyb.get("partitions", [])]
        check(
            "install-hybrid-two-partitions",
            r.returncode == 0 and "AKSUM_EFI" in part_names and "AKSUM_DATA" in part_names,
            r.stderr or r.stdout,
        )

        # 10. Refuse overwriting existing virtual disk without --overwrite
        r = run_inst(["install", "--target", str(t_hyb), "--size-mb", "64", "--mode", "hybrid",
                      "--confirm", "INSTALL AKSUM ON hybrid.img"])
        check("refuse-overwrite-without-flag", r.returncode != 0 and "already exists" in r.stderr, r.stderr)

        # 11. Failure recovery: injected failure leaves pre-existing target byte-for-byte intact
        sentinel = td_path / "existing.img"
        sentinel.write_bytes(b"AKSUM-SENTINEL-DATA-09" * 1024)
        orig_hash = sha256(sentinel)
        for stage in ("partition", "copy", "bios", "verify"):
            r = run_inst(["install", "--target", str(sentinel), "--size-mb", "64", "--mode", "hybrid",
                          "--overwrite", "--confirm", "INSTALL AKSUM ON existing.img",
                          "--inject-fail-stage", stage])
            ok_rec = (r.returncode != 0) and (sha256(sentinel) == orig_hash)
            leftover = list(td_path.glob(f".{sentinel.name}.*"))
            check(f"rollback-on-failure-{stage}", ok_rec and len(leftover) == 0,
                  f"rc={r.returncode} hash_match={sha256(sentinel)==orig_hash} leftovers={leftover}")

        # 12. Security: refuse Windows physical device, drive letters, UNC, WSL mounts
        win_cases = [
            ("win-physicaldrive0", r"\\.\PhysicalDrive0", "INSTALL AKSUM ON PhysicalDrive0"),
            ("win-physicaldrive-slash", "//./PhysicalDrive1", "INSTALL AKSUM ON PhysicalDrive1"),
            ("win-drive-letter-c", r"C:\Windows\System32\disk.img", "INSTALL AKSUM ON disk.img"),
            ("win-unc-path", r"\\server\share\disk.img", "INSTALL AKSUM ON disk.img"),
            ("wsl-host-mount", "/mnt/c/Users/dev/disk.img", "INSTALL AKSUM ON disk.img"),
            ("linux-system-dir", "/boot/aksum-test.img", "INSTALL AKSUM ON aksum-test.img"),
        ]
        for label, tgt, tok in win_cases:
            r = run_inst(["install", "--target", tgt, "--confirm", tok])
            check(f"refuse-{label}", r.returncode != 0 and "SAFETY REFUSAL" in r.stderr, r.stderr)

        # 13. Security: refuse symlink target pointing to virtual disk
        sym_target = td_path / "sym.img"
        sym_target.symlink_to(t_hyb)
        r = run_inst(["install", "--target", str(sym_target), "--overwrite", "--confirm", "INSTALL AKSUM ON sym.img"])
        check("refuse-symlink-target", r.returncode != 0 and "symlink" in r.stderr.lower(), r.stderr)

        # 14. Security: --allow-block-device bypass flag is completely removed
        r = run_inst(["install", "--target", "/dev/sda", "--allow-block-device", "--confirm", "INSTALL AKSUM ON sda"])
        check("bypass-flag-removed", r.returncode != 0, r.stderr)

        # 15. Security: refuse excessive target size (>4096 MiB)
        r = run_inst(["install", "--target", str(td_path / "huge.img"), "--size-mb", "99999",
                      "--confirm", "INSTALL AKSUM ON huge.img"])
        check("refuse-oversized-disk", r.returncode != 0 and "out of safe bounds" in r.stderr, r.stderr)

    print(f"\n=== INSTALLER TEST SUMMARY: {passed} passed, {failed} failed (total {passed + failed}) ===")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
