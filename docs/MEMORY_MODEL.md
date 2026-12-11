# AKSUM Memory Model & Safety Boundaries (`2.1.0`)

## 1. Storage Classes

1. **Stack Slots**: Local variables and temporaries occupy 64-bit aligned `%rbp`-relative slots on the OS thread stack (or register-allocated in `-O2`+). Returning a `&T` / `&mut T` reference to a local stack variable is statically rejected by semantic analysis.
2. **Static `.rodata` / `.data` / `.bss`**: String literals and read-only tables reside in read-only memory (`PF_R | PF_X` segment). Mutable global runtime state resides in `PF_R | PF_W` `.data`/`.bss`.
3. **Heap Allocations**: Dynamic arrays, strings, closures, structs, and `std/*` objects use `__ak_alloc(size)` / `__ak_realloc(ptr, size)` / `__ak_free(ptr)` backed by the standalone Linux `mmap` / arena runtime (`rt_x86_64.c`) or C runtime (`runtime.c`).

## 2. Value, Move, Borrow, and Deterministic Drop Semantics

- **Copy vs Move**: Scalar primitives (`i*`, `u*`, `f*`, `bool`, `char`, raw pointers) are `Copy`. Structs implementing `Drop` or non-copy aggregate handles move ownership on reassignment/pass-by-value; subsequent reads of a moved binding are rejected by the semantic borrow/move checker.
- **Lexical Borrowing**:
  - Multiple simultaneous shared borrows (`&T`) are allowed.
  - A mutable borrow (`&mut T`) requires exclusive access (no concurrent active `&T` or `&mut T` to the same binding).
- **Deterministic Cleanup (`defer` & `Drop`)**:
  - `defer stmt;` executes in LIFO (reverse declaration) order on every scope exit / `return`.
  - Types implementing `Drop` (`func drop(mut self)`) automatically invoke `drop` on scope exit unless ownership was moved out.

## 3. Heap Diagnostics & Safety Controls (2.1)

- **Bounds Checking**: Dynamic array reads/writes check index bounds and trap safely on OOB.
- **Double-Free Guard**: Heap blocks carry magic header tags cleared upon `__ak_free`. Freeing an already-freed block traps/reports deterministically rather than corrupting free metadata.
- **Runtime Memory Counters & Leak Summary**:
  - Programs can query live heap statistics via `mem_live_bytes()`, `mem_peak_bytes()`, `mem_alloc_count()`, `mem_free_count()` in `std/core`.
  - Setting `AKSUM_MEM_DEBUG=1` in the process environment causes normal program exit to print an allocation/leak summary to `stderr`.

## 4. Documented Safety Boundaries

AKSUM 2.1 enforces memory safety in safe code via bounds checks, borrow/move checking, and non-null reference rules, **with the following explicit boundaries**:
1. Code inside `unsafe { ... }` blocks or `unsafe func` bypasses pointer validity, aliasing, and bounds guarantees; C FFI (`extern "C"`) also requires the caller to uphold C ABI memory invariants.
2. Safe functions accepting raw pointer handles returned as opaque `int` / `i64` (such as low-level `std/sync` / `std/arena` buffers) trust the caller not to pass fabricated addresses or use handles after `*_free`.
3. No garbage collector runs at runtime; long-running daemons must pair `*_new` with `*_free` or `defer` / `Drop` to avoid unbounded heap growth.
4. Thread-safety is protected by OS futex locks/atomics (`std/sync`), not full cross-thread Rust-style `Send`/`Sync` trait markers yet.
