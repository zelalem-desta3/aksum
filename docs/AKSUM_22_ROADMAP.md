# AKSUM 2.2 Roadmap & Release Status

## Milestone Summary

| Track | Scope | Status in Repo | Verification Evidence |
|---|---|---|---|
| **Backend Interface & Profiles** | `backend.h`, `--profile debug\|release`, optimization mapping | Implemented | `test_v22_backend_llvm_and_arm64_enc` |
| **Typed LLVM IR Emitter** | `codegen_llvm.c`, `--emit-llvm` output | Implemented | `test_v22_backend_llvm_and_arm64_enc` (IR structure & types; `llc`/`clang` absent in sandbox) |
| **Experimental AArch64 Backend** | `arm64_enc.c`, `codegen_arm64.c`, `--emit-arm64-elf-experimental`, `--target aarch64-linux` rejection | Foundation Implemented | `readelf` header check in `test_v22_backend_llvm_and_arm64_enc`; runtime unverified (no QEMU/ARM64 host) |
| **Standard DWARF-4 & DAP** | `.debug_str`/`.debug_abbrev`/`.debug_info`/`.debug_line`, `aksum dap` | Implemented | `test_v22_dwarf_dap_and_workspace_lsp` (`ptrace` + DAP lifecycle) |
| **Workspace Multi-File LSP** | Workspace indexing, `workspace/symbol`, cross-file `definition`/`references`/`rename`, `codeAction` | Implemented | `test_v22_dwarf_dap_and_workspace_lsp` |
| **Ed25519 Package Security** | Asymmetric `.key`/`.pub`, trust-required installs, `aksum.lock` v2 SHA-256 pinning | Implemented | `test_v21_cache_and_pkg_hardening` & `test_v22_ed25519_pkg_security_and_lockfile` |
| **Production Networking & TLS** | IPv6, `O_NONBLOCK`, `poll` + pipe cancel-pair, `getaddrinfo`, OpenSSL 3 TLS 1.2/1.3 | Implemented | `tests/net_tls_v22.ak` (live IPv6 `[::1]` TLS handshake + wrong host & untrusted CA rejection) |
| **Ethiopic Typography & GUI** | UTF-8 codepoint cells, Ethiopic NFC, `libfreetype.so.6` + `libharfbuzz.so.0` shaping | Implemented | `tests/ethiopic_typography_v22.ak` (`NotoSansEthiopic-Regular.ttf` shaping) |
| **Self-Hosting Parity** | Stage 1 C vs Stage 2/3 AKSUM bootstrap fixpoint & documented feature delta | Verified Baseline | Stage 2 == Stage 3 fixpoint; `docs/SELF_HOSTING_PARITY.md` |

## Explicit Next Milestones (AKSUM 2.3+)

1. Verify emitted LLVM `.ll` files with `llvm-as` / `llc` / `clang` in a CI runner with LLVM installed and extend `codegen_llvm.c` for full float/closure/FFI runtime intrinsics.
2. Execute `--emit-arm64-elf-experimental` outputs under `qemu-aarch64` or native ARM64 Linux CI before lifting the `--target aarch64-linux` rejection gate.
3. Expand Stage 2 `tools/aksum_selfhost/` compiler IR optimizer, dynamic linking (`extern "C"` / `.so`), and package/LSP tooling toward full Stage 1 C11 feature parity.
4. Provide native Wayland/X11 GPU surface blitting connecting HarfBuzz+FreeType glyph rasters in `std/gui.ak` to interactive desktop windows.
