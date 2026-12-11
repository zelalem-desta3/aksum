# AKSUM 2.1 — Execution Roadmap (Phases 0–18)

| Phase | Deliverable | Key Engineering Actions | Status |
|-------|-------------|-------------------------|--------|
| **0** | Real Baseline Audit & Architecture | Inspect compiler/linker/runtime/pkg/cache/tools/apps; write `AKSUM_21_*` reports | **Completed** |
| **1** | Frozen Language Spec & Conformance Suite | Write frozen `docs/{LANGUAGE_SPEC,TYPE_SYSTEM,MEMORY_MODEL,ABI_SPECIFICATION,MIGRATION_GUIDE}.md`; add valid/invalid/diagnostic conformance fixtures | Next |
| **2** | Compiler Verification, IR Invariants & Differential Opt | Upgrade `ir_verify.c` (slot/temp/param/call/reachability); run before & after every pass in `ir_opt.c`; add `-O0..-O3/-Os/-Oz` differential + PRNG property tests | Planned |
| **3** | Independent ELF & Linker Security Hardening | Fix overflow & bounds checks in `elf_obj.c` & `linker.c`; enforce resource caps; emit `.rela.dyn`/`.plt`/`.got` shdrs; add malformed ELF corpus | Planned |
| **4** | Genuine Self-Hosting Compiler & 3-Stage Bootstrap | Implement modular native ELF64 x86-64 compiler in `tools/aksum_selfhost/src/*.ak`; complete C11 -> Stage1 -> Stage2 -> Stage3 (`sha256(S2)==sha256(S3)`); compile stdlib/apps; write `docs/BOOTSTRAP.md` | Planned |
| **5** | Runtime Memory Safety & Diagnostics | Add alloc/free/live/peak counters, double-free detection, `AKSUM_MEM_DEBUG=1` leak report, panic backtrace in `rt_x86_64.c` & `runtime.c` | Planned |
| **6** | Concurrency Maturity & Stress Verification | Add `condvar_wait_timeout_ms`, channel timeouts/try-ops, cancellation token in `std/sync.ak`; stress test threads, locks, pools, channels | Planned |
| **7** | Standard Library API Stability & Hardening | Add `tests/stdlib_stability.ak`, bounds/error tests, update `docs/STANDARD_LIBRARY.md` | Planned |
| **8** | Package Security, Signing & SBOM | Archive-bomb caps & `lstat` symlink protection in `pkg.c`; `keygen`/`sign`/`verify`/`trust`/`revoke`; `pkg audit --json` SBOM; `pkg graph`; `docs/PACKAGE_SECURITY.md` | Planned |
| **9** | Build System & Cache Determinism | Include compiler version, `lib/std/*.ak`, and `-I` imports in `project.c` SHA-256; strict cache parsing; 11 invalidation test scenarios; `[build] freestanding` support | Planned |
| **10** | Debugger, Profiler & LSP Hardening | Fix `aksum prof` flexible arg parsing; improve debugger prologue/multi-module frame handling; dynamic/larger doc store & resilience in `lsp.c`; E2E tests | Planned |
| **11** | Real-World Applications Verification | Fix `apps/10_freestanding` test & manifest; harden HTTP/DB/CLI/Net/FFI apps (`01..11`) and run full production checks | Planned |
| **12** | Cross-Architecture Honest Documentation | Document `x86_64-linux` (Verified Complete) vs `aarch64`/`riscv64` (Not Implemented) accurately across docs | Planned |
| **13–14** | Fuzzing, Sanitizer Testing & Reproducible Benchmarks | Expand ASan/UBSan fuzz corpus (`test-san`); multi-run warmup/variance/RSS/compile-time benchmark suite with regression budgets | Planned |
| **15–16** | Installer, SBOM & CI Automation | Upgrade `scripts/build_dist.sh` (`2.1.0`, `MANIFEST.json`, `SBOM.spdx.json`); create `scripts/ci_verify.sh` covering clean build, sanitizers, bootstrap, apps, installer | Planned |
| **17–18** | Complete Docs & Final Release Gate Verification | Add/update `OBJECT_FORMAT.md`, `LINKER_DESIGN.md`, `PROFILER.md`, `LSP.md`, `RELEASE_PROCESS.md`, `BOOTSTRAP.md`; verify Release Gates A–G | Planned |
