#!/usr/bin/env python3
"""AKSUM OS 0.9 — Live QEMU Boot, First-Boot, Installed-Disk & Persistence Verification."""

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ISO = ROOT / "target" / "aksum-os.iso"
DISK = ROOT / "target" / "aksum-os-disk.img"
OVMF = "/usr/share/OVMF/OVMF_CODE.fd"


def run_qemu_session(qemu_args, commands, timeout_s=35):
    proc = subprocess.Popen(
        qemu_args,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )
    out_chunks = []
    start = time.time()
    buf = ""

    def read_until(marker, limit_s):
        nonlocal buf
        t0 = time.time()
        while time.time() - t0 < limit_s:
            ch = proc.stdout.read(1)
            if not ch:
                if proc.poll() is not None:
                    break
                time.sleep(0.01)
                continue
            buf += ch
            out_chunks.append(ch)
            if marker in buf:
                return True
        return False

    try:
        # Wait for shell prompt
        if not read_until("aksum> ", timeout_s):
            return False, "".join(out_chunks)

        for cmd, wait_for in commands:
            buf = ""
            proc.stdin.write(cmd + "\n")
            proc.stdin.flush()
            if wait_for:
                if not read_until(wait_for, 18):
                    return False, "".join(out_chunks)
            else:
                time.sleep(0.5)
        # Try clean poweroff
        try:
            proc.stdin.write("poweroff\n")
            proc.stdin.flush()
            proc.wait(timeout=8)
        except Exception:
            proc.kill()
            proc.wait(timeout=3)
        return True, "".join(out_chunks)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=3)


def make_blank_img(path: Path, mb: int = 32):
    with open(path, "wb") as f:
        f.truncate(mb * 1024 * 1024)


