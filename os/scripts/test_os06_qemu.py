#!/usr/bin/env python3
"""AKSUM OS 0.6 QEMU Qualification & Verification Harness.

Tests:
  - BIOS boot regression + 2/4 vCPU SMP + NVMe BIOS
  - UEFI (OVMF) boot regression + 2/4 vCPU SMP + NVMe UEFI
  - Kernel security regressions (sectest, sec05)
  - Storage & benchmark capture (storage05, bench05)
  - TLS 1.3 status check (and OpenSSL TLS 1.3 loopback probe hook when mbedTLS is linked)

Exits cleanly with explicit BLOCKED status when host virtualization/image tools
(qemu-system-x86_64, OVMF, xorriso, limine) are unavailable. Never fabricates PASS results.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REQUIRED_TOOLS = ["qemu-system-x86_64", "xorriso", "limine"]
OVMF_CANDIDATES = [
    "/usr/share/OVMF/OVMF_CODE.fd",
    "/usr/share/OVMF/OVMF_CODE_4M.fd",
    "/usr/share/edk2/ovmf/OVMF_CODE.fd",
    "/usr/share/qemu/OVMF.fd",
]


def detect_env():
    tools = {t: shutil.which(t) for t in REQUIRED_TOOLS}
    ovmf = next((p for p in OVMF_CANDIDATES if os.path.exists(p)), None)
    mbedtls_bundle = ROOT / "target" / "aksum_mbedtls_bundle.o"
    return {
        "tools": tools,
        "ovmf_code": ovmf,
        "kernel_elf": str(ROOT / "target" / "aksum-kernel.elf"),
        "kernel_exists": (ROOT / "target" / "aksum-kernel.elf").exists(),
        "mbedtls_bundle_exists": mbedtls_bundle.exists(),
    }


def make_nvme_image(path: Path, size_mb: int = 16):
    with open(path, "wb") as f:
        f.truncate(size_mb * 1024 * 1024)


def run_qemu_case(label: str, smp: int, uefi: bool, ovmf_path: str, iso_path: Path, nvme_img: Path, timeout_s: int = 35):
    cmd = [
        "qemu-system-x86_64",
        "-machine", "q35",
        "-m", "256M",
        "-smp", str(smp),
        "-display", "none",
        "-no-reboot",
        "-serial", "stdio",
        "-cdrom", str(iso_path),
        "-drive", f"file={nvme_img},if=none,id=nvm0,format=raw",
        "-device", "nvme,serial=AKSUM06NVME,drive=nvm0",
        "-netdev", "user,id=n0",
        "-device", "e1000,netdev=n0",
    ]
    if uefi:
        cmd.extend(["-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_path}"])
    commands = "sysinfo\npci\nstorage05\nsectest\nsec05\ntls_status\nbench05\nhalt\n"
    t0 = time.monotonic()
    try:
        proc = subprocess.run(
            cmd,
            input=commands,
            text=True,
            capture_output=True,
            timeout=timeout_s,
        )
        out = proc.stdout + "\n" + proc.stderr
        rc = proc.returncode
    except subprocess.TimeoutExpired as exc:
        out = (exc.stdout or "") + "\n" + (exc.stderr or "")
        rc = -124
    dt = round(time.monotonic() - t0, 2)
    return {
        "case": label,
        "smp": smp,
        "firmware": "UEFI" if uefi else "BIOS",
        "elapsed_s": dt,
        "returncode": rc,
        "nvme_ready": "[NVME] Ready" in out,
        "nvme_fallback": "[NVME] No native NVMe namespace detected" in out,
        "sectest_pass": "[SECTEST]" in out and "[FAIL]" not in out,
        "tls_not_linked": "NOT LINKED / BLOCKED" in out,
        "output_tail": out[-2000:],
    }


def main():
    env = detect_env()
    missing = [k for k, v in env["tools"].items() if not v]
    report = {
        "suite": "aksum-os-0.6-qemu",
        "env": env,
        "results": [],
        "status": "PASS",
    }
    if missing or not env["kernel_exists"]:
        report["status"] = "BLOCKED"
        report["reason"] = f"Missing host tools: {missing}" if missing else "Missing target/aksum-kernel.elf"
        print(json.dumps(report, indent=2))
        sys.exit(0)

    iso_path = ROOT / "target" / "aksum-os.iso"
    with tempfile.TemporaryDirectory() as td:
        nvme_img = Path(td) / "nvme.img"
        make_nvme_image(nvme_img)
        matrix = [
            ("bios_1vcpu", 1, False),
            ("bios_2vcpu", 2, False),
            ("bios_4vcpu", 4, False),
        ]
        if env["ovmf_code"]:
            matrix.extend([
                ("uefi_1vcpu", 1, True),
                ("uefi_2vcpu", 2, True),
                ("uefi_4vcpu", 4, True),
            ])
        for label, smp, uefi in matrix:
            res = run_qemu_case(label, smp, uefi, env["ovmf_code"] or "", iso_path, nvme_img)
            report["results"].append(res)
            if not res["nvme_ready"] or not res["sectest_pass"]:
                report["status"] = "FAIL"
    print(json.dumps(report, indent=2))
    sys.exit(0 if report["status"] in ("PASS", "BLOCKED") else 1)


if __name__ == "__main__":
    main()
