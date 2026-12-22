# AKSUM OS v1.0.0-rc1 — Windows 10 & Oracle VirtualBox Qualification Report

**Date:** 2026-12-22 *(final qualification update)*
**Target Host Requested:** HP EliteBook 840 G3 (Windows 10 64-bit, Intel Core i5-6300U, 8 GB RAM)
**Actual Execution Environment:** Linux container (`Linux localhost 4.19.0-gvisor #1 SMP x86_64 GNU/Linux`, QEMU `7.2`, OVMF, Limine `v8.7.0-binary`, xorriso `1.5.4`)
**Repository / Tag Requested:** `https://github.com/zelalem-desta3/aksum` (`v1.0.0-rc1`)
**Canonical Source Extension:** `.ኣክ`
**Backup Preserved:** `/tmp/aksum_backup_integrity_20261222T195001Z`
**Release Assessment:** **`READY FOR LOCAL VIRTUALBOX TEST`** *(NOT GA `1.0.0`)*

> **Honest Scope Notice:** All Linux/QEMU/OVMF/TLS 1.3/installer/OS/compiler/Studio validations were genuinely **executed and passed** in this container. Windows 10, Oracle VirtualBox 7.x, and physical bare-metal hardware tests were **not** executed here because this container has no access to your Windows laptop.

---

## Executive Status Matrix

| Gate | Status | Evidence |
|---|---|---|
| Bit-for-bit compiler, Mbed TLS bundle & kernel ELF | **PASS** | `aksum` `815086cc...`, `aksum_mbedtls_bundle.o` `78332a8d...`, `aksum-kernel.elf` `b14e69a4...` |
| Remove stale `src/sys/user_bins.s` from `os/aksum.toml` | **PASS** | Zero references anywhere; kernel links cleanly & matches frozen `b14e69a4...` |
| OS test suite (`aksum os test --dir os`) | **PASS** | `12 passed, 0 failed (total 12)` |
| Limine boot validation | **PASS** | `LIMINE_DIR=/opt/limine ./c-compiler/build/aksum os validate-boot --dir os` (`PASS`) |
| Installer safety & full E2E suite (`test_installer.py`) | **PASS** | **`31 passed, 0 failed, 0 blocked (total 31)`** |
| Live 5 GiB (`--allow-large-disk`) sparse install | **PASS** | `5120 MiB` hybrid GPT+ESP+DATA verified (`5.69s`, `gpt=True`, `fat32=True`, `10/10` SHA-256) |
| Host Mbed TLS v3.6.2 TLS 1.3 (`run_tls13_verification.sh`) | **PASS** | `11/11 PASS`, `delta=0`, `corrupt=0` |
| Live QEMU BIOS/UEFI OS 0.9 suite (`test_os09_qemu.py`) | **PASS** | `5/5 PASS` (ISO BIOS/UEFI 4-vCPU, disk BIOS/UEFI 2-vCPU, first-boot setup + AKFSv4 persistence) |
| Live In-Kernel TLS 1.3 (BIOS & UEFI/OVMF) | **PASS** | `6/6 + 3/3 concurrent PASS` each (`TLSv1.3 / TLS1-3-AES-256-GCM-SHA384`, `heap 448->448`, `corrupt=0`) |
| Compiler + ASan/UBSan + repro (`make test test-san repro-check`) | **PASS** | `47/47 PASS`, deterministic `b1==b2` |
| Studio conformance + Ed25519 E2E + lint + build | **PASS** | `12/12` + `1/1` + `tsc` 0 errors + `vite build` `3.86s` |
| Bundled `.ኣክ` examples (`selam`, `math_geez`, `mixed_sysinfo`) | **PASS** | `3/3 OK` |
| VirtualBox script syntax & single-ISO audit (`test_virtualbox.sh`) | **PASS** | `dvd=1` on 5 ISO profiles, `dvd=0` on 2 VDI profiles, boot order & scoped `--cleanup` verified |
| Windows 10 host check & VT-x inspection | **BLOCKED** | No Windows 10 host access from Linux container |
| GitHub clone of `v1.0.0-rc1` into `C:\AKSUM` | **BLOCKED** | No `.git` metadata in `/app/applet`; no Windows access |
| Oracle VirtualBox 7.x live boot / install / persist / NAT | **BLOCKED** | `VBoxManage` absent in Linux container |
| Physical bare-metal x86-64 hardware boot | **BLOCKED** | No physical test hardware attached |

---

## Verified Local Artifacts in `os/target/`

```text
b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d  aksum-kernel.elf
78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd  aksum_mbedtls_bundle.o
3f08b9926c9bf05220039553fef95e5093df1d95ed0f33eafc1b9bc3cf822e07  aksum-os.iso
2ef30a88d30566f451a67c11368e47d823387930fa5e79bd56707a3a4d441a86  aksum-os-disk.img
815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56  c-compiler/build/aksum
```

---

## Exact Commands to Execute on Your Windows 10 Host (HP EliteBook 840 G3)

