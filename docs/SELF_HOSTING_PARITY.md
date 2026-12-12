# Self-Hosting Compiler Parity (`tools/aksum_selfhost/`)

## Deterministic Bootstrap Fixpoint (Verified)

The Stage 2/3 AKSUM-written native compiler (`tools/aksum_selfhost/src/*.ak`) compiles itself natively and reaches an exact byte-for-byte SHA-256 fixpoint:

1. **Stage 1 (`c-compiler/build/aksum`):** Compiles `tools/aksum_selfhost/src/main.ak` -> `stage1`.
2. **Stage 2 (`stage1`):** Compiles `tools/aksum_selfhost/src/main.ak` -> `stage2`.
3. **Stage 3 (`stage2`):** Compiles `tools/aksum_selfhost/src/main.ak` -> `stage3`.
4. **Verification:** `sha256(stage2) == sha256(stage3)` (verified in Gate 2 of `scripts/ci_verify.sh`).

## Honest Feature Comparison: Stage 1 (C11) vs Stage 2/3 (AKSUM)

| Capability | Stage 1 C11 Compiler (`c-compiler/`) | Stage 2/3 Self-Hosted (`tools/aksum_selfhost/`) |
|---|---|---|
| **UTF-8 & Bilingual Ge'ez Lexer** | Full UTF-8 + NFC + Ge'ez keywords & numerals | Full UTF-8 + Ge'ez keywords & numerals |
| **Core Imperative / Modular Language** | Functions, structs, control flow, imports, `std/core/io/fs/str/collections/process` | Functions, structs, control flow, imports, self-compiles full `aksum_selfhost` codebase |
| **Static `x86_64-linux` ELF64 Emission** | `ET_EXEC` static + dynamic + `ET_REL` `.o` + `ET_DYN` `.so` + `--freestanding` | Static `x86_64-linux` `ET_EXEC` (`elf64.ak`, `x64_rt.ak`) |
| **Generics, Traits, Closures, Match** | Full compile-time monomorphization, traits, tagged unions, closures, RAII `Drop` | Not yet implemented in Stage 2 frontend (`sema.ak`/`codegen.ak`) |
| **Optimizer & RegAlloc** | CFG IR verifier + `-O0..-O3/-Os/-Oz` + linear-scan regalloc (`RBX`, `R12..R15`) | Direct single-pass stack-frame codegen (`codegen.ak`) |
| **`extern "C"` & Dynamic Linking** | `PT_INTERP`/`DT_NEEDED` ELF64 linker (`linker.c`) + `__ak_ccall` | Static syscall runtime only (`--emit-llvm`, DAP, LSP, `pkg` remain Stage 1 C11 tools) |
| **DWARF-4, DAP, LSP, ARM64, LLVM IR** | Complete in `c-compiler/src/*.c` | Hosted in Stage 1 C11 toolchain |

## Parity Roadmap

Full Stage 1 / Stage 2 compiler replacement requires porting generics/traits monomorphization, CFG IR + optimizer, dynamic `ET_DYN`/`.o`/linker support, and `aksum.toml` build orchestration into `tools/aksum_selfhost/`. Until those modules land, `c-compiler/build/aksum` remains the canonical Stage 1 production toolchain while `aksum_selfhost` proves end-to-end self-compilation reproducibility for the core imperative subset.
