# AKSUM 2.1 Release Checklist

This checklist reflects verified execution on `x86_64-linux` inside the repository workspace (`bash scripts/ci_verify.sh`).

## Verification Pipeline Status
- [x] **Clean C11 compiler build** (`make -C c-compiler clean && make -C c-compiler`): `-std=c11 -Wall -Wextra -Werror -O2`, 0 warnings.
- [x] **Strict unit & E2E tests** (`make -C c-compiler test`): 30 / 30 suites PASS.
- [x] **ASan + UBSan tests** (`make -C c-compiler test-san`): 30 / 30 suites PASS (0 leaks, 0 UB).
- [x] **3-stage self-hosting bootstrap** (`Stage 0 C11 -> Stage 1 -> Stage 2 -> Stage 3`): PASS, bit-for-bit fixpoint `sha256(stage2) == sha256(stage3) = 729c66a85e5ec9221cdc9c92bb482e97390b4e45b8919d7167ca5568659d51f2`.
- [x] **Language conformance & stdlib**: `conformance_v21.ak` (21/21), `concurrency_stress.ak` (16/16), `stdlib_stability.ak` (23 modules), `std_tests.ak -- --hello` (56/56), `std2_tests.ak` (55/55), `tools/aksum_selfhost` (6/6).
- [x] **Showcase apps (`apps/01..11` + `mathlib`)**: All 12 project builds and `aksum test` suites PASS.
- [x] **Unsupported-target honesty rejection**: `--target aarch64-linux` and `--target riscv64-linux` fail with explicit diagnostic.
- [x] **Reproducible benchmarks**: `benchmarks/run_benchmarks.sh` PASS (1 warmup + 5 runs median/p95, compile ms, RSS, size, GCC `-O2` output parity).
- [x] **Distribution bundle, SBOM & offline install/uninstall**: `scripts/build_dist.sh` emits `dist/aksum-2.1.0-linux-x86_64.tar.gz`, `SHA256SUMS`, `MANIFEST.json`, `SBOM.spdx.json` and verifies `env -i` install/compile/uninstall.
- [x] **Web workbench**: `npm run lint`, `npm test` (11/11), `compile_applet`, and `lint_applet` PASS.

## Environment Scope Note
- Verification ran on the local Linux `x86_64` snapshot workspace (`/app/applet`) without `.git` / `gh` remote credentials attached; git branch tagging (`aksum-2.1-hardening`) and GitHub PR synchronization must be executed from a workstation/CI checkout with repository push access.
