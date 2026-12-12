# AKSUM 2.1 — Execution Roadmap (Phases 0–18, Completed)

| Phase | Deliverable | Key Engineering Actions | Status |
|-------|-------------|-------------------------|--------|
| **0** | Real Baseline Audit & Architecture | Inspected compiler/linker/runtime/pkg/cache/tools/apps; established `AKSUM_21_*` baseline | **Verified Complete** |
| **1** | Frozen Language Spec & Conformance Suite | Added `docs/{LANGUAGE_SPEC,TYPE_SYSTEM,MEMORY_MODEL,ABI_SPECIFICATION,MIGRATION_GUIDE}.md` and `tests/conformance_v21.ak` | **Verified Complete** |
| **2** | Compiler Verification, IR Invariants & Differential Opt | Upgraded `ir_verify.c` (slot/temp/param/call/branch checks); guarded every pass in `ir_opt.c`; added PRNG `-O0..-O3/-Os/-Oz` differential tests | **Verified Complete** |
| **3** | Independent ELF & Linker Security Hardening | Overflow-safe `elf_mul_ok`/`elf_range_ok`, resource caps in `elf_obj.c`, relocation bounds in `linker.c`, explicit `.rela.dyn`/`.plt`/`.got` shdrs | **Verified Complete** |
| **4** | Genuine Self-Hosting Compiler & 3-Stage Bootstrap | Implemented native ELF64 x86-64 compiler in `tools/aksum_selfhost/src/*.ak`; deterministic `sha256(Stage2)==sha256(Stage3)`; `docs/BOOTSTRAP.md` | **Verified Complete** |
| **5** | Runtime Memory Safety & Diagnostics | Added live/peak/alloc/free counters, double-free poisoning/trap, `AKSUM_MEM_DEBUG=1` leak summary, panic backtrace in `rt_x86_64.c` & `runtime.c` | **Verified Complete** |
| **6** | Concurrency Maturity & Stress Verification | Added `condvar_wait_timeout_ms`, channel timeouts/try-ops, cancellation tokens in `std/sync.ak`; verified `tests/concurrency_stress.ak` (16/16) | **Verified Complete** |
| **7** | Standard Library API Stability & Hardening | Verified 23 modules in `tests/stdlib_stability.ak`, `tests/std_tests.ak -- --hello` (56/56), `tests/std2_tests.ak` (55/55); updated `docs/STANDARD_LIBRARY.md` | **Verified Complete** |
| **8** | Package Security, Signing & SBOM | Archive-bomb caps & `lstat` symlink checks in `pkg.c`; HMAC-SHA256 `keygen`/`sign`/`verify`/`trust`/`revoke`; `pkg audit --json`; `pkg graph`; `docs/PACKAGE_SECURITY.md` | **Verified Complete** |
| **9** | Build System & Cache Determinism | `cache_v=2` hashing `AKSUM_VERSION_STR`, `std_dir`, `-I` dirs, opt/size/freestanding flags; 11 invalidation scenarios; `[build] freestanding` | **Verified Complete** |
| **10** | Debugger, Profiler & LSP Hardening | Fixed `aksum prof` flag order, post-prologue breakpoints & `-O2` register vars in `debugger.c`, dynamic docs + `didClose` + structural JSON parser in `lsp.c` | **Verified Complete** |
| **11** | Real-World Applications Verification | Fixed `apps/10_freestanding` manifest/test path; verified cold+cached build & tests across all 11 apps (`01..11` + `mathlib`) | **Verified Complete** |
| **12** | Cross-Architecture Honest Documentation | Documented `x86_64-linux` (verified) vs `aarch64`/`riscv64` (rejected in CLI); added `--target` enforcement | **Verified Complete** |
| **13–14** | Sanitizer Testing & Reproducible Benchmarks | Verified `make test-san` (ASan/UBSan 30/30); upgraded `benchmarks/run_benchmarks.sh` to warmup+5-run median/p95, compile ms, RSS, and size parity | **Verified Complete** |
| **15–16** | Installer, SBOM & CI Automation | Updated `scripts/build_dist.sh` (`2.1.0`, `MANIFEST.json`, `SBOM.spdx.json`), offline `env -i` install/uninstall, and unified `scripts/ci_verify.sh` | **Verified Complete** |
| **17–18** | Complete Docs & Final Release Gate Verification | Added `OBJECT_FORMAT.md`, `LINKER_DESIGN.md`, `PROFILER.md`, `LSP.md`, `RELEASE_PROCESS.md`, `RELEASE_CHECKLIST_21.md`; all CI gates pass | **Verified Complete** |
