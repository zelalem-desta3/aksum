# Part III — The AKSUM Compiler and Toolchain

This part explains how an AKSUM source file becomes a runnable program and how the surrounding tools fit together. It distinguishes documented architecture from guarantees that must be verified on a specific platform and release.

## 1. The standalone compiler

The repository identifies the native compiler as a standalone implementation written in portable C11. Its source is under `c-compiler/`, with public headers under `include/`, implementation files under `src/`, a runtime under `runtime/`, and compiler tests under `tests/`.

The compiler can be built without using the browser workbench:

```sh
make -C c-compiler
make -C c-compiler test
```

The resulting executable is `c-compiler/build/aksum`.

The project also contains a browser workbench and a self-hosting compiler effort. These are related parts of the ecosystem, but they are not the same thing as the authoritative C11 compiler implementation described by the native compiler README.

## 2. The compilation pipeline

A compiler transforms a source program through several representations. The AKSUM source and documentation describe a pipeline with these conceptual stages:

1. **Source loading:** Read the source file and retain source positions for diagnostics.
2. **UTF-8 validation and normalization:** Validate encoded text and normalize Unicode before tokenization.
3. **Lexical analysis:** Convert characters into tokens such as identifiers, keywords, literals, and punctuation.
4. **Parsing:** Recognize declarations and expressions and construct an abstract syntax tree (AST).
5. **Module loading:** Resolve imports and assemble the program's module graph.
6. **Semantic analysis:** Check names, types, declarations, and language rules.
7. **Intermediate representation:** Lower the checked program into the compiler's intermediate representation (IR).
8. **Optimization:** Apply enabled IR optimization passes according to the requested optimization level.
9. **Code generation:** Select a backend and emit the requested representation.
10. **Object/executable linking:** Produce the final output artifact using the relevant linker path.

This is a conceptual model. Specific stages may be combined, skipped, or implemented differently for a particular backend or output mode.

## 3. Inspecting the frontend

Use the compiler's diagnostic and dump options:

```sh
aksum check src/main.ኣክ
aksum build src/main.ኣክ --dump-tokens
aksum build src/main.ኣክ --dump-ast
aksum build src/main.ኣክ --emit-ir
aksum build src/main.ኣክ --emit-asm
```

### Tokens

The lexer identifies the smallest meaningful source units. For example, in:

```aksum
var total = 20 + 22;
```

the frontend must distinguish the mutable-binding keyword, identifier, assignment operator, integer literals, addition operator, and statement terminator.

### Abstract syntax tree

The parser groups tokens into language constructs. The AST represents meaning and grammatical structure rather than raw character positions alone.

### Semantic analysis

Semantic analysis verifies that names resolve and that operations are legal for the relevant types. A program can be grammatically valid but semantically invalid; for example, using an undeclared identifier or passing an incompatible argument.

### Intermediate representation

IR is a lower-level representation that makes control flow and operations explicit. It allows later compiler stages to reason about the program without repeatedly interpreting the original source syntax.

## 4. Optimization

The repository documents optimization levels `-O0`, `-O1`, `-O2`, `-O3`, `-Os`, and `-Oz`. It also documents debug and release profiles.

A typical workflow is:

```sh
# Debug-oriented build
aksum build --profile debug

# Release-oriented build
aksum build --profile release

# Explicit optimization level
aksum build -O2
```

Optimization can change generated machine code and make debugging less direct. Start with a debug profile when investigating correctness. Use release optimization for performance measurements, and benchmark representative workloads rather than assuming a higher level is always faster.

## 5. Native executable and object output

The repository describes an independent ELF64 writer and linker for its native x86-64 Linux path. The compiler documentation describes output forms including:

- Native executable.
- Relocatable object file (`.o`).
- Static archive (`.a`).
- Shared library (`.so`).
- Freestanding executable for system and bare-metal work.

Examples documented by the CLI include:

```sh
# Default executable
aksum build src/main.ኣክ -o app

# Relocatable object
aksum build src/main.ኣክ -c -o main.o

# Shared library
aksum build src/library.ኣክ --shared -o libexample.so

# Static library/archive workflow
aksum build src/library.ኣክ --lib -o libexample.a
```

