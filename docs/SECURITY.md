# AKSUM Security Architecture

## Compiler & Package Security
- **No Shell Interpolation:** The C11 toolchain invokes child binaries directly via `fork()` + `execv()` / `execvp()` without `/bin/sh` (`system()` / `popen()` are never used).
- **Archive Bomb, Traversal & Symlink Escape Rejection:** `aksum pkg` implements POSIX `ustar` extraction directly in `c-compiler/src/pkg.c`, validating header checksums, enforcing extraction caps (4,096 files, 64 MiB per file, 256 MiB total), validating package names, walking destination path parents via `lstat` to block symlink escapes, and rejecting leading `/`, `\`, `..`, symlinks, hardlinks, and device/FIFO entries.
- **Cryptographic Integrity & Signing:** `aksum pkg` computes RFC 6234 SHA-256 digests (`sha256.c`) and supports RFC 2104 HMAC-SHA256 package signing/verification (`keygen`, `sign`, `verify`, `trust`, `revoke`) with constant-time comparison and `0600` key files.
- **ELF/Linker & LSP Input Bounds:** `elf_obj.c`, `linker.c`, `debugger.c`, and `lsp.c` validate section bounds against integer overflow, symbol/relocation index bounds, signed/unsigned relocation ranges, and Content-Length limits (16 MiB).
- **UTF-8 & Normalization Validation:** Invalid UTF-8 sequences, overlong encodings, and UTF-16 surrogates are rejected in `c-compiler/src/utf8.c` before parsing.

## Runtime Memory & Arithmetic Safety
- **Division-by-Zero Traps:** Runtime checks trap division and modulo by zero cleanly with diagnostics and backtraces rather than crashing silently.
- **Bounds Checking:** Array element indexing verifies bounds at runtime and halts with an out-of-bounds error if violated.
- **Thread-Safe Allocator:** The pure-syscall `mmap` / free-list heap allocator uses an atomic spinlock in `rt_x86_64.c` to remain safe across `SYS_clone` worker threads.
