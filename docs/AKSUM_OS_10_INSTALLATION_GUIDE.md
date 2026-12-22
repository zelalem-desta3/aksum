# AKSUM OS 1.0 RC — Installation, Windows & VirtualBox Guide

## 1. Public Release Artifacts

Download or build via `os/scripts/clean_repro_build.sh` (outputs in `dist/os-release/`):

- `aksum-os.iso` — Hybrid BIOS + UEFI El-Torito bootable ISO (includes `/examples/*.ኣክ`)
- `aksum-os-disk.img` — 64 MiB GPT disk (`p1: AKSUM_EFI` FAT32, `p2: AKSUM_DATA`)
- `aksum-os-0.9.0-src.tar.gz` — Clean reproducible source archive (no large binaries)
- `aksum-kernel.elf` & `aksum_mbedtls_bundle.o` — Freestanding kernel and TLS 1.3 bundle
- `aksum-compiler` — Linux x86-64 AKSUM compiler binary
- `SHA256SUMS` — Integrity digests for every artifact

Verify checksums before booting:

```bash
sha256sum -c SHA256SUMS
```

Large binary artifacts (`os/target/`, `*.iso`, `*.img`, `*.vdi`) are excluded via `.gitignore` and published as GitHub Release assets via `.github/workflows/os-release.yml`.

---

## 2. Clean Independent Build from Source (Linux / WSL2)

```bash
sudo apt-get update && sudo apt-get install -y \
  build-essential binutils python3 openssl curl tar \
  xorriso gdisk dosfstools mtools qemu-system-x86 ovmf

git clone --depth=1 --branch=v8.7.0-binary \
  https://github.com/limine-bootloader/limine.git /tmp/limine
make -C /tmp/limine
sudo cp /tmp/limine/limine /usr/local/bin/

LIMINE_DIR=/opt/limine bash os/scripts/clean_repro_build.sh --out-dir dist/os-release
```

`clean_repro_build.sh` compiles the compiler, fetches and SHA-256-verifies Mbed TLS v3.6.2 (`f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8`), links the kernel, builds the hybrid ISO, safely installs the GPT+ESP+DATA virtual disk, runs integrity & installer safety checks, and emits `SHA256SUMS` without relying on any prebuilt workspace files.

---

## 3. Safe Virtual-Disk Installer (Host Protection)

`os/scripts/install_aksum_os.py` installs **strictly onto dedicated virtual disk image files (`.img` / `.raw`)** and blocks host/Windows targets unconditionally:

