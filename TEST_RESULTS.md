# AKSUM Test Results

## Latest Verification Run (2026-12-10 — AKSUM 2.0)

### 1. Native C11 Compiler, Linker & Runtime (`c-compiler/`)
- **`make -C c-compiler clean && make -C c-compiler`** (`-std=c11 -Wall -Wextra -Werror -O2`): **PASS (0 warnings)**
- **`make -C c-compiler test`**: **PASS (26 / 26 tests passed)**
- **`make -C c-compiler test-san`** (`-fsanitize=address,undefined -fno-omit-frame-pointer`): **PASS (26 / 26 tests passed, 0 leaks, 0 UB)**
- **Covered suites:** UTF-8/NFC, lexer, semantic negative cases, IR verifier/optimizer, E2E core/floats/strings/Ge'ez/file I/O, safety traps, fuzz boundaries, runtime unit, module imports/cycles, `-O0..-O3/-Os` optimization levels, intrinsics/threads, SHA-256/manifest/cache/pkg security, sized types/tuples, enums/`Option`/`Result`/`match`, generics/traits/defaults/overloading/`const func`, closures/fn pointers, borrows/lifetimes, `unsafe`/raw pointers/layouts, moves/RAII `Drop`, `.o`/`.a`/linker, `.so`/C FFI, `--freestanding`, regalloc/TCO/inlining/LICM/unroll, and `async`/`await` + Stdlib 2.0.

### 2. Standard Library 2.0 (`lib/std/` — 23 Modules)
- **`./c-compiler/build/aksum run tests/std_tests.ak -- --hello`**: **PASS (56 / 56 checks)**
- **`./c-compiler/build/aksum run tests/std2_tests.ak`**: **PASS (55 / 55 checks across `arena`, `bytes`, `rand`, `log`, `compress`, `sync`, `process`, `cli`, `http`, `db`, `gui`)**

### 3. CLI Toolchain, Debugger, Profiler, LSP, Pkg, Docgen & Installer
- **`aksum doctor`**: **PASS (`READY (100% standalone)`)**
- **`aksum doc lib/std -o docs/api`**: **PASS (351 documented items -> `API.md` + `index.html`)**
- **`aksum debug`**: **PASS (`b <line|func>`, conditional `b`, `watch`, `x/`, `set`, `bt`, `regs`, `vars`, `c`)**
- **`aksum prof`**: **PASS (PC sampling + wall/CPU/peak RSS report)**
- **`aksum lsp`**: **PASS (`initialize`, `didOpen`, `documentSymbol`, `hover`, `completion`, `rename`, `shutdown`, `exit`)**
- **`aksum pkg`**: **PASS (`init`, `build`, `publish`, `add`, `list`, `info`, `audit`, `install --offline`)**
- **Distributable Bundle (`./scripts/build_dist.sh`) + Isolated `--prefix` Install/Uninstall**: **PASS**

### 4. Showcase Applications (`apps/01..11`) & Stage 2 Self-Host (`tools/aksum_selfhost/`)
- **`apps/01_task_cli` .. `apps/07_pkg_consumer/app`**: **PASS (all unit suites + E2E runs)**
- **`apps/08_db_rest_api`**: **PASS (unit tests + live HTTP + DB persistence `--self-test`)**
- **`apps/09_gui_app`**: **PASS (unit tests + TUI mode + dynamic `-lX11` FFI build)**
- **`apps/10_freestanding`**: **PASS (unit tests + raw syscall `--freestanding` `< 16 KB` ELF64 execution)**
- **`apps/11_c_ffi`**: **PASS (unit tests + AKSUM calling `libm`/`libc` + GCC C host calling `libakffi.so` via generated `akffi.h`)**
- **`tools/aksum_selfhost`**: **PASS (unit tests + native Ge'ez/English evaluator run `eval = 42`)**

### 5. AKSUM vs GCC Benchmarks (`./benchmarks/run_benchmarks.sh`)
- **`bench_int`**, **`bench_float`**, **`bench_vec`**, **`bench_io`**: **4 / 4 PASS (exact output parity across AKSUM `-O0`/`-O2`/`-O3` vs GCC `-O0`/`-O2`)**

### 6. Web Workbench (`npm test`, `compile_applet`, `lint_applet`)
- **`npm test`** (`tests/aksum_compiler.test.ts` + `tests/conformance.test.ts`): **PASS (11 / 11 tests passed)**
- **`compile_applet` + `lint_applet`**: **PASS**
