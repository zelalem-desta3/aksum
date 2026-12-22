#!/usr/bin/env bash
# Reproducible QEMU / UEFI (OVMF) / Limine / GDB verification script for AKSUM OS 0.2
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
OS_DIR="${ROOT_DIR}/os"
ISO="${OS_DIR}/target/aksum-os.iso"
KERNEL="${OS_DIR}/target/aksum-kernel.elf"
OUT_ISO="${OS_DIR}/target/aksum-os-bootable.iso"

check_tool() {
    if command -v "$1" >/dev/null 2>&1; then
        echo "[FOUND] $1 -> $(command -v "$1")"
        return 0
    else
        echo "[MISSING] $1"
        return 1
    fi
}

MISSING=0
check_tool qemu-system-x86_64 || MISSING=1
check_tool xorriso || MISSING=1
check_tool limine || MISSING=1
check_tool gdb || MISSING=1

OVMF=""
for p in /usr/share/OVMF/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/edk2/ovmf/OVMF_CODE.fd /usr/share/qemu/OVMF.fd; do
    if [[ -f "$p" ]]; then OVMF="$p"; break; fi
done
if [[ -n "$OVMF" ]]; then
    echo "[FOUND] OVMF -> $OVMF"
else
    echo "[MISSING] OVMF UEFI firmware"
    MISSING=1
fi

if [[ "$MISSING" -ne 0 ]]; then
    cat <<'EOF'

Cannot execute live QEMU/UEFI boot on this host because required external tools are missing.
To run live BIOS + UEFI boot validation on an Ubuntu/Debian Linux machine:

  sudo apt-get update && sudo apt-get install -y qemu-system-x86 ovmf xorriso gdb git make gcc
  # Install Limine v8 binary release:
  git clone https://github.com/limine-bootloader/limine.git --branch=v8.x-binary --depth=1 /tmp/limine
  make -C /tmp/limine
  sudo cp /tmp/limine/limine /usr/local/bin/

  # Package bootable BIOS + UEFI Hybrid ISO:
  mkdir -p /tmp/iso_root/boot/limine /tmp/iso_root/EFI/BOOT
  cp os/target/aksum-kernel.elf /tmp/iso_root/boot/
  cp os/limine.conf /tmp/iso_root/boot/limine/
  cp /tmp/limine/limine-bios.sys /tmp/limine/limine-bios-cd.bin /tmp/limine/limine-uefi-cd.bin /tmp/iso_root/boot/limine/
  cp /tmp/limine/BOOTX64.EFI /tmp/iso_root/EFI/BOOT/
  xorriso -as mkisofs -b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
      --efi-boot boot/limine/limine-uefi-cd.bin -efi-boot-part --efi-boot-image --protective-msdos-label \
      /tmp/iso_root -o os/target/aksum-os-bootable.iso
  limine bios-install os/target/aksum-os-bootable.iso

  # Boot BIOS + capture serial log:
  timeout 10 qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M -cdrom os/target/aksum-os-bootable.iso \
      -serial file:os/target/qemu_bios_serial.log -display none -no-reboot

  # Boot UEFI (OVMF) + capture serial log:
  timeout 10 qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M -bios /usr/share/OVMF/OVMF_CODE.fd \
      -cdrom os/target/aksum-os-bootable.iso -serial file:os/target/qemu_uefi_serial.log -display none -no-reboot
EOF
    exit 2
fi

if [[ ! -f "$KERNEL" ]]; then
    "${ROOT_DIR}/c-compiler/build/aksum" os build --dir "${OS_DIR}" --force
fi

echo "[QEMU] Booting ${ISO} (BIOS)..."
timeout 10 qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M \
    -cdrom "${ISO}" -serial stdio -display none -no-reboot || true

echo "[QEMU] Booting ${ISO} (UEFI OVMF)..."
timeout 10 qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M \
    -bios "${OVMF}" -cdrom "${ISO}" -serial stdio -display none -no-reboot || true
