#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "[1/9] Host toolchain qualification..."
bash scripts/check_toolchains.sh

echo "[2/9] Clean build, 42 unit tests (O2 + ASan/UBSan), & compiler reproducibility..."
make -C c-compiler clean
make -C c-compiler test
make -C c-compiler test-san
make -C c-compiler repro-check

AKSUM="${ROOT}/c-compiler/build/aksum"
STD="${ROOT}/lib/std"

echo "[3/9] Deterministic Stage 2 == Stage 3 self-hosting bootstrap..."
TMP_BOOT="$(mktemp -d "${TMPDIR:-/tmp}/ak_ci_boot_XXXXXX")"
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

echo "[4/9] Conformance, concurrency stress, 24-module stdlib stability, and AKSUM async/TLS/typography..."
"$AKSUM" run tests/conformance_v21.ak
"$AKSUM" run tests/concurrency_stress.ak
"$AKSUM" run tests/stdlib_stability.ak
"$AKSUM" run tests/async_runtime_v23.ak
"$AKSUM" run tests/net_tls_v22.ak
"$AKSUM" run tests/ethiopic_typography_v22.ak
"$AKSUM" run tests/std_tests.ak -- --hello
"$AKSUM" run tests/std2_tests.ak
(cd tools/aksum_selfhost && timeout 15s "$AKSUM" test)

echo "[5/9] Showcase apps 01..11 + 5 release demos (demo_a..demo_e)..."
(cd apps/07_pkg_consumer/mathlib && timeout 15s "$AKSUM" pkg pack)
(cd apps/07_pkg_consumer/app && timeout 15s "$AKSUM" pkg install --allow-unsigned)
for d in apps/01_task_cli apps/02_file_util apps/03_http_api apps/04_net_diag apps/05_csv_proc apps/06_concurrent apps/07_pkg_consumer/mathlib apps/07_pkg_consumer/app apps/08_db_rest_api apps/09_gui_app apps/10_freestanding apps/11_c_ffi; do
  (cd "$d" && timeout 15s "$AKSUM" build && timeout 15s "$AKSUM" test)
done
for d in demos/demo_a_cli demos/demo_b_http demos/demo_c_net demos/demo_d_gui; do
  (cd "$d" && timeout 15s "$AKSUM" build --std-dir "$STD" && timeout 15s "$AKSUM" run --std-dir "$STD" && timeout 15s "$AKSUM" test --std-dir "$STD")
done
(
  cd demos/demo_e_wasm
  mkdir -p target
  "$AKSUM" build --std-dir "$STD" --target x86_64-linux-gnu src/main.ak -o target/demo_native
  ./target/demo_native
  "$AKSUM" build --std-dir "$STD" --target wasm32-wasi src/main.ak -o target/demo_wasi.wasm
  node host.mjs wasi target/demo_wasi.wasm
  "$AKSUM" build --std-dir "$STD" --target wasm32 src/main.ak -o target/demo_lib.wasm
  node host.mjs exports target/demo_lib.wasm
  "$AKSUM" test --std-dir "$STD"
)

echo "[6/9] Cross-arch ELF, LLVM IR emission, & unsupported target rejection..."
"$AKSUM" build --target aarch64-linux-gnu examples/hello_geez.ak -o "${TMP_BOOT}/hello_arm64"
readelf -h "${TMP_BOOT}/hello_arm64" | grep -q 'Machine:.*AArch64'
readelf -h "${TMP_BOOT}/hello_arm64" | grep -q 'Type:.*EXEC'
"$AKSUM" build --target aarch64-linux-gnu -c examples/hello_geez.ak -o "${TMP_BOOT}/hello_arm64.o"
readelf -h "${TMP_BOOT}/hello_arm64.o" | grep -q 'Machine:.*AArch64'
readelf -h "${TMP_BOOT}/hello_arm64.o" | grep -q 'Type:.*REL'
readelf -r "${TMP_BOOT}/hello_arm64.o" | grep -q 'R_AARCH64_'
"$AKSUM" build --emit-llvm examples/hello_geez.ak -o "${TMP_BOOT}/hello.ll"
grep -q 'define .*@main' "${TMP_BOOT}/hello.ll"
if "$AKSUM" build --target riscv64-linux examples/hello_geez.ak -o "${TMP_BOOT}/bad_rv64" 2>/dev/null; then
  echo "ERROR: expected --target riscv64-linux to fail" >&2
  exit 1
fi

echo "[7/9] Benchmarks & regression gates..."
bash benchmarks/run_benchmarks.sh

echo "[8/9] Reproducible distribution tarball, SBOM, & clean-prefix install/uninstall..."
bash scripts/verify_reproducibility.sh

echo "[9/9] Tooling, Distribution E2E, LSP E2E, Studio API E2E, WebAssembly E2E, & TypeScript checks..."
bash tests/test_tooling_v2.sh
bash tests/test_distribution_e2e.sh
node --test tests/lsp_e2e.test.mjs
node --test tests/wasm_e2e.test.mjs
node --test tests/test_studio_e2e.mjs
npm run lint
npm test

echo "AKSUM 3.0.1 CI VERIFICATION COMPLETE — ALL GATES PASSED"
