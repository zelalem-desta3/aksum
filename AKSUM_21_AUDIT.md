# AKSUM 2.1 — Independent Baseline Technical Audit (Phase 0)

This audit evaluates the existing AKSUM 2.0 codebase (`c-compiler/`, `lib/std/`, `tools/aksum_selfhost/`, `apps/`, `scripts/`, `src-web/`) strictly by inspecting source implementations and running independent verification commands rather than relying on prior status reports.

## Classification Scale

- **Verified complete**: Source inspected, works end-to-end with strong verification and no blocking defects.
- **Implemented with limitations**: Functional core exists and passes baseline checks, with documented gaps or edge-case hardening required in 2.1.
- **Partially implemented**: Significant functionality exists, but critical capabilities for production readiness are incomplete.
- **Placeholder**: Stub or prototype; does not fulfill production requirements.
- **Broken**: Fails under clean execution conditions.
- **Missing**: Feature absent.

---

## Component-by-Component Audit

### 1. Native Machine Code Generation (`c-compiler/src/x86_64_enc.c`, `codegen_elf64.c`, `codegen_x86_64.c`)
- **Implementation location**: `c-compiler/src/x86_64_enc.c`, `c-compiler/src/codegen_elf64.c`, `c-compiler/src/codegen_x86_64.c`
- **Public interface**: `codegen_elf64_build_with_opts`, `codegen_elf64_build_module_obj`, `codegen_elf64_build_runtime_obj`, `codegen_x86_64_emit`
- **Internal architecture**: Lowers typed 3-address SSA-like IR (`IRModule`) directly to x86-64 machine bytes using a custom instruction encoder and a linear-scan register allocator (at `-O2`+), plus fallback AT&T assembly emission (`--emit-asm`).
- **Test coverage & actual results**: Compiled `26/26` C unit/E2E suites (`make -C c-compiler test`), `tests/std_tests.ak` (`56/56` when passed `--hello`), `tests/std2_tests.ak` (`55/55`), and `benchmarks/` (`4/4` matching `gcc -O2` outputs). `readelf` confirms real `x86-64` instruction sections (`ET_REL`, `ET_EXEC`, `ET_DYN`).
- **Known limitations**: Single target architecture (`x86_64-linux` only); DWARF debug info is not emitted (custom `.aksum_dbg` section used instead).
- **Security implications**: Codegen trusts IR invariants (`OP_VAR` slot bounds, `OP_TEMP` bounds, `str_id` bounds), making thorough IR verification mandatory after optimization passes.
- **Remaining work**: Verify edge-case IR patterns and cross-check `-O0/-O1/-O2/-O3/-Os/-Oz` semantic equivalence systematically.
- **Classification**: **Implemented with limitations** (x86-64 verified; relies on strengthening IR verification and differential optimization tests).

### 2. ELF64 Object Writer & Reader (`c-compiler/src/elf64.c`, `c-compiler/src/elf_obj.c`)
- **Implementation location**: `c-compiler/src/elf64.c`, `c-compiler/src/elf_obj.c`, `c-compiler/include/elf_obj.h`
- **Public interface**: `elf_obj_write_rel`, `elf_obj_read_rel_buf`, `elf_obj_read_rel_file`, `elf_ar_write`, `elf_ar_read_members`
- **Internal architecture**: Builds and parses `ET_REL` ELF64 sections, `.symtab`, `.strtab`, `.shstrtab`, `.rela.*` tables, and System V `ar` archives (`!<arch>\n`).
- **Test coverage & actual results**: `readelf -h -S -r` returned exit code 0 on `aksum`-emitted `.o` files. Archive roundtrips pass in `test_v2_obj_archive_and_linker`.
- **Known limitations**: Static archives omit optional BSD/GNU symbol index table (`/`), relying on member scanning.
- **Security implications**: **Critical findings in `elf_obj_read_rel_buf` / `elf_ar_read_members`**:
  1. `uint64_t` integer wraparound risks in offset+size bounds checks (`elf_obj.c` lines 405, 419, 439, 457, 468, 495).
  2. Missing resource caps on section count, symbol count, relocation count, archive member count, and input file size (DoS / OOM risk on malformed inputs).
  3. Insufficient validation of `sh_entsize`, `sh_link`, and `st_shndx` (e.g., symbols referencing non-mapped sections).
