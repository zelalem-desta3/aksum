# AKSUM 2.0 Architecture Specification

## 1. Design Principles
- **Preserve 1.0 Compatibility:** Existing `.ak` / `.አክ` programs, bilingual Ge'ez + English keywords, 13 `lib/std/` modules, `aksum.toml`, and `src-web/` IDE remain functional.
- **Zero External Toolchain by Default:** Pure AKSUM projects compile, assemble, link, and run without invoking `gcc`, `clang`, `as`, or `ld`.
- **Optional System / C Interop Mode:** When a project links external `.o`, `.a`, or `.so` libraries via `extern "C"` / `ውጭ "C"`, AKSUM's own ELF linker emits standard SysV AMD64 relocations / `PT_INTERP` + `DT_NEEDED` dynamic ELF64 segments or resolves static `.o`/`.a` objects directly.

## 2. Compiler Pipeline
```text
Source (.ak/.አክ) -> UTF-8 & NFC -> Lexer -> Parser (AST)
  -> Generics / Trait & Monomorphization Pre-pass
  -> Type Checker + Ownership/Unsafe/Lifetime Validator
  -> SSA-capable IR Lowering & IR Verifier
  -> Optimization Pipeline (-O0, -O1, -O2, -O3, -Os, -Oz)
  -> Register Allocation (Linear Scan) + Codegen (x86_64)
  -> Output Artifacts:
       ├── ELF64 Relocatable Object (.o, ET_REL with .rela.text/.symtab)
       ├── Static Library Archive (.a, GNU ar!<arch> format)
       ├── Shared Library (.so, ET_DYN PIC with .dynsym/.plt/.got)
       ├── Freestanding Raw/ELF Binary (--freestanding, no OS runtime)
       └── Static or Dynamic ELF64 Executable (linked by aksum-ld)
```

## 3. Advanced Language & Type Model
- **Scalar & Width Types:** `i8`, `i16`, `i32`, `i64` (`int`/`ቁጥር`), `u8`, `u16`, `u32`, `u64`, `usize`, `f32`, `f64` (`float`/`ነጥብ`), `bool`, `char`, `str`, `void`, `never` (`!`).
- **Composite & Algebraic Types:** Fixed arrays `[T; N]`, dynamic arrays `[T]`, tuples `(A, B, ...)`, structs with optional `@packed` / `@repr(C)` layout, enums, tagged unions (`enum Name { Variant(T), ... }`), `Option<T>`, `Result<T, E>`.
- **Pointers, References & Memory Safety:**
  - Safe references `&T`, `&mut T` with compile-time lexical borrow / move tracking (single active mutable borrow or multiple shared immutable borrows within scope, preventing use-after-move and dangling return).
  - Raw pointers `*T`, `*mut T` (and `addr_of` `&raw` / `*ptr` deref / pointer arithmetic) permitted **only inside `unsafe { ... }` / `ያልተጠበቀ { ... }` blocks** or `unsafe func`.
  - RAII `defer` + struct `Drop` (`destructor`) hooks automatically invoked on scope exit.
- **Functions, Closures & Generics:**
  - Generic functions & structs (`func map<T, U>(...)`, `struct Box<T>`) resolved by full compile-time monomorphization.
  - Traits / interfaces (`trait Printable { func show(self): str }`, `impl Printable for User { ... }`) + trait bounds (`<T: Printable>`).
  - Closures (`|a, b| expr` or `func(a: int): int { ... }`) with explicit heap environment capture struct passed as hidden context pointer (`fn(env_ptr, args...)`).
  - Default parameter values, function overloading (disambiguated by parameter types/arity), `const func` compile-time evaluation, `inline` hints.
  - Exhaustive `match` expression/statement destructuring enums, tagged unions, tuples, literals, and wildcards `_`.

## 4. Native ELF Object Format & Independent Linker (`elf_obj.c` + `linker.c`)
- **Object Emitter (`ET_REL`):** Emits standard 64-bit ELF relocatable objects with `.text`, `.rodata`, `.data`, `.bss`, `.rela.text` (`R_X86_64_PC32`, `R_X86_64_PLT32`, `R_X86_64_64`), `.symtab`, `.strtab`, `.aksum_dbg`.
- **Static Archive (`ar`):** Pure C11 `!<arch>\n` writer and reader for `.a` libraries with `/` symbol table (`ar` BSD/GNU compatible).
- **Independent Linker (`aksum_link`):**
  - Reads multiple AKSUM (or SysV x86-64 `.o`/`.a`) relocatable objects.
  - Resolves global/weak/undefined symbols, detects duplicate definitions, reports precise undefined symbol errors.
  - Applies `R_X86_64_PC32`, `R_X86_64_PLT32`, `R_X86_64_64`, `R_X86_64_REX_GOTPCRELX`/`GOTPCREL` relocations.
  - Emits either static `ET_EXEC`, dynamic `ET_EXEC` (with `PT_INTERP` `/lib64/ld-linux-x86-64.so.2`, `.dynsym`, `.dynstr`, `.rela.plt`, `.plt`, `.got.plt`, `DT_NEEDED`), or `ET_DYN` shared library `.so`!
