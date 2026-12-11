# AKSUM Technical Debt & Remaining Work

## Resolved in AKSUM 1.0 & 2.0
- [x] Unicode NFC normalization, combining-mark column tracking, and invalid UTF-8/surrogate diagnostics (Web + C11).
- [x] Ethiopic numerals (`፩`–`፼`) and Ge'ez punctuation (`።`, `፣`, `፤`, `፥`, `፡`).
- [x] Full parser/semantic/runtime support for `for`, `for..in`, `switch`, `match`, `struct` (`@repr(C)`/`@packed`), `enum`, tagged unions, `Option`/`Result`, tuples, generics + monomorphization, `trait`/`impl`, closures, `async`/`await`, `defer`, RAII `Drop`, lexical borrow/move checking, and `unsafe` raw pointers.
- [x] Standalone C11 native compiler + linear-scan regalloc (`RBX`, `R12`–`R15`) + optimizer (`-O0..-O3/-Os/-Oz`) + independent ELF linker (`ET_EXEC`, `ET_REL`, `ET_DYN`, `.a`, `extern "C"`, `--emit-header`, `--freestanding`).
- [x] 23-module pure AKSUM standard library (`tests/std_tests.ak` + `tests/std2_tests.ak`), Stage 2 self-hosting frontend (`tools/aksum_selfhost/`), GCC parity benchmarks (`benchmarks/`), and 11 showcase apps (`apps/01..11`).
- [x] Full toolchain (`aksum fmt`, `doctor`, `doc`, `debug`, `prof`, `lsp`, `pkg`, workspaces, SHA-256 build cache) and distributable bundle (`scripts/build_dist.sh`).
- [x] C unit/E2E suite (`make test` + `make test-san` with ASan/UBSan) and shared web-vs-native conformance (`npm test`).

## Future Scope (Post-2.0)
1. **Additional Native ELF Backends:** Add `aarch64-linux` and `riscv64-linux` native code generators behind `ir.h`.
2. **SSA Phi-Node Optimization & Stage 3 Self-Hosting:** Upgrade 3-address CFG IR to full SSA with `Phi` nodes and extend `tools/aksum_selfhost/` toward full native codegen.
3. **Top-Level Mutable Globals & Extra Operators:** Add `.bss`/`.data` global variable emission across functions and compile-time `sizeof`/`alignof` operators.
4. **Valgrind Note:** `valgrind` is not installed in this container; leak and UB verification runs via GCC AddressSanitizer + UndefinedBehaviorSanitizer (`make -C c-compiler test-san`).
