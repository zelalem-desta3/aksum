# AKSUM 2.2 Architecture

## Overview

AKSUM 2.2 extends the hardened AKSUM 2.1 native compiler, independent ELF linker, 23-module standard library, and deterministic self-hosting compiler into a multi-backend developer platform while maintaining zero-dependency `x86_64-linux` native compilation as the default production path.

```
                     AKSUM Source (.ak / .aksum / .አክ)
                                    │
         UTF-8 Validator + NFC Normalizer (utf8.c) + Ge'ez Lexer
                                    │
            Bilingual Parser (parser.c) & Semantic Analyzer (semantic.c)
                                    │
          Typed CFG IR (ir.c) + Verifier (ir_verify.c) + Optimizer (ir_opt.c)
                                    │
                       Backend Dispatch (backend.h)
            ┌───────────────────────┼───────────────────────┐
            ▼                       ▼                       ▼
  x86_64-linux Native       Typed LLVM IR           Experimental AArch64
  (codegen_x86_64.c,        (--emit-llvm,           (--emit-arm64-elf-experimental,
   codegen_elf64.c,          codegen_llvm.c)         arm64_enc.c + codegen_arm64.c)
   elf_obj.c, linker.c)
            │
            ├── ELF64 + DWARF-4 (.debug_str/.debug_abbrev/.debug_info/.debug_line)
            └── Runtime (__ak_alloc, __ak_syscall6, __ak_ccall, threads, atomics)
```

## Subsystems Introduced in AKSUM 2.2

1. **Target-Independent Backend Interface (`c-compiler/include/backend.h`):** Separates target selection (`AK_TARGET_X86_64_LINUX`, `AK_TARGET_LLVM_IR`, `AK_TARGET_AARCH64_EXPERIMENTAL`) and build profiles (`AK_PROFILE_DEBUG`, `AK_PROFILE_RELEASE`) from frontend/IR lowering.
2. **Typed LLVM IR Backend (`c-compiler/src/codegen_llvm.c`):** Lowers verified 3-address `IRModule` functions, globals, string literals, structs, arrays, branches, and calls to textual `.ll` IR (`--emit-llvm`).
3. **Experimental AArch64 Backend (`c-compiler/include/arm64_enc.h`, `arm64_enc.c`, `codegen_arm64.c`):** Encodes AAPCS64 integer/branch/load-store/SVC instructions and writes `EM_AARCH64` (`e_machine = 183`) `ET_EXEC` ELF64 binaries under `--emit-arm64-elf-experimental`, while preserving strict rejection of `--target aarch64-linux` until real QEMU/hardware execution tests are run.
4. **DWARF-4 & Debug Adapter Protocol (`c-compiler/src/elf64.c`, `c-compiler/src/dap.c`):** Emits DWARF-4 debug sections alongside `.aksum.dbg` and implements `aksum dap` (`Content-Length` JSON-RPC over stdin/stdout with `ptrace` process control).
5. **Workspace Multi-File LSP (`c-compiler/src/lsp.c`):** Indexes workspace source directories on `initialize` and provides cross-file `definition`, `references`, `rename`, `workspace/symbol`, and `textDocument/codeAction`.
6. **Ed25519 Supply-Chain Security (`c-compiler/src/pkg.c`):** Uses OpenSSL 3 `libcrypto.so.3` (`dlopen`) for asymmetric Ed25519 `.akpkg` signing/verification, enforces trust-by-default installation (rejecting unsigned/untrusted archives unless `--allow-unsigned`), and pins package SHA-256 digests in `aksum.lock` (`lock_version = 2`).
7. **Networking + OpenSSL 3 TLS (`lib/std/net.ak`, `__ak_ccall`):** Adds IPv6 `sockaddr_in6`, non-blocking `O_NONBLOCK`, `poll` + pipe cancel-pair, `getaddrinfo` DNS, and OpenSSL 3 TLS 1.2/1.3 client/server sockets with SNI and CA/SAN hostname checks.
8. **Ethiopic Typography & UTF-8 Canvas (`lib/std/gui.ak`):** Upgrades TUI canvas cells to 64-bit Unicode codepoints, adds Ethiopic combining-mark NFC normalization, and integrates real `libfreetype.so.6` + `libharfbuzz.so.0` OpenType text shaping via `__ak_ccall`.
