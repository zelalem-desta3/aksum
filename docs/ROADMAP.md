# AKSUM Native Roadmap

## Completed (1.0.0)
- Complete C11 frontend (UTF-8, NFC, Ethiopic numerals, bilingual Ge'ez/English lexer/parser/semantic analyzer)
- SSA-like IR, IR verifier, and multi-level optimizer (`-O0`..`-O3`, `-Os`)
- Direct x86-64 encoder + ELF64 static binary writer + Linux syscall runtime
- Multi-file module loader & 13-module standard library
- `aksum.toml` project manager, incremental cache, test runner, offline `.akpkg` package manager
- `aksum doc`, `ptrace`-based `aksum debug`, JSON-RPC 2.0 `aksum lsp`, distributable `install.sh`

## Future Milestones
- **v1.1:** Workspace cross-reference index in `aksum lsp` for rich go-to-definition and type hover
- **v1.2:** Generics / parametric polymorphism and DWARF v4 debug sections alongside `.aksum_dbg`
- **v2.0:** Direct `aarch64-linux` native backend (`arm64` ELF64 encoder + Linux syscall runtime)
