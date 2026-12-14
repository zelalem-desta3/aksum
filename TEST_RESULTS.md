# AKSUM Test Results

## Latest Verification Run (2026-12-14 — AKSUM 3.0 Complete)

### 1. Native C11 Compiler, Linker, Safety & WASM Backend (`c-compiler/`)
- **`make -C c-compiler clean && make -C c-compiler`** (`-std=c11 -Wall -Wextra -Werror -O2`): **PASS (0 warnings)**
- **`make -C c-compiler test`**: **PASS (40 / 40 suites)**
- **`make -C c-compiler test-san`** (`-fsanitize=address,undefined -fno-omit-frame-pointer`): **PASS (40 / 40 suites, 0 leaks, 0 UB)**
- **AKSUM 3.0 compiler suites (`test_v3_*`)**: ownership/borrow/lifetime/bounds checks, generics/associated types/`?`/match exhaustiveness/visibility/comptime `static_assert!`, and native WebAssembly 1.0 (`wasm32-wasi` & `wasm32`) code generation (`-O0` and `-O2`).

### 2. WebAssembly (`wasm32-wasi` & `wasm32`) E2E & Native Parity (`tests/wasm_e2e.test.mjs`)
- **`node --test tests/wasm_e2e.test.mjs`**: **PASS (9 / 9 suites)**
- **Verified parity**: Exact stdout and exit code parity across `x86_64-linux-gnu` (`-O0`/`-O2`) and `wasm32-wasi` (`-O0`/`-O2`) on all 6 examples (`01_hello_wasi`, `02_math_lib`, `03_json_parser`, `04_http_handler`, `05_browser_module`, `06_wasi_cli` including CLI `--sum`/`--greet` UTF-8/`--bad` cases).
- **Standalone browser modules (`--target wasm32`)**: Zero external imports verified via `WebAssembly.Module.imports(mod)`, `WebAssembly.validate`, and direct JS typed export invocation (`02_math_lib` and `05_browser_module` + `05_browser_host.mjs`) on Node.js v22 `WebAssembly` + `node:wasi`.

### 3. Self-Hosting Bootstrap, Networking/TLS, Typography & Language Suites
- **Stage 1 -> Stage 2 -> Stage 3 Bootstrap**: **PASS** (`sha256(stage2) == sha256(stage3) = 729c66a85e5ec9221cdc9c92bb482e97390b4e45b8919d7167ca5568659d51f2`)
- **`tools/aksum_selfhost` (`aksum test`)**: **PASS**
- **`tests/conformance_v21.ak`**, **`tests/concurrency_stress.ak`**, **`tests/stdlib_stability.ak`**, **`tests/async_runtime_v23.ak`**, **`tests/net_tls_v22.ak`**, **`tests/ethiopic_typography_v22.ak`**, **`tests/std_tests.ak -- --hello`**, **`tests/std2_tests.ak`**: **PASS**

### 4. Showcase Applications, Cross-Arch, Benchmarks, CI & Web Workbench
- **Apps `01..11` + `07_pkg_consumer/mathlib`**: **PASS (12 / 12 build + `aksum test`)**
- **Cross-arch `--target aarch64-linux-gnu` (`ET_EXEC` & `ET_REL` with `R_AARCH64_*`) & `--target riscv64-linux` rejection**: **PASS**
- **`bash benchmarks/run_benchmarks.sh`**: **PASS (4 / 4 GCC `-O2` output parity + regression gates)**
- **`bash scripts/build_dist.sh`**: **PASS (462 documented API items, `MANIFEST.json`, `SBOM.spdx.json`, offline install/uninstall)**
- **`bash scripts/ci_verify.sh`**: **PASS (all 8 CI gates including WebAssembly E2E, `npm run lint`, and `npm test` with 11 / 11 + registry E2E)**

### 5. Environment Tooling Constraints
- **Available and verified**: `gcc`, `node` v22 (`WebAssembly` + `node:wasi`), `npm`, `tsx`, `readelf`, `openssl`.
- **Unavailable on host (not executed natively via these external tools)**: `clang`, `llc`, `qemu-aarch64`, `wasmtime`, `wasmer`, `wabt` (`wasm-validate`/`wat2wasm`), `Xvfb`, `gdb`. (WebAssembly validation and WASI/standalone execution were verified via Node.js v22 `WebAssembly` and `node:wasi`; LLVM IR emission and AArch64 ELF headers/relocations were verified structurally.)
