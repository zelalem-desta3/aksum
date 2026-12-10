# AKSUM 1.0 Technical Audit (Pre-2.0 Baseline)

This audit reflects direct inspection of `c-compiler/`, `lib/std/`, `tests/`, `apps/`, `scripts/`, and `src-web/` alongside independent test execution on `x86_64-linux`.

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
| **Frontend** | UTF-8 validation, NFC normalization, Ethiopic numerals (`utf8.c`, `source.c`) | 1. Fully implemented and tested | Rejects surrogates/overlong UTF-8, normalizes NFD->NFC, parses `፩`..`፼`, covered by `test_utf8_and_normalization`. |
| **Frontend** | Bilingual Ge'ez + English lexer (`lexer.c`, `token.c`) | 1. Fully implemented and tested | Supports bilingual keywords (`ተግባር`/`func`, `ለውጥ`/`var`, etc.), `፡`/`።` punctuation, escape sequences. |
| **Frontend** | Recursive-descent parser (`parser.c`, `ast.c`) | 2. Implemented with limitations | Supports functions, structs, enums, arrays, loops, `switch`, `defer`, `type` aliases; lacks tuples, generics `<T>`, closures, `match`, `unsafe`, `extern "C"`, pointers `*T`/`&T`, traits, `Result`/`Option`. |
| **Frontend** | Semantic analyzer & type checker (`semantic.c`, `symtab.c`) | 2. Implemented with limitations | Checks lexical scopes, const mutability, break/continue loops, struct fields, enum variants, arity; single 64-bit integer width (`TYPE_I64` for `int`/`i32`/`i64`) and `TYPE_F64`, no generics/monomorphization, no ownership/borrow checks, no function pointer type checking (`fn_ptr` passed as `int`). |
| **IR & Opt** | IR lowering & IR verifier (`ir.c`, `ir_verify.c`) | 2. Implemented with limitations | 3-address CFG basic blocks (`IRModule`, `IRFunction`, `IRBasicBlock`), verified well-formedness; not SSA form (no phi nodes, uses stack-slotted `OP_VAR`/`OP_TEMP`). |
| **IR & Opt** | Optimizer (`ir_opt.c`) | 2. Implemented with limitations | Supports `-O0`, `-O1`, `-O2`, `-O3`, `-Os`: constant folding, copy prop, algebraic simplification, CSE, DCE, CFG block pruning, basic inlining (`-O3`). Missing SSA passes, LICM, loop unrolling, tail-call opt, register allocation, `-Oz`. |
| **Backend** | x86-64 machine-code encoder (`x86_64_enc.c`, `codegen_elf64.c`) | 2. Implemented with limitations | Emits real native x86-64 code directly without `gcc`/`as`; uses frame-pointer stack slots (`[rbp - 8*n]`) for all vars/temps (no graph-coloring/linear-scan register allocator), `x86_64-linux` only (`arm64`/`riscv64` in `src/codegen/` are web/legacy text emitters, not native C11 ELF backends). |
| **Backend** | ELF writer (`elf64.c`) | 2. Implemented with limitations | Directly writes static `ET_EXEC` ELF64 with `.text`, `.rodata`, `.data`, `.bss`, `.symtab`, `.strtab`, `.aksum_dbg`. Does NOT emit `ET_REL` (`.o`) relocatable objects, `ET_DYN` (`.so`) shared libraries, or `PT_INTERP`/`DT_NEEDED` dynamic linking. |
| **Linker** | Independent Native Linker | 5. Missing | Compiler writes a single monolithic static `ET_EXEC` directly; there is no `.o` object reader, symbol/relocation resolver, static `.a` archiver/linker, or ELF dynamic linker integration. |
| **ABI / FFI** | C ABI & Foreign Function Interface | 5. Missing | No `extern "C"` / `ውጭ "C"` syntax, no C calling-convention struct/type marshalling, no `.so` / `.a` symbol imports/exports. |
| **Runtime** | Pure Linux syscall runtime (`rt_x86_64.c`) | 2. Implemented with limitations | Zero-libc `mmap` allocator with atomic spinlock, `SYS_clone` threads, atomics, file/console I/O, traps. Missing `--freestanding` mode (runtime `_start` & syscall wrappers are always unconditionally emitted). |
| **Memory** | Ownership, borrowing, RAII, `unsafe`, arenas | 5. Missing | Only raw `__ak_alloc`/`__ak_free`/`__ak_mem_*` intrinsics exist; no typed pointers (`*T`), references (`&T`/`&mut T`), `unsafe` blocks, `sizeof`/`alignof`, `defer`-based RAII destructors, or arena/pool stdlib allocators. |
| **Stdlib** | 13-module Standard Library (`lib/std/*.ak`) | 2. Implemented with limitations | `core`, `str`, `collections`, `math`, `io`, `fs`, `time`, `sync`, `crypto`, `json`, `csv`, `net`, `test` all pass 54/54 tests; missing `rand`, `process`, `fmt`/`log`, `compress`, `db`/`kv`, `bytes`/binary I/O, `channels`/`threadpool`, `async`/`future`. |
| **Concurrency** | Threads, atomics, futex mutex (`std/sync`) | 2. Implemented with limitations | Real OS threads (`SYS_clone`), atomics (`lock xadd`/`cmpxchg`), futex mutex verified in 4-thread stress tests; missing `RwLock`, `Condvar`, bounded channels, thread pool, `async`/`await` futures. |
| **Build System** | `aksum.toml` build & test runner (`project.c`) | 2. Implemented with limitations | `new`, `init`, `build` (mtime cache), `run`, `test`, `clean` work; missing workspaces, multiple bin/lib targets, `--target` / `--freestanding` / `--lib` / `--shared` / `--emit-obj`, content-hash cache, parallel compilation. |
| **Package Mgr** | `.akpkg` packager & lockfile (`pkg.c`, `sha256.c`) | 2. Implemented with limitations | Deterministic POSIX `ustar` `.akpkg`, path-traversal rejection, `aksum.lock`, SHA-256 verification work; missing semver constraint solver, local registry index, `pkg publish`/`audit`, signature verification. |
| **Dev Tools** | `aksum doc` (`docgen.c`) | 1. Fully implemented and tested | Scans `///` comments -> offline `API.md` + `index.html` (196 items in `lib/std`). |
| **Dev Tools** | `aksum debug` (`debugger.c`) | 2. Implemented with limitations | Real `ptrace` debugger with `INT3` breakpoints, `s`/`n`/`si`/`c`, `bt`, `regs`, `vars` via `.aksum_dbg`. Missing conditional breakpoints, watchpoints, memory hex dump (`x/`). |
| **Dev Tools** | `aksum lsp` (`lsp.c`) | 3. Partially implemented | JSON-RPC 2.0 `initialize`, live `publishDiagnostics`, `formatting`, `completion` work; `textDocument/definition` returns `null` (placeholder) and `textDocument/hover` returns a static string (placeholder). |
| **Installer & Apps** | `dist/AKSUM/` installer & 7 apps (`apps/01..07`) | 1. Fully implemented and tested | Verified isolated `--prefix` install/uninstall with empty `PATH` and all 7 real apps E2E. |
| **Web Workbench** | Browser IDE & conformance tests (`src-web/`, `tests/`) | 1. Fully implemented and tested | 11/11 tests pass (`aksum_compiler.test.ts` + `conformance.test.ts`), `tsc` & `vite build` succeed. |