- Refuses `/dev/*`, `\\.\PhysicalDrive*`, `//./PhysicalDrive*`, Windows drive letters (`C:\`, `D:/`), UNC paths (`\\server\share`), WSL/Cygwin host mounts (`/mnt/c/...`, `/cygdrive/c/...`), symlinks, mounted paths, protected system directories (`/boot`, `/etc`, `/usr`, ...), and `.iso` boot media **before** checking host tools or opening any file.
- Has **no bypass flag** for host block devices (`--allow-block-device` removed).
- Requires both `--overwrite` and exact confirmation `--confirm "INSTALL AKSUM ON <filename>"` before replacing an existing image.
- Default size ceiling is `4096 MiB` (4 GiB); dedicated sparse virtual disks up to `65536 MiB` (64 GiB) require explicit `--allow-large-disk` and pass 48-bit LBA overflow, GPT boundary, and FAT16/FAT32 ESP checks.
- Builds and verifies on a temporary staging file with atomic swap and rollback on any failure.

```bash
# Inspect virtual disks vs boot ISO
python3 os/scripts/install_aksum_os.py list --dir os/target

# Install to a dedicated 64 MiB virtual disk image
python3 os/scripts/install_aksum_os.py install \
  --target /tmp/aksum-dev.img \
  --size-mb 64 \
  --mode hybrid \
  --confirm "INSTALL AKSUM ON aksum-dev.img"

# Install to a dedicated 20 GiB sparse virtual disk image (Linux path; copy to Windows before converting to VDI)
python3 os/scripts/install_aksum_os.py install \
  --target ~/aksum-vm/aksum-20g.img \
  --size-mb 20480 \
  --allow-large-disk \
  --mode hybrid \
  --confirm "INSTALL AKSUM ON aksum-20g.img"
```

---

## 4. Windows + Oracle VirtualBox 7.x Procedure (External Host — Currently `BLOCKED`)

> **Important:** Live VirtualBox tests were **not** executed in this Linux container (`VBoxManage` and `qemu-img` are absent). Run these steps on a Windows 10/11 or Linux host with Oracle VirtualBox 7.x and VT-x/AMD-V enabled.

### On Windows (PowerShell)
1. Download `aksum-os.iso`, `aksum-os-disk.img`, and `SHA256SUMS` from the GitHub Release into a **dedicated empty folder**, e.g. `C:\AKSUM-VM\`.
2. Verify checksums:
   ```powershell
   Get-FileHash C:\AKSUM-VM\aksum-os.iso -Algorithm SHA256
   Get-FileHash C:\AKSUM-VM\aksum-os-disk.img -Algorithm SHA256
   ```
   Compare against `SHA256SUMS`.
3. **Never** run raw disk commands against `\\.\PhysicalDrive0` or your Windows system drive. Convert only the downloaded `.img` file to a VirtualBox VDI inside `C:\AKSUM-VM\`:
   ```powershell
   & "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe" convertfromraw `
     C:\AKSUM-VM\aksum-os-disk.img C:\AKSUM-VM\aksum-os.vdi --format VDI
   ```
4. Create and test VMs (or run `bash os/scripts/test_virtualbox.sh --iso C:\AKSUM\release\aksum-os.iso --disk C:\AKSUM\release\aksum-os-disk.img --out C:\AKSUM\vm --ram-mb 2048` on Linux/WSL with VirtualBox CLI):
   - **OS Type:** `Other / Other/Unknown (64-bit)`
   - **Memory / Chipset:** `2048 MiB` (for 8 GB host), `ICH9`, `I/O APIC: ON`, `Hardware clock in UTC: ON`
   - **CPU:** Start with `2 vCPUs`; optionally test `4 vCPUs` after stable boot
   - **Firmware:** Test both `BIOS` and `EFI` separately
   - **Boot Order:** `dvd, disk, none, none` when booting the ISO; `disk, none, none, none` after detaching the ISO
   - **Storage:** Test `Intel AHCI` (SATA) and `NVMe` (PCIe); attach `aksum-os.iso` **exactly once** (never duplicate DVD attachments)
   - **Network:** Adapter 1 = `NAT`, Type = `Intel PRO/1000 MT Desktop (82540EM)`
   - **Serial Port:** Enable `COM1` (`0x3F8`, IRQ `4`) redirected to a log file
5. Inside each VM verify:
   - `welcome`, `whoami`, `sysinfo`, `lsblk`, `smp_test`, `storage05`, `dhcp`, `sectest`, `sec05`
   - Persistence across reboot: `setup dev aksum-vbox` -> `echo VBOX-OK > /vbox.txt` -> `sync` -> `poweroff` -> restart -> confirm `dev@aksum-vbox [saved]`, `cat /vbox.txt`, `fsck` (`repaired=0`).
6. Scoped cleanup (removes only VMs created inside `--out` matching `--vm-prefix`):
   `bash os/scripts/test_virtualbox.sh --cleanup --out /tmp/aksum-os-10-vbox --vm-prefix aksum10`

---

## 5. Developer Quick Start (`.ኣክ`)

1. Start AKSUM OS (via QEMU or VirtualBox) to view the first-boot banner and shell prompt (`aksum> `).
2. Run `sysinfo`, `lsblk`, and `help` to inspect hardware, storage, and commands.
3. On a host/terminal with `aksum`, access the bundled Ge'ez examples (`os/examples/`, also packaged inside the ISO and disk image under `/examples/`) and the 24-module standard library (`lib/std/`):
   ```bash
   ./c-compiler/build/aksum check os/examples/selam.ኣክ
   ./c-compiler/build/aksum run os/examples/selam.ኣክ
   ./c-compiler/build/aksum run os/examples/math_geez.ኣክ
   ./c-compiler/build/aksum run os/examples/mixed_sysinfo.ኣክ
   ./c-compiler/build/aksum build os/examples/selam.ኣክ -o /tmp/selam && /tmp/selam
   ```
4. Canonical extension: **`.ኣክ`** for all AKSUM programs and developer examples.
