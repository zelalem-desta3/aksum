# AKSUM 2.0 Technical Audit (Verified Implementation State)

This audit reflects direct source inspection of `c-compiler/`, `lib/std/`, `tests/`, `apps/`, `benchmarks/`, `tools/aksum_selfhost/`, `scripts/`, and `src-web/`, alongside independent native and browser test execution on `x86_64-linux`.

## Classification Legend
1. **Fully implemented and tested**
2. **Implemented with limitations**
3. **Partially implemented**
4. **Placeholder or simulated**
5. **Missing**
6. **Broken**

---

## Feature Classification Matrix

| Area | Feature / Component | Classification | Evidence & Findings |
| :--- | :--- | :--- | :--- |
| **Frontend** | UTF-8 validation, NFC normalization, Ethiopic numerals (`utf8.c`, `source.c`) | 1. Fully implemented and tested | Rejects surrogates/overlong UTF-8, normalizes NFD->NFC, parses `፩`–`፼`, covered by `test_utf8_and_normalization`. |
| **Frontend** | Bilingual Ge'ez + English lexer (`lexer.c`, `token.c`) | 1. Fully implemented and tested | Full Ge'ez + English keywords (`ተግባር`/`func`, `ለውጥ`/`var`, `ያልተጠበቀ`/`unsafe`, `ውጭ`/`extern`, `ባህሪ`/`trait`, etc.), `፡`/`።`, escapes, f-strings/raw strings. |
| **Frontend** | Recursive-descent parser (`parser.c`, `ast.c`) | 1. Fully implemented and tested | Supports functions, methods, closures, generics `<T: Bound>`, traits/impls, structs (`@repr(C)`/`@packed`), enums, tagged unions, tuples, fixed/dynamic arrays, `match`, `switch`, `for..in`, `defer`, `unsafe`, `extern "C"`, `@export`, `async`/`await`. (Uses `if/else` rather than C-style `?:` ternary.) |
| **Frontend** | Semantic analyzer, generics & borrow/unsafe checker (`semantic.c`, `symtab.c`) | 1. Fully implemented and tested | Sized ints (`i8`..`i64`, `u8`..`u64`, `usize`), `f32`/`f64`, `Option<T>`/`Result<T,E>`, monomorphization, trait bound checks, lexical move/borrow (`&T`/`&mut T`) and lifetime escape rejection, `unsafe` raw-pointer gating, RAII `Drop`, overloading, `const func`, default args. |
| **IR & Opt** | CFG IR, verifier & optimizer (`ir.c`, `ir_verify.c`, `ir_opt.c`) | 2. Implemented with limitations | 3-address CFG basic-block IR with verifier; `-O0..-O3/-Os/-Oz` runs constant folding, algebraic simplification, copy forwarding, local CSE, CFG jump-threading, DCE, tail-call opt, small-fn inlining, LICM, and loop unrolling (`-O3`). Uses 3-address non-SSA form (no `Phi` nodes) and top-level `var` is per-function/context rather than cross-function mutable globals. |
| **Backend** | x86-64 encoder, linear-scan regalloc & ELF64 writer (`x86_64_enc.c`, `codegen_elf64.c`, `elf64.c`) | 2. Implemented with limitations | Direct native x86-64 machine-code encoding with linear-scan register allocation (`RBX`, `R12`–`R15` at `-O1+`) and SSE2 floats. Targets `x86_64-linux` ELF64 (`ET_EXEC`, `ET_REL`, `ET_DYN`); ARM64/RISC-V native ELF backends are not implemented. |
| **Linker & ABI** | Independent native ELF linker, archiver & C FFI (`elf_obj.c`, `linker.c`) | 1. Fully implemented and tested | Emits & reads `ET_REL` `.o` and GNU/SysV `.a` archives (`aksum ar`), resolves relocations (`PC32`, `PLT32`, `64`, `GOTPCREL`), links static `ET_EXEC`, dynamic `PT_INTERP`/`DT_NEEDED` executables, and `ET_DYN` `.so` libraries; `extern "C"`, `@export`, and `--emit-header` verified bidirectionally with `gcc`/`libc`/`libm`/`libX11`. |
| **Runtime** | Pure Linux syscall runtime & `--freestanding` (`rt_x86_64.c`) | 1. Fully implemented and tested | Zero-libc `mmap` allocator with spinlock, `SYS_clone` threads, futex, atomics, traps, and pure `--freestanding` `_start` ELF64 binaries (`< 16 KB` verified in `apps/10_freestanding`). |
| **Stdlib 2.0** | 23-module Standard Library (`lib/std/*.ak`) | 1. Fully implemented and tested | 13 core modules (56/56 `tests/std_tests.ak`) + 10 new/expanded modules (`arena`, `bytes`, `rand`, `log`, `compress`, `process`, `cli`, `http`, `db`, `gui`, plus `RwLock`/`WaitGroup`/channel/threadpool in `sync`) verified by 55/55 assertions in `tests/std2_tests.ak`. |
| **Build & Pkg** | Workspace build system & `.akpkg` manager (`project.c`, `pkg.c`, `sha256.c`) | 1. Fully implemented and tested | Workspaces, SHA-256 content-hash build cache, `--offline`, `--shared`, `--lib`, `--emit-obj`, semver (`^`, `~`, `>=`, `<=`), `aksum.lock`, `.akpkg` ustar security checks, local registry `publish`/`audit`/`install`. |
| **Dev Tools** | Docgen, `ptrace` debugger, profiler & LSP (`docgen.c`, `debugger.c`, `lsp.c`) | 1. Fully implemented and tested | `aksum doc` (351 items -> `API.md` + `index.html`), `aksum debug` (line & symbol breakpoints, conditional `if`, `watch`, `x/`, `set`, `bt`, `regs`, `vars`), `aksum prof` (PC sampling + `rusage`), `aksum lsp` (`publishDiagnostics`, `documentSymbol`, `hover`, `definition`, `completion`, `rename`, `formatting`). |
| **Self-Hosting** | Stage 2 AKSUM frontend (`tools/aksum_selfhost/`) | 1. Fully implemented and tested | Pure-AKSUM bilingual Ge'ez + English lexer, recursive-descent expression parser, and evaluator compiled natively (`aksum test` + `aksum run`). |
| **Benchmarks & Apps** | 11 showcase apps (`apps/01..11`) & GCC benchmarks (`benchmarks/`) | 1. Fully implemented and tested | All 11 apps (CLI, file util, HTTP, netdiag, CSV, concurrent, pkg consumer, DB REST API, TUI/X11 GUI, freestanding, bidirectional C FFI) pass; all 4 AKSUM-vs-GCC benchmarks pass exact output parity. |
| **Web Workbench** | Browser IDE & conformance tests (`src-web/`, `tests/`) | 1. Fully implemented and tested | `npm test` (11/11), `tsc`/`vite build` (`compile_applet`), and `lint_applet` all pass. |
