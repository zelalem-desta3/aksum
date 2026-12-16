# AKSUM 3.0.1 Production Readiness & Release Report

**Release Gate**: **PASS** (Tier-1 `x86_64-linux-gnu`, `wasm32-wasi`, `wasm32`, Package Manager/Registry, LSP/DAP, and AKSUM Studio verified; optional host tools not installed on this machine are transparently documented as unverified runtime executions).

---

## 1. Release Artifacts & Reproducibility

- **Tarball**: `dist/aksum-3.0.1-linux-x86_64.tar.gz`
- **Tarball SHA-256**: `c4a27b6a756ef9a67d7d5c47dcbca2aa0a13e0e74722fb6724b1173119a8419d`
- **Compiler Binary (`bin/aksum`) SHA-256**: `2fcc6d7d5fa0605f5a0d20cabac3ef88cb95dc679e579e17b334b272ef556a2f`
- **Runtime Archive (`bin/libaksum_rt.a`) SHA-256**: `470562a6f58df7e592926d2920d21f64176b3f849a90dd2287a682ecc02fcc5a`
- **Checksums & SBOM**: `dist/AKSUM/SHA256SUMS` (127 verified entries), `dist/AKSUM/MANIFEST.json`, `dist/AKSUM/BUILD_METADATA.json`, `dist/AKSUM/SUPPORTED_TARGETS.json`, `dist/AKSUM/SBOM.spdx.json`
- **Reproducibility (`scripts/verify_reproducibility.sh`)**: Two clean compiler builds (`-ffile-prefix-map`, `ar rcsD`) and two full tarball builds (`SOURCE_DATE_EPOCH=1797033600`, `tar --sort=name --numeric-owner`, `gzip -n`) produced byte-identical outputs.
- **Offline Install/Uninstall**: Verified in an isolated `env -i` clean prefix (version check, native ELF64 compile & run, `wasm32-wasi` compile, and complete uninstall cleanup).

---

## 2. Automated Verification Summary (`scripts/ci_verify.sh`)

| Suite | Result | Details |
|---|---|---|
| Host Toolchain Qualification (`scripts/check_toolchains.sh`) | PASS | Required tools present (`gcc 12.2.0`, `binutils 2.40`, `node v22.24.0`, `npm 10.9.9`, `python3 3.11.2`, `openssl 3.0.22`, `git 2.34.1`) |
| C Compiler Unit Tests (`-O2`) | PASS | 42/42 tests passed (`test_v301_opt_parity_and_runtime_hardening` added, incl. multi-file `aksum lint` fix) |
| C Compiler Sanitizers (`-fsanitize=address,undefined`) | PASS | 42/42 tests passed with zero memory leaks or undefined behavior |
| Self-Hosting Bootstrap Fixpoint | PASS | Stage 2 SHA-256 == Stage 3 SHA-256 |
| Stdlib (24 modules), Conformance, Concurrency, Async/TLS/Typography | PASS | All 8 language/runtime suites + `tools/aksum_selfhost test` passed |
| Showcase Apps (`apps/01..11`) | PASS | 12/12 targets built and passed tests |
| Release Demos (`demos/demo_a..demo_e`) | PASS | CLI with file I/O + error handling, HTTP loopback, epoll+TCP+UDP loopback, adaptive GUI/TUI, and dual `wasm32`/`wasm32-wasi` demos built, executed, and passed tests |
| LSP End-to-End (`tests/lsp_e2e.test.mjs` + `test_tooling_v2.sh`) | PASS | JSON-RPC 2.0 `initialize` (`3.0.1`), UTF-16 hover, cross-file definition, incremental `didChange`, `didClose`, `$/cancelRequest`, `-32601`/`-32602` |
| WebAssembly Parity (`tests/wasm_e2e.test.mjs`) | PASS | 9/9 tests passed (`wasm32-wasi` vs native stdout/exit parity & zero-import `wasm32` exports) |
| Studio API & Auth E2E (`tests/test_studio_e2e.mjs` + `:3000`) | PASS | `cli`/`lib`/`net`/`gui` templates, multi-file edit, diagnostics, single & suite tests, Git init/status/diff, multi-target build/run, traversal/symlink confinement, terminal allowlist, cross-origin `403`, and timing-safe Bearer auth `401`/`200` |
| TypeScript & Package Registry (`npm run lint`, `npm test`) | PASS | `tsc --noEmit` clean, 11 web compiler/conformance tests + Ed25519 HTTP registry E2E passed |

