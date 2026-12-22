#!/usr/bin/env bash
# AKSUM OS 1.0 RC — Clean Independent Reproducible Build Script
# Verifies building from pure source with NO reliance on prebuilt workspace binaries.
#
# Usage:
#   LIMINE_DIR=/opt/limine bash os/scripts/clean_repro_build.sh [--out-dir DIR]
#
# Produces inside OUT_DIR:
#   - aksum-kernel.elf
#   - aksum_mbedtls_bundle.o
#   - aksum-os.iso (hybrid BIOS+UEFI El-Torito ISO + /examples/*.ኣክ)
#   - aksum-os-disk.img (64 MiB GPT + AKSUM_EFI FAT32 + AKSUM_DATA)
#   - aksum-os-0.9.0-src.tar.gz (clean source archive without large binaries)
#   - SHA256SUMS

set -euo pipefail

SRC_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LIMINE_DIR="${LIMINE_DIR:-/opt/limine}"
OUT_DIR="${SRC_ROOT}/dist/os-release"
SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1797033600}"
export SOURCE_DATE_EPOCH

while [[ $# -gt 0 ]]; do
    case "$1" in
        --out-dir) OUT_DIR="$2"; shift 2 ;;
        *) echo "Unknown arg: $1" >&2; exit 1 ;;
    esac
done

for tool in gcc make as ld readelf xorriso sgdisk mkfs.fat mmd mcopy mdir fsck.fat limine python3 tar sha256sum; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "[REPRO] ERROR: Required tool missing: $tool" >&2
        exit 1
    fi
done
for f in BOOTX64.EFI limine-bios.sys limine-bios-cd.bin limine-uefi-cd.bin; do
    if [[ ! -f "${LIMINE_DIR}/${f}" ]]; then
        echo "[REPRO] ERROR: Missing Limine artifact: ${LIMINE_DIR}/${f}" >&2
        exit 1
    fi
done

WORK="$(mktemp -d /tmp/aksum_repro_XXXXXX)"
trap 'rm -rf "${WORK}"' EXIT
CLEAN_SRC="${WORK}/src"
mkdir -p "${CLEAN_SRC}" "${OUT_DIR}"

echo "[REPRO] 1. Copying clean source tree (excluding build outputs, node_modules, target, dist, .git)..."
tar -C "${SRC_ROOT}" \
    --exclude='./node_modules' \
    --exclude='./dist' \
    --exclude='./.git' \
    --exclude='./c-compiler/build' \
    --exclude='./os/target' \
    --exclude='./os/userspace/build' \
    --exclude='*.iso' \
    --exclude='*.img' \
    --exclude='*.vdi' \
    --exclude='*.tar.gz' \
    -cf - . | tar -C "${CLEAN_SRC}" -xf -

echo "[REPRO] 2. Creating source release archive..."
SRC_ARCHIVE="${OUT_DIR}/aksum-os-0.9.0-src.tar.gz"
tar --sort=name --mtime="@${SOURCE_DATE_EPOCH}" --owner=0 --group=0 --numeric-owner \
    -C "${CLEAN_SRC}" -czf "${SRC_ARCHIVE}" .

echo "[REPRO] 3. Building AKSUM compiler from scratch..."
make -C "${CLEAN_SRC}/c-compiler" clean >/dev/null
make -C "${CLEAN_SRC}/c-compiler" all >/dev/null

echo "[REPRO] 4. Fetching/verifying pinned Mbed TLS v3.6.2 & compiling freestanding bundle..."
MBEDTLS_SRC="${WORK}/mbedtls_src" bash "${CLEAN_SRC}/os/scripts/fetch_mbedtls.sh"
MBEDTLS_SRC="${WORK}/mbedtls_src" bash "${CLEAN_SRC}/os/scripts/build_mbedtls_freestanding.sh"

echo "[REPRO] 5. Building kernel ELF, hybrid ISO, and safe-installed GPT+ESP+DATA disk..."
LIMINE_DIR="${LIMINE_DIR}" bash "${CLEAN_SRC}/os/scripts/build_dist_09.sh"

echo "[REPRO] 6. Running integrity checks (ISO, GPT, FAT32, installer tests)..."
xorriso -indev "${CLEAN_SRC}/os/target/aksum-os.iso" -find / >/dev/null
sgdisk -v "${CLEAN_SRC}/os/target/aksum-os-disk.img" | grep -q "No problems found"
python3 "${CLEAN_SRC}/os/scripts/test_installer.py"

echo "[REPRO] 7. Exporting release artifacts & SHA256SUMS to ${OUT_DIR}..."
cp "${CLEAN_SRC}/os/target/aksum-kernel.elf" "${OUT_DIR}/"
cp "${CLEAN_SRC}/os/target/aksum_mbedtls_bundle.o" "${OUT_DIR}/"
cp "${CLEAN_SRC}/os/target/aksum-os.iso" "${OUT_DIR}/"
cp "${CLEAN_SRC}/os/target/aksum-os-disk.img" "${OUT_DIR}/"
cp "${CLEAN_SRC}/c-compiler/build/aksum" "${OUT_DIR}/aksum-compiler"

(
    cd "${OUT_DIR}" && sha256sum \
        aksum-kernel.elf \
        aksum_mbedtls_bundle.o \
        aksum-os.iso \
        aksum-os-disk.img \
        aksum-compiler \
        aksum-os-0.9.0-src.tar.gz
) > "${OUT_DIR}/SHA256SUMS"

cat "${OUT_DIR}/SHA256SUMS"
echo "[REPRO] Clean independent rebuild COMPLETE (SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH})."
