# Changelog

## [2.0.0] - 2026-12-10 (AKSUM 2.0)
- **Advanced Type System & Language:** Added sized integers (`i8..i64`, `u8..u64`, `usize`), `f32`/`f64`, tuples, tagged unions, `Option<T>`, `Result<T, E>`, exhaustive `match`, generics with compile-time monomorphization, `trait`/`impl` bounds, lexical closures, default arguments, overloading, `const func`, and `async`/`await`.
- **Memory Safety & Low-Level Control:** Added lexical move/borrow checking (`&T`/`&mut T`), `unsafe {}` gating for raw pointers (`*T`, `*mut T`, `&raw`, pointer arithmetic), `@repr(C)`/`@packed` struct layout attributes, and deterministic RAII `Drop` hooks alongside `defer`.
- **Independent ELF Linker, Archiver & C ABI:** Added `ET_REL` `.o` emitter (`elf_obj.c`), `aksum ar` static `.a` archive support, independent native linker (`linker.c` / `aksum link`) for static/dynamic `ET_EXEC` and `ET_DYN` `.so` libraries, `extern "C"` / `ውጭ "C"`, `@export`, and `--emit-header`.
- **Freestanding Mode & Optimizer:** Added `--freestanding` zero-runtime ELF64 generation, linear-scan register allocation (`RBX`, `R12..R15`), tail-call opt, small-fn inlining, LICM, `-O3` loop unrolling, CSE, CFG simplification, and `-Oz`.
- **23-Module Pure AKSUM Standard Library (`lib/std/`):** Added `arena`, `bytes`, `rand`, `log`, `compress`, `process`, `cli`, `http`, `db`, `gui`, plus `RwLock`/`WaitGroup`/channel/threadpool in `sync` (56/56 `std_tests.ak` + 55/55 `std2_tests.ak` PASS).
- **Tooling 2.0 & Stage 2 Self-Hosting:** Added workspace support, SHA-256 content-hash build cache, semver + `aksum pkg publish/audit`, LSP `documentSymbol`/`hover`/`definition`/`rename`, debugger conditional `b`/`watch`/`x/`/`set`, `aksum prof` sampler, Stage 2 AKSUM-written lexer/parser/evaluator (`tools/aksum_selfhost/`), GCC parity benchmarks (`benchmarks/`), and 11 showcase apps (`apps/01..11`).

## [1.0.0] - 2026-12-09 (AKSUM Native 1.0)
- **Standalone Native Machine-Code Backend:** Built-in x86-64 instruction encoder (`x86_64_enc.c`), ELF64 static executable writer (`elf64.c`), and pure Linux syscall runtime (`rt_x86_64.c`).
- **Multi-File Modules & Optimizer:** Recursive `import` resolver (`module.c`) and `-O0`/`-O1`/`-O2`/`-O3`/`-Os` optimization pipeline (`ir_opt.c`).
- **13-Module Standard Library & Initial Toolchain:** `core`..`test`, `aksum.toml` build system, `.akpkg`, `aksum doc`, `aksum debug`, `aksum lsp`, 7 apps, and preserved `src-web/` IDE.
