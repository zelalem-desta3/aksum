# Known Limitations

1. **Target Architecture & OS:** Native code emission (`x86_64_enc.c`, `elf64.c`, `rt_x86_64.c`) targets `x86_64-linux` static ELF64 executables only. `arm64` / `riscv64` / macOS / Windows native code generation is not implemented.
2. **Thread Exit Cleanup:** Worker threads spawned via `SYS_clone` share the process address space and exit cleanly via `SYS_exit`, and heap allocations are protected by an atomic spinlock, though complex multi-threaded long-running workloads do not perform automatic garbage collection (use explicit `free` / `vec_free` / `json_free` / `csv_free` where appropriate).
3. **Float Conversions in Binary Ops:** Direct IR float arithmetic (`+`, `-`, `*`, `/` on `float`) assumes float operands; mix integer values with `__ak_i_to_f()` or `.0` literals when writing low-level math routines.
4. **LSP Definition & Hover:** `textDocument/definition` currently returns `null` placeholder and `textDocument/hover` provides generic symbol metadata; live diagnostics, completions, and formatting are fully active.
5. **Memory Checker in Container:** `valgrind` is not installed in the build container; memory safety and leak checks are performed via GCC AddressSanitizer + UndefinedBehaviorSanitizer (`make -C c-compiler test-san`).
6. **Package Path Length Limit:** Standard POSIX `ustar` archive headers restrict archive-relative file paths to 99 bytes (no PAX extended headers).
