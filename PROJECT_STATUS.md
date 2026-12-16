# AKSUM Project Status

**Last Updated:** 2026-12-16  
**Current Stage:** **AKSUM 3.0.1 + Bare-Metal OS Enablement** — Ownership/Borrow/Lifetime Memory Safety, Generics + Associated Types + `?` + Exhaustive `match` + Visibility + `static_assert!`, Typed SSA IR + Optimizer, Multi-Backend Codegen (`x86_64-linux`, `x86_64-none-elf`, `aarch64-linux`, `--emit-llvm`, native `wasm32-wasi` & standalone `wasm32`), Custom Linker Scripts & `.s` Linking, `aksum os` Tooling & ECMA-119 ISO Builder, Independent Bare-Metal x86-64 Kernel (`os/`), DWARF-4 & DAP, Workspace LSP, Ed25519 Package Signing, Async/IPv6/OpenSSL 3 TLS & Ethiopic Typography Stdlib, Deterministic Self-Hosting Fixpoint, and Preserved Web Workbench (`src-web/`)

## Verified Component Status

| Component | Web (`src-web/`) | Native C11 (`c-compiler/`) | Notes |
|---|---|---|---|
| UTF-8 & Bilingual Ge'ez Lexer | **Pass** | **Pass** | Strict UTF-8, NFC normalization, Ethiopic numerals `፩`–`፼`, Ge'ez + English keywords |
| Type System, Generics & Safety | **Pass** | **Pass** | Ownership/move/Drop, mutable/shared borrows, lifetimes, generics, assoc types, `?`, exhaustive `match`, module visibility, `static_assert!` |
| SSA IR, Verifier & Optimizer | **Pass** | **Pass** | Mem2reg, SCCP, GVN, LICM, DCE, `IR_GLOBAL_GET`/`SET`, `-O0..-O3/-Os/-Oz`, strict CFG/dominance verifier |
| Native, Bare-Metal & WebAssembly Backends | **Pass** (preview ASM) | **Pass** (`x86_64-linux`, `x86_64-none-elf`, `aarch64`, `wasm32-wasi`, `wasm32`) | Production `x86_64-linux` ELF64/linker, `--freestanding --no-stdlib -T -e --stack-size`, `--emit-llvm`, `--target aarch64-linux-gnu` (`ET_EXEC`/`ET_REL`), WebAssembly 1.0 binary emitter + in-WASM runtime (`9/9` E2E tests) |
| AKSUM OS Bare-Metal Kernel & CLI (`os/`) | — | **Build + 4/4 Unit Tests Pass** | Higher-half `os/target/aksum-kernel.elf` (`0xffffffff80000000`, W^X, `.limine_requests`), `os/target/aksum-os.iso` (ECMA-119), `os/target/hello_ring3.elf`, `4/4` `/os/tests/*.ak` suites (`mm`, `arch_sched`, `drivers_fs`, `net_sys_gui`). Live QEMU/OVMF boot is host-blocked (`qemu-system-x86_64`, `ovmf`, `xorriso`, `limine` not installed). |
| DWARF-4, DAP & Workspace LSP | — | **Pass** | `.debug_*` sections, `aksum dap`, workspace-indexed LSP (`workspace/symbol`, cross-file def/ref/rename, `codeAction`) |
| Standard Library & Runtime | — | **Pass** | `std_tests.ak`, `std2_tests.ak`, `stdlib_stability.ak`, `concurrency_stress.ak`, `async_runtime_v23.ak`, `net_tls_v22.ak`, `ethiopic_typography_v22.ak` |
| Package Security (`aksum pkg`) | — | **Pass** | OpenSSL 3 Ed25519 `.key`/`.pub` signing, trust-required installs, `aksum.lock` v2 SHA-256 pinning, archive bomb/symlink guards |
| Self-Host, Benchmarks & Apps | — | **Pass** | Deterministic `Stage 2 == Stage 3` fixpoint, 4 multi-run benchmarks, 11 verified apps (`apps/01..11`), 5 demos (`demos/demo_a..e`), tarball + SPDX-2.3 SBOM |
| Test Suites & Toolchain Limits | **11/11 + E2E Pass** | **46/46 + 4/4 OS + 9/9 WASM Pass** | Verified via `make test`, `make test-san`, `aksum os test --dir os`, `tests/wasm_e2e.test.mjs`, `scripts/ci_verify.sh`, `npm run lint`, `npm test`. Host lacks `qemu-system-x86_64`, `ovmf`, `xorriso`, `limine`, `clang`, `llc`, `qemu-aarch64`, `wasmtime`, `wasmer`, `wabt`, `Xvfb`, and `gdb`. |
