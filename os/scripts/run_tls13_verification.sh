#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MBEDTLS_SRC="${MBEDTLS_SRC:-/tmp/mbedtls_src}"
CERT_DIR="/tmp/tls13_certs"
BLD_DIR="/tmp/tls13_host_bld"

if [[ ! -d "$MBEDTLS_SRC/library" ]]; then
    echo "ERROR: Mbed TLS v3.6.2 source not found at $MBEDTLS_SRC (run os/scripts/fetch_mbedtls.sh)" >&2
    exit 1
fi

rm -rf "$CERT_DIR" "$BLD_DIR"
mkdir -p "$CERT_DIR" "$BLD_DIR"

# Generate real ECDSA P-256 Root CA -> Intermediate CA -> Leaf (SAN DNS:aksum.local)
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 3650 \
  -subj "/CN=AKSUM Test Root CA" -keyout "$CERT_DIR/root_ca.key" -out "$CERT_DIR/root_ca.pem" 2>/dev/null

cat > "$CERT_DIR/int.ext" <<EOF
basicConstraints=critical,CA:TRUE,pathlen:0
keyUsage=critical,keyCertSign,cRLSign
EOF
openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
  -subj "/CN=AKSUM Test Intermediate CA" -keyout "$CERT_DIR/int_ca.key" -out "$CERT_DIR/int_ca.csr" 2>/dev/null
openssl x509 -req -in "$CERT_DIR/int_ca.csr" -CA "$CERT_DIR/root_ca.pem" -CAkey "$CERT_DIR/root_ca.key" \
  -CAcreateserial -days 1825 -extfile "$CERT_DIR/int.ext" -out "$CERT_DIR/int_ca.pem" 2>/dev/null

cat > "$CERT_DIR/leaf.ext" <<EOF
basicConstraints=CA:FALSE
keyUsage=critical,digitalSignature
extendedKeyUsage=serverAuth
subjectAltName=DNS:aksum.local
EOF
openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
  -subj "/CN=aksum.local" -keyout "$CERT_DIR/server.key" -out "$CERT_DIR/server.csr" 2>/dev/null
openssl x509 -req -in "$CERT_DIR/server.csr" -CA "$CERT_DIR/int_ca.pem" -CAkey "$CERT_DIR/int_ca.key" \
  -CAcreateserial -days 365 -extfile "$CERT_DIR/leaf.ext" -out "$CERT_DIR/server.pem" 2>/dev/null
cat "$CERT_DIR/server.pem" "$CERT_DIR/int_ca.pem" > "$CERT_DIR/server_chain.pem"

# Short-lived leaf (10 days; harness shifts clock +10y to test expiry deterministically)
openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
  -subj "/CN=aksum.local" -keyout "$CERT_DIR/expired.key" -out "$CERT_DIR/expired.csr" 2>/dev/null
openssl x509 -req -in "$CERT_DIR/expired.csr" -CA "$CERT_DIR/int_ca.pem" -CAkey "$CERT_DIR/int_ca.key" \
  -CAcreateserial -days 10 -extfile "$CERT_DIR/leaf.ext" -out "$CERT_DIR/expired.pem" 2>/dev/null
cat "$CERT_DIR/expired.pem" "$CERT_DIR/int_ca.pem" > "$CERT_DIR/expired_chain.pem"

# Rogue untrusted CA + leaf
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 365 \
  -subj "/CN=Rogue Untrusted CA" -keyout "$CERT_DIR/rogue_ca.key" -out "$CERT_DIR/rogue_ca.pem" 2>/dev/null
openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
  -subj "/CN=aksum.local" -keyout "$CERT_DIR/rogue.key" -out "$CERT_DIR/rogue.csr" 2>/dev/null
openssl x509 -req -in "$CERT_DIR/rogue.csr" -CA "$CERT_DIR/rogue_ca.pem" -CAkey "$CERT_DIR/rogue_ca.key" \
  -CAcreateserial -days 365 -extfile "$CERT_DIR/leaf.ext" -out "$CERT_DIR/rogue_chain.pem" 2>/dev/null

# Compile genuine Mbed TLS v3.6.2 + aksum_tls_shim.c + host socket harness
CFLAGS=(-O2 -std=c99 -Wall -Wno-unused-function -Wno-unused-parameter -Wno-pointer-sign
  -DMBEDTLS_CONFIG_FILE='"aksum_mbedtls_config.h"'
  -include "$ROOT/os/third_party/mbedtls/aksum_libc_protos.h"
  -I"$ROOT/os/third_party/mbedtls"
  -I"$MBEDTLS_SRC/include"
  -I"$MBEDTLS_SRC/library")

OBJS=()
for src in "$MBEDTLS_SRC"/library/*.c; do
    base="$(basename "$src" .c)"
    case "$base" in
        net_sockets|timing|entropy_poll|mps_trace|debug) continue ;;
    esac
    gcc "${CFLAGS[@]}" -c "$src" -o "$BLD_DIR/${base}.o"
    OBJS+=("$BLD_DIR/${base}.o")
done

gcc "${CFLAGS[@]}" -c "$ROOT/os/third_party/mbedtls/aksum_tls_shim.c" -o "$BLD_DIR/aksum_tls_shim.o"
gcc -O2 -std=c11 -Wall \
  -DMBEDTLS_CONFIG_FILE='"aksum_mbedtls_config.h"' \
  -include "$ROOT/os/third_party/mbedtls/aksum_libc_protos.h" \
  -I"$ROOT/os/third_party/mbedtls" -I"$MBEDTLS_SRC/include" -I"$MBEDTLS_SRC/library" \
  -c "$ROOT/os/scripts/test_tls13_mbedtls.c" -o "$BLD_DIR/test_tls13_mbedtls.o"

gcc -pthread "$BLD_DIR/test_tls13_mbedtls.o" "$BLD_DIR/aksum_tls_shim.o" "${OBJS[@]}" -o "$BLD_DIR/test_tls13"
"$BLD_DIR/test_tls13" "$CERT_DIR"
