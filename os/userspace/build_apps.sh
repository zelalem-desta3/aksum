#!/usr/bin/env bash
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
AKSUM="${ROOT_DIR}/c-compiler/build/aksum"
US_DIR="${ROOT_DIR}/os/userspace"
OUT_DIR="${US_DIR}/build"
mkdir -p "${OUT_DIR}"

APPS=(
    hello_ring3
    sysmon
    files
    editor
    calc
    netdiag
    ps_cmd
    sh_selfhost_probe
    terminal
    pkgmgr
    svcctl
    studio
    settings
    sysinfo
    secmon
)

for app in "${APPS[@]}"; do
    "${AKSUM}" build "${US_DIR}/${app}.ak" "${US_DIR}/crt0.s" \
        --target x86_64-none-elf --freestanding --no-stdlib \
        -T "${US_DIR}/user.ld" -e _start \
        -o "${OUT_DIR}/${app}.elf"
    echo "[USERSPACE] Built ${OUT_DIR}/${app}.elf ($(wc -c < "${OUT_DIR}/${app}.elf") bytes)"
done

# Build all 6 canonical .ኣክ native Ge'ez Ring-3 applications
GEEZ_APPS=(
    selam_demo
    system_info
    memory_test
    process_test
    file_test
    network_test
)

for app in "${GEEZ_APPS[@]}"; do
    "${AKSUM}" build "${US_DIR}/${app}.ኣክ" "${US_DIR}/crt0.s" \
        --target x86_64-none-elf --freestanding --no-stdlib \
        -T "${US_DIR}/user.ld" -e _start \
        -o "${OUT_DIR}/${app}.elf"
    echo "[USERSPACE] Built ${OUT_DIR}/${app}.elf ($(wc -c < "${OUT_DIR}/${app}.elf") bytes)"
done