- **Remaining work**: Add overflow-safe range checks, strict resource caps, section/symbol/relocation sanity checks, and malformed ELF adversarial tests.
- **Classification**: **Implemented with limitations** (valid output confirmed, parser hardening needed).

### 3. Independent ELF64 Linker & Dynamic Linking (`c-compiler/src/linker.c`)
- **Implementation location**: `c-compiler/src/linker.c`, `c-compiler/include/linker.h`
- **Public interface**: `aksum_link(const LinkConfig *cfg, DiagList *diags)`
- **Internal architecture**: Combines in-memory `ElfObj` runtime objects, `.o` relocatables, and `.a` archives; resolves global/local/weak symbols; assigns virtual addresses with `W^X` page alignment (`PF_R|PF_X` RX `.text`/`.plt` vs `PF_R|PF_W` RW `.data`/`.got`); emits static `ET_EXEC`, dynamic `ET_EXEC` (`.interp`, `.dynamic`, `.dynsym`, `.dynstr`, `.hash`, `.plt`, `.got`, `.rela.dyn`), and shared `ET_DYN` libraries; patches `R_X86_64_*` relocations.
- **Test coverage & actual results**: `readelf -l -d -S` passed on both `ET_EXEC` and `ET_DYN` outputs; `test_v2_shared_lib_and_c_ffi` exercises linking and calling shared libraries / `libc` / `libm`.
- **Known limitations**: Emitted dynamic ELFs include `.rela.dyn`, `.plt`, and `.got` bytes inside `PT_LOAD` segments via `PT_DYNAMIC` entries, but omit explicit `Elf64_Shdr` entries for `.rela.dyn`, `.plt`, and `.got` in the section header table.
- **Security implications**: Relocation patching writes into target section buffers without verifying `rela->offset + patch_width <= target_sec->size`.
- **Remaining work**: Enforce strict relocation target bounds (`r_offset + width <= sec_size`), validate symbol/section indices on resolve, emit explicit `.rela.dyn`/`.plt`/`.got` section headers, and expand adversarial linker tests.
- **Classification**: **Implemented with limitations**.

### 4. IR Verifier & Optimization Pipeline (`c-compiler/src/ir_verify.c`, `c-compiler/src/ir_opt.c`)
- **Implementation location**: `c-compiler/src/ir_verify.c`, `c-compiler/src/ir_opt.c`
- **Public interface**: `ir_verify`, `ir_optimize`, `ir_optimize_level`
- **Internal architecture**: Multi-pass optimizer supporting `-O0`..`-O3`, `-Os`, `-Oz`: function inlining, tail-call optimization, constant folding & copy propagation, CFG simplification, LICM, loop unrolling (`-O3`), local CSE, and dead-code elimination.
- **Test coverage & actual results**: Covered by `test_ir_verifier_and_optimizer`, `test_optimization_levels`, and `test_v2_opt2_regalloc_tco_inline_licm_unroll`.
- **Known limitations**: `ir_verify` only checks non-empty blocks, terminator placement, branch target IDs, and `OP_IMM_STR` bounds. It does NOT check `OP_VAR` slot bounds, `OP_TEMP` ID bounds, `param_count <= local_count`, `IR_CALL`/`IR_ARG` invariants, or block reachability; nor does `ir_optimize_level` invoke `ir_verify` after each pass.
- **Security implications**: Corrupted IR after an optimization pass could pass silently to codegen and cause OOB memory accesses in the compiler backend.
- **Remaining work**: Expand `ir_verify` to full structural, operand, call-arity, and CFG invariant verification, and run it before & after every optimization pass.
- **Classification**: **Implemented with limitations**.

