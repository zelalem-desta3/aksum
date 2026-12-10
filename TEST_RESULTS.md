# AKSUM Test Results

## Latest Verification Run (2026-12-09)

### 1. Native C11 Compiler & Runtime (`c-compiler/`)
- **`make -C c-compiler clean && make -C c-compiler`** (`-std=c11 -Wall -Wextra -Werror -O2`): **PASS (0 warnings)**
- **`make -C c-compiler test`**: **PASS (14 / 14 tests passed)**
  1. `test_utf8_and_normalization` — PASS
  2. `test_lexer_tokens_and_errors` — PASS
  3. `test_semantic_negative_cases` — PASS
  4. `test_ir_verifier_and_optimizer` — PASS
  5. `test_e2e_samples_and_core_features` — PASS
  6. `test_e2e_floats_strings_geez_and_many_args` — PASS
  7. `test_e2e_file_io_and_array_push` — PASS
  8. `test_runtime_safety_traps` — PASS
  9. `test_fuzz_and_stress_boundaries` — PASS
  10. `test_runtime_direct_unit` — PASS
  11. `test_module_imports_and_cycles` — PASS
  12. `test_optimization_levels` (`-O0`, `-O1`, `-O2`, `-O3`, `-Os`) — PASS
  13. `test_intrinsics_syscall_mem_float_and_threads` (syscalls, heap alloc, float sqrt, 4 OS threads + atomics) — PASS
  14. `test_sha256_manifest_cache_and_pkg_security` (NIST SHA-256 vectors, `aksum.toml`, incremental cache, `.akpkg` traversal rejection) — PASS
- **`make -C c-compiler test-san`** (`-fsanitize=address,undefined -fno-omit-frame-pointer`): **PASS (14 / 14 tests passed, 0 leaks, 0 UB)**
- **Note on Valgrind:** `valgrind` is not installed in the container environment; memory leak and undefined behavior checks were executed via GCC AddressSanitizer + UndefinedBehaviorSanitizer (`test-san`).

### 2. 13-Module Standard Library (`tests/std_tests.ak`)
- **`./c-compiler/build/aksum run tests/std_tests.ak -- --hello`**: **PASS (54 / 54 assertions passed across `core`, `str`, `collections`, `math`, `io`, `fs`, `time`, `sync`, `crypto`, `json`, `csv`, `net`, `test`)**

### 3. CLI Toolchain, Debugger (`ptrace`), LSP, Docgen, Installer & 7 Apps
- **`aksum doctor`**: **PASS (`READY (100% standalone)`)**
- **Project CLI (`new`, `build` incremental cache, `run`, `test`, `clean`)**: **PASS**
- **Doc Generator (`aksum doc lib/std -o docs/api`)**: **PASS (196 items in `API.md` + `index.html`)**
- **Native Debugger (`aksum debug`)**: **PASS (`ptrace` attach, `b 2`, `bt`, `regs`, `vars`, `c`, exit 42)**
- **Language Server (`aksum lsp`)**: **PASS (JSON-RPC 2.0 `initialize`, `publishDiagnostics`, `formatting`, `shutdown`, `exit`)**
- **Offline Package Manager (`aksum pkg`)**: **PASS (`init`, `build`, `add`, `list`, `info`, `install --offline`, `remove`, `.akpkg` traversal blocked)**
- **Distributable Installer (`make -C c-compiler dist` + `install.sh --prefix /tmp/aksum_inst` with empty `PATH` except installed `bin/` + `uninstall.sh`)**: **PASS**
- **7 Native Applications (`apps/01_task_cli` .. `apps/07_pkg_consumer`)**: **PASS (all unit suites + live CLI/HTTP/TCP/CSV/threaded/offline-package E2E runs)**

### 4. Web Workbench & Shared Web-vs-Native Conformance (`npm test`)
- **`npm test`** (`tests/aksum_compiler.test.ts` + `tests/conformance.test.ts`): **PASS (11 / 11 tests passed)**
- **`compile_applet` + `lint_applet`**: **PASS**