The exact accepted option combinations and artifact contents must be verified against the installed compiler's CLI help and tests. Use `file` and platform binary-inspection tools such as `readelf` to inspect output rather than relying only on the filename extension.

## 6. The runtime and system calls

The main project README describes a Linux x86-64 syscall runtime for hosted executables. It states that pure AKSUM programs can run without requiring external libc for the documented path. The runtime is part of the compiler distribution and supplies process startup and runtime services.

This does not mean every AKSUM program is automatically portable to every operating system. Runtime behavior depends on the selected target and the APIs a program imports.

## 7. Linking and C interoperability

The project documents an independent linker and C interoperability through `extern "C"`, `@export`, and C-layout attributes such as `@repr(C)`. It also documents object and archive support.

A high-level library workflow is:

1. Declare the public interface.
2. Define the implementation.
3. Build an object or library artifact.
4. Link the required object files or libraries.
5. Inspect the resulting binary and test it from both sides of the interface.

Do not copy C struct declarations into AKSUM by visual resemblance alone. Confirm field sizes, alignment, calling convention, symbol names, ownership, and error behavior. Consult the repository's ABI and object-format specifications for the release being used.

## 8. Target architectures and platform honesty

The top-level 3.0.1 README and compiler CLI identify target names including:

- `x86_64-linux`
- `x86_64-pc-windows-gnu`
- `x86_64-none-elf`
- `aarch64-linux`
- `wasm32-wasi`
- `wasm32`

The CLI source also identifies `x86_64-aksum-os`.

**A target name is not, by itself, proof that every feature is production-ready on that target.** The repository contains older 2.1 documents that describe a narrower production backend and mark some other paths experimental or unsupported. The Windows installation guide also distinguishes the Windows-hosted CLI from native Win64 PE code generation.

For each release, the book must publish a tested target matrix that separates:

- Compiler can run on this host.
- Compiler accepts this target triple.
- Backend can emit an artifact.
- Artifact passes structural validation.
- Artifact runs on the target OS or emulator.
- Standard library and runtime are supported on the target.

Use `aksum target list`, the current CLI help, release tests, and the release notes to determine the actual state. Never infer target support from a marketing list alone.

## 9. WebAssembly

The repository documents `wasm32-wasi` and standalone `wasm32` output modes. The build guide gives examples:

```sh
aksum build --target wasm32-wasi src/main.ኣክ -o target/app.wasm
aksum build --target wasm32 src/lib.ኣክ -o target/lib.wasm
```

WASI modules and standalone WebAssembly modules have different runtime assumptions. A WASI program expects the relevant WASI host interface; a standalone module may have no imports and may expose functions for another program to call. Inspect the module imports and exports with a WebAssembly inspection tool and test it in the intended runtime.

## 10. Freestanding and bare-metal programs

A freestanding build does not use the normal hosted startup/runtime path. The repository documents options such as:

```sh
aksum build src/kernel.ኣክ \
  --target x86_64-none-elf \
  --freestanding \
  --no-stdlib \
  -o kernel.elf
```

The project also documents custom linker scripts, entry symbols, stack sizing, assembly source inputs, low-level memory and I/O operations, and an AKSUM OS workspace. These are advanced facilities. A freestanding ELF file is not automatically a bootable operating system: the boot protocol, linker layout, entry point, memory map, drivers, and emulator or hardware environment must all agree.

## 11. AKSUM OS

The top-level README describes AKSUM OS as a bare-metal x86-64 kernel project. Its documented components include boot protocol integration, serial and framebuffer output, CPU tables and interrupt handling, memory management, scheduling, device drivers, a VFS, networking, a syscall ABI, a user-mode loader, and a graphical shell.

The documented OS CLI workflow is:

```sh
aksum os check --dir os
aksum os build --dir os
aksum os image --dir os
aksum os test --dir os
aksum os info --dir os
```

Running a virtual machine requires external emulator and firmware components. The project README specifically identifies QEMU and OVMF as external requirements for the documented workflow. A successful kernel build or ISO creation is not the same as a successful boot test; record those outcomes separately.

## 12. Standard library

The repository describes a pure-AKSUM standard library with modules for core functionality, strings, collections, math, I/O, files, time, synchronization, cryptography, JSON, CSV, networking, testing, and other application needs.

