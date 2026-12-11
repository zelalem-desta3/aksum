# AKSUM 2.1 — Baseline Security Review (Phase 0)

This review documents verified security findings discovered by reading `c-compiler/src/` and `lib/std/` prior to 2.1 hardening.

## 1. High-Priority Security Findings (To Fix in AKSUM 2.1)

| ID | Component | File / Lines | Issue | Risk | Remediation Target |
|----|-----------|--------------|-------|------|--------------------|
| SEC-01 | ELF64 Parser | `c-compiler/src/elf_obj.c:405,419,439,457,468,495` | `offset + size > len` checks can overflow `uint64_t` on malicious `e_shoff`, `sh_offset`, or `sh_size`. | Heap OOB read / crash when linking untrusted `.o` files. | Phase 3 (`check_range` overflow-safe arithmetic) |
| SEC-02 | ELF64 & AR Parser | `c-compiler/src/elf_obj.c` | No upper bounds on ELF size, `e_shnum`, symbol count, relocation count, or `ar` member count/sizes. | Memory exhaustion (DoS) via crafted object/archive. | Phase 3 (`AK_MAX_ELF_*`, `AK_MAX_AR_*` caps) |
| SEC-03 | ELF64 Linker | `c-compiler/src/linker.c` | Relocation patching (`R_X86_64_PC32`, `PLT32`, `64`, `32`, `32S`, etc.) does not verify `rela->offset + patch_bytes <= sec->size` or `rela->sym_index < obj->sym_count`. | Heap buffer write overflow when linking corrupted relocatables. | Phase 3 |
| SEC-04 | ELF64 Parser | `c-compiler/src/elf_obj.c` | Missing strict validation of `sh_entsize` (must match struct size for `SYMTAB`/`RELA`), `sh_link`, and `st_shndx` validity against loaded sections. | Null/invalid index dereference in linker. | Phase 3 |
| SEC-05 | Package Manager | `c-compiler/src/pkg.c` | Archive unpacking rejects `../` paths and symlink member flags, but lacks file-count / per-file / total-extracted size limits and `lstat` parent-directory symlink checks. | Zip/tar-bomb DoS or pre-existing symlink overwrite in `.aksum/pkgs`. | Phase 8 |
| SEC-06 | Package Manager | `c-compiler/src/pkg.c` | Uses SHA-256 content hashes only; no cryptographic signature / trusted key ring verification (`sign`/`verify`/`trust`/`revoke`) and no SBOM export. | Tampered registry/bundle cannot be verified by publisher key. | Phase 8 |
| SEC-07 | IR Optimizer / Verifier | `c-compiler/src/ir_verify.c`, `ir_opt.c` | `ir_verify` skips operand slot/temp bounds and call arity checks; optimizer passes do not run `ir_verify` after each pass. | Miscompilation or compiler OOB crash on optimizer bug. | Phase 2 |
| SEC-08 | Runtime Allocator | `c-compiler/src/rt_x86_64.c` | Small arena allocations (`__ak_alloc`) ignore `__ak_free` silently rather than detecting double-free or tracking leaks/counters. | Silent UAF/double-free bugs during native app testing. | Phase 5 |
| SEC-09 | Build Cache | `c-compiler/src/project.c:500-519` | Incremental SHA-256 omits compiler version, `lib/std/*.ak`, and external `-I` imported sources; cache file read uses brittle `fscanf`. | Stale mislinked binaries served after compiler/stdlib upgrade. | Phase 9 |

## 2. Already Mitigated Controls (Verified in Source)

- **W^X Memory Permissions**: `linker.c` places RX code (`.text`, `.plt`) in read+exec `PT_LOAD` (`PF_R | PF_X = 5`) and RW data (`.data`, `.bss`, `.got`) in read+write `PT_LOAD` (`PF_R | PF_W = 6`). No `PF_R | PF_W | PF_X` segments exist.
- **Unicode Security**: `utf8.c` / `lexer.c` reject invalid UTF-8 sequences, replacement char `U+FFFD` from malformed input, and lone surrogates, and apply NFC normalization cleanly.
- **Package Path Traversal**: `pkg.c` explicitly rejects leading `/`, `..` path components, backslashes, control characters, and symlink archive entries during `.akpkg` unpacking.
- **Compiler Warning & Sanitizer Hygiene**: `c-compiler/Makefile` builds cleanly with `-std=c11 -Wall -Wextra -Werror` and passes `test-san` (`-fsanitize=address,undefined`).
- **No Unapproved Install Scripts**: `.akpkg` format executes zero install-time shell hooks.
