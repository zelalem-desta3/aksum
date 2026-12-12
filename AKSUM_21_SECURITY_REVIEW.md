# AKSUM 2.1 — Security Review & Remediations

All high-priority findings identified at the AKSUM 2.1 baseline audit (`SEC-01` through `SEC-09`) have been fixed and verified under `make -C c-compiler test` (`-O2`) and `make -C c-compiler test-san` (`ASan + UBSan`).

## 1. Remediated Findings Matrix

| ID | Component | Remediation Implemented | Regression Coverage | Status |
|----|-----------|-------------------------|---------------------|--------|
| SEC-01 | ELF64 Parser (`elf_obj.c`) | Added `elf_mul_ok` and `elf_range_ok` arithmetic overflow guards for `e_shoff`, `sh_offset`, and `sh_size`. | `test_v21_elf_linker_security_hardening` | **Verified Fixed** |
| SEC-02 | ELF64 & AR Parser (`elf_obj.c`) | Enforced `AK_MAX_ELF_FILE_SIZE`, `AK_MAX_ELF_SECTIONS`, `AK_MAX_ELF_SYMS`, `AK_MAX_ELF_RELAS`, `AK_MAX_AR_MEMBERS`. | `test_v21_elf_linker_security_hardening` | **Verified Fixed** |
| SEC-03 | ELF64 Linker (`linker.c`) | Validated `r->sym_index < o->sym_count` and `r->offset + patch_width <= s->size` before patching. | `test_v21_elf_linker_security_hardening` | **Verified Fixed** |
| SEC-04 | ELF64 Parser (`elf_obj.c`) | Enforced `sh_entsize` sizes, `.symtab` string link validity, and `st_shndx` mapping checks. | `test_v21_elf_linker_security_hardening` | **Verified Fixed** |
| SEC-05 | Package Manager (`pkg.c`) | Enforced `PKG_MAX_ARCHIVE_FILES` (`4096`), `PKG_MAX_SINGLE_FILE_BYTES` (`64 MiB`), `PKG_MAX_TOTAL_EXTRACT_BYTES` (`256 MiB`), symlink/device rejection, and `lstat` parent checks (`pkg_ensure_safe_dest_path`). | `test_v21_cache_and_pkg_hardening` | **Verified Fixed** |
| SEC-06 | Package Signing (`pkg.c`) | Implemented `keygen`/`sign`/`verify`/`trust`/`revoke` (RFC 2104 HMAC-SHA256) and `pkg audit --json` SBOM + cycle-aware `pkg graph`. | `test_v21_cache_and_pkg_hardening` | **Verified Fixed** (symmetric HMAC; Ed25519 planned in 2.2) |
| SEC-07 | IR Verifier & Optimizer (`ir_verify.c`, `ir_opt.c`) | Verified `OP_VAR`, `OP_TEMP`, `OP_IMM_STR`, `param_count <= local_count`, `IR_CALL`/`IR_ARG`/`IR_ADDR_OF`, branch bounds, and guarded every pass with `opt_verify_guard`. | `test_v21_ir_verify_negative_and_diff_opt` | **Verified Fixed** |
| SEC-08 | Runtime Allocator (`rt_x86_64.c`, `runtime.c`) | Added `0x44454144` double-free poison trap + backtrace, `AKSUM_MEM_DEBUG=1` leak diagnostic, and live/peak/alloc/free counters. | `test_v21_elf_linker_security_hardening` & `tests/concurrency_stress.ak` | **Verified Fixed** |
| SEC-09 | Build Cache (`project.c`) | Upgraded to `cache_v=2` hashing `AKSUM_VERSION_STR`, `std_dir`, `-I` dirs, opt/size/freestanding flags, and sorted tree checksums. | `test_v21_cache_and_pkg_hardening` | **Verified Fixed** |

## 2. Structural Controls

- **W^X Memory Permissions**: Separate RX (`PF_R|PF_X`) and RW (`PF_R|PF_W`) `PT_LOAD` segments; zero `RWX` segments.
- **Strict UTF-8 / Unicode Safety**: `utf8.c` / `lexer.c` reject invalid UTF-8, `U+FFFD` replacement chars from malformed sequences, and lone surrogates; NFC-normalize identifiers.
- **No Unapproved Install Hooks**: `.akpkg` extraction executes no post-install shell scripts.
- **Honest Compiler Hygiene**: `-std=c11 -Wall -Wextra -Werror` clean build + ASan/UBSan clean pass.