### 5. C ABI Interoperability (`c-compiler/src/semantic.c`, `c-compiler/src/codegen_elf64.c`)
- **Implementation location**: `c-compiler/src/ast.c`, `c-compiler/src/semantic.c`, `c-compiler/src/ir.c`, `c-compiler/src/codegen_elf64.c`
- **Public interface**: `extern "C" { ... }`, `@repr(C)`, `@packed`, `@export`, `--emit-header <file.h>`
- **Internal architecture**: System V AMD64 ABI argument passing (6 GPRs + 8 XMMs + stack), C header generator for `@export` / `@repr(C)`.
- **Test coverage & actual results**: Verified in `test_v2_shared_lib_and_c_ffi` and `apps/11_c_ffi`.
- **Known limitations**: Struct-by-value >16 bytes follows simplified pointer/register handling rather than full multi-register eightbyte classification; ABI specification document is missing.
- **Remaining work**: Formalize ABI rules in `docs/ABI_SPECIFICATION.md` and verify FFI error/edge tests.
- **Classification**: **Implemented with limitations**.

### 6. Embedded x86-64 Runtime & C Fallback Runtime (`c-compiler/src/rt_x86_64.c`, `c-compiler/runtime/runtime.c`)
- **Implementation location**: `c-compiler/src/rt_x86_64.c`, `c-compiler/runtime/runtime.c`
- **Public interface**: Runtime allocator (`__ak_alloc`, `__ak_free`, `__ak_realloc`), bounds traps, division-by-zero checks, thread primitives (`__ak_thread_spawn`/`join`), Linux syscalls (`__ak_syscall6`).
- **Internal architecture**: Pure Linux syscall runtime compiled/encoded directly into machine bytes in `rt_x86_64.c` (bump arena + `mmap` large blocks with `0x414B4C47` header magic).
- **Test coverage & actual results**: `test_runtime_safety_traps`, `test_runtime_direct_unit`, `test_intrinsics_syscall_mem_float_and_threads` pass (including under ASan/UBSan).
- **Known limitations**: No allocation statistics API (`mem_live_bytes`, `mem_peak_bytes`, `mem_alloc_count`, `mem_free_count`), no opt-in leak summary (`AKSUM_MEM_DEBUG=1`), no stack frame backtrace on panic, and no poisoned double-free detection for small arena allocations.
- **Security implications**: Double-free on small blocks is currently a silent no-op; large-block double-free relies on header magic invalidation.
- **Remaining work**: Add runtime allocation tracking, opt-in leak summary, double-free diagnostics, and RBP-chain stack backtrace on panic.
- **Classification**: **Implemented with limitations**.

### 7. Standard Library (23 Modules in `lib/std/*.ak`)
- **Implementation location**: `lib/std/{core,str,collections,math,io,fs,time,sync,crypto,json,csv,net,test,arena,bytes,cli,compress,db,gui,http,log,process,rand}.ak`
- **Test coverage & actual results**: `tests/std_tests.ak` passes 56/56 checks when invoked with `--hello` (note: running without `--hello` fails `core_argv_flag`), and `tests/std2_tests.ak` passes 55/55 checks.
- **Known limitations**: `std/sync.ak` has `Condvar`, `Mutex`, `RwLock`, `WaitGroup`, bounded channels, and `ThreadPool`, but lacks timed waits (`condvar_wait_timeout_ms`), channel timeout/non-blocking ops, and stress verification under contention. `std/net` & `std/http` need stress/error tests; `std/db` supports ACID-style JSON/WAL key-value/table persistence; `std/gui` supports ANSI TUI + optional X11 socket client (unverified live without X11 server in headless container).
- **Remaining work**: Add concurrency timeouts & cancellation, write API stability and stress suites, and review stdlib bounds checks.
- **Classification**: **Implemented with limitations**.

