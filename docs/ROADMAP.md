# AKSUM Native Roadmap

## Completed: AKSUM 1.0 & 2.0 (2026-12-09 – 2026-12-10)
- Standalone C11 frontend, typed CFG IR + `-O0..-O3/-Os/-Oz` optimizer, x86-64 encoder + ELF64 linker (`ET_EXEC`, `ET_REL`, `ET_DYN`, `.a`, `--freestanding`), `extern "C"`, `@repr(C)`/`@packed`, 23 stdlib modules, 11 apps, and Web Workbench (`src-web/`).

## Completed: AKSUM 2.1 — Production Hardening & Self-Hosting (2026-12-11)
- Overflow-safe ELF/linker bounds checking, IR pre/post pass verification + differential optimization tests, runtime double-free trap & `AKSUM_MEM_DEBUG=1` counters, `cache_v=2`, `.akpkg` bomb/symlink caps + HMAC signing, hardened debugger/profiler/LSP, deterministic 3-stage self-hosting bootstrap (`Stage 2 == Stage 3`), SPDX-2.3 SBOM, and 8-gate `scripts/ci_verify.sh`.

## Completed: AKSUM 2.2 — Systems Language & Developer Platform (`docs/AKSUM_22_ROADMAP.md`)
1. Target-independent backend interface (`backend.h`), build profiles (`--profile debug|release`), and typed LLVM IR emitter (`--emit-llvm`)
2. Experimental AArch64 (`arm64`) instruction encoder & ELF64 foundation (`--emit-arm64-elf-experimental`, keeping `--target aarch64-linux` gated cleanly until QEMU/hardware CI tests pass)
3. Standard DWARF-4 debug sections (`.debug_str`, `.debug_abbrev`, `.debug_info`, `.debug_line`) + Debug Adapter Protocol (`aksum dap`)
4. Workspace-aware multi-file LSP (`workspace/symbol`, cross-file definition/references/rename, `codeAction`)
5. Production networking (`lib/std/net.ak`: IPv6, non-blocking `poll` + pipe cancel-pair, `getaddrinfo` DNS, OpenSSL 3 TLS 1.2/1.3 + SNI/CA/SAN verification)
6. Ed25519 asymmetric package signatures, trust-required verification by default, and `aksum.lock` v2 SHA-256 enforcement
7. Ethiopic / Ge'ez UTF-8 canvas alignment, Ethiopic NFC normalization, and `libharfbuzz.so.0` + `libfreetype.so.6` text shaping (`lib/std/gui.ak`)
8. Self-hosting parity documentation (`docs/SELF_HOSTING_PARITY.md`) and expanded CI verification (`scripts/ci_verify.sh`)
