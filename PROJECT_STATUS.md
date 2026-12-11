# AKSUM Project Status

**Last Updated:** 2026-12-11  
**Current Stage:** **AKSUM 2.1 Complete** — Hardened C11 Native Compiler + Independent Linker + Deterministic Self-Hosting Compiler + 23-Module Stdlib + 11 Verified Showcase Apps + Preserved Web Workbench (`src-web/`)

## Verified Component Status

| Component | Web (`src-web/`) | Native C11 (`c-compiler/`) | Notes |
|---|---|---|---|
| UTF-8 & Bilingual Ge'ez Lexer | **Pass** | **Pass** | Strict UTF-8, NFC normalization, Ethiopic numerals `፩`–`፼`, Ge'ez + English keywords |
| Parser & AST | **Pass** | **Pass** | Generics, traits/impls, closures, tagged unions, tuples, `match`, `unsafe`, `extern "C"`, `@repr(C)`/`@packed`, `async`/`await` |
| Semantic & Memory Checker | **Pass** | **Pass** | Sized ints/floats, monomorphization, trait bounds, lexical move/borrow checks, `unsafe` gating, RAII `Drop` |
| CFG IR, Verifier & Optimizer | **Pass** | **Pass** | `-O0..-O3/-Os/-Oz`, strict CFG dominance/terminator verifier, diff `-O0..-O3` equivalence, TCO, inlining, LICM, loop unroll |
| RegAlloc, x86-64 & ELF Linker | **Pass** (preview ASM) | **Pass** (`x86_64-linux`) | Linear-scan regalloc (`RBX`, `R12..R15`), hardened `ET_REL` `.o`, `.a` archives, `ET_DYN` `.so`, `--freestanding`, honest `--target` rejection |
| Standard Library (23 Modules) | — | **Pass** | `std_tests.ak`, `std2_tests.ak`, `stdlib_stability.ak` (all 23 modules + edge cases), `concurrency_stress.ak` (16/16) |
| CLI, Package Security & Dev Tools | Workbench UI | **Pass** (`aksum`) | `cache_v=2` SHA-256 build cache, HMAC-SHA256 `.akpkg` signing/trust/revoke, `doc` (364 items), hardened `debug`/`prof`/`lsp` |
| Self-Host, Benchmarks & Apps | — | **Pass** | Deterministic `Stage 2 == Stage 3` fixpoint, 4 multi-run GCC-parity benchmarks (`benchmarks/`), 11 verified apps (`apps/01..11`), `aksum-2.1.0` dist + SBOM |
| Test Suites | **11/11 Pass** | **30/30 Pass** (+ASan/UBSan) | `make test`, `make test-san`, `scripts/ci_verify.sh`, `npm test`, `compile_applet`, `lint_applet` |