---

## 3. Observed Benchmark Measurements (`AKSUM_BENCH_RUNS=5`, `linux/x86_64`)

| Benchmark | Compile `-O2` (ms) | AKSUM `-O2` Med / p95 (ms) | GCC `-O2` Med (ms) | Peak RSS (KB) | Output Match |
|---|---|---|---|---|---|
| `bench_int` | 9.75 | 39.68 / 40.03 | 18.42 | 16032 | PASS (`1021145600`) |
| `bench_float` | 8.61 | 101.42 / 249.66 | 9.31 | 16644 | PASS (`10187641078`) |
| `bench_vec` | 13.02 | 10.33 / 12.69 | 3.57 | 16756 | PASS (`6517134368`) |
| `bench_io` | 17.85 | 6.92 / 7.57 | 2.18 | 17240 | PASS (`144000`) |

- **Compiler Pipeline (`bench_int.ak`)**: startup `1.50 ms`, `check` (lex+parse+sema) `8.49 ms`, object emit (`-c -O2`) `8.42 ms`, full compile+link (`-O2`) `9.24 ms`
- **`examples/hello_geez.ak` (`-O2`) Startup**: `0.81 ms` median (`1.23 ms` p95), `17248 KB` peak RSS, `43288 B` binary
- **LSP Session (`initialize` + `hover` + `shutdown`)**: `7.53 ms`
- **Studio Vite Build**: `4017.64 ms`
- **Incremental Cache (`apps/01_task_cli`)**: `43.98 ms` cold -> `5.26 ms` cached
- **Baseline Comparison vs. AKSUM 3.0 (`TEST_RESULTS.md`)**: Expanded from 40/40 to 42/42 C compiler tests (`-O2` + ASan/UBSan), maintained 4/4 GCC `-O2` output parity across `bench_*` with all regression gates (`<= 2000 ms` compile/LSP, `<= 500 ms` cached build) passing, and added measured compiler stage timings and Studio workflow coverage.

---

## 4. Host Limitations & Explicitly Unverified External Executions

1. **ARM64 (`aarch64-linux-gnu`) Execution**: `qemu-aarch64` and `aarch64-linux-gnu-gcc` are absent; compiler `ET_EXEC`/`ET_REL` generation and `R_AARCH64_*` relocations are verified via GNU `readelf 2.40`.
2. **LLVM Backend Execution**: `clang`, `llc`, `lli`, and `llvm-config` are absent; LLVM IR `.ll` generation (`--emit-llvm`) is verified cleanly.
3. **Standalone WASI CLI Engines**: `wasmtime` and `wasmer` are absent; WASI execution and parity are verified via Node.js `v22.24.0` `node:wasi` and `WebAssembly.validate`.
4. **External `gdb` DWARF Stepping**: `gdb` is absent; debugging and DWARF sections are verified through AKSUM's built-in `ptrace` debugger and `dap` test suite.
5. **Live X11 GUI Windowing**: Running headless (`$DISPLAY` unset); `std/gui` canvas rendering and honest `gui_x11_display_available()` reporting are verified without synthesizing X11 framebuffers.
6. **Git Repository Metadata**: `.git/` is absent in the container workspace snapshot; `.github/workflows/ci.yml` and `.github/workflows/release.yml` are prepared for GitHub-hosted `ubuntu-24.04` runners, and no remote pushes were performed.
