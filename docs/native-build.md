# AKSUM Native Build & Toolchain Guide

## Prerequisites

- C11 compiler: `gcc` (tested with GCC 12.2.0) or compatible C11 compiler
- GNU Assembler: `as` (binutils 2.40+)
- System linker driver: `gcc` + `ld` with standard C library & `libm`
- GNU `make`

Run toolchain verification at any time:

```bash
./c-compiler/build/aksum doctor
```

## Build Pipeline

1. **Frontend:** `source.c` -> `utf8.c` (strict UTF-8 + NFC) -> `lexer.c` -> `parser.c` -> `semantic.c`.
2. **IR & Optimization:** `ir.c` lowers AST to typed CFG basic blocks -> optional `ir_opt.c` (intra-block constant folding and pure-temp DCE) -> `ir_verify.c` verifies terminators, block targets, and string IDs.
3. **x86-64 Codegen (`codegen_x86_64.c`):** Emits System V AMD64 position-independent assembly (`leaq .L_str_N(%rip)`, SSE2 `addsd`/`subsd`/`mulsd`/`divsd`/`ucomisd`, 16-byte stack alignment, and C `main` wrapper).
4. **Assemble & Link (`toolchain.c`):** Uses `fork()` + `execvp()` (never shell interpolation) to invoke `as --64` and `gcc` linking against `libaksum_rt.a` and `-lm`.
