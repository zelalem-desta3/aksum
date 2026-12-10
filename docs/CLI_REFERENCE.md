# AKSUM CLI Reference

| Command | Description |
| :--- | :--- |
| `aksum new <name>` | Create a new project (`aksum.toml`, `src/main.ak`, `tests/basic_test.ak`, `README.md`) |
| `aksum init [dir]` | Initialize `aksum.toml` and `src/main.ak` in an existing directory |
| `aksum build [file.ak]` | Compile a standalone file or `aksum.toml` project to native ELF64 |
| `aksum run [file.ak] [-- args]` | Build (cached when in a project) and run native executable forwarding CLI args |
| `aksum test [path]` | Recursively discover `.ak` / `.aksum` / `.አክ` tests, compile & execute each |
| `aksum clean [dir]` | Remove `target/` and `.aksum/cache/` |
| `aksum check [file.ak]` | Run UTF-8, lexer, parser, semantic, IR lowering, and IR verification |
| `aksum fmt <file.ak> [-w]` | Format AKSUM source canonically to stdout or in-place (`-w`) |
| `aksum pkg <subcmd>` | Offline package manager (`init`, `build`, `add`, `remove`, `install`, `update`, `list`, `info`) |
| `aksum doc [path] [-o dir]` | Extract `///` doc comments into offline `API.md` + `index.html` |
| `aksum debug <exe> [-- args]` | Launch interactive `ptrace` native debugger |
| `aksum lsp` | Start JSON-RPC 2.0 Language Server on stdin/stdout |
| `aksum doctor` | Report standalone engine and environment readiness |
| `aksum version` | Print compiler version and target ABI |

## Common Flags

- `-o <path>`: Override output binary path
- `-O0` / `--debug`, `-O1`, `-O2` / `--release`, `-O3`, `-Os`: Optimization profile
- `-f` / `--force`: Bypass incremental build cache
- `--offline`: Enforce offline build/package mode
- `-I <dir>`, `--std-dir <dir>`: Add module or stdlib search directory
- `--emit-ir`, `--emit-asm`, `--dump-tokens`, `--dump-ast`: Inspect compiler stages
