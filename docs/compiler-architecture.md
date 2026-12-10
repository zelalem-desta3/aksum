# AKSUM Native C11 Compiler Architecture (2.0)

## Overview

The native compiler (`c-compiler/`) is an independent, self-contained C11 compiler, assembler/encoder, linker, and runtime targeting Linux x86-64 ELF binaries. Pure AKSUM builds never invoke `gcc`, `clang`, `as`, or `ld`.

## Pipeline Stages

1. **Source & UTF-8 Frontend (`source.c`, `utf8.c`, `token.c`, `lexer.c`)**
   - Strict RFC 3629 UTF-8 validation and deterministic Unicode NFC normalization.
   - Bilingual Ge'ez + English keyword table, Ethiopic numerals (`፩`–`፼`), Ge'ez punctuation aliases, attributes (`@...`), generics, closures, and pattern tokens.
2. **Parser & Formatter (`ast.c`, `parser.c`, `fmt.c`)**
   - Recursive-descent parser constructing a typed AST with full support for sized scalar types, tuples, tagged unions, `Option`/`Result`, `match`, traits/impl, generics, closures, `&T`/`&mut T`, `*T`/`*mut T`, `unsafe`, `extern "C"`, and `async`/`await`.
3. **Monomorphization, Type Checker & Safety Analyzer (`semantic.c`, `symtab.c`)**
   - Expands generic functions, structs, and enums per concrete type instantiation.
   - Validates types, casts (`as`), exhaustiveness of `match`, trait conformance, overload resolution, and `const func` compile-time evaluation.
   - Enforces lexical move/borrow exclusivity (`&T` vs `&mut T`), `unsafe` raw-pointer boundaries, and automatic `Drop` / `defer` scope cleanup.
4. **SSA-Capable Typed CFG IR & Optimizer (`ir.c`, `ir_verify.c`, `ir_opt.c`)**
   - CFG of basic blocks with `Phi` SSA nodes, typed operations (width-aware integer ops, unsigned/signed variants, `f32`/`f64`, closures, struct/union layout, indirect & C-ABI calls).
   - `ir_verify()` validates CFG edges, SSA dominance/def-use, and signature types.
   - `ir_optimize_level()` supports `-O0`, `-O1`, `-O2`, `-O3`, `-Os`, `-Oz` (mem2reg SSA promotion, SCCP/constant folding, copy propagation, CSE, LICM, loop unrolling, tail-call optimization, inlining, DCE).
5. **x86-64 Encoder, Register Allocator & Pure Runtime (`x86_64_enc.c`, `codegen_elf64.c`, `rt_x86_64.c`)**
   - Linear-scan register allocator over SysV AMD64 GPRs and XMM registers with spill slots.
   - Direct machine-code emission (`x86_64_enc.c`) without external assemblers.
   - Optional pure syscall Linux runtime (`rt_x86_64.c`), omitted completely in `--freestanding` mode.
6. **ELF64 Object Emitter, Archive Handler & Native Linker (`elf64.c`, `elf_obj.c`, `linker.c`)**
   - Emits `ET_REL` `.o` objects (`.text`, `.rodata`, `.data`, `.bss`, `.rela.text`, `.symtab`, `.strtab`, `.aksum_dbg`).
   - Reads/writes GNU/SysV `.a` static archives (`!<arch>\n`).
   - Links `.o`/`.a`/`.so` inputs into static `ET_EXEC`, position-independent `ET_DYN` (`.so`), or dynamic `ET_EXEC` (`PT_INTERP` + `DT_NEEDED` + `.dynsym` + `.plt` + `.got.plt`) for C library interop.
7. **Integrated Developer Tools (`project.c`, `pkg.c`, `lsp.c`, `debugger.c`, `profiler.c`, `docgen.c`)**
   - Workspace build orchestration, content-hashed parallel builds, semver/signed package registry, AST-backed LSP, ptrace debugger with conditional breakpoints & watchpoints, profiler, and documentation generator.
