# AKSUM Native Runtime Design (`libaksum_rt.a`)

The native runtime (`c-compiler/runtime/runtime.c`) is compiled into `build/libaksum_rt.a` and linked into every native AKSUM executable.

## Entry & Shutdown Lifecycle

The generated x86-64 assembly provides the C `main()` entrypoint:
1. Calls `aksum_rt_init()` (configures line-buffered UTF-8 `stdout`).
2. Calls `aksum_entry()` (the compiled `ዋና` / `main` AKSUM function).
3. Calls `aksum_rt_shutdown()` (flushes `stdout`/`stderr` and frees all tracked heap allocations).
4. Returns the 64-bit exit code from `aksum_entry` to the OS.

## Runtime Primitives

- **Formatted I/O:** `aksum_rt_print_{i64,f64,str,bool,char,array,space,nl}`, `aksum_rt_read_line`.
- **UTF-8 Strings:** `aksum_rt_str_concat`, `aksum_rt_str_eq`, `aksum_rt_str_len` (codepoint count), `aksum_rt_str_char_at` (bounds-checked codepoint slice), numeric-to-string conversions.
- **Bounds-Checked Arrays (`AksumArray`):** Dynamic 64-bit element storage with element-kind metadata for accurate array printing and runtime bounds diagnostics on `get`/`set`.
- **Structs (`AksumStruct`):** Fixed-slot heap records (`aksum_rt_struct_{new,get,set}`).
- **Math & Ge'ez Builtins:** `aksum_rt_abs`, `aksum_rt_min`, `aksum_rt_max`, `aksum_rt_to_geez_num`.
- **File I/O:** `aksum_rt_file_read`, `aksum_rt_file_write`.
- **Safety Traps:** `aksum_rt_div_check` aborts cleanly with source `[line:col]` diagnostics on division or modulo by zero.