def main():
    passed = 0
    failed = 0

    def report(name, ok, log, required):
        nonlocal passed, failed
        missing = [r for r in required if r not in log]
        full_ok = ok and not missing
        if full_ok:
            passed += 1
            print(f"[PASS] {name}")
        else:
            failed += 1
            print(f"[FAIL] {name} (ok={ok}, missing={missing})")
            tail = "\n".join(log.splitlines()[-25:])
            print("  --- LOG TAIL ---\n" + tail)

    with tempfile.TemporaryDirectory(prefix="aksum_q09_") as td:
        td_path = Path(td)
        ahci_img = td_path / "ahci.img"
        nvme_img = td_path / "nvme.img"
        akfs_img = td_path / "akfs.img"
        make_blank_img(ahci_img, 16)
        make_blank_img(nvme_img, 16)
        make_blank_img(akfs_img, 16)

        base_net = ["-netdev", "user,id=n0", "-device", "e1000,netdev=n0"]
        base_io = ["-m", "512M", "-display", "none", "-no-reboot", "-serial", "stdio"]

        # 1. Live ISO — BIOS, 4 vCPU, AHCI + NVMe + e1000
        args = [
            "qemu-system-x86_64", "-machine", "q35", "-cpu", "qemu64", "-smp", "4",
            *base_io,
            "-cdrom", str(ISO),
            "-drive", f"file={ahci_img},format=raw,if=none,id=s0",
            "-device", "ahci,id=ahci0", "-device", "ide-hd,drive=s0,bus=ahci0.0",
            "-drive", f"file={nvme_img},format=raw,if=none,id=nv0",
            "-device", "nvme,drive=nv0,serial=AKSUM09",
            *base_net,
        ]
        ok, log = run_qemu_session(args, [
            ("sysinfo", "aksum> "),
            ("lsblk", "aksum> "),
            ("whoami", "aksum> "),
            ("smp_test", "aksum> "),
            ("storage05", "aksum> "),
            ("dhcp", "aksum> "),
            ("sectest", "aksum> "),
            ("sec05", "aksum> "),
        ])
        report("iso-bios-4vcpu-full", ok, log, [
            "Welcome to AKSUM OS 0.9.0",
            "AKSUM OS 0.9.0 SYSTEM INFO",
            "STORAGE DEVICES (READ-ONLY)",
            "aksum@aksum-os",
            "cpus_online=4",
            "SMP-TEST",
            "[PASS]",
            "2/2 [PASS]",
            "8/8 [PASS]",
            "6/6 [PASS]",
        ])

        # 2. Live ISO — UEFI (OVMF), 4 vCPU, AHCI + NVMe + e1000
        args_uefi = [
            "qemu-system-x86_64", "-machine", "q35", "-cpu", "qemu64", "-smp", "4",
            "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF}",
            *base_io,
            "-cdrom", str(ISO),
            "-drive", f"file={ahci_img},format=raw,if=none,id=s0",
            "-device", "ahci,id=ahci0", "-device", "ide-hd,drive=s0,bus=ahci0.0",
            "-drive", f"file={nvme_img},format=raw,if=none,id=nv0",
            "-device", "nvme,drive=nv0,serial=AKSUM09U",
            *base_net,
        ]
        ok, log = run_qemu_session(args_uefi, [
            ("sysinfo", "aksum> "),
            ("lsblk", "aksum> "),
            ("smp_test", "aksum> "),
            ("storage05", "aksum> "),
            ("dhcp", "aksum> "),
            ("sectest", "aksum> "),
            ("sec05", "aksum> "),
        ])
        report("iso-uefi-4vcpu-full", ok, log, [
            "Welcome to AKSUM OS 0.9.0",
            "cpus_online=4",
            "2/2 [PASS]",
            "8/8 [PASS]",
            "6/6 [PASS]",
        ])

        # 3. Installed GPT+ESP+DATA Disk Image — BIOS boot (NO ISO attached!)
        args_disk_bios = [
            "qemu-system-x86_64", "-machine", "q35", "-cpu", "qemu64", "-smp", "2",
            *base_io,
            "-drive", f"file={DISK},format=raw,if=none,id=d0",
            "-device", "ahci,id=ahci0", "-device", "ide-hd,drive=d0,bus=ahci0.0",
            *base_net,
        ]
        ok, log = run_qemu_session(args_disk_bios, [
            ("sysinfo", "aksum> "),
            ("lsblk", "aksum> "),
            ("smp_test", "aksum> "),
            ("sec05", "aksum> "),
        ])
        report("installed-disk-bios-2vcpu", ok, log, [
            "Welcome to AKSUM OS 0.9.0",
            "sata0",
            "cpus_online=2",
            "6/6 [PASS]",
        ])

        # 4. Installed GPT+ESP+DATA Disk Image — UEFI/OVMF boot (NO ISO attached!)
        args_disk_uefi = [
            "qemu-system-x86_64", "-machine", "q35", "-cpu", "qemu64", "-smp", "2",
            "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF}",
            *base_io,
            "-drive", f"file={DISK},format=raw,if=none,id=d0",
            "-device", "nvme,drive=d0,serial=AKSUMDISK09",
            *base_net,
        ]
        ok, log = run_qemu_session(args_disk_uefi, [
            ("sysinfo", "aksum> "),
            ("lsblk", "aksum> "),
            ("smp_test", "aksum> "),
            ("sec05", "aksum> "),
        ])
        report("installed-disk-uefi-2vcpu", ok, log, [
            "Welcome to AKSUM OS 0.9.0",
            "nvme0",
            "cpus_online=2",
            "6/6 [PASS]",
        ])

        # 5. Two-boot persistence of first-boot setup identity + AKFSv4 file
        args_p = [
            "qemu-system-x86_64", "-machine", "pc", "-cpu", "qemu64", "-smp", "2",
            *base_io,
            "-cdrom", str(ISO),
            "-hda", str(akfs_img),
            *base_net,
        ]
        ok1, log1 = run_qemu_session(args_p, [
            ("setup dev aksum-09", "aksum> "),
            ("echo PERSIST-09-OK > /p09.txt", "aksum> "),
            ("sync", "aksum> "),
        ])
        ok2, log2 = run_qemu_session(args_p, [
            ("whoami", "aksum> "),
            ("cat /p09.txt", "aksum> "),
            ("fsck", "aksum> "),
        ])
        report("firstboot-setup-and-akfs-persist", ok1 and ok2, log2, [
            "dev@aksum-09 [saved]",
            "dev@aksum-09",
            "PERSIST-09-OK",
            "repaired=0",
        ])

    print(f"\n=== OS 0.9 QEMU SUITE: {passed} passed, {failed} failed (total {passed + failed}) ===")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
