#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "[1/8] Clean build & unit tests (O2 + ASan/UBSan)..."
make -C c-compiler clean
make -C c-compiler test
make -C c-compiler test-san

AKSUM="${ROOT}/c-compiler/build/aksum"

echo "[2/8] Deterministic Stage 2 == Stage 3 self-hosting bootstrap..."
TMP_BOOT="$(mktemp -d /tmp/ak_ci_boot_XXXXXX)"
trap 'rm -rf "$TMP_BOOT"' EXIT
(
  cd tools/aksum_selfhost
  "$AKSUM" build --std-dir ../../lib/std src/main.ak -o "${TMP_BOOT}/stage1"
)
"${TMP_BOOT}/stage1" build tools/aksum_selfhost/src/main.ak -o "${TMP_BOOT}/stage2"
"${TMP_BOOT}/stage2" build tools/aksum_selfhost/src/main.ak -o "${TMP_BOOT}/stage3"
h2=$(sha256sum "${TMP_BOOT}/stage2" | awk '{print $1}')
h3=$(sha256sum "${TMP_BOOT}/stage3" | awk '{print $1}')
test "$h2" = "$h3"
echo "Bootstrap fixpoint OK: sha256=${h2}"

echo "[3/8] Conformance, concurrency stress, 24-module stdlib stability, and AKSUM 2.3 async/TLS/typography..."
"$AKSUM" run tests/conformance_v21.ak
"$AKSUM" run tests/concurrency_stress.ak
"$AKSUM" run tests/stdlib_stability.ak
"$AKSUM" run tests/async_runtime_v23.ak
"$AKSUM" run tests/net_tls_v22.ak
"$AKSUM" run tests/ethiopic_typography_v22.ak
"$AKSUM" run tests/std_tests.ak -- --hello
"$AKSUM" run tests/std2_tests.ak
(cd tools/aksum_selfhost && timeout 15s "$AKSUM" test)

echo "[4/8] Showcase apps 01..11 build + test..."
(cd apps/07_pkg_consumer/mathlib && timeout 15s "$AKSUM" pkg pack)
(cd apps/07_pkg_consumer/app && timeout 15s "$AKSUM" pkg install --allow-unsigned)
for d in apps/01_task_cli apps/02_file_util apps/03_http_api apps/04_net_diag apps/05_csv_proc apps/06_concurrent apps/07_pkg_consumer/mathlib apps/07_pkg_consumer/app apps/08_db_rest_api apps/09_gui_app apps/10_freestanding apps/11_c_ffi; do
  (cd "$d" && timeout 15s "$AKSUM" build && timeout 15s "$AKSUM" test)
done

echo "[5/8] Cross-arch target verification (AArch64 ET_EXEC + ET_REL & unsupported target rejection)..."
"$AKSUM" build --target aarch64-linux-gnu examples/hello_geez.ak -o "${TMP_BOOT}/hello_arm64"
readelf -h "${TMP_BOOT}/hello_arm64" | grep -q 'Machine:.*AArch64'
readelf -h "${TMP_BOOT}/hello_arm64" | grep -q 'Type:.*EXEC'
"$AKSUM" build --target aarch64-linux-gnu -c examples/hello_geez.ak -o "${TMP_BOOT}/hello_arm64.o"
readelf -h "${TMP_BOOT}/hello_arm64.o" | grep -q 'Machine:.*AArch64'
readelf -h "${TMP_BOOT}/hello_arm64.o" | grep -q 'Type:.*REL'
readelf -r "${TMP_BOOT}/hello_arm64.o" | grep -q 'R_AARCH64_'
if "$AKSUM" build --target riscv64-linux examples/hello_geez.ak -o "${TMP_BOOT}/bad_rv64" 2>/dev/null; then
  echo "ERROR: expected --target riscv64-linux to fail" >&2
  exit 1
fi

echo "[6/8] Benchmarks & regression gates..."
bash benchmarks/run_benchmarks.sh

echo "[7/8] Distribution tarball, SBOM, and offline install/uninstall..."
bash scripts/build_dist.sh

echo "[8/8] WebAssembly E2E parity, Web workbench tests & TypeScript lint..."
node --test tests/wasm_e2e.test.mjs
npm run lint
npm test

echo "AKSUM 3.0 CI VERIFICATION COMPLETE — ALL GATES PASSED"
