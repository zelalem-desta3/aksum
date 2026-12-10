# AKSUM Technical Debt & Remaining Work

## Resolved
- [x] Unicode NFC normalization, combining-mark column tracking, and invalid UTF-8/surrogate diagnostics (Web + C11).
- [x] Ethiopic numerals (`፩`–`፼`) and Ge'ez punctuation (`።`, `፣`, `፤`, `፥`, `፡`).
- [x] Full parser/semantic/runtime support for `for`/`ለ`, `for..in`/`ለ..ውስጥ`, `switch`/`ወደ`, `struct`/`መዋቅር`, `enum`/`መረጃ`, arrays, `defer`/`አስተናግድ`, and bitwise operators.
- [x] Independent C11 native compiler (`c-compiler/`) producing real Linux x86-64 ELF binaries via GNU `as` + `gcc` with `fork`/`execvp`.
- [x] Native runtime (`libaksum_rt.a`) with tracked allocation cleanup, bounds checks, div-by-zero checks, UTF-8 strings, file I/O, and Ge'ez numeral formatting.
- [x] C unit/negative/fuzz/stress/e2e test suite (`make test` + `make test-san` with ASan/UBSan) and shared web-vs-native conformance suite (`tests/conformance.test.ts`).
- [x] Formatter (`aksum fmt`) and toolchain diagnostics (`aksum doctor`).

## Remaining / Future Scope (P2)
1. **Additional Native ELF Backends:** `c-compiler/` targets Linux `x86_64` ELF as the primary verified native backend; AArch64 and RISC-V native ELF code generators can be added behind `ir.h` cleanly now that x86-64 passes the full conformance suite.
2. **Multi-file Module Linking & Generics:** Currently `import`/`ጨምር` parses module declarations cleanly; multi-file package resolution, generics, and an LSP server remain future P2 items.
3. **Valgrind Check:** `valgrind` is not installed in this container; leak and UB verification ran via GCC AddressSanitizer + UndefinedBehaviorSanitizer (`make test-san`).
