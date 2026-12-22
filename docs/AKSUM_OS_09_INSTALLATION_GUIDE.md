# AKSUM OS 0.9 — Installation & VirtualBox Guide

## 1. Prerequisites

Debian / Ubuntu Linux host tools required for building images and running QEMU:

```bash
sudo apt-get update && sudo apt-get install -y \
  qemu-system-x86 ovmf xorriso gdisk dosfstools mtools make gcc python3 openssl
```

Install Limine v8 binary release in `/opt/limine` (with `/usr/local/bin/limine` symlinked), then export `LIMINE_DIR=/opt/limine`.

---

## 2. Build Distribution Artifacts

Run the single reproducible builder:

```bash
LIMINE_DIR=/opt/limine bash os/scripts/build_dist_09.sh
```

This produces:
- `os/target/aksum-kernel.elf` — Higher-half x86-64 kernel linked with freestanding Mbed TLS v3.6.2
- `os/target/aksum-os.iso` — Hybrid BIOS + UEFI El-Torito bootable ISO including `/examples/*.ኣክ`
- `os/target/aksum-os-disk.img` — 64 MiB GPT disk (`p1: AKSUM_EFI` FAT32, `p2: AKSUM_DATA`) installed and SHA-256 verified by `os/scripts/install_aksum_os.py`
- `os/target/SHA256SUMS` — Integrity checksums for all release outputs

---

## 3. Safe Virtual-Disk Installer (`os/scripts/install_aksum_os.py`)

**Safety guarantees:**
- Defaults strictly to dedicated virtual disk image files (`.img`).
- Refuses `/dev/*` host block devices, mounted paths, and boot `.iso` media.
- Never auto-overwrites an existing disk; requires both `--overwrite` and the exact confirmation token `--confirm "INSTALL AKSUM ON <filename>"`.
- Stages all writes on a temporary image, verifies GPT (`sgdisk -v`), FAT filesystem (`fsck.fat -n`), and byte-for-byte SHA-256 read-back of every installed file, and atomically replaces the target only after verification succeeds. Any failure rolls back cleanly without corrupting pre-existing data.

### Inspect targets vs boot media

```bash
python3 os/scripts/install_aksum_os.py list --dir os/target
```

### Install onto a fresh virtual disk

```bash
# Hybrid BIOS + UEFI (64 MiB GPT: AKSUM_EFI + AKSUM_DATA)
python3 os/scripts/install_aksum_os.py install \
  --target /tmp/aksum-vm.img \
  --size-mb 64 \
  --mode hybrid \
  --confirm "INSTALL AKSUM ON aksum-vm.img"

# UEFI-only or BIOS-only modes are also supported: --mode uefi | --mode bios
```

Verify the installer itself with:

```bash
python3 os/scripts/test_installer.py
```

---

## 4. First Boot Experience

