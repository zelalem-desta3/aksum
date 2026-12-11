# AKSUM 2.1 Independent Native Linker (`linker.c`)

## Capabilities (`aksum link` & `codegen_elf64_build_with_opts`)
`c-compiler/src/linker.c` links relocatable objects (`.o`), static archives (`.a`), in-memory compiled `ElfObj` modules/runtime, and external shared libraries (`-l<name>`, `-L<dir>`) directly into:
1. **Static Executables (`LINK_EXEC_STATIC`, `ET_EXEC`)** — pure Linux x86-64 `PT_LOAD` segments (`RX` + `RW`), zero external `ld`/`gcc` dependencies.
2. **Dynamic Executables (`LINK_EXEC_DYNAMIC`, `ET_EXEC`)** — emits `.interp` (`/lib64/ld-linux-x86-64.so.2`), `.hash`, `.dynsym`, `.dynstr`, `.rela.dyn`, `.plt`, `.got`, `.dynamic` (`DT_NEEDED`, `DT_BIND_NOW`), enabling direct `extern "C"` linkage with `libc`, `libm`, and custom `.so` libraries.
3. **Shared Libraries (`LINK_SHARED_LIB`, `ET_DYN`)** — emits PIC/GOT/PLT relocations and `DT_SONAME` (`--soname`).

## Relocation & Security Hardening (v2.1)
- **Strict Archive Symbol Resolution:** Multi-pass archive scanning extracts only members resolving undefined global symbols, detecting missing symbol definitions early with clear diagnostics.
- **Overflow-Safe Relocation Patching:** Explicit signed 32-bit range validation (`INT32_MIN..INT32_MAX`) for `PC32`, `PLT32`, and `32S` relocations and unsigned 32-bit range validation for `R_X86_64_32`, plus patch-offset bounds checks (`r_offset + width <= sec_size`).
- **Dynamic Linking Safety:** GOT/PLT slot synthesis with non-overlapping `.got` and `.rela.dyn` offsets (`R_X86_64_GLOB_DAT`), bounded symbol/section indexing, and verified header parsing via `readelf -l -S -r`.
- **Freestanding Support:** `--freestanding` or `[build] freestanding = true` skips runtime startup (`_start` emits direct `aksum_entry` + `sys_exit_group(231)`).
