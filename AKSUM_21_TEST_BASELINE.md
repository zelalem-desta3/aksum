# AKSUM 2.1 — Verified Test Summary (`AKSUM_21_TEST_BASELINE.md`)

All checks below ran cleanly after AKSUM 2.1 hardening via `bash scripts/ci_verify.sh`.

| Gate / Suite | Result | Verification Scope |
|--------------|--------|--------------------|
| `make -C c-compiler clean && make -C c-compiler test` | **30 / 30 PASS** (0 warnings) | `-std=c11 -Wall -Wextra -Werror -O2`; frontend, IR verifier/optimizer, ELF/linker security, runtime traps, cache, pkg, E2E debugger/profiler/LSP |
| `make -C c-compiler test-san` | **30 / 30 PASS** (0 leaks/UB) | GCC AddressSanitizer + UndefinedBehaviorSanitizer |
| Stage 1 -> Stage 2 -> Stage 3 Bootstrap | **PASS (`Stage2 == Stage3`)** | Native ELF64 compilation (`sha256(stage2) == sha256(stage3) = 729c66a85e5ec9221cdc9c92bb482e97390b4e45b8919d7167ca5568659d51f2`) |
| `tools/aksum_selfhost` (`aksum test`) | **PASS (6 / 6)** | Lexer, Ge'ez numerals, ByteBuf, x86-64 encoder unit checks |
| `tests/conformance_v21.ak` | **PASS (21 / 21)** | Language grammar, precedence, eval order, casts, generics, traits, closures, `async`/`await`, `unsafe`, Ge'ez syntax |
| `tests/concurrency_stress.ak` | **PASS (16 / 16)** | Mutex contention, atomics, MPMC channels, timeouts, condvar timeouts, cancellation tokens, RwLock, WaitGroup, ThreadPool |
| `tests/stdlib_stability.ak` | **PASS** | Positive & negative edge cases across all 23 `lib/std/*.ak` modules |
| `tests/std_tests.ak -- --hello` & `tests/std2_tests.ak` | **PASS (56 / 56 + 55 / 55)** | Full 1.0 + 2.0 standard library regressions |
| Showcase Apps (`apps/01..11` + `mathlib`) | **PASS (12 / 12)** | Cold builds, incremental builds, and `aksum test` (including `apps/10_freestanding`) |
| `--target` Honesty Rejection | **PASS** | Cleanly rejects `aarch64-linux` and `riscv64-linux` with explicit diagnostic |
| `bash benchmarks/run_benchmarks.sh` | **PASS (4 / 4)** | Warmup + 5-run median/p95 timing, GCC `-O2` output parity, compile time, RSS, binary size, incremental cache speedup |
| `bash scripts/build_dist.sh` | **PASS** | `aksum-2.1.0-linux-x86_64.tar.gz`, `SHA256SUMS`, `MANIFEST.json`, `SBOM.spdx.json`, `env -i` offline install/compile/uninstall |
| `npm run lint` & `npm test` | **PASS (11 / 11)** | Web workbench TypeScript typecheck & web-vs-native parity conformance |
