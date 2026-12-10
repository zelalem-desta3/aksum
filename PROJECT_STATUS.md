# AKSUM Project Status

**Last Updated:** 2026-12-09  
**Current Stage:** Dual Implementation Complete — Web Workbench (`src-web/`) + Independent Native C11 x86-64 Compiler (`c-compiler/`)

## Environment & Toolchain Inspection

- **Git Repository State:** Not present in this container (`fatal: not a git repository: .git`).
- **Upstream Remote Check:** `https://github.com/zelalem-desta3/aksum.git` is inaccessible without credentials.
- **Installed Native Tools:** `gcc 12.2.0`, GNU `as 2.40`, GNU `ld 2.40`, `make`, `node v22.23.5`, `npm`. (`valgrind` is not installed; ASan + UBSan `-fsanitize=address,undefined` is used for memory/UB verification.)

## Verified Component Status

| Component | Web (`src-web/`) | Native C11 (`c-compiler/`) | Notes |
|---|---|---|---|
| UTF-8 & Ge'ez Lexer | **Pass** | **Pass** | Strict UTF-8, NFC normalization, combining-mark columns, Ethiopic numerals `፩`–`፼`, Ge'ez punctuation |
| Parser & AST | **Pass** | **Pass** | `func`/`ተግባር`, `struct`/`መዋቅር`, `enum`/`መረጃ`, arrays, `for`/`ለ`, `for..in`, `switch`/`ወደ`, `defer`/`አስተናግድ`, depth guard |
| Semantic Analyzer | **Pass** | **Pass** | Scoped symbol tables, `ቋሚ` immutability, return/arg/field/loop validation |
| Typed CFG IR & Opt | **Pass** | **Pass** | Basic blocks, CFG verifier (`ir_verify.c`), constant folding & pure-temp DCE (`ir_opt.c`) |
| Code Generation | **Pass** (preview ASM) | **Pass** (ELF x86-64) | Real System V AMD64 ELF binaries via `as` + `gcc` (`fork`/`execvp`), SSE2 floats, RIP-relative PIC strings |
| Runtime Library | **Pass** (JS eval) | **Pass** (`libaksum_rt.a`) | Tracked heap cleanup on exit, bounds-checked arrays/strings, div-by-zero traps, file & console I/O, Ge'ez numerals |
| CLI & Formatter | Workbench UI | **Pass** (`aksum`) | `build`, `run`, `check`, `fmt`, `doctor`, `version`, `--emit-ir`, `--emit-asm`, `--dump-tokens`, `--dump-ast` |
| Tests | **11/11 Pass** | **10/10 Pass** (+ASan/UBSan) | Shared web-vs-native conformance (`tests/conformance.test.ts`) + C unit/negative/fuzz/e2e suite |
