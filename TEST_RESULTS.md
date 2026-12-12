# AKSUM Test Results

## Latest Verification Run (2026-12-12 — AKSUM 2.1 Complete)

### 1. Native C11 Compiler, Linker & Runtime (`c-compiler/`)
- **`make -C c-compiler clean && make -C c-compiler`** (`-std=c11 -Wall -Wextra -Werror -O2`): **PASS (0 warnings)**
- **`make -C c-compiler test`**: **PASS (30 / 30 suites)**
- **`make -C c-compiler test-san`** (`-fsanitize=address,undefined -fno-omit-frame-pointer`): **PASS (30 / 30 suites, 0 leaks, 0 UB)**
- **Hardened regression suites (`test_v21_*`):** IR verifier negative cases + PRNG differential `-O0..-O3/-Os/-Oz`, ELF overflow & relocation bounds + runtime double-free trap & `AKSUM_MEM_DEBUG=1`, `cache_v=2` 11 invalidation cases + `.akpkg` bomb/symlink/HMAC revocation, and E2E debugger/profiler/LSP.

### 2. Self-Hosting Bootstrap & Language Suites
- **Stage 1 -> Stage 2 -> Stage 3 Bootstrap**: **PASS** (`sha256(stage2) == sha256(stage3) = 729c66a85e5ec9221cdc9c92bb482e97390b4e45b8919d7167ca5568659d51f2`)
- **`tools/aksum_selfhost` (`aksum test`)**: **PASS (6 / 6)**
- **`tests/conformance_v21.ak`**: **PASS (21 / 21)**
- **`tests/concurrency_stress.ak`**: **PASS (16 / 16)**
- **`tests/stdlib_stability.ak`** + **`tests/std_tests.ak -- --hello`** + **`tests/std2_tests.ak`**: **PASS (all 23 modules)**

### 3. Showcase Applications, Benchmarks & Distribution
- **Apps `01..11` + `07_pkg_consumer/mathlib`**: **PASS (12 / 12 build + `aksum test`)**
- **`--target aarch64-linux` & `--target riscv64-linux`**: **PASS (cleanly rejected)**
- **`bash benchmarks/run_benchmarks.sh`**: **PASS (4 / 4 GCC `-O2` output parity + regression gates)**
- **`bash scripts/build_dist.sh`**: **PASS (`aksum-2.1.0-linux-x86_64.tar.gz`, `MANIFEST.json`, `SBOM.spdx.json`, offline `env -i` install/uninstall)**

### 4. Web Workbench (`src-web/`)
- **`npm run lint`** (`tsc --noEmit`) + **`npm test`**: **PASS (11 / 11)**
- **`compile_applet` + `lint_applet`**: **PASS**