**Safety rule:** Never target any physical disk (`PhysicalDrive0`, `C:\`, `/dev/sda`). Use only dedicated `.img`/`.vdi` files under `C:\AKSUM\release\` or Linux directories inside WSL2 (`~/aksum-vm/`).

### 1. Check Windows, VT-x, WSL2, Git & VirtualBox (PowerShell)
```powershell
Get-ComputerInfo | Select-Object WindowsProductName, OsArchitecture, CsProcessors, CsTotalPhysicalMemory, HyperVisorPresent
Get-CimInstance Win32_Processor | Select-Object Name, VirtualizationFirmwareEnabled
Get-PSDrive C | Select-Object Used, Free
wsl --status
git --version
& "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe" --version
```
If `VirtualizationFirmwareEnabled` is `False`, enable **Intel Virtualization Technology (VTx)** in HP BIOS (`F10` at startup).

### 2. Clone `v1.0.0-rc1` & Verify Release Checksums (PowerShell)
```powershell
if (!(Test-Path C:\AKSUM)) { git clone https://github.com/zelalem-desta3/aksum.git C:\AKSUM }
git -C C:\AKSUM status
git -C C:\AKSUM fetch --tags
git -C C:\AKSUM checkout v1.0.0-rc1
git -C C:\AKSUM rev-parse HEAD
New-Item -ItemType Directory -Force -Path C:\AKSUM\release | Out-Null
Get-FileHash C:\AKSUM\release\aksum-os.iso -Algorithm SHA256
Get-FileHash C:\AKSUM\release\aksum-os-disk.img -Algorithm SHA256
Get-Content C:\AKSUM\release\SHA256SUMS
```

### 3. Build / Safe-Install Dedicated Virtual Disk in WSL2 Ubuntu (If Assets Absent)
```bash
sudo apt-get update && sudo apt-get install -y \
  build-essential binutils python3 openssl curl tar \
  xorriso gdisk dosfstools mtools qemu-system-x86 ovmf
git clone --depth=1 --branch=v8.7.0-binary https://github.com/limine-bootloader/limine.git /tmp/limine
make -C /tmp/limine && sudo cp /tmp/limine/limine /usr/local/bin/

mkdir -p ~/aksum-vm
cd /mnt/c/AKSUM
LIMINE_DIR=/tmp/limine bash os/scripts/clean_repro_build.sh --out-dir ~/aksum-vm/dist
cp ~/aksum-vm/dist/aksum-os.iso /mnt/c/AKSUM/release/aksum-os.iso
cp ~/aksum-vm/dist/aksum-os-disk.img /mnt/c/AKSUM/release/aksum-os-disk.img
cp ~/aksum-vm/dist/SHA256SUMS /mnt/c/AKSUM/release/SHA256SUMS

# Dedicated 20 GiB sparse virtual disk (Linux path; requires --allow-large-disk):
python3 os/scripts/install_aksum_os.py install \
  --target ~/aksum-vm/aksum-installed.img \
  --size-mb 20480 --allow-large-disk --mode hybrid \
  --kernel ~/aksum-vm/dist/aksum-kernel.elf \
  --iso ~/aksum-vm/dist/aksum-os.iso \
  --limine-dir /tmp/limine \
  --confirm "INSTALL AKSUM ON aksum-installed.img"
cp ~/aksum-vm/aksum-installed.img /mnt/c/AKSUM/release/aksum-installed.img
```

### 4. Convert Raw Image to VDI & Boot in Oracle VirtualBox 7.x (PowerShell)
```powershell
$VB  = "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
$VM  = "AKSUM-OS-1.0.0-RC1"
$VDI = "C:\AKSUM\release\aksum-os.vdi"
$ISO = "C:\AKSUM\release\aksum-os.iso"

& $VB convertfromraw "C:\AKSUM\release\aksum-os-disk.img" $VDI --format VDI
& $VB createvm --name $VM --ostype "Other_64" --register --basefolder "C:\AKSUM\vm"
& $VB modifyvm $VM --memory 2048 --cpus 2 --chipset ich9 --ioapic on --rtcuseutc on `
    --firmware bios --boot1 dvd --boot2 disk --boot3 none --boot4 none `
    --nic1 nat --nictype1 82540EM `
    --uart1 0x3F8 4 --uartmode1 file "C:\AKSUM\vm\bios-serial.log"
& $VB storagectl $VM --name "SATA" --add sata --controller IntelAhci --portcount 2 --bootable on
& $VB storageattach $VM --storagectl "SATA" --port 0 --device 0 --type hdd --medium $VDI
& $VB storageattach $VM --storagectl "SATA" --port 1 --device 0 --type dvddrive --medium $ISO
& $VB startvm $VM
```
- **UEFI test:** Shut down cleanly, switch `--firmware efi --uartmode1 file "C:\AKSUM\vm\uefi-serial.log"` (or create a separate VM using NVMe), and boot again.
- **Installed-disk boot & persistence:** Shut down, detach the ISO (`--medium none`), set `--boot1 disk --boot2 none`, boot `$VDI`, verify `welcome`, `whoami`, `sysinfo`, `lsblk`, run `setup dev aksum-vbox`, write a test file (`echo VBOX-OK > /vbox.txt`), `sync`, `poweroff`, restart, and confirm `dev@aksum-vbox` and `/vbox.txt` persist.
- **Optional 4-vCPU SMP test:** After stable 2-vCPU boot, test `--cpus 4` if host RAM remains responsive.
