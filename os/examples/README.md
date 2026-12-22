# AKSUM OS 0.9 Developer Environment Examples (`.ኣክ`)

All canonical AKSUM programs use the **`.ኣክ`** extension and support Ge'ez, English, or mixed Ge'ez/English identifiers and strings.

## Quick Start (Build & Execute)

```bash
# Pure Ge'ez greeting
./c-compiler/build/aksum run os/examples/selam.ኣክ

# Ge'ez numerals, loops, and recursion
./c-compiler/build/aksum run os/examples/math_geez.ኣክ

# Mixed Ge'ez / English system profile struct
./c-compiler/build/aksum run os/examples/mixed_sysinfo.ኣክ

# Compile to native binary
./c-compiler/build/aksum build os/examples/selam.ኣክ -o /tmp/selam
/tmp/selam

# Diagnostics / type-check
./c-compiler/build/aksum check os/examples/math_geez.ኣክ
```

## Included Developer Tools

- **Compiler (`c-compiler/build/aksum`)**: Lexer, parser, type-checker, bytecode/LLVM/native x86-64 compiler, and freestanding OS builder (`aksum os build|test|iso|validate-boot`).
- **Standard Library (`lib/std/`)**: Core strings, collections, math, I/O, networking, and crypto primitives.
- **Ring-3 Ge'ez Userspace Apps (`os/userspace/*.ኣክ`)**: `selam_demo.ኣክ`, `system_info.ኣክ`, `memory_test.ኣክ`, `process_test.ኣክ`, `file_test.ኣክ`, `network_test.ኣክ`, plus `os/userspace/apps/{calc,editor,files,netdiag,ps,sysmon}.ኣክ`.
- **In-OS Editor, Terminal & Studio Apps (`os/userspace/`)**: `editor.ak`, `terminal.ak`, `studio.ak`.
- **Web IDE**: Built-in AKSUM Studio (syntax highlighting, live terminal, compiler diagnostics, and `.ኣክ` project templates).
