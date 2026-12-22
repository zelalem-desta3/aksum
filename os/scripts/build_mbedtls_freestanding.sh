#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MBEDTLS_SRC="${MBEDTLS_SRC:-/tmp/mbedtls_src}"
OUT_DIR="$ROOT/os/target/mbedtls_build"
BUNDLE="$ROOT/os/target/aksum_mbedtls_bundle.o"

if [[ ! -d "$MBEDTLS_SRC/library" ]]; then
    echo "ERROR: Mbed TLS v3.6.2 source not found at $MBEDTLS_SRC" >&2
    exit 1
fi

rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR"

CFLAGS=(
    -ffreestanding -fno-stack-protector -mno-red-zone
    -mno-mmx -mno-sse -mno-sse2
    -mcmodel=kernel -fno-pic -fno-pie
    -O2 -std=c99 -Wall -Wno-unused-function -Wno-unused-parameter -Wno-pointer-sign
    -DMBEDTLS_CONFIG_FILE='"aksum_mbedtls_config.h"'
    -include "$ROOT/os/third_party/mbedtls/aksum_libc_protos.h"
    -I"$ROOT/os/third_party/mbedtls"
    -I"$MBEDTLS_SRC/include"
    -I"$MBEDTLS_SRC/library"
)
if [[ -n "${EXTRA_CFLAGS:-}" ]]; then
    # shellcheck disable=SC2206
    CFLAGS+=(${EXTRA_CFLAGS})
fi

echo "[MBEDTLS] Compiling freestanding Mbed TLS v3.6.2 (TLS 1.3 + X.509 + PSA Crypto)..."
OBJS=()
for src in "$MBEDTLS_SRC"/library/*.c; do
    base="$(basename "$src" .c)"
    # Skip unused platform-only/net_sockets/timing files
    case "$base" in
        net_sockets|timing|entropy_poll|mps_trace|debug) continue ;;
    esac
    obj="$OUT_DIR/${base}.o"
    gcc "${CFLAGS[@]}" -c "$src" -o "$obj"
    OBJS+=("$obj")
done

for src in \
    "$ROOT/os/third_party/mbedtls/aksum_libc_freestanding.c" \
    "$ROOT/os/third_party/mbedtls/aksum_tls_shim.c"
do
    base="$(basename "$src" .c)"
    obj="$OUT_DIR/${base}.o"
    gcc "${CFLAGS[@]}" -c "$src" -o "$obj"
    OBJS+=("$obj")
done

echo "[MBEDTLS] Linking ${#OBJS[@]} objects into $BUNDLE ..."
ld -r -o "$BUNDLE" "${OBJS[@]}"

echo "[MBEDTLS] Auditing unresolved symbols in $BUNDLE ..."
BAD_SYMS="$(nm -u "$BUNDLE" | awk '{print $2}' | grep -vE '^(aksum_tls_bio_recv_cb|aksum_tls_bio_send_cb|hw_rdrand64)$' || true)"
if [[ -n "$BAD_SYMS" ]]; then
    echo "ERROR: Unexpected unresolved host/libc symbols in $BUNDLE:" >&2
    echo "$BAD_SYMS" >&2
    exit 1
fi
echo "[MBEDTLS] Symbol audit PASS (only allowed kernel hooks: aksum_tls_bio_recv_cb, aksum_tls_bio_send_cb, hw_rdrand64)."
ls -lh "$BUNDLE"
echo "[MBEDTLS] Done."
