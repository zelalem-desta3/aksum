# AKSUM OS 0.9 — Release Notes

**Release:** `0.9.0` (Distribution, Installer & First Boot Experience)
**Date:** 2026-12-22
**Canonical Language Extension:** `.ኣክ`

## Highlights

- **Safe Virtual-Disk Installer (`os/scripts/install_aksum_os.py`):**
  - Inspects virtual targets vs boot ISO media (`list`).
  - Hard safety guards refuse `/dev/*` host block devices, mounted paths, boot `.iso` overwrites, and unconfirmed replacements.
  - Supports `bios`, `uefi`, and `hybrid` GPT layouts (`AKSUM_EFI` + optional `AKSUM_DATA`), Limine BIOS/UEFI staging, `/etc/aksum-release`, `/etc/MANIFEST.SHA256`, and bundled `/examples/*.ኣክ`.
  - Verifies every installed artifact via `sgdisk -v`, `fsck.fat -n`, and byte-for-byte SHA-256 read-back with atomic staging and rollback recovery on failure (`14/14` automated tests passing).
- **First Boot Experience & Read-Only Storage View (`os/src/main.ak`):**
  - Added welcome banner (English + Ge'ez `ሰላም`), `welcome`, `sysinfo`, `lsblk` (read-only), `whoami`, and `setup <username> <hostname>` persisted to AKFSv4 `/aksum.conf` across reboots.
  - Updated kernel banner, window title, `/motd`, and shell version output to `AKSUM OS 0.9.0` while preserving existing commands, prompt (`aksum> `), and all OS 0.8 subsystems.
- **Reproducible Distribution Builder (`os/scripts/build_dist_09.sh`):**
  - Generates `os/target/aksum-kernel.elf`, hybrid BIOS+UEFI `os/target/aksum-os.iso` (with `/examples/*.ኣክ`), safe-installed 64 MiB `os/target/aksum-os-disk.img`, and `os/target/SHA256SUMS`.
- **Ge'ez Developer Examples (`os/examples/`):**
  - Added and executed `selam.ኣክ`, `math_geez.ኣክ`, `mixed_sysinfo.ኣክ`, and `README.md`.
- **Oracle VirtualBox Test Harness (`os/scripts/test_virtualbox.sh`):**
  - Reproducible `VBoxManage` configuration script covering BIOS/EFI, 2/4-vCPU, SATA/AHCI, NVMe, NAT (`82540EM`), VDI conversion, and persistent restart profiles. Live execution is marked **BLOCKED** because `VBoxManage` is not installed in this environment.

## Test Summary

- OS Tests: `12/12 PASS` | Limine Boot Validation: `PASS`
- Compiler & Sanitizers (ASan+UBSan): `47/47 PASS` each
- Host Mbed TLS v3.6.2 TLS 1.3 Verification: `11/11 PASS`
- Safe Installer Suite: `14/14 PASS`
- Live QEMU OS 0.9 Suite (ISO BIOS/UEFI 4-vCPU, Installed Disk BIOS/UEFI 2-vCPU, Two-Boot Setup/AKFSv4 Persistence): `5/5 PASS`
- Live In-Kernel TLS 1.3 over e1000/TCP (BIOS & UEFI/OVMF): `6/6 + 3/3 concurrent PASS` each
- Studio Conformance & Ed25519 Registry E2E: `12/12` + `1/1 PASS`
- VirtualBox Live & Physical Bare-Metal Hardware: `BLOCKED` (unavailable in container)

See `docs/AKSUM_OS_09_VALIDATION_REPORT.md` and `docs/AKSUM_OS_09_INSTALLATION_GUIDE.md` for full evidence and instructions.
