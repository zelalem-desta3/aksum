# AKSUM ABI & Binary Interface Specification (`2.1.0`)

## 1. Platform Target: `x86_64-linux`

AKSUM 2.1 specifies one production native ABI: **System V AMD64 ELF64 on Linux (`x86_64-linux`)**.
(`aarch64-linux` and `riscv64-linux` are not implemented in the native C11 backend.)

## 2. Calling Convention

### 2.1 AKSUM Internal & C Interop Calls (`extern "C"`, `@export`)
Follows System V AMD64 ABI:
- **Integer / Pointer Arguments (1–6)**: `%rdi`, `%rsi`, `%rdx`, `%rcx`, `%r8`, `%r9`.
- **Floating-Point Arguments (`f32`/`f64`, 1–8)**: `%xmm0`..`%xmm7`.
- **Additional Arguments**: Pushed right-to-left on 8-byte stack slots, preserving **16-byte `%rsp` alignment prior to `call`**.
- **Variadic C Calls (`printf`, etc.)**: `%al` carries the count of vector (`%xmm`) registers passed.
- **Return Values**: Integer/pointer/boolean in `%rax`; `f32`/`f64` in `%xmm0`.
- **Caller-Saved Registers**: `%rax`, `%rcx`, `%rdx`, `%rsi`, `%rdi`, `%r8`–`%r11`, `%xmm0`–`%xmm15`.
- **Callee-Saved Registers**: `%rbx`, `%rbp`, `%r12`–`%r15`.

## 3. Data Layout & Struct Representation

| Construct | Alignment | Layout Rules |
|-----------|-----------|--------------|
| `i8` / `u8` / `bool` | 1 byte | 1 byte storage |
| `i16` / `u16` | 2 bytes | 2 bytes little-endian |
| `i32` / `u32` / `char` / `f32` | 4 bytes | 4 bytes little-endian |
| `i64` / `u64` / `usize` / `f64` / `*T` / `str` | 8 bytes | 8 bytes little-endian |
| `@repr(C)` struct | `max(field aligns)` | Natural System V C struct padding; struct total size padded to alignment. |
| `@packed` struct | 1 byte | Zero inter-field padding; fields stored consecutively. |
| Standard AKSUM heap `struct` | 8 bytes | `AksumStruct` header + 64-bit boxed field slots (uniform 8-byte fields). |

- `sizeof<T>()` and `alignof<T>()` evaluate to exact compile-time byte constants for `@repr(C)`, `@packed`, and scalar types.
- **C ABI Limitation**: Passing or returning `@repr(C)` structs **by value** larger than 16 bytes is passed via pointer indirection (`*PairC`); C headers emitted via `--emit-header` document exact C types (`int8_t`..`uint64_t`, `double`, `float`, structs).

## 4. ELF64 Binary & Library Artifacts

| Output Kind | Flag | ELF `e_type` | Runtime & Segments |
|-------------|------|--------------|--------------------|
| Static Executable | default | `ET_EXEC` | Embedded syscall `_start` (`rt_x86_64.c`), two `PT_LOAD` segments (`R|X` and `R|W`, strict `W^X`). |
| Dynamic Executable | `-l<lib>` | `ET_EXEC` | Adds `PT_INTERP` (`/lib64/ld-linux-x86-64.so.2`), `PT_DYNAMIC`, `.dynsym`, `.dynstr`, `.hash`, `.rela.dyn`, `.plt`, `.got`. |
| Shared Library | `--shared` | `ET_DYN` | Exports `@export` symbols in `.dynsym` + `DT_SONAME` (`--soname`). |
| Relocatable Object | `-c` / `--emit-obj` | `ET_REL` | Standard `.symtab`, `.strtab`, `.rela.*` (`R_X86_64_PC32`, `PLT32`, `GOTPCREL`, `64`, `32`, `32S`). |
| Static Archive | `--lib` / `aksum ar` | System V `ar` | `!<arch>\n` with GNU `/` symbol index table. |
| Freestanding | `--freestanding` | `ET_EXEC` | Omits runtime; `e_entry` binds directly to user `_start`. |
