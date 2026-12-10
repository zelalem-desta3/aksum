# Changelog

## [1.0.0] - 2026-12-09 (AKSUM Native 1.0)
- **Standalone Native Machine-Code Backend:** Built-in x86-64 instruction encoder (`x86_64_enc.c`), ELF64 static executable writer (`elf64.c`), and pure Linux syscall runtime (`rt_x86_64.c`) — zero external `gcc`/`as`/`ld` required to compile or run AKSUM programs.
- **Multi-File Modules & Optimizer:** Recursive `import` resolver (`module.c`) with circular-dependency detection and `-O0`/`-O1`/`-O2`/`-O3`/`-Os` optimization pipeline (`ir_opt.c`).
- **13-Module Pure AKSUM Standard Library (`lib/std/`):** `core`, `str`, `collections`, `math`, `io`, `fs`, `time`, `sync`, `crypto`, `json`, `csv`, `net`, `test` (54/54 verified test cases).
- **Project Build System (`aksum.toml`):** `new`, `init`, `build` (incremental `.aksum/cache`), `run`, `test`, `clean`.
- **Offline Package Manager (`aksum pkg`):** Native POSIX `ustar` `.akpkg` builder & safe extractor with SHA-256 verification and `aksum.lock`.
- **Developer Tools:** Offline Markdown/HTML doc generator (`aksum doc`), interactive `ptrace` debugger (`aksum debug`), and JSON-RPC 2.0 LSP server (`aksum lsp`).
- **Distributable Bundle & 7 Real Apps:** `dist/AKSUM/` + `dist/aksum-1.0.0-linux-x86_64.tar.gz` and 7 end-to-end verified apps under `apps/`.
- **Web Workbench Preserved:** Existing Vite/React IDE (`src-web/`) and 11/11 shared conformance tests remain passing.
