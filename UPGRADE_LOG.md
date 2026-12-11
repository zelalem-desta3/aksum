# AKSUM Upgrade Log

## Entry 001 — Baseline Migration & Initial Web Workbench (2026-12-09)
- Ported core frontend, IR, assembly preview emitters, and browser evaluator to `src-web/` TypeScript + React on port 3000.

## Entry 002 — Stage 1–4 Inspection & Technical Audit (2026-12-09)
- Established baseline tracking docs (`PROJECT_STATUS.md`, `TECHNICAL_DEBT.md`, `UPGRADE_LOG.md`, `TEST_RESULTS.md`).

## Entry 003 — Stage 5–7 Web Compiler, Unicode & Language Completion (2026-12-09)
- Upgraded `src-web/compiler/` for strict UTF-8/NFC, Ethiopic numerals, `struct`/`enum`/array/`for`/`switch`/`defer`, and added `tests/aksum_compiler.test.ts` (8/8 PASS).

## Entry 004 — Native C11 x86-64 Compiler, Runtime & Conformance Suite (2026-12-09)
- Implemented C11 compiler (`c-compiler/src/`), direct x86-64 encoder + ELF64 writer, pure syscall runtime, 13-module stdlib, CLI, and 7 initial apps.

## Entry 005 — AKSUM 2.0 Language, Linker, C FFI, Stdlib 2.0, Tooling 2.0 & Ecosystem (2026-12-10)
- **Audit & Spec:** Verified baseline and documented architecture/audit/baseline in `AKSUM_20_*.md`.
- **Language & Type System:** Added sized integers/floats, tuples, tagged unions, `Option`/`Result`, `match`, generics monomorphization, traits/impls, closures, defaults, overloading, `const func`, `async`/`await`, lexical borrow/move checking, `unsafe` raw pointers, `@repr(C)`/`@packed`, and RAII `Drop`.
- **Independent Linker, C FFI & Optimizer:** Added `ET_REL` `.o` emitter, `.a` archives (`aksum ar`), `linker.c` (`aksum link`) for static/dynamic executables and `.so` shared libraries, `--emit-header`, `--freestanding`, linear-scan register allocation, TCO, inlining, LICM, and `-O3` loop unrolling.
- **Stdlib 2.0 & Tooling 2.0:** Added `arena`, `bytes`, `rand`, `log`, `compress`, `process`, `cli`, `http`, `db`, `gui`, plus `RwLock`/`WaitGroup`/channels/threadpool in `sync` (23 modules total); upgraded LSP (`documentSymbol`, semantic `hover`/`definition`/`completion`, `rename`), debugger (`b <fn>`, conditional `b`, `watch`, `x/`, `set`), `aksum prof`, workspace cache, semver `pkg publish/audit`, Stage 2 AKSUM frontend (`tools/aksum_selfhost/`), GCC benchmarks (`benchmarks/`), 4 new showcase apps (`apps/08..11`), and updated `scripts/build_dist.sh`.
