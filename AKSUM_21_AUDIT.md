# AKSUM 2.1 — Final Release Technical Audit

This audit records the verified state of AKSUM `2.1.0` after production hardening, automated regression testing, sanitizer runs, 3-stage self-hosting bootstrap, and clean-environment installation checks (`scripts/ci_verify.sh`).

## Classification Scale

- **Verified complete**: Inspected in source and verified end-to-end under clean execution, strict warnings (`-std=c11 -Wall -Wextra -Werror`), and sanitizers/CI gates.
- **Implemented with limitations**: Functional and verified for its declared scope (`x86_64-linux` native target), with explicitly documented architectural boundaries.
- **Not Implemented / Experimental**: Absent or strictly gated from production claims.

---

## Verified Component Status

1. **Compiler Frontend, Semantics, IR Verifier & Optimizer (`c-compiler/src/`)**: **Verified complete**
   - `ir_verify.c` validates operand slots (`OP_VAR`, `OP_TEMP`, `OP_IMM_STR`), parameter slot invariants, non-empty blocks, terminator placement, branch targets, `IR_CALL`/`IR_ARG`/`IR_ADDR_OF`, and CFG traversal.
   - `ir_opt.c` invokes `opt_verify_guard` before and after `-O1`/`-O2`/`-O3`/`-Os`/`-Oz` passes.
   - Verified by `30/30` tests under both `-O2` (`make -C c-compiler test`) and ASan+UBSan (`make -C c-compiler test-san`), including PRNG differential optimization equivalence.
2. **x86-64 Codegen, ELF64 Object Reader/Writer & Independent Linker (`x86_64_enc.c`, `elf_obj.c`, `linker.c`)**: **Verified complete (`x86_64-linux`)**
   - Overflow-safe `elf_mul_ok`/`elf_range_ok`, strict resource limits (`AK_MAX_ELF_*`, `AK_MAX_AR_MEMBERS`), relocation offset/width bounds verification, explicit `.rela.dyn`/`.plt`/`.got` section headers, and `W^X` `PT_LOAD` segments (`R|X` and `R|W`).
   - Target guard rejects unimplemented triples (`--target aarch64-linux`, `riscv64-linux`).
3. **Runtime Allocator & Memory Diagnostics (`rt_x86_64.c`, `runtime.c`)**: **Verified complete**
   - Tracks `mem_live_bytes`, `mem_peak_bytes`, `mem_alloc_count`, `mem_free_count`.
   - Poisons freed small/large headers (`0x44454144`) to trap double-free with stack backtrace and prints leak diagnostics when `AKSUM_MEM_DEBUG=1`.
4. **Standard Library (23 Modules in `lib/std/`)**: **Verified complete**
   - Passes `tests/stdlib_stability.ak` (all 23 modules), `tests/std_tests.ak -- --hello` (`56/56`), `tests/std2_tests.ak` (`55/55`), and `tests/concurrency_stress.ak` (`16/16` mutex/atomics/MPMC channels/timeout/cancellation/RwLock/WaitGroup/ThreadPool).
   - *Limitation*: `std/net` in 2.1 covers IPv4 TCP/UDP + HTTP; IPv6/poll/TLS belong to 2.2. `std/gui` runs in ANSI TUI mode when no X11 `DISPLAY` is running.
5. **Package Manager (`c-compiler/src/pkg.c`)**: **Implemented with limitations**
   - Verified archive-bomb limits (`4096` files, `64 MiB` file, `256 MiB` total), symlink & `../` path traversal defenses, `lstat` parent component checks, HMAC-SHA256 `keygen`/`sign`/`verify`/`trust`/`revoke`, `pkg audit --json` SBOM, and cycle-aware `pkg graph`.
   - *Limitation*: 2.1 `.akpkg` signing uses symmetric RFC 2104 HMAC-SHA256 (`ustar` 99-char paths); asymmetric Ed25519 signing belongs to 2.2.
6. **Build System & Cache `cache_v=2` (`project.c`)**: **Verified complete**
   - Hashes sorted directory contents across `src/`, `aksum.toml`, `.aksum/pkgs/`, `std_dir`, `-I` dirs, optimization flags, `[build] freestanding`, and `AKSUM_VERSION_STR`. Covered by 11 invalidation unit cases.
7. **Debugger, Profiler & LSP (`debugger.c`, `lsp.c`)**: **Implemented with limitations**
   - `aksum debug`: post-prologue breakpoints (`b <func>`), `-O2` register/stack local inspection (`vars`), `set`, `bt`, `watch`, conditional breakpoints verified E2E.
   - `aksum prof`: flexible `--freq`/`--out` flag ordering before or after executable, verified E2E.
   - `aksum lsp`: dynamic doc store, `didClose`, escape-aware structural JSON-RPC parser, hover/definition/completion/formatting/diagnostics verified E2E (`>40` docs).
   - *Limitation*: `.aksum_dbg` is custom rather than DWARF-4; LSP in 2.1 is single-document scoped (DWARF + DAP + workspace LSP belong to 2.2).
8. **Self-Hosting Compiler (`tools/aksum_selfhost/`)**: **Verified complete (for declared 2.1 scope)**
   - Replaces the 2.0 prototype evaluator with a modular 9-file native `x86_64-linux` ELF64 compiler.
   - Deterministic bootstrap fixpoint verified: `sha256(stage2) == sha256(stage3)`.
   - *Limitation*: emits static `x86_64-linux` executables without `-O1..-O3` SSA IR optimizer or `.o`/`.so` C FFI linking.
9. **Showcase Applications (`apps/01..11`), Installer & Web Workbench (`src-web/`)**: **Verified complete**
   - All 11 apps (including fixed `apps/10_freestanding`) build cleanly and pass `aksum test`.
   - `scripts/build_dist.sh` generates `aksum-2.1.0-linux-x86_64.tar.gz`, `MANIFEST.json`, `SBOM.spdx.json`, and passes clean `env -i` install/compile/uninstall.
   - `src-web/` passes `npm run lint`, `npm test` (`11/11`), `compile_applet`, and `lint_applet`.
