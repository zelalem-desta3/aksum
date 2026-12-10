# AKSUM Memory Model

## Stack & Register Representation

- All local variables (`OP_VAR`) and compiler temporaries (`OP_TEMP`) occupy uniform 64-bit `%rbp`-relative stack slots in the current function's 16-byte-aligned System V AMD64 frame.
- `i64`, `bool`, and pointers (`string`, `array`, `struct`) are stored directly in 64-bit integer slots; `f64` values are stored as IEEE-754 64-bit patterns and moved into `%xmm0`/`%xmm1` for SSE2 operations.

## Heap Ownership & Deterministic Cleanup

- Runtime objects (strings from concatenation/conversions, `AksumArray` structs + backing buffers, `AksumStruct` records + field arrays, and `file_read`/`read_line` buffers) are allocated via `aksum_alloc(size)`.
- Every allocation prepends an `AksumAllocHeader` intrusive doubly-linked node tracked in a process-wide allocation list.
- When `aksum_rt_array_push` grows capacity, the old `items` buffer is explicitly freed via `aksum_free` after copying.
- At program termination (normal return via `aksum_rt_shutdown()` or runtime trap panic), every remaining tracked allocation is freed deterministically so compiled ELF binaries exit with zero leaked memory.
