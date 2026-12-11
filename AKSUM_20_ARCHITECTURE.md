# AKSUM 2.0 Architecture Specification (Verified Implementation)

## 1. Design Principles
- **Preserve 1.0 Compatibility:** Existing `.ak` / `.አክ` programs, bilingual Ge'ez + English syntax, all original 13 `lib/std/` modules, `aksum.toml`, and the `src-web/` browser workbench remain compatible and verified.
- **Zero External Toolchain by Default:** Pure AKSUM binaries compile, assemble, link, and execute directly on `x86_64-linux` without invoking `gcc`, `clang`, `as`, or `ld`.
- **Optional System / C Interop Mode:** When linking external `.o`, `.a`, or `.so` libraries via `extern "C"` / `ውጭ "C"` and `-l<lib>`, AKSUM's built-in ELF linker (`linker.c`) resolves relocations and emits standard SysV AMD64 dynamic executables (`PT_INTERP` `/lib64/ld-linux-x86-64.so.2`, `.dynsym`, `.plt`, `.got.plt`, `DT_NEEDED`) or `ET_DYN` shared libraries (`.so`).

## 2. Compiler Pipeline
```text
Source (.ak/.አክ) -> UTF-8 & NFC (`utf8.c`, `source.c`) -> Lexer (`lexer.c`) -> Parser (`parser.c`)
  -> Generics Monomorphization & Trait Resolution (`semantic.c`)
  -> Type Checker + Lexical Move/Borrow & `unsafe` Validator + RAII `Drop` (`semantic.c`)
  -> 3-Address CFG IR Lowering & IR Verifier (`ir.c`, `ir_verify.c`)
  -> Optimization Pipeline (`ir_opt.c`: -O0, -O1, -O2, -O3, -Os, -Oz)
       ├── Constant folding & algebraic simplification
       ├── Copy forwarding & local CSE
       ├── CFG jump-threading, unreachable-block pruning, DCE
       ├── Tail-call optimization (TCO) & small-function inlining
       └── Loop-invariant code motion (LICM) & small-loop unrolling (-O3)
  -> Linear-Scan Register Allocation (`RBX`, `R12`–`R15`) + x86-64 Encoder (`x86_64_enc.c`, `codegen_elf64.c`)
  -> Output Artifacts (`elf64.c`, `elf_obj.c`, `linker.c`):
       ├── ELF64 Relocatable Object (.o, `ET_REL` with `.rela.text`/`.symtab`)
       ├── Static Library Archive (.a, GNU `!<arch>\n` format via `aksum ar` / `--lib`)
       ├── Shared Library (.so, `ET_DYN` via `--shared` + optional `--emit-header`)
       ├── Freestanding ELF64 Binary (`--freestanding`, user `_start`, no runtime)
       └── Static or Dynamic ELF64 Executable (linked by `aksum_link`)
```

## 3. Advanced Language & Type Model
- **Scalar & Width Types:** `i8`, `i16`, `i32`, `i64` (`int`/`ቁጥር`), `u8`, `u16`, `u32`, `u64`, `usize`, `f32`, `f64` (`float`/`ነጥብ`), `bool`, `char`, `str`, `void`, `never` (`!`).
- **Composite & Algebraic Types:** Fixed arrays `[T; N]`, dynamic arrays `[T]`, tuples `(A, B, ...)`, structs with `@packed` and `@repr(C)` layout control, enums, tagged unions (`enum Name { Variant(T), ... }`), `Option<T>`, `Result<T, E>`.
- **Pointers, References & Memory Safety:**
  - Safe references `&T`, `&mut T` with compile-time lexical move/borrow tracking (exclusive mutable vs shared immutable borrows, use-after-move and dangling-return diagnostics).
  - Raw pointers `*T`, `*mut T` (and `&raw` / `*ptr` deref / pointer arithmetic) gated inside `unsafe { ... }` / `ያልተጠበቀ { ... }` blocks or `unsafe func`.
  - Deterministic cleanup via `defer` / `አስተናግድ` and struct `Drop` hooks on scope exit.
- **Functions, Generics, Traits & Async:**
  - Compile-time monomorphization for generic functions and structs (`func id<T>(...)`, `struct Box<T>`).
  - Traits & bounds (`trait` / `impl Trait for Type`, `<T: Bound>`).
  - Closures (`|a, b| expr`) with heap environment capture, default parameter values, function overloading, `const func` compile-time evaluation, `inline` hints, `async`/`await`, and exhaustive `match`.

## 4. Native ELF Object Format & Independent Linker (`elf_obj.c` + `linker.c`)
- **Object Emitter (`ET_REL`):** Standard 64-bit ELF relocatable objects with `.text`, `.rodata`, `.data`, `.bss`, `.rela.text` (`R_X86_64_PC32`, `R_X86_64_PLT32`, `R_X86_64_64`), `.symtab`, `.strtab`, `.aksum_dbg`.
- **Static Archive (`ar`):** Pure C11 `!<arch>\n` reader and writer with symbol directory.
- **Independent Linker (`aksum_link`):** Resolves global/weak/undefined symbols across `.o`/`.a` inputs, rejects duplicate/undefined symbols cleanly, emits static `ET_EXEC`, dynamic `ET_EXEC` (`PT_INTERP`, `.dynsym`, `.plt`, `.got.plt`, `DT_NEEDED`), or `ET_DYN` `.so` shared libraries with `--emit-header` C header generation.
