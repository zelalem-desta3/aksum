# AKSUM Project Status

**Last Updated:** 2026-12-12  
**Current Stage:** **AKSUM 2.1 Verified + AKSUM 2.2 Platform Established** — Multi-Backend Architecture (`backend.h`, `--emit-llvm`, Experimental ARM64 ELF64), DWARF-4 & DAP (`aksum dap`), Workspace LSP, Ed25519 Package Signing + `aksum.lock` v2, IPv6/Poll/OpenSSL 3 TLS (`std/net`), HarfBuzz+FreeType Ethiopic Typography (`std/gui`), Deterministic Self-Hosting Fixpoint, 11 Verified Showcase Apps, and Preserved Web Workbench (`src-web/`)

## Verified Component Status

| Component | Web (`src-web/`) | Native C11 (`c-compiler/`) | Notes |
|---|---|---|---|
| UTF-8 & Bilingual Ge'ez Lexer | **Pass** | **Pass** | Strict UTF-8, NFC normalization, Ethiopic numerals `፩`–`፼`, Ge'ez + English keywords |
| Parser & Semantic / Memory Checker | **Pass** | **Pass** | Generics, traits/impls, closures, tagged unions, `match`, `unsafe`, `extern "C"`, `__ak_ccall`, borrow/move/Drop checks |
| CFG IR, Verifier & Optimizer | **Pass** | **Pass** | `-O0..-O3/-Os/-Oz`, `--profile debug\|release`, strict CFG verifier, diff `-O0..-O3` equivalence |
| Backends (`backend.h`) | **Pass** (preview ASM) | **Pass** (`x86_64-linux`) | Production `x86_64-linux` ELF64/linker + `--emit-llvm` (IR structural checks) + `--emit-arm64-elf-experimental` (`EM_AARCH64`; `--target aarch64-linux` still rejected cleanly) |
| DWARF-4, DAP & Workspace LSP | — | **Pass** | `.debug_str`/`.debug_abbrev`/`.debug_info`/`.debug_line`, `aksum dap` (`ptrace`), workspace-indexed LSP (`workspace/symbol`, cross-file def/ref/rename, `codeAction`) |
| Standard Library (23 Modules) | — | **Pass** | `std_tests.ak`, `std2_tests.ak`, `stdlib_stability.ak`, `concurrency_stress.ak`, `net_tls_v22.ak` (IPv6 + OpenSSL 3 TLS), `ethiopic_typography_v22.ak` (UTF-8 canvas + HarfBuzz/FreeType) |
| Package Security (`aksum pkg`) | — | **Pass** | OpenSSL 3 Ed25519 `.key`/`.pub` signing, trust-required installs (`--allow-unsigned` escape), `aksum.lock` v2 SHA-256 pinning, archive bomb/symlink guards |
| Self-Host, Benchmarks & Apps | — | **Pass** | Deterministic `Stage 2 == Stage 3` fixpoint, 4 multi-run benchmarks, 11 verified apps (`apps/01..11`), tarball + SPDX-2.3 SBOM |
| Test Suites | **11/11 Pass** | **33/33 Pass** (+ASan/UBSan) | `make test`, `make test-san`, `bash scripts/ci_verify.sh`, `npm run lint`, `npm test`, `compile_applet`, `lint_applet` |