### 8. Package Manager (`c-compiler/src/pkg.c`)
- **Implementation location**: `c-compiler/src/pkg.c`
- **Public interface**: `aksum pkg pack|install|add|remove|list|search|verify|audit|update|publish`
- **Internal architecture**: Builds/extracts `.akpkg` custom binary archives with manifest, SHA-256 verification, semver bounds, and local index (`aksum-registry.json` / `.aksum/cache`).
- **Test coverage & actual results**: `test_sha256_manifest_cache_and_pkg_security` verifies path traversal (`../`) and symlink rejection during unpack.
- **Known limitations / Security implications**:
  1. Missing strict archive decompression/unpack caps (file count, max file size, max total extracted bytes) — archive bomb risk.
  2. Missing destination parent-directory `lstat` symlink checks before extraction.
  3. Missing cryptographic/keyed package signing & trusted keyring (`keygen`, `sign`, `verify`, `trust`, `revoke`), JSON SBOM export (`pkg audit --json`), and `pkg graph`.
- **Classification**: **Implemented with limitations**.

### 9. Build System & Incremental Cache (`c-compiler/src/project.c`, `c-compiler/src/main.c`)
- **Implementation location**: `c-compiler/src/project.c`, `c-compiler/src/main.c`
- **Public interface**: `aksum new|init|build|run|test|clean|check`, `aksum.toml` workspaces.
- **Internal architecture**: Parses `aksum.toml`, executes workspace members sequentially, caches `.aksum/cache/build.cache` with SHA-256 over project inputs.
- **Known limitations**: **Cache invalidation bug in `compute_project_input_sha256` (`project.c:500-519`)**: hashes `entry_path`, `src/`, `aksum.toml`, `.aksum/pkgs/`, and `opt_level`, **omitting** `AKSUM_VERSION_STR`, `lib/std/*.ak`, and external `-I` imported source files. Also `build.cache` lacks versioned validation / corruption recovery beyond simple field counts.
- **Classification**: **Implemented with limitations**.

### 10. Interactive Debugger (`c-compiler/src/debugger.c`)
- **Implementation location**: `c-compiler/src/debugger.c` (`debug_cmd`)
- **Public interface**: `aksum debug <exe> [-- args]`
- **Test coverage & actual results**: Real `ptrace` attachment works (`info`, `b`, `c`, `regs`, `bt`, `q` ran cleanly on compiled binaries).
- **Known limitations**: Stopping on `b <func>` halts at function entry before the stack frame prologue / first `.aksum_dbg` line address (`No active source frame`), requiring a `step`/`next` to inspect `vars`. Multi-module line numbers lack module/file attribution in `.aksum_dbg`.
- **Classification**: **Implemented with limitations**.

### 11. Native Statistical Profiler (`c-compiler/src/debugger.c`)
- **Implementation location**: `c-compiler/src/debugger.c` (`prof_cmd`)
- **Public interface**: `aksum prof <exe|file.ak> [--freq hz] [--out file]`
- **Test coverage & actual results**: Real `ptrace` + `SIGSTOP` sampling + `getrusage` + `clock_gettime` works when `<exe>` is passed immediately after `prof` (`aksum prof exe --freq 200` attributed `10/10` samples to `aksum_fn_work`).
- **Known limitations**: CLI parser fails if options precede the target binary (`aksum prof --freq 200 exe` returns exit 1: `'--freq' is not a valid ELF64 executable`). Multi-threaded child sampling only samples main tid.
- **Classification**: **Implemented with limitations**.

### 12. Language Server Protocol (`c-compiler/src/lsp.c`)
- **Implementation location**: `c-compiler/src/lsp.c` (`lsp_cmd`)
- **Public interface**: `aksum lsp` (JSON-RPC 2.0 over stdio)
- **Test coverage & actual results**: Tested `initialize`, `didOpen`, `publishDiagnostics`, `documentSymbol`, `shutdown`, `exit`.
- **Known limitations**: `g_docs` array has fixed static capacity (`32` open documents, silently dropping extra docs or failing under heavy sessions), manual `find_json_field` parsing may struggle with complex escaped JSON strings or large headers.
- **Classification**: **Implemented with limitations**.

