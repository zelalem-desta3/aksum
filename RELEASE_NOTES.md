# AKSUM 3.0.1 Release Notes

## Overview

AKSUM 3.0.1 is a production-readiness and release-engineering milestone focused on version alignment, I/O and network boundary hardening, Studio API security, reproducible packaging, expanded automated verification, and honest toolchain/target qualification.

## Highlights

- **Consistent Release Versioning (`3.0.1`)**: Aligned CLI (`aksum version`), LSP (`serverInfo`), Package Manager (`aksum-pkg/3.0.1`), Project Build Cache, LLVM IR producer metadata, Studio API (`/api/health`), Package Registry (`/health`), Self-Hosting Compiler (`sh_version()`), and VS Code extension (`editors/vscode/package.json`).
- **Compiler & Runtime Hardening**:
  - Enforced `fstat`/`S_ISREG` checks and explicit size upper bounds across `aksum_rt_file_read`, `elf_obj_read_rel_file`, `read_file_bytes`, `link_with_script`, `dap_load_elf`, `lsp_read_file_text`, `pkg` `read_whole_file`, and the standalone x86-64 runtime `file_read`.
  - Bounded frame-pointer backtrace delta walks in `aksum_rt_print_backtrace`.
  - Honored `TMPDIR` (falling back to `/tmp`) in `toolchain_make_temp_dir`.
- **Standard Library Security (`std/net`)**:
  - Clamped HTTP status codes (`100..599`) and sanitized CR/LF/control bytes in `http_response` header fields to block HTTP response splitting.
  - Added control-character rejection in `http_parse_request` request lines/targets and a 64 MiB upper cap in `net_recv` / `net_tls_recv`.
- **Studio & Package Registry Security**:
  - Enforced cross-origin / `Sec-Fetch-Site: cross-site` rejection on Studio mutating API routes, optional timing-safe `AKSUM_STUDIO_TOKEN` bearer auth (`.env.example`), security response headers, concurrency bounding, strict `/api/terminal` flag allowlisting, and broken-symlink confinement checks.
  - Hardened `tools/pkg_registry/server.ts` with prototype-key rejection, `lstatSync` directory checks, and strict base64 payload validation.
- **Reproducible Build & Release Infrastructure**:
  - Added `-ffile-prefix-map`, deterministic `ar rcsD`, `make repro-check`, deterministic tarball generation (`SOURCE_DATE_EPOCH`, `--sort=name`, `--numeric-owner`, `gzip -n`), `BUILD_METADATA.json`, `SUPPORTED_TARGETS.json`, updated 24-module SBOM metadata, GitHub Actions CI/release workflows, and offline clean-environment install/uninstall checks.

## Target & External Toolchain Qualification Scope

- **Tier 1 (Built + Executed in CI)**: `x86_64-linux-gnu` native ELF64 compiler/linker, `wasm32-wasi` (executed under Node WASI preview1), `wasm32` (validated & invoked via WebAssembly JS runtime).
- **Tier 2 / Cross-Emit Only (Not Executed Here)**: `aarch64-linux-gnu` ELF64/ET_REL output inspected with `readelf` (`qemu-aarch64` unavailable on host), and `--backend llvm` `.ll` IR text output (`clang`/`llc`/`lli` unavailable on host).
- **GUI Display**: `lib/std/gui` builds cleanly against X11 headers, while live window opening skips cleanly when `$DISPLAY` is unset in headless environments.
