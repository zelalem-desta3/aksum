# አክሱም (AKSUM 2.0) — Native Systems Programming Language & Workbench

AKSUM is an independent Ge'ez-first and bilingual (Ge'ez / English) compiled systems programming language and ecosystem featuring:

1. **Standalone C11 Native Compiler, Linker & ABI (`c-compiler/`):**
   - Full UTF-8 + NFC Unicode + Ethiopic numeral frontend, generics monomorphization, traits/impls, lexical borrow/move & `unsafe` checking, RAII `Drop`, `async`/`await`, and `-O0`..`-O3`/`-Os`/`-Oz` optimization passes.
   - Built-in **x86-64 encoder** (`x86_64_enc.c`), **linear-scan register allocator** (`codegen_elf64.c`), **ELF64 writer** (`elf64.c`, `elf_obj.c`), and **independent native linker** (`linker.c`) emitting static/dynamic `ET_EXEC`, `ET_REL` `.o`, `.a` archives, `ET_DYN` `.so` shared libraries (`--emit-header`), and `--freestanding` binaries.
   - Pure Linux x86-64 syscall runtime (`rt_x86_64.c`) — zero external `gcc`, `as`, `ld`, or `libc` required for pure AKSUM programs, with seamless bidirectional `extern "C"` / `@export` C FFI when linking external `.o`/`.a`/`.so` libraries.
2. **23-Module Pure AKSUM Standard Library (`lib/std/`):**
   - Core: `core`, `str`, `collections`, `math`, `io`, `fs`, `time`, `sync` (including `RwLock`, `WaitGroup`, channels, thread pool), `crypto`, `json`, `csv`, `net`, `test`.
   - AKSUM 2.0: `arena`, `bytes`, `rand`, `log`, `compress`, `process`, `cli`, `http`, `db`, `gui`.
3. **Developer Toolchain (`aksum` CLI):**
   - `new`, `init`, `build` (workspaces + SHA-256 content-hash cache), `run`, `link`, `ar`, `test`, `clean`, `check`, `fmt`, `doc`, `debug` (`ptrace`), `prof`, `lsp` (JSON-RPC 2.0), `pkg` (`.akpkg` offline/local registry with semver + `aksum.lock`), and `doctor`.
4. **Stage 2 Self-Hosting Frontend, Benchmarks & Showcase Apps:**
   - Pure-AKSUM lexer/parser/evaluator (`tools/aksum_selfhost/`), GCC parity benchmarks (`benchmarks/`), 11 verified applications (`apps/01..11`), and preserved Vite/React Browser Workbench (`src-web/`).

## Quick Start (Native)

```sh
# Build the standalone native compiler & run tests
make -C c-compiler
make -C c-compiler test

# Verify standalone toolchain health
./c-compiler/build/aksum doctor

# Run the standard library test suites
./c-compiler/build/aksum run tests/std_tests.ak -- --hello
./c-compiler/build/aksum run tests/std2_tests.ak

# Run AKSUM vs GCC benchmarks
./benchmarks/run_benchmarks.sh
```

## Distributable Offline Installer

```sh
make -C c-compiler dist
./dist/AKSUM/install.sh --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
aksum doctor
```

## Documentation

- [AKSUM 2.0 Technical Audit](AKSUM_20_AUDIT.md)
- [AKSUM 2.0 Architecture](AKSUM_20_ARCHITECTURE.md)
- [AKSUM 2.0 Roadmap](AKSUM_20_ROADMAP.md)
- [AKSUM 2.0 Test Baseline](AKSUM_20_TEST_BASELINE.md)
- [Language Specification](docs/language-specification.md)
- [Standard Library](docs/STANDARD_LIBRARY.md)
- [CLI Reference](docs/CLI_REFERENCE.md)
- [Installation Guide](docs/INSTALLATION.md)
- [Native Debugger, Profiler & LSP](docs/DEBUGGER.md)
- [Known Limitations](docs/KNOWN_LIMITATIONS.md)
- [Test Results](TEST_RESULTS.md)
- [Changelog](docs/CHANGELOG.md)
