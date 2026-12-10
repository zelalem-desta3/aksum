# AKSUM Security Architecture

## Compiler & Package Security
- **No Shell Interpolation:** The C11 toolchain invokes child binaries directly via `fork()` + `execv()` / `execvp()` without `/bin/sh` (`system()` / `popen()` are never used).
- **Archive Traversal & Link Rejection:** `aksum pkg` implements POSIX `ustar` extraction directly in `c-compiler/src/pkg.c`, validating header checksums and rejecting leading `/`, backslash `\`, `..` path segments, symlinks, hardlinks, and device/FIFO entries before writing any byte to disk.
- **Cryptographic Integrity:** `aksum pkg` computes and verifies RFC 6234 SHA-256 checksums (`c-compiler/src/sha256.c`) against `aksum.toml` and `aksum.lock`.
- **UTF-8 & Normalization Validation:** Invalid UTF-8 sequences, overlong encodings, and UTF-16 surrogates are rejected in `c-compiler/src/utf8.c` before parsing.

## Runtime Memory & Arithmetic Safety
- **Division-by-Zero Traps:** Runtime checks trap division and modulo by zero cleanly with diagnostics rather than crashing silently.
- **Bounds Checking:** Array element indexing verifies bounds at runtime and halts with an out-of-bounds error if violated.
- **Thread-Safe Allocator:** The pure-syscall `mmap` / free-list heap allocator uses an atomic spinlock in `rt_x86_64.c` to remain safe across `SYS_clone` worker threads.
