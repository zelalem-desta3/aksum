#!/usr/bin/env bash
set -euo pipefail

VERSION="3.6.2"
URL="https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v${VERSION}.tar.gz"
EXPECTED_SHA256="f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8"
DEST_DIR="${MBEDTLS_SRC:-/tmp/mbedtls_src}"
TARBALL="${MBEDTLS_TARBALL:-/tmp/mbedtls-${VERSION}.tar.gz}"

if [[ ! -f "$TARBALL" ]]; then
    echo "[FETCH] Downloading Mbed TLS v${VERSION} from ${URL} ..."
    curl -sSL --fail --max-time 120 -o "$TARBALL" "$URL"
fi

ACTUAL_SHA256="$(sha256sum "$TARBALL" | awk '{print $1}')"
if [[ "$ACTUAL_SHA256" != "$EXPECTED_SHA256" ]]; then
    echo "ERROR: SHA-256 mismatch for $TARBALL" >&2
    echo "  expected: $EXPECTED_SHA256" >&2
    echo "  actual:   $ACTUAL_SHA256" >&2
    exit 1
fi

echo "[FETCH] SHA-256 verified: $ACTUAL_SHA256"
rm -rf "$DEST_DIR"
mkdir -p "$DEST_DIR"
tar -xzf "$TARBALL" -C "$DEST_DIR" --strip-components=1
echo "[FETCH] Extracted Mbed TLS v${VERSION} to $DEST_DIR"