Booting either `aksum-os.iso` or `aksum-os-disk.img` in QEMU displays a concise **First Boot Welcome Banner** (in English and Ge'ez `ሰላም`) with active identity, vCPU count, PMM free/total MiB, AKFS/e1000 status, and quick-start commands:

- `welcome` — Re-display the welcome banner
- `sysinfo` — Kernel load addresses, CPU/SMP count, memory, storage, network, and TLS 1.3 version
- `lsblk` — Read-only storage device listing clearly marking `[BOOT MEDIA - RO]` vs `[TARGET DISK - RW]`
- `whoami` — Print active `<username>@<hostname>`
- `setup <username> <hostname>` — Configure user/host identity (persisted to AKFSv4 `/aksum.conf` when an ATA persistent disk is attached)
- `help` — List all shell commands (`smp_test`, `storage05`, `dhcp`, `tls_status`, `sectest`, `sec05`, `fsck`, `sync`, `poweroff`, etc.)

### Quick QEMU boot commands

```bash
# Boot installed GPT disk under BIOS (2 vCPU, SATA/AHCI)
qemu-system-x86_64 -machine q35 -cpu qemu64 -smp 2 -m 512M -display none -no-reboot -serial stdio \
  -drive file=os/target/aksum-os-disk.img,format=raw,if=none,id=d0 \
  -device ahci,id=ahci0 -device ide-hd,drive=d0,bus=ahci0.0 \
  -netdev user,id=n0 -device e1000,netdev=n0

# Boot installed GPT disk under UEFI (OVMF, 2 vCPU, NVMe)
qemu-system-x86_64 -machine q35 -cpu qemu64 -smp 2 -m 512M -display none -no-reboot -serial stdio \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE.fd \
  -drive file=os/target/aksum-os-disk.img,format=raw,if=none,id=d0 \
  -device nvme,drive=d0,serial=AKSUMDISK09 \
  -netdev user,id=n0 -device e1000,netdev=n0
```

---

## 5. Oracle VirtualBox Configuration Guide (NOT Executed Here — `BLOCKED`)

Because `VBoxManage` and `qemu-img` are absent in this container, VirtualBox testing is **BLOCKED** and has **not** been claimed as passed. On a desktop/server host with VirtualBox 7.x and VT-x/AMD-V:

1. Preview exact reproducible commands without modifying anything:
   ```bash
   bash os/scripts/test_virtualbox.sh --dry-run
   ```
2. Provision all 7 VirtualBox test profiles (BIOS/EFI, 2-vCPU/4-vCPU, SATA/AHCI, NVMe, NAT `82540EM`, serial log, raw-to-VDI conversion, and persistent ATA restart test):
   ```bash
   bash os/scripts/test_virtualbox.sh
   ```
3. Inside each VM (`VBoxManage startvm <name> --type headless`), inspect serial output and verify:
   - `welcome`, `sysinfo`, `lsblk`, `smp_test`, `storage05`, `dhcp`, `sectest`, `sec05`
   - For `aksum09-persist-ata`: boot once, run `setup dev aksum-vbox`, `echo VBOX-PERSIST-09 > /vbox.txt`, `sync`, `poweroff`; reboot and verify `dev@aksum-vbox [saved]`, `cat /vbox.txt`, and `fsck` (`repaired=0`).

### Manual VirtualBox VM defaults
- **Type / Version:** Other / Other/Unknown (64-bit)
- **Memory / Chipset:** 512 MiB RAM, ICH9, I/O APIC enabled, UTC RTC enabled
- **CPUs:** 2 or 4 vCPUs
- **Firmware:** Toggle `BIOS` vs `Enable EFI (special OSes only)`
- **Storage:** `Intel AHCI` (SATA) and/or `NVMe` (PCIe); attach `aksum-os.iso` or convert `aksum-os-disk.img` via `VBoxManage convertfromraw os/target/aksum-os-disk.img aksum-os-09.vdi --format VDI`
- **Network:** Adapter 1 attached to `NAT`, adapter type `Intel PRO/1000 MT Desktop (82540EM)`
- **Serial:** Enable COM1 (`0x3F8`, IRQ 4) connected to a log file

---

## 6. AKSUM Developer Environment (`.ኣክ`)

Example Ge'ez and mixed Ge'ez/English programs are bundled in `os/examples/` (and inside both the ISO and disk image under `/examples/`):

```bash
./c-compiler/build/aksum run os/examples/selam.ኣክ
./c-compiler/build/aksum run os/examples/math_geez.ኣክ
./c-compiler/build/aksum run os/examples/mixed_sysinfo.ኣክ
./c-compiler/build/aksum check os/examples/math_geez.ኣክ
```

Also available:
- Compiler & stdlib: `c-compiler/build/aksum`, `stdlib/`
- Ring-3 Ge'ez apps: `os/userspace/*.ኣክ` and `os/userspace/apps/*.ኣክ`
- In-OS tools: `os/userspace/editor.ak`, `terminal.ak`, `studio.ak`
- Web IDE: built-in AKSUM Studio

---

## 7. Known Limitations

- VirtualBox live verification and physical bare-metal boot remain **BLOCKED** pending external host hardware / VirtualBox installation.
- The kernel's `lsblk` command is read-only; installation onto virtual disks is intentionally performed from the host installer to prevent accidental in-guest disk erasure.
- AKFSv4 is capped at 16 files/dirs per volume (40-byte names, 460-byte content).
