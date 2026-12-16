#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1797033600}"

echo "[Repro 1/3] Checking clean C compiler binary & runtime archive reproducibility..."
make -C "$ROOT_DIR/c-compiler" repro-check

echo "[Repro 2/3] Checking deterministic distribution tarball & manifest generation..."
TMP_REPRO="$(mktemp -d "${TMPDIR:-/tmp}/ak_dist_repro_XXXXXX")"
trap 'rm -rf "$TMP_REPRO"' EXIT

bash "$ROOT_DIR/scripts/build_dist.sh" >/dev/null
cp "$ROOT_DIR/dist/aksum-3.0.1-linux-x86_64.tar.gz" "$TMP_REPRO/tar1.tar.gz"
cp "$ROOT_DIR/dist/AKSUM/SHA256SUMS" "$TMP_REPRO/sums1.txt"

sleep 1
bash "$ROOT_DIR/scripts/build_dist.sh" >/dev/null
cp "$ROOT_DIR/dist/aksum-3.0.1-linux-x86_64.tar.gz" "$TMP_REPRO/tar2.tar.gz"
cp "$ROOT_DIR/dist/AKSUM/SHA256SUMS" "$TMP_REPRO/sums2.txt"

h_tar1=$(sha256sum "$TMP_REPRO/tar1.tar.gz" | awk '{print $1}')
h_tar2=$(sha256sum "$TMP_REPRO/tar2.tar.gz" | awk '{print $1}')
h_sum1=$(sha256sum "$TMP_REPRO/sums1.txt" | awk '{print $1}')
h_sum2=$(sha256sum "$TMP_REPRO/sums2.txt" | awk '{print $1}')

echo "  Tarball run 1: $h_tar1"
echo "  Tarball run 2: $h_tar2"
echo "  SHA256SUMS 1 : $h_sum1"
echo "  SHA256SUMS 2 : $h_sum2"

test "$h_tar1" = "$h_tar2"
test "$h_sum1" = "$h_sum2"

echo "[Repro 3/3] Rebuilding main compiler build directory cleanly..."
make -C "$ROOT_DIR/c-compiler" all >/dev/null
echo "REPRODUCIBILITY VERIFICATION PASSED"
