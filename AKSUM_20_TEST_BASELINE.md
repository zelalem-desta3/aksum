# AKSUM 2.0 Verification & Test Baseline

## Pre-2.0 Baseline (`x86_64-linux`, 2026-12-10)
- `make -C c-compiler test`: **14 / 14 PASS**
- `make -C c-compiler test-san`: **14 / 14 PASS**
- `aksum run tests/std_tests.ak -- --hello`: **54 / 54 PASS**
- `npm test`: **11 / 11 PASS**

## Post-Upgrade AKSUM 2.0 Verified Results (`x86_64-linux`, 2026-12-10)
- **`make -C c-compiler test`** (`-std=c11 -Wall -Wextra -Werror -O2`): **26 / 26 PASS** (0 warnings)
- **`make -C c-compiler test-san`** (`-fsanitize=address,undefined`): **26 / 26 PASS** (0 leaks, 0 UB)
- **`./c-compiler/build/aksum doctor`**: **READY (100% standalone)**
- **`./c-compiler/build/aksum run tests/std_tests.ak -- --hello`**: **56 / 56 PASS**
- **`./c-compiler/build/aksum run tests/std2_tests.ak`**: **55 / 55 PASS**
- **All 11 Showcase Apps (`apps/01..11`)**: **11 / 11 PASS** (unit tests + E2E runs including live DB HTTP API, TUI/`-lX11` GUI app, `--freestanding` `< 16 KB` ELF64 binary, and bidirectional C FFI `.so` + generated C header)
- **Stage 2 Self-Hosting Frontend (`tools/aksum_selfhost/`)**: unit test + native Ge'ez/English evaluator run **PASS** (`eval = 42`)
- **Benchmarks (`./benchmarks/run_benchmarks.sh`)** — exact output parity (`PASS`) across AKSUM `-O0`/`-O2`/`-O3` vs GCC `-O0`/`-O2`:

| Benchmark | AKSUM -O0 (ms) | AKSUM -O2 (ms) | AKSUM -O3 (ms) | GCC -O0 (ms) | GCC -O2 (ms) | AKSUM -O2 Size | GCC -O2 Size | Output Match |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| `bench_int` | 50.48 | 37.47 | 36.67 | 24.23 | 17.23 | 36,344 B | 15,968 B | **PASS** (`1021145600`) |
| `bench_float` | 96.93 | 95.94 | 99.95 | 16.20 | 10.25 | 36,424 B | 15,968 B | **PASS** (`10187641078`) |
| `bench_vec` | 11.53 | 12.94 | 12.13 | 4.66 | 4.14 | 53,120 B | 16,120 B | **PASS** (`6517134368`) |
| `bench_io` | 7.74 | 8.34 | 7.75 | 4.08 | 2.33 | 62,496 B | 16,472 B | **PASS** (`144000`) |

- **Web Workbench (`npm test`, `compile_applet`, `lint_applet`)**: **11 / 11 PASS**

## Host Environment Capabilities
- `x86_64` Linux kernel (`4.19.0-gvisor`), `gcc`, `ld`, `as`, `make`, `python3`, `node`, `npm`
- System shared libraries verified for FFI: `libc.so.6`, `libm.so.6`, `libdl.so.2`, `libX11.so.6`
- Not present in container: `valgrind` (ASan + UBSan used instead), `Xvfb` (X11 display server; `apps/09_gui_app` runs TUI dashboard when `DISPLAY` is unset), `qemu-aarch64-static`, `qemu-riscv64-static`
