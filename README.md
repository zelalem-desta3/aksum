# አክሱም (AKSUM) — Native Systems Programming Language & Workbench

AKSUM is an independent Ge'ez-first and bilingual (Ge'ez / English) compiled programming language with:

1. **Standalone C11 Native Compiler (`c-compiler/`):**
   - Full UTF-8 + NFC Unicode + Ethiopic numeral frontend, recursive-descent parser, semantic & type analyzer, SSA-like IR with verification and `-O0`/`-O1`/`-O2`/`-O3`/`-Os` optimization passes.
   - Direct built-in **x86-64 machine-code encoder** (`x86_64_enc.c`) and **ELF64 static executable writer** (`elf64.c`) — zero external `gcc`, `as`, `ld`, or `libc` required at user compile or run time.
   - Pure Linux x86-64 syscall runtime (`rt_x86_64.c`) emitting `.text`, `.rodata`, `.data`, `.bss`, `.symtab`, `.strtab`, and `.aksum_dbg` (`AKDB`).
2. **13-Module Standard Library (`lib/std/`):** `core`, `str`, `collections`, `math`, `io`, `fs`, `time`, `sync`, `crypto`, `json`, `csv`, `net`, `test`.
3. **Developer Toolchain (`aksum` CLI):**
   - `new`, `init`, `build` (incremental `.aksum/cache`), `run`, `test`, `clean`, `check`, `fmt`, `doc`, `debug` (`ptrace`), `lsp` (JSON-RPC 2.0), `pkg` (`.akpkg` offline package manager with SHA-256 + `aksum.lock`), and `doctor`.
4. **Browser Web Workbench (`src-web/`):** Preserved Vite/React IDE + interpreter/conformance suite.

## Quick Start (Native)

```sh
# Build the standalone native compiler & run tests
make -C c-compiler
make -C c-compiler test

# Verify standalone toolchain health
./c-compiler/build/aksum doctor

# Run the standard library test suite (54 checks)
./c-compiler/build/aksum run tests/std_tests.ak -- --hello

# Create and run a project
./c-compiler/build/aksum new myapp
cd myapp
../c-compiler/build/aksum test
../c-compiler/build/aksum run
```

## Distributable Offline Installer

```sh
make -C c-compiler dist
./dist/AKSUM/install.sh --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
aksum doctor
```

## Documentation

- [Language Specification](docs/language-specification.md)
- [Compiler Architecture](docs/compiler-architecture.md)
- [Runtime Design](docs/runtime-design.md)
- [Standard Library](docs/STANDARD_LIBRARY.md)
- [Build System](docs/BUILD_SYSTEM.md)
- [Package Manager](docs/PACKAGE_MANAGER.md)
- [Installation Guide](docs/INSTALLATION.md)
- [CLI Reference](docs/CLI_REFERENCE.md)
- [Native Debugger & LSP](docs/DEBUGGER.md)
- [Security & Sandboxing](docs/SECURITY.md)
- [Known Limitations](docs/KNOWN_LIMITATIONS.md)
- [Test Results](TEST_RESULTS.md)
- [Changelog](docs/CHANGELOG.md)
- [Roadmap](docs/ROADMAP.md)
- [Contributing](docs/CONTRIBUTING.md)
