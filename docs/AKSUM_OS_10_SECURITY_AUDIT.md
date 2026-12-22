# AKSUM OS 1.0 RC — Installer & Release Security Audit

**Date:** 2026-12-22
**Scope:** `os/scripts/install_aksum_os.py`, `os/scripts/test_installer.py`, `os/scripts/build_dist_09.sh`, `os/scripts/clean_repro_build.sh`, `.github/workflows/os-release.yml`, `.gitignore`, and web package lockfile (`bun.lock`).

---

## 1. Security Review Summary

| Area | Status | Details |
|---|---|---|
| Host Linux block device refusal | **PASS** | Unconditionally rejects `/dev/*` and existing block devices |
| Windows physical/volume/drive protection | **PASS** | Unconditionally rejects `\\.\PhysicalDrive*`, `//./PhysicalDrive*`, `HarddiskNPartitionM`, drive letters (`C:\`, `D:/`), UNC paths (`\\server\share`), and WSL/Cygwin host mounts (`/mnt/c/...`, `/cygdrive/c/...`) |
| Privileged bypass flag removal | **PASS** | Removed the hidden `--allow-block-device` CLI option so no invocation can bypass host disk protections |
| Symlink & system-directory confinement | **PASS** | Rejects symlink targets and refuses paths under `/`, `/boot`, `/etc`, `/usr`, `/bin`, `/sbin`, `/lib`, `/lib64`, `/proc`, `/sys`, `/dev`, `/var`, `/run` |
| Mounted path check | **PASS** | Fixed prefix collision bug in `is_path_mounted()` (`norm + "/"` and exact mount-point check) |
| Boot media protection | **PASS** | Rejects overwriting the boot ISO or any `.iso` path |
| Destructive-operation confirmation | **PASS** | Requires `--overwrite` for existing files AND exact confirmation token `"INSTALL AKSUM ON <filename>"` |
| Size & disk-space bounds | **PASS** | Enforces `MIN_SIZE_MB[mode] <= size_mb <= 4096` and verifies `>= 2.2 × size_mb` free space before staging |
| Example payload traversal protection | **PASS** | Rejects symlinks, `..`, `/`, `\`, null bytes, and dotfiles in `examples_dir` |
| Partition, GPT & FAT integrity | **PASS** | Validates primary+backup GPT (`sgdisk -v`), FAT16/FAT32 (`fsck.fat -n`), and byte-for-byte SHA-256 read-back of every installed file |
| Interruption & failure recovery | **PASS** | Stages on temporary file; backs up pre-existing target; rolls back intact on failure in all 4 tested stages (`partition`, `copy`, `bios`, `verify`) |
| Bootloader & persistent config | **PASS** | Limine BIOS/UEFI binaries verified; `/aksum.conf` saved atomically via AKFSv4 with backup superblock and CRC32 checks |
| Reproducible release timestamps | **PASS** | Supports `SOURCE_DATE_EPOCH` inside `/etc/aksum-release` and `tar`/`xorriso` |
| Web dependency audit (`bun audit`) | **PASS** | 235 packages checked, **0 vulnerabilities** |
| Cryptographic dependency pinning | **PASS** | Mbed TLS v3.6.2 tarball pinned to SHA-256 `f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8` |

---

## 2. Automated Verification

`python3 os/scripts/test_installer.py`: **23 passed, 0 failed**

Covers:
- Device separation (boot ISO vs virtual disk target)
- Refusal of `/dev/sda`, boot ISO, missing/wrong confirmation, overwrite without `--overwrite`
- Refusal of `\\.\PhysicalDrive0`, `//./PhysicalDrive1`, `C:\Windows\System32\disk.img`, `\\server\share\disk.img`, `/mnt/c/Users/dev/disk.img`, `/boot/aksum-test.img`, symlink target, removed `--allow-block-device`, undersized (`8 MiB`), and oversized (`99999 MiB`) images
- Clean BIOS (`32 MiB`), UEFI (`48 MiB`), and Hybrid 2-partition (`64 MiB`) installs with GPT/FAT/SHA-256 verification
- Atomic rollback verification across `partition`, `copy`, `bios`, and `verify` failure stages leaving pre-existing image bytes and hash unchanged with zero leftover temp files

---

## 3. Residual Risk & Scope Notes

- **Host-side VirtualBox & Windows execution:** Automated guard checks run on Linux and block Windows path patterns statically; actual Windows PowerShell + VirtualBox 7.x runs remain **BLOCKED** pending external Windows host testing.
- **Container lacks `.git` / GitHub token:** `.github/workflows/os-release.yml` is staged for tag-triggered publication once synced to GitHub; binaries are ignored via `.gitignore`.
- **In-guest `lsblk`:** Strictly read-only; no in-guest destructive partitioning path is exposed.
