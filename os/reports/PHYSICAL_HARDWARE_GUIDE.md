# AKSUM OS — Physical Hardware & UEFI Boot Guide

## Prerequisites
Build on an x86-64 Linux workstation with `gcc`, `as`, `xorriso`, `ovmf`, `qemu-system-x86_64`, and Limine (`v8.x-binary`) installed.

## 1. Build Kernel & Hybrid Bootable ISO
```bash
make -C c-compiler
./c-compiler/build/aksum os check --dir os
./c-compiler/build/aksum os build --dir os --force
./c-compiler/build/aksum os test --dir os
```

Create a UEFI/BIOS bootable ISO using Limine and `xorriso`:
```bash
mkdir -p /tmp/iso_root/boot/limine /tmp/iso_root/EFI/BOOT
cp os/target/aksum-kernel.elf /tmp/iso_root/boot/
cp os/limine.conf /tmp/iso_root/boot/limine/
cp /usr/local/share/limine/limine-bios.sys /usr/local/share/limine/limine-bios-cd.bin /usr/local/share/limine/limine-uefi-cd.bin /tmp/iso_root/boot/limine/
cp /usr/local/share/limine/BOOTX64.EFI /tmp/iso_root/EFI/BOOT/

xorriso -as mkisofs -b boot/limine/limine-bios-cd.bin \
  -no-emul-boot -boot-load-size 4 -boot-info-table \
  --efi-boot boot/limine/limine-uefi-cd.bin \
  -efi-boot-part --efi-boot-image --protective-msdos-label \
  /tmp/iso_root -o os/target/aksum-os-bootable.iso

/usr/local/share/limine/limine bios-install os/target/aksum-os-bootable.iso
```

## 2. Verify First in QEMU UEFI (OVMF)
```bash
qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE.fd \
  -cdrom os/target/aksum-os-bootable.iso \
  -serial stdio
```
Expected COM1 serial log at `115200 8N1`:
- `[AKSUM OS] Booting x86-64 Higher-Half Kernel...`
- `[AKSUM OS] PMM free pages: ...`
- `[AKSUM OS] ACPI MADT CPUs=... LAPIC=...`
- `[AKSUM OS] READY. Starting interactive shell.`
- `aksum> ` prompt accepting interactive commands (`help`, `mem`, `ls`, `ps`, etc.).

## 3. Boot on Physical x86-64 UEFI Hardware
1. **Back up any important data** and verify your target USB drive device path with `lsblk` (never overwrite your internal OS disk).
2. Flash the hybrid ISO directly to the USB flash drive:
   ```bash
   sudo dd if=os/target/aksum-os-bootable.iso of=/dev/sdX bs=4M status=progress oflag=sync
   ```
3. Enter UEFI Setup (`F2`/`Del`/`F12`) on target PC:
   - Disable **Secure Boot** (since the kernel/Limine image is unsigned).
   - Enable USB / UEFI boot.
   - Select the flashed USB device.
4. Connect a USB-to-UART serial adapter (COM1 `0x3F8`, `115200 8N1`) if the machine exposes an RS-232 header, or view the interactive GOP/Limine framebuffer console directly on screen.
