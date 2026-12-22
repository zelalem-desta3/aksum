#!/usr/bin/env bash
# AKSUM OS 0.9 — Reproducible Release Distribution Builder
# Builds:
#   1. os/target/aksum-kernel.elf  (linked with freestanding Mbed TLS v3.6.2)
#   2. os/target/aksum-os.iso      (hybrid BIOS+UEFI El-Torito ISO + /examples/*.ኣክ)
#   3. os/target/aksum-os-disk.img (64 MiB GPT + AKSUM_EFI FAT32 + AKSUM_DATA via safe installer)
#   4. os/target/SHA256SUMS        (exact artifact digests)

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
OS_DIR="${ROOT_DIR}/os"
AKSUM="${ROOT_DIR}/c-compiler/build/aksum"
LIMINE_DIR="${LIMINE_DIR:-/opt/limine}"
KERNEL="${OS_DIR}/target/aksum-kernel.elf"
ISO_OUT="${OS_DIR}/target/aksum-os.iso"
DISK_OUT="${OS_DIR}/target/aksum-os-disk.img"
STAGE_ISO="$(mktemp -d /tmp/aksum_iso09_XXXXXX)"
trap 'rm -rf "${STAGE_ISO}"' EXIT

echo "[DIST09] Building kernel ELF..."
"${AKSUM}" os build --dir "${OS_DIR}" --force

echo "[DIST09] Verifying Limine binaries in ${LIMINE_DIR}..."
for f in BOOTX64.EFI limine-bios.sys limine-bios-cd.bin limine-uefi-cd.bin; do
    if [[ ! -f "${LIMINE_DIR}/${f}" ]]; then
        echo "[DIST09] ERROR: Missing ${LIMINE_DIR}/${f}" >&2
        exit 1
    fi
done

echo "[DIST09] Staging hybrid BIOS+UEFI ISO tree..."
mkdir -p "${STAGE_ISO}/boot/limine" "${STAGE_ISO}/EFI/BOOT" "${STAGE_ISO}/etc" "${STAGE_ISO}/examples"
cp "${KERNEL}" "${STAGE_ISO}/boot/aksum-kernel.elf"
cp "${OS_DIR}/limine.conf" "${STAGE_ISO}/boot/limine/limine.conf"
cp "${LIMINE_DIR}/limine-bios.sys" "${LIMINE_DIR}/limine-bios-cd.bin" "${LIMINE_DIR}/limine-uefi-cd.bin" "${STAGE_ISO}/boot/limine/"
cp "${LIMINE_DIR}/BOOTX64.EFI" "${STAGE_ISO}/EFI/BOOT/BOOTX64.EFI"
cp "${OS_DIR}/examples/"* "${STAGE_ISO}/examples/"
cat > "${STAGE_ISO}/etc/aksum-release" <<EOF
NAME=AKSUM OS
VERSION=0.9.0
ARCH=x86_64
CANONICAL_EXT=.ኣክ
BOOT_MODES=BIOS,UEFI
EOF

echo "[DIST09] Generating hybrid ISO-9660 + El-Torito ISO..."
rm -f "${ISO_OUT}.tmp"
xorriso -as mkisofs \
    -R -r -J -joliet-long \
    -V "AKSUM_OS_09" \
    -b boot/limine/limine-bios-cd.bin \
    -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
    -apm-block-size 2048 \
    --efi-boot boot/limine/limine-uefi-cd.bin \
    -efi-boot-part --efi-boot-image --protective-msdos-label \
    "${STAGE_ISO}" -o "${ISO_OUT}.tmp" 2>&1 | tail -n 10
limine bios-install "${ISO_OUT}.tmp"
mv -f "${ISO_OUT}.tmp" "${ISO_OUT}"

echo "[DIST09] Installing 64 MiB GPT+ESP+DATA virtual disk via safe installer..."
python3 "${OS_DIR}/scripts/install_aksum_os.py" install \
    --target "${DISK_OUT}" \
    --size-mb 64 \
    --mode hybrid \
    --kernel "${KERNEL}" \
    --iso "${ISO_OUT}" \
    --limine-conf "${OS_DIR}/limine.conf" \
    --limine-dir "${LIMINE_DIR}" \
    --examples-dir "${OS_DIR}/examples" \
    --overwrite \
    --confirm "INSTALL AKSUM ON aksum-os-disk.img"

echo "[DIST09] Writing ${OS_DIR}/target/SHA256SUMS..."
(
    cd "${OS_DIR}/target" && sha256sum aksum-kernel.elf aksum_mbedtls_bundle.o aksum-os.iso aksum-os-disk.img
) > "${OS_DIR}/target/SHA256SUMS"
(cd "${ROOT_DIR}" && sha256sum c-compiler/build/aksum) >> "${OS_DIR}/target/SHA256SUMS"
cat "${OS_DIR}/target/SHA256SUMS"
echo "[DIST09] Release distribution build COMPLETE."
