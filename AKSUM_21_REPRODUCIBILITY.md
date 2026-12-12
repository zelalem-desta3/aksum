# AKSUM 2.1 — Reproducibility & Determinism Report

## 1. Compiler Build & Binary Determinism
- `c-compiler/Makefile` builds with `-std=c11 -Wall -Wextra -Werror -O2` cleanly (0 warnings on GCC 12.2.0 `x86_64-linux-gnu`).
- `aksum build` omits timestamps/random UUIDs from `.text`, `.rodata`, `.data`, and ELF headers so repeated builds produce identical SHA-256 digests.

## 2. Remediated Reproducibility Controls
1. **Versioned Cache `cache_v=2` (`c-compiler/src/project.c`)**:
   - Deterministic sorted traversal hashes `entry_path`, `src/`, `aksum.toml`, `.aksum/pkgs/`, `std_dir`, `-I` directories, optimization profile, `[build] freestanding`, and `AKSUM_VERSION_STR`.
   - Covered by 11 invalidation test cases in `test_v21_cache_and_pkg_hardening`.
2. **Self-Hosting 3-Stage Bootstrap Fixpoint (`tools/aksum_selfhost/`)**:
   - `Stage 0 (C11) -> Stage 1 -> Stage 2 -> Stage 3` verified deterministic (`sha256(Stage2) == sha256(Stage3)`).
3. **Distribution Manifest & SPDX-2.3 SBOM (`scripts/build_dist.sh`)**:
   - Emits `dist/AKSUM/SHA256SUMS`, `MANIFEST.json`, `SBOM.spdx.json`, and `aksum-2.1.0-linux-x86_64.tar.gz.sha256`.
   - Verified offline in a stripped `env -i PATH="/usr/bin:/bin"` prefix install, compile (`hello_geez.ak`), run, and uninstall cycle.
4. **Statistical Benchmarks (`benchmarks/run_benchmarks.sh`)**:
   - Runs 1 warmup + 5 timed iterations reporting compile time, `-O0`/`-O2`/`-O3` median and `-O2` p95 latencies, peak RSS (KB), binary sizes, GCC `-O2` output parity, and cold vs `cache_v=2` hit timing.

## 3. Host Environment Inventory (`x86_64` Container)
- Host toolchain: Linux `x86_64` (`4.19.0-gvisor`), GCC `12.2.0`, GNU Binutils (`as`, `ld`, `readelf`, `objdump`), Node `v22.23.5`, Python `3`, OpenSSL `3.0.22`, `libharfbuzz.so.0`, `libfreetype.so.6`.
- Absent in container: `clang`/`llc`, `qemu-aarch64-static`, `qemu-riscv64-static`, `valgrind`, `gdb`, `gh`, X11 display server (`DISPLAY` unset).
