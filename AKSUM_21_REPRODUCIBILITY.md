# AKSUM 2.1 — Reproducibility & Determinism Baseline (Phase 0)

## 1. Compiler Build Determinism

- `c-compiler/Makefile` builds with `-std=c11 -Wall -Wextra -Werror -O2` and emits zero warnings under GCC 12.2.0 (`x86_64-linux-gnu`).
- `aksum build` emits identical ELF64 binaries for identical source inputs when invoked multiple times (no `__DATE__`/`__TIME__`/random UUID timestamps baked into `.text`, `.data`, or headers).

## 2. Reproducibility Gaps Identified at Phase 0 Baseline

1. **Incremental Cache Blind Spots (`c-compiler/src/project.c`)**:
   - Currently `compute_project_input_sha256` hashes `entry_path`, `src/`, `aksum.toml`, `.aksum/pkgs/`, and optimization flags.
   - Changing `lib/std/*.ak`, changing an external `-I` imported module, or upgrading the `aksum` compiler binary does NOT change the project hash, risking non-reproducible stale cache hits (`Up-to-date`).
2. **Self-Hosting Bootstrap Determinism (`tools/aksum_selfhost/`)**:
   - Currently `tools/aksum_selfhost/src/main.ak` is only an expression evaluator, so Stage 2 == Stage 3 reproducibility is **Not Achieved** at Phase 0. Phase 4 will establish a full 3-stage bootstrap (`C11 aksum -> Stage1 -> Stage2 -> Stage3`) verifying `sha256(Stage2) == sha256(Stage3)`.
3. **Distribution Manifest & SBOM (`scripts/build_dist.sh`)**:
   - Currently writes `SHA256SUMS`, `install.sh`, `uninstall.sh`, and `.tar.gz.sha256`, but lacks a machine-readable `MANIFEST.json` and `SBOM.spdx.json` tying together exact compiler version, target triple, bootstrap hashes, and stdlib checksums.
4. **Benchmark Variance Reporting (`benchmarks/run_benchmarks.sh`)**:
   - Currently measures single-shot runs without warmup/multi-run variance (`min/median/p95`), memory RSS, incremental rebuild timing, or explicit regression thresholds.

## 3. Host Verification Toolchain Snapshot

- `gcc` 12.2.0 (build host compiler for Stage 0 C11 compiler)
- `readelf`, `objdump`, `nm`, `file`, `ar` (independent ELF inspection tools)
- `node` v22.23.5 + `npm` (Web Workbench test harness)
- Missing in container: `valgrind`, `qemu-aarch64-static`, `qemu-riscv64-static`, Xvfb/X11 server.