The top-level README says 24 modules. An older standard-library reference says 23 modules. The exact module inventory must therefore be reconciled with the actual `lib/std/` directory and release test suite before publishing a numbered count.

Examples of documented APIs include:

| Area | Example APIs |
|---|---|
| I/O | `io_print`, `io_println`, `io_read_line` |
| Strings | `str_char_len`, `str_byte_len`, `str_split`, `str_join` |
| Math | `math_abs_i`, `math_gcd`, `math_sqrt` |
| Collections | `vec_new`, `vec_push`, `smap_new` |
| Files | `fs_read_text`, `fs_write_text`, `fs_copy` |
| JSON | `json_parse`, `json_stringify` |
| CSV | `csv_parse`, `csv_stringify` |
| Crypto | `sha256_hex` |
| Networking | `net_tcp_listen`, `net_tcp_connect` |
| HTTP | `http_router_new`, `http_route`, `http_serve` |
| Concurrency | `thread_spawn`, `thread_join`, `mutex_new` |
| Testing | `test_suite_begin`, `test_check`, `test_eq_i` |

Import the relevant module using `import "std/<module>";`. Consult the standard-library reference and shipped source for exact function signatures, ownership rules, and error conventions. This table is an index, not a substitute for API signatures.

## 13. Debugging, profiling, LSP, and generated documentation

The project README and CLI source document:

- `aksum debug` — interactive native debugger.
- `aksum dap` — Debug Adapter Protocol server.
- `aksum prof` — statistical profiler.
- `aksum lsp` — Language Server Protocol server.
- `aksum doc` — API documentation generation from documentation comments.

Examples:

```sh
aksum debug ./target/debug/my_app
aksum prof ./target/release/my_app
aksum doc src -o docs/api
aksum lsp
```

The debugger and profiler are platform-dependent. Use the tool only where the release and host support it. The documentation generator produces API documentation; it does not replace this language book.

## 14. Packages and application distribution

The repository documents an offline package manager with commands for package initialization, build, publishing, auditing, dependency graphs, key generation, signing, verification, trust, revocation, adding, removing, installing, updating, listing, and inspecting packages.

The package format is described as `.akpkg`, with signing and extraction defenses. The CLI also documents application bundling and installation/publishing workflows. Exact syntax should be obtained from:

```sh
aksum pkg
aksum package
aksum install
aksum publish
```

Do not install an untrusted package simply because it compiles. Review its source, dependency graph, signatures, permissions, and release provenance.

## 15. Self-hosting compiler

The repository documents a self-hosting compiler under `tools/aksum_selfhost/`. Its bootstrap description outlines a staged process:

- Stage 0: the C11 compiler builds the AKSUM self-hosting compiler.
- Stage 1: the resulting compiler builds the self-hosting compiler again.
- Stage 2 and Stage 3 are compared for deterministic output.

The repository's bootstrap document reports a Stage 2 / Stage 3 bit-for-bit parity result for its documented baseline. It also explicitly lists features that remain in the Stage 1 C11 compiler rather than the self-hosted subset. Therefore, self-hosting should be described as a verified subset and bootstrap property, not as proof that every compiler feature has been rewritten in AKSUM.

## 16. Compiler development and verification

For compiler contributors, the repository documents:

```sh
make -C c-compiler
make -C c-compiler test
make -C c-compiler test-san
bash scripts/ci_verify.sh
```

The project also documents browser-workbench checks such as `npm test`, `npm run lint`, and `npm run build`. Run the full release verification script for the current branch and record the actual output. Do not publish old test totals as current without rerunning them.

## 17. Compiler experiments

Use the following exercises to understand the compiler:

1. Compile a hello-world program and inspect its tokens.
2. Inspect its AST and identify the function declaration and call.
3. Emit IR and identify the return and output operations.
4. Emit assembly and identify the function prologue, call, and return.
5. Build a debug and release version and compare the artifacts.
6. Emit an object file and inspect its ELF sections.
7. Link two objects and inspect the final executable.
8. Compile a program that intentionally has an undefined name and inspect the semantic diagnostic.
9. Build a freestanding example only after understanding its entry-point and runtime requirements.
10. Compare a self-hosted compiler build with the documented bootstrap stages.

For each experiment, save the compiler version, exact command, exit status, output, and platform. That record makes the book reproducible.
