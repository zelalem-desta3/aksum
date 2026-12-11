# AKSUM 2.1 Release & Verification Process

## Release Gates (A–G)
1. **Gate A (Toolchain & Sanitizers):** `make -C c-compiler clean && make -C c-compiler test && make -C c-compiler test-san` must compile with zero warnings under `-std=c11 -Wall -Wextra -Werror` and pass all 30 C tests under both `-O2` and ASan+UBSan.
2. **Gate B (Self-Hosting Bootstrap):** Stage 2 and Stage 3 compilers built from `tools/aksum_selfhost/src/main.ak` must produce identical SHA-256 digests (`Stage 2 == Stage 3`).
3. **Gate C (Language, Concurrency & Stdlib):** `tests/conformance_v21.ak`, `tests/concurrency_stress.ak`, `tests/stdlib_stability.ak` (all 23 modules), `tests/std_tests.ak`, and `tests/std2_tests.ak` pass.
4. **Gate D (Showcase Apps):** All 11 showcase applications (`apps/01..11`, plus `07_pkg_consumer/mathlib`) build cold, hit incremental build cache, and pass `aksum test`.
5. **Gate E (Cross-Arch Honesty):** `--target` or `aksum.toml [build] target` values other than `x86_64-linux` fail cleanly with explicit unsupported-target diagnostics.
6. **Gate F (Benchmarks & Distribution):** `benchmarks/run_benchmarks.sh` passes regression/correctness gates; `scripts/build_dist.sh` generates `dist/aksum-2.1.0-linux-x86_64.tar.gz`, `SHA256SUMS`, `MANIFEST.json`, `SBOM.spdx.json`, and passes clean-environment (`env -i`) offline install/build/uninstall checks.
7. **Gate G (Unified CI & Web Workbench):** `scripts/ci_verify.sh`, `npm run lint`, `npm test`, and `npm run build` pass with no regressions.
