# AKSUM Project Status

**Last Updated:** 2026-12-10  
**Current Stage:** **AKSUM 2.0 Complete** — Standalone C11 Native Compiler + Independent Linker + 23-Module Stdlib + Stage 2 Self-Host Frontend + 11 Showcase Apps + Preserved Web Workbench (`src-web/`)

## Verified Component Status

| Component | Web (`src-web/`) | Native C11 (`c-compiler/`) | Notes |
|---|---|---|---|
| UTF-8 & Bilingual Ge'ez Lexer | **Pass** | **Pass** | Strict UTF-8, NFC normalization, Ethiopic numerals `፩`–`፼`, Ge'ez + English keywords |
| Parser & AST | **Pass** | **Pass** | Generics, traits/impls, closures, tagged unions, tuples, `match`, `unsafe`, `extern "C"`, `@repr(C)`/`@packed`, `async`/`await` |
| Semantic & Memory Checker | **Pass** | **Pass** | Sized ints/floats, monomorphization, trait bounds, lexical move/borrow checks, `unsafe` gating, RAII `Drop` |
| CFG IR, Verifier & Optimizer | **Pass** | **Pass** | `-O0..-O3/-Os/-Oz`, const/copy/CSE/DCE/CFG-prune, TCO, inlining, LICM, `-O3` loop unrolling |
| RegAlloc, x86-64 & ELF Linker | **Pass** (preview ASM) | **Pass** (`x86_64-linux`) | Linear-scan regalloc (`RBX`, `R12..R15`), `ET_REL` `.o`, `.a` archives, `ET_DYN` `.so`, `PT_INTERP`/`DT_NEEDED`, `--freestanding`, `--emit-header` |
| Standard Library (23 Modules) | — | **Pass** | `std_tests.ak` (56/56) + `std2_tests.ak` (55/55) pure syscall/atomic implementations |
| CLI & Dev Tools | Workbench UI | **Pass** (`aksum`) | Workspaces, SHA-256 build cache, `pkg publish/audit`, `doc` (351 items), `debug` (`ptrace`), `prof`, `lsp` |
| Self-Host, Benchmarks & Apps | — | **Pass** | `tools/aksum_selfhost`, 4 GCC-parity benchmarks (`benchmarks/`), 11 apps (`apps/01..11`) |
| Test Suites | **11/11 Pass** | **26/26 Pass** (+ASan/UBSan) | `make test`, `make test-san`, `npm test`, `compile_applet`, `lint_applet` |