### 13. Documentation Generator (`c-compiler/src/docgen.c`)
- **Implementation location**: `c-compiler/src/docgen.c` (`docgen_cmd`)
- **Test coverage & actual results**: Generates Markdown + HTML docs from `///` doc comments across `lib/std/*.ak`.
- **Classification**: **Verified complete**.

### 14. Clean-Machine Installer & Bundle (`scripts/build_dist.sh`)
- **Implementation location**: `scripts/build_dist.sh`
- **Public interface**: `make -C c-compiler dist` / `./scripts/build_dist.sh` producing `dist/AKSUM/` and `dist/aksum-*.tar.gz`.
- **Known limitations**: Still versioned `2.0.0`, lacks SPDX/CycloneDX SBOM JSON, lacks structured release manifest (`MANIFEST.json`), lacks self-hosting bootstrap verification step, and `install.sh` assumes non-privileged `/usr/local` or explicit `--prefix`.
- **Classification**: **Implemented with limitations**.

### 15. Showcase Applications (`apps/01..11`)
- **Implementation location**: `apps/01_task_cli` through `apps/11_c_ffi`
- **Actual baseline test results**:
  - `01_task_cli` .. `09_gui_app` and `11_c_ffi`: `10/10` build and `aksum test` pass.
  - `10_freestanding`: `aksum build` builds without `--freestanding` by default (because `aksum.toml` lacks a `freestanding` build flag), and `aksum test` **FAILS** when executed from inside `apps/10_freestanding/` (`./c-compiler/build/aksum: not found` because the test hardcoded repo-root paths). When invoked manually with `aksum build --freestanding`, `apps/10_freestanding/src/main.ak` produces an 8,904-byte zero-runtime ELF64 binary that exits 0 and prints `AKSUM 2.0 freestanding ELF64 OK`.
- **Classification**: `apps/01..09, 11`: **Implemented with limitations** (production features like HTTP auth/graceful shutdown, DB migrations/pool, CLI parallelism need 2.1 verification/expansion); `apps/10_freestanding`: **Broken** test path / missing manifest freestanding support.

### 16. Web Workbench (`src-web/`, `server.ts`, `tests/*.test.ts`)
- **Implementation location**: `src-web/` + root TypeScript compiler workbench + `tests/aksum_compiler.test.ts` & `tests/conformance.test.ts`.
- **Test coverage & actual results**: `npm test` passes `11/11` tests (`257ms`). Remains cleanly decoupled from the native C11 toolchain.
- **Classification**: **Verified complete**.

### 17. Self-Hosting Compiler (`tools/aksum_selfhost/`)
- **Implementation location**: `tools/aksum_selfhost/src/main.ak` (210 lines)
- **Internal architecture**: Tokenizes a tiny subset (`func`, `var`, `return`, integers, strings, identifiers, single-char ops) and runs a stackless expression interpreter for `sh_run_mini_program`.
- **Test coverage & actual results**: Runs `tools/aksum_selfhost/src/main.ak` and prints `AKSUM Stage 2 Self-Host Frontend eval = 42`.
- **Known limitations**: Cannot parse full AKSUM 2.0 grammar, perform semantic/type analysis, emit IR, encode x86-64 machine code, emit ELF64 files, or compile itself!
- **Classification**: **Placeholder** (prototype expression evaluator, NOT a compiler). Must be replaced in Phase 4 with a genuine native-emitting AKSUM compiler capable of 3-stage self-hosting bootstrap.

### 18. Cross-Architecture Support (`aarch64-linux`, `riscv64-linux`)
- **Implementation location**: None in `c-compiler/` (only `x86_64_enc.c` / `codegen_x86_64.c` / `rt_x86_64.c` exist; `src-web/` has pedagogical bytecode/asm emitters).
- **Environment check**: Host is `Linux x86_64`; neither `qemu-aarch64-static` nor `qemu-riscv64-static` is installed.
- **Classification**: **Missing** in native C11 compiler (documented honestly; `x86_64-linux` is the single verified native production target).
