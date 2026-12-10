# AKSUM Upgrade Log

## Entry 001 — Baseline Migration & Initial Web Workbench (2026-12-09)
- Ported core frontend, IR, assembly preview emitters, and browser evaluator to `src-web/` TypeScript + React on port 3000.

## Entry 002 — Stage 1–4 Inspection & Technical Audit (2026-12-09)
- Recorded absence of `.git` and authenticated remote; established baseline tracking docs (`PROJECT_STATUS.md`, `TECHNICAL_DEBT.md`, `UPGRADE_LOG.md`, `TEST_RESULTS.md`).

## Entry 003 — Stage 5–7 Web Compiler, Unicode & Language Completion (2026-12-09)
- Upgraded `src-web/compiler/` for strict UTF-8/NFC, Ethiopic numerals, `struct`/`enum`/array/`for`/`switch`/`defer`, and added `tests/aksum_compiler.test.ts` (8/8 PASS).

## Entry 004 — Native C11 x86-64 Compiler, Runtime & Conformance Suite (2026-12-09)
- **Architecture & Spec (`docs/`):** Documented `language-specification.md`, `compiler-architecture.md`, `native-build.md`, `runtime-design.md`, `memory-model.md`, `unicode-support.md`, `diagnostics.md`, and `compatibility.md`.
- **C11 Frontend & Middle-End (`c-compiler/src/`):** Built modular `source.c`, `utf8.c`, `token.c`, `lexer.c`, `ast.c`, `parser.c`, `fmt.c`, `symtab.c`, `semantic.c`, `ir.c`, `ir_verify.c`, and `ir_opt.c` compiled cleanly under `-std=c11 -Wall -Wextra -Werror`.
- **x86-64 Codegen, Runtime & Toolchain (`codegen_x86_64.c`, `runtime/runtime.c`, `toolchain.c`, `main.c`):** Implemented System V AMD64 ELF generation (SSE2 floats, PIC `.rodata` strings, 16-byte stack alignment, >6 ABI stack args), `libaksum_rt.a` with tracked heap cleanup, safe `fork`/`execvp` assembling/linking, and `aksum {build,run,check,fmt,doctor,version}`.
- **Tests (`c-compiler/tests/test_compiler.c`, `tests/conformance.test.ts`):** Added 10 C unit/negative/fuzz/stress/e2e tests (`make test` and `make test-san` with ASan+UBSan) and shared web-vs-native conformance tests (`npm test`).
