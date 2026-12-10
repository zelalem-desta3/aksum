# AKSUM 2.0 Independent Test Baseline

Executed independently on `2026-12-10` on `Linux x86_64` prior to AKSUM 2.0 modifications.

- **`make -C c-compiler test`**: **14 / 14 PASS**
- **`make -C c-compiler test-san`** (ASan + UBSan): **14 / 14 PASS**
- **`./c-compiler/build/aksum doctor`**: **READY (100% standalone)**
- **`./c-compiler/build/aksum run tests/std_tests.ak -- --hello`**: **54 / 54 PASS**
- **`npm test`** (`tests/aksum_compiler.test.ts` + `tests/conformance.test.ts`): **11 / 11 PASS**
- **Host Environment Capabilities Verified:**
  - `x86_64` Linux kernel (`4.19.0-gvisor`), `gcc`, `ld`, `as`, `make`, `python3`, `node`, `npm`
  - Shared system libraries available for C FFI testing: `libc.so.6`, `libm.so.6`, `libdl.so.2`, `libX11.so.6`, `libSDL2-2.0.so.0`
  - Not present in container: `valgrind`, `Xvfb` (headless X11 display), `qemu-aarch64-static`, `qemu-riscv64-static`
