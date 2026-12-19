# Building and Running AKSUM Projects

## Project Templates

`aksum new` supports six project templates using `.ኣክ` as the default entry extension:

```sh
aksum new my_app --template cli      # Default CLI app
aksum new my_lib --template lib      # Library + unit test
aksum new my_net --template net      # Async loopback server/client
aksum new my_gui --template gui      # Text/canvas UI demo
aksum new my_sys --template sys      # Freestanding syscall binary
aksum new my_ffi --template shared   # Shared library (.so) + C header
```

## Core Commands

| Command | Purpose |
| :--- | :--- |
| `aksum check` | Parse, import-resolve, and typecheck without emitting binaries |
| `aksum build` | Compile debug binary (`target/debug/<name>`) |
| `aksum build --release` | Compile `-O2` release binary (`target/release/<name>`) |
| `aksum run` | Build and execute project |
| `aksum test` | Compile and run `.ኣክ` / `.ak` tests under `tests/` |
| `aksum fmt -w` | Canonical code formatter |
| `aksum lint --strict` | Style and safety lint checks |
| `aksum clean` | Clear `target/` and `.aksum/cache` |

## Cross-Compilation & Backends

```sh
# Native Linux x86-64 (built-in static ELF64 linker & syscall runtime)
aksum build --target x86_64-linux-gnu --release

# Freestanding OS kernel / bare-metal ELF64
aksum build --target x86_64-none-elf --freestanding --no-stdlib

# Portable WebAssembly (WASI preview1)
aksum build --target wasm32-wasi src/main.ኣክ -o target/app.wasm

# Standalone zero-import WebAssembly library module
aksum build --target wasm32 src/lib.ኣክ -o target/lib.wasm

# Cross-emit AArch64 Linux ELF64 (inspect via readelf; execute on ARM64 Linux or qemu-aarch64)
aksum build --target aarch64-linux-gnu src/main.ኣክ -o target/app_arm64

# Emit LLVM IR (.ll)
aksum build --emit-llvm src/main.ኣክ -o target/app.ll
```
