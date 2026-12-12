# AKSUM 2.1 CLI Reference

| Command | Description |
| :--- | :--- |
| `aksum new <name>` | Create a new project (`aksum.toml`, `src/main.ak`, `tests/basic_test.ak`, `README.md`) |
| `aksum init [dir]` | Initialize `aksum.toml` and `src/main.ak` in an existing directory |
| `aksum build [files...] [options]` | Compile file(s), `.o`/`.a`/`.so`, or `aksum.toml` project / workspace |
| `aksum run [file.ak] [-- args]` | Build (`cache_v=2` SHA-256 cached in projects) and execute native executable |
| `aksum link <objs...> -o <out>` | Independent native ELF64 / shared library / static archive linker |
| `aksum ar [rcs] <out.a> <objs...>` | Create GNU/SysV static archive (`.a`) |
| `aksum test [path] [options]` | Recursively discover `.ak` / `.aksum` / `.አክ` tests, compile & execute each |
| `aksum clean [dir]` | Remove `target/` and `.aksum/cache/` (workspace-aware) |
| `aksum check <file.ak>` | Run UTF-8, lexer, parser, semantic/borrow/unsafe checks, IR lowering, and IR verification |
| `aksum fmt <file.ak> [-w]` | Format AKSUM source canonically to stdout or in-place (`-w`) |
| `aksum pkg <subcmd>` | Offline package manager (`init`, `build`, `publish`, `audit [--json]`, `graph`, `keygen`, `sign`, `verify`, `trust`, `revoke`, `add`, `remove`, `install`, `update`, `list`, `info`) |
| `aksum doc [path] [-o dir]` | Extract `///` doc comments into offline `API.md` + `index.html` |
| `aksum debug <exe> [-- args]` | Launch interactive `ptrace` native debugger (`akdb`) |
| `aksum dap` | Start Debug Adapter Protocol (DAP) JSON-RPC server over stdin/stdout |
| `aksum prof [--freq N] [--out f] <exe\|file.ak>` | Statistical PC + `rusage` native profiler |
| `aksum lsp` | Start workspace-aware JSON-RPC 2.0 Language Server on stdin/stdout |
| `aksum doctor` | Report standalone engine and environment readiness |
| `aksum version` | Print compiler version and target ABI |

## Common Flags

- `-o <path>`: Override output binary/object/library path
- `-c` / `--emit-obj`, `--shared`, `--lib`: Emit `.o` (`ET_REL`), `.so` (`ET_DYN`), or `.a` archive
- `--freestanding`, `--no-runtime`: Emit freestanding ELF64 binary without AKSUM OS runtime startup
- `--target <triple>`: Set/validate target triple (supported: `x86_64-linux`; unsupported triples error clearly)
- `--profile <debug|release>`: Select debug (`-O0` + DWARF-4) or release (`-O2`) build profile
- `--emit-llvm`: Emit typed textual LLVM IR (`.ll`) instead of native ELF64 binary
- `--emit-arm64-elf-experimental`: Emit experimental static AArch64 (`EM_AARCH64`) ELF64 binary
- `--allow-unsigned`: Allow installing unsigned/untrusted `.akpkg` archives during `aksum pkg add`/`install`
- `--soname <name>`, `--emit-header <file.h>`: Set `DT_SONAME` and generate C ABI header for `@export`/`@repr(C)` declarations
- `-l<lib>`, `-L<dir>`: Link external shared libraries dynamically (`PT_INTERP`/`DT_NEEDED`)
- `-O0` / `--debug`, `-O1`, `-O2` / `--release`, `-O3`, `-Os`, `-Oz`: Optimization profile
- `-f` / `--force`, `--offline`, `-j <n>`: Force rebuild, offline enforcement, parallel job hint
- `-I <dir>`, `--std-dir <dir>`: Add module or stdlib search directory
- `--emit-ir`, `--emit-asm`, `--dump-tokens`, `--dump-ast`: Inspect compiler stages
