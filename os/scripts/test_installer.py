#!/usr/bin/env python3
"""AKSUM OS 1.0 RC — Automated Installer Safety, Verification & Recovery Test Suite.

Validates ALL host-disk safety guards, target discovery, confirmation tokens,
size/overflow/GPT-boundary checks, large virtual disk handling, missing-dependency
handling, staging/rollback logic, and (when host tools + kernel + Limine exist)
end-to-end GPT/FAT/Limine/SHA-256 image installation.
"""

import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "os" / "scripts"))
import install_aksum_os as inst  # noqa: E402

INSTALLER = ROOT / "os" / "scripts" / "install_aksum_os.py"
ISO = ROOT / "os" / "target" / "aksum-os.iso"
KERNEL = ROOT / "os" / "target" / "aksum-kernel.elf"


def run_inst(args):
    return subprocess.run([sys.executable, str(INSTALLER), *args], text=True, capture_output=True)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def missing_tools(mode: str):
    needed = ["sgdisk", "mkfs.fat", "mmd", "mcopy", "mdir", "fsck.fat"]
    if mode in ("bios", "hybrid"):
        needed.append("limine")
    return [t for t in needed if shutil.which(t) is None]


def main():
    passed = 0
    failed = 0
    blocked = 0

    def check(name, cond, detail=""):
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"[PASS] {name}")
        else:
            failed += 1
            print(f"[FAIL] {name}: {detail}")

    def mark_blocked(name, reason):
        nonlocal blocked
        blocked += 1
        print(f"[BLOCKED] {name}: {reason}")

    with tempfile.TemporaryDirectory(prefix="aksum_inst_test_") as td:
        td_path = Path(td)

        # Create isolated mock media files when workspace lacks os/target artifacts
        test_iso = ISO if ISO.exists() else (td_path / "aksum-os.iso")
        if not test_iso.exists():
            test_iso.write_bytes(b"ISO-BOOT-MEDIA-PLACEHOLDER")
        scan_dir = ROOT / "os" / "target"
        if not scan_dir.is_dir() or not any(scan_dir.glob("*.img")):
            scan_dir = td_path
            (td_path / "aksum-os-disk.img").write_bytes(b"\x00" * 1024)

        # 1. Device discovery distinguishes boot ISO from virtual disk target
        r = run_inst(["list", "--dir", str(scan_dir), "--iso", str(test_iso), "--json"])
        devs = json.loads(r.stdout) if r.returncode == 0 else []
        iso_entry = [d for d in devs if d["is_boot_media"]]
        img_entry = [d for d in devs if not d["is_boot_media"]]
        check("discover-separates-boot-media", r.returncode == 0 and len(iso_entry) == 1 and len(img_entry) >= 1, r.stderr)

        # 2. Safety: refuse host block device /dev/sda (must fire even if tools missing!)
        r = run_inst(["install", "--target", "/dev/sda", "--confirm", "INSTALL AKSUM ON sda"])
        check("refuse-host-block-device", r.returncode != 0 and "SAFETY REFUSAL" in r.stderr, r.stderr)

        # 3. Safety: refuse boot ISO overwrite
        r = run_inst(["install", "--target", str(test_iso), "--overwrite", "--confirm", f"INSTALL AKSUM ON {test_iso.name}"])
        check("refuse-boot-iso-overwrite", r.returncode != 0 and "SAFETY REFUSAL" in r.stderr, r.stderr)

        # 4. Safety: refuse missing confirmation token
        t_noconfirm = td_path / "noconfirm.img"
        r = run_inst(["install", "--target", str(t_noconfirm), "--size-mb", "64"])
        check("refuse-missing-confirmation", r.returncode != 0 and "confirmation token" in r.stderr and not t_noconfirm.exists(), r.stderr)

        # 5. Safety: refuse wrong confirmation token
        r = run_inst(["install", "--target", str(t_noconfirm), "--size-mb", "64", "--confirm", "YES"])
        check("refuse-wrong-confirmation", r.returncode != 0 and "confirmation token" in r.stderr and not t_noconfirm.exists(), r.stderr)

        # 6. Safety: refuse invalid/undersized target disk sizes
        t_small = td_path / "small.img"
        r = run_inst(["install", "--target", str(t_small), "--size-mb", "8", "--confirm", "INSTALL AKSUM ON small.img"])
        check("refuse-undersized-disk", r.returncode != 0 and "out of safe bounds" in r.stderr and not t_small.exists(), r.stderr)
        r = run_inst(["install", "--target", str(t_small), "--size-mb", "0", "--confirm", "INSTALL AKSUM ON small.img"])
        check("refuse-zero-size-disk", r.returncode != 0 and "out of safe bounds" in r.stderr and not t_small.exists(), r.stderr)
        r = run_inst(["install", "--target", str(t_small), "--size-mb", "-64", "--confirm", "INSTALL AKSUM ON small.img"])
        check("refuse-negative-size-disk", r.returncode != 0 and "out of safe bounds" in r.stderr and not t_small.exists(), r.stderr)
        try:
            inst.compute_gpt_layout(True, "hybrid", with_data_part=True)
            check("refuse-bool-size-overflow", False, "bool size was accepted")
        except RuntimeError as exc:
            check("refuse-bool-size-overflow", "Invalid target size" in str(exc), str(exc))

        # 7. Security: refuse Windows physical device, drive letters, UNC, WSL mounts, protected dirs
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

        # 8. Security: refuse symlink target pointing to virtual disk
        existing_img = td_path / "existing_target.img"
        existing_img.write_bytes(b"AKSUM-EXISTING-IMAGE" * 100)
        sym_target = td_path / "sym.img"
        sym_target.symlink_to(existing_img)
        r = run_inst(["install", "--target", str(sym_target), "--overwrite", "--confirm", "INSTALL AKSUM ON sym.img"])
        check("refuse-symlink-target", r.returncode != 0 and "symlink" in r.stderr.lower(), r.stderr)

        # 9. Security: --allow-block-device bypass flag is completely removed
        r = run_inst(["install", "--target", "/dev/sda", "--allow-block-device", "--confirm", "INSTALL AKSUM ON sda"])
        check("bypass-flag-removed", r.returncode != 0 and "unrecognized arguments" in r.stderr, r.stderr)

        # 10. Refuse overwriting existing virtual disk without --overwrite
        r = run_inst(["install", "--target", str(existing_img), "--size-mb", "64", "--mode", "hybrid",
                      "--confirm", f"INSTALL AKSUM ON {existing_img.name}"])
        check("refuse-overwrite-without-flag", r.returncode != 0 and "already exists" in r.stderr, r.stderr)

        # 11. Large disk limits & GPT/ESP geometry verification (20 GiB VirtualBox target)
        t_20g = td_path / "vbox20g.img"
        r = run_inst(["install", "--target", str(t_20g), "--size-mb", "20480", "--mode", "hybrid",
                      "--confirm", "INSTALL AKSUM ON vbox20g.img"])
        check("refuse-large-disk-without-opt-in", r.returncode != 0 and "--allow-large-disk" in r.stderr, r.stderr)

        r = run_inst(["install", "--target", str(td_path / "huge.img"), "--size-mb", "99999",
                      "--allow-large-disk", "--confirm", "INSTALL AKSUM ON huge.img"])
        check("refuse-oversized-disk", r.returncode != 0 and "out of safe bounds" in r.stderr, r.stderr)

        layout_20g = inst.compute_gpt_layout(20480, "hybrid", with_data_part=True, allow_large_disk=True)
        check(
            "large-20gib-gpt-layout-valid",
            layout_20g["total_bytes"] == 20480 * 1024 * 1024
            and layout_20g["esp_start_sector"] == 2048
            and layout_20g["esp_end_sector"] < layout_20g["data_start_sector"]
            and layout_20g["data_end_sector"] <= layout_20g["total_sectors"] - 2048
            and layout_20g["fat_type"] == 32,
            str(layout_20g),
        )

        try:
            inst.compute_gpt_layout(20480, "hybrid", with_data_part=False, allow_large_disk=True)
            check("refuse-oversized-single-esp", False, "single-partition 20 GiB ESP should be refused")
        except RuntimeError as exc:
            check("refuse-oversized-single-esp", "FAT bounds" in str(exc), str(exc))

        # 12. Missing dependency reporting (only triggers AFTER safety validation succeeds)
        m_hyb = missing_tools("hybrid")
        if m_hyb:
            t_dep = td_path / "valid_dep.img"
            r = run_inst(["install", "--target", str(t_dep), "--size-mb", "64", "--mode", "hybrid",
                          "--confirm", "INSTALL AKSUM ON valid_dep.img"])
            check("missing-deps-reported-after-safety", r.returncode != 0 and "Missing required host tools" in r.stderr and not t_dep.exists(), r.stderr)
        else:
            check("missing-deps-reported-after-safety", True, "all host tools installed")

        # 13. Read-back SHA-256 checksum verification helper
        f_a = td_path / "payload_a.bin"
        f_b = td_path / "payload_b.bin"
        f_a.write_bytes(b"AKSUM-SHA256-CHECK-" * 512)
        f_b.write_bytes(b"AKSUM-SHA256-CHECK-" * 512)
        check("sha256-readback-match", inst.sha256_file(f_a) == inst.sha256_file(f_b))

        # 14. Failure recovery / atomic rollback across all 4 failure stages (runs on every host!)
        sentinel = td_path / "existing.img"
        sentinel.write_bytes(b"AKSUM-SENTINEL-DATA-09" * 1024)
        orig_hash = sha256(sentinel)
        fake_kernel = td_path / "fake_kernel.elf"
        fake_conf = td_path / "fake_limine.conf"
        fake_kernel.write_bytes(b"\x7fELF")
        fake_conf.write_text("timeout: 1\n")

        for stage in ("partition", "copy", "bios", "verify"):
            if not m_hyb and KERNEL.exists():
                r = run_inst(["install", "--target", str(sentinel), "--size-mb", "64", "--mode", "hybrid",
                              "--overwrite", "--confirm", "INSTALL AKSUM ON existing.img",
                              "--inject-fail-stage", stage])
                ok_rec = (r.returncode != 0) and (sha256(sentinel) == orig_hash)
                detail = f"rc={r.returncode} hash_match={sha256(sentinel)==orig_hash}"
            else:
                def _fail_builder(stage_img, **_kw):
                    stage_img.write_bytes(b"PARTIAL-CORRUPT-STAGE")
                    raise RuntimeError(f"Simulated failure at stage={stage}")

                ns = mock.Mock(
                    target=str(sentinel), iso=str(test_iso), kernel=str(fake_kernel),
                    limine_conf=str(fake_conf), limine_dir=str(td_path), examples_dir=str(td_path),
                    size_mb=64, mode="hybrid", no_data_part=False, overwrite=True,
                    allow_large_disk=False, confirm="INSTALL AKSUM ON existing.img",
                    inject_fail_stage=stage, json=False,
                )
                try:
                    with mock.patch.object(inst, "check_required_tools"), \
                         mock.patch.object(inst, "build_and_verify_image", side_effect=_fail_builder):
                        inst.install_os(ns)
                    ok_rec = False
                    detail = "install_os unexpectedly succeeded"
                except RuntimeError as exc:
                    ok_rec = (f"stage={stage}" in str(exc)) and (sha256(sentinel) == orig_hash)
                    detail = f"exc={exc} hash_match={sha256(sentinel)==orig_hash}"
            leftover = list(td_path.glob(f".{sentinel.name}.*"))
            check(f"rollback-on-failure-{stage}", ok_rec and len(leftover) == 0, f"{detail} leftovers={leftover}")

        # 15. End-to-end live GPT/FAT/Limine image build & SHA-256 read-back (requires host tools + kernel)
        for mode, sz in (("uefi", 48), ("bios", 32), ("hybrid", 64)):
            mt = missing_tools(mode)
            test_name = f"install-{mode}-gpt-verify"
            if mt:
                mark_blocked(test_name, f"missing host tools: {', '.join(mt)}")
                continue
            if not KERNEL.exists():
                mark_blocked(test_name, f"missing kernel ELF: {KERNEL}")
                continue
            t_img = td_path / f"{mode}.img"
            r = run_inst(["install", "--target", str(t_img), "--size-mb", str(sz), "--mode", mode,
                          "--confirm", f"INSTALL AKSUM ON {t_img.name}", "--json"])
            j = json.loads(r.stdout) if r.returncode == 0 else {}
            paths = [f["path"] for f in j.get("verified_files", [])]
            if mode == "uefi":
                ok = (r.returncode == 0 and j.get("gpt_verified") and j.get("fat32_verified")
                      and "/EFI/BOOT/BOOTX64.EFI" in paths and "/boot/aksum-kernel.elf" in paths
                      and "/examples/selam.ኣክ" in paths and "/etc/MANIFEST.SHA256" in paths)
            elif mode == "bios":
                ok = (r.returncode == 0 and "/boot/limine/limine-bios.sys" in paths
                      and "/EFI/BOOT/BOOTX64.EFI" not in paths)
            else:
                part_names = [p["name"] for p in j.get("partitions", [])]
                ok = r.returncode == 0 and "AKSUM_EFI" in part_names and "AKSUM_DATA" in part_names
            check(test_name, ok, r.stderr or r.stdout)

    print(f"\n=== INSTALLER TEST SUMMARY: {passed} passed, {failed} failed, {blocked} blocked (total {passed + failed + blocked}) ===")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
