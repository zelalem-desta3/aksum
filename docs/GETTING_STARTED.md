# Getting Started with AKSUM (3.0.1)

Welcome to **AKSUM**, a compiled systems and application language featuring native Ge'ez (`.ኣክ`) syntax and Unicode keywords alongside standard ASCII syntax, direct ELF64 executable generation, a built-in static Linux syscall runtime, WebAssembly (`wasm32-wasi` / `wasm32`) output, an integrated package manager, LSP server, and debugger.

## 1. Choose Your Platform Guide

- **Linux (Ubuntu / Debian / Fedora / Tarball)**: See [LINUX_INSTALLATION.md](LINUX_INSTALLATION.md)
- **Windows (x64 Installer / Portable ZIP)**: See [WINDOWS_INSTALLATION.md](WINDOWS_INSTALLATION.md)
- **macOS (Apple Silicon / Intel `.pkg` / `.dmg`)**: See [MACOS_INSTALLATION.md](MACOS_INSTALLATION.md)

## 2. First-Run Verification

After installing AKSUM, open a new terminal and verify:

```sh
aksum --version
aksum setup --add-path
aksum doctor
```

`aksum doctor` checks compiler permissions, `PATH`, standard library path resolution, runtime availability, system dependencies, and Ge'ez font availability—printing actionable repair commands if anything needs attention.

## 3. Create, Build, and Run Your First Project

```sh
aksum new hello
cd hello
aksum run
aksum test
```

See [FIRST_AKSUM_PROGRAM.md](FIRST_AKSUM_PROGRAM.md) and [BUILDING_AND_RUNNING.md](BUILDING_AND_RUNNING.md) to go further.
