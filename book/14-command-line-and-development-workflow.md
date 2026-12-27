# Chapter 14 — Command-Line Workflow, Formatting, Linting, and Diagnostics

The command-line reference in this chapter is taken from print_usage and the command handlers in c-compiler/src/main.c. The compiler evolves, so the installed binary's own help and version output take precedence over a copied command list.

## 14.1 Start with the installed compiler

Run:

~~~sh
aksum version
aksum doctor
aksum target list
~~~

The version command prints the compiler version. Doctor inspects the compiler environment, runtime, standard library, PATH, permissions, and dependencies. Target list prints the targets and backend kinds advertised by the installed build.

If the compiler command is not found, repair PATH or use the full executable path before debugging AKSUM source code.

## 14.2 Create or initialize a project

The CLI supports project creation:

~~~sh
aksum new network-monitor --template cli
~~~

The usage text lists cli, lib, net, gui, sys, and shared templates. To initialize a manifest in an existing directory:

~~~sh
aksum init
~~~

The compiler's manifest entry resolver checks an explicitly configured entry first. Otherwise, it checks src/main.ኣክ, then src/main.ak, and falls back to src/main.ኣክ.

For a new project, use src/main.ኣክ as the canonical entry path and keep modules in a predictable src tree.

## 14.3 The four commands every beginner should distinguish

~~~sh
aksum check src/main.ኣክ
aksum build src/main.ኣክ -o app
./app
aksum run src/main.ኣክ
~~~

- check loads modules, tokenizes, parses, and runs semantic analysis. It does not lower the program to IR or generate an executable.
- build compiles the source through IR lowering, optimization, IR verification, backend code generation, and the selected output path.
- run builds into a temporary location and executes the result.
- Running the built file directly executes the already-produced artifact without invoking the compiler again.

A successful check is useful, but it is not the same as a successful build.

## 14.4 Formatting with fmt

The formatter parses the source, formats the AST, and either prints the formatted text or writes it back when asked to do so.

Preview formatting:

~~~sh
aksum fmt src/main.ኣክ
~~~

Write formatting changes in place:

~~~sh
aksum fmt src/main.ኣክ -w
~~~

Use version control before formatting a large codebase. Review the diff to ensure that the formatter did not expose a parser ambiguity or an unintended change in source layout.

Formatting is not semantic validation. Follow it with check and build.

## 14.5 Linting

The lint command walks source paths, tokenizes and parses each file, checks formatting against the formatter's output, and invokes frontend/semantic validation when parsing succeeds.

~~~sh
aksum lint src
aksum lint src --strict
~~~

The implementation prints counts of files checked, warnings, and errors. Strict mode treats formatting differences as errors. Lint walks directories while skipping common generated/cache directories such as .git, target, node_modules, build, dist, and .aksum.

A lint pass is a useful quality gate, but it does not execute application behavior. Keep runtime tests separate.

## 14.6 Inspect tokens and the AST

When the lexer is in doubt:

~~~sh
aksum build src/main.ኣክ --dump-tokens
~~~

When the parser grouping is in doubt:

~~~sh
aksum build src/main.ኣክ --dump-ast
~~~

The token dump prints line, column, token category, and lexeme. The AST dump prints the parsed program structure. These flags are diagnostics; the normal compilation pipeline continues after dumping unless an earlier stage reports an error.

## 14.7 Inspect targets

The target command lists supported target triples and backend kinds:

~~~sh
aksum target list
aksum target show x86_64-linux-gnu
aksum target info wasm32-wasi
~~~

The target information includes canonical and LLVM triples, data layout where available, pointer width, endianness, object format, debug format, freestanding defaults, and backend information.

A listed target is a compiler capability statement, not proof that every standard-library module is portable to that target. The current fs, net, process, time, and async modules include Linux-specific implementation details.

## 14.8 Select output and optimization

The usage text documents output selection for object files, ELF executables, assembly, LLVM IR, generic IR, shared libraries, and static archives.

Examples:

~~~sh
aksum build src/main.ኣክ -o app
aksum build src/main.ኣክ --emit=obj -o main.o
aksum build src/main.ኣክ --emit=asm -o main.s
aksum build src/main.ኣክ --emit=llvm -o main.ll
aksum build src/main.ኣክ --shared -o libapp.so
aksum build src/main.ኣክ --lib -o libapp.a
~~~

Optimization levels listed by the CLI are O0, O1, O2, O3, Os, and Oz. The default is O2. Debug profile selects O0 and release profile selects O2 according to the usage text.

~~~sh
aksum build src/main.ኣክ --debug -o app-debug
aksum build src/main.ኣክ --release -o app-release
aksum build src/main.ኣክ -O3 -o app-optimized
~~~

Measure real workloads before choosing an optimization level. A larger optimization number is not a universal performance guarantee.

## 14.9 Standard-library and module search paths

Use -I to add a module search directory and --std-dir to point to a standard-library directory:

~~~sh
aksum build src/main.ኣክ -I ./vendor
aksum build src/main.ኣክ --std-dir ./toolchain/lib/std
aksum build src/main.ኣክ --no-stdlib
~~~

The last form deliberately disables automatic standard-library resolution. It is useful for freestanding code or for diagnosing accidental standard-library dependencies.

## 14.10 Documentation generation

The CLI advertises a documentation command:

~~~sh
aksum doc
aksum doc src -o generated-docs
~~~

The command generates Markdown and HTML API documentation. The exact extraction rules, supported comment conventions, and output layout should be checked against the doc command implementation and the generated output for the installed version.

The mdBook publication workflow for this book is separate from the compiler's aksum doc command. One generates API documentation from a source project; the other builds this technical book.

## 14.11 Testing

The CLI advertises test discovery and execution:

~~~sh
aksum test
aksum test path/to/tests
~~~

The compiler's own C test suite is run from the repository with:

~~~sh
make -C c-compiler test
~~~

These are separate systems. The first is the AKSUM source-level test command; the second builds and runs the C compiler's own regression suite.

For the book, the dedicated script performs check, build, execution, and stdout comparison for each example. Do not replace those steps with a syntax-only test.

## 14.12 Debugging and profiling

The CLI usage advertises a native debugger, Debug Adapter Protocol server, and statistical profiler:

~~~sh
aksum debug ./app
aksum dap
aksum prof ./app
aksum prof src/main.ኣክ
~~~

The debugger is described as a native ptrace debugger, so host operating-system permissions and platform support matter. The profiler is described as collecting statistical program-counter and resource-usage information. Check the exact flags in the installed CLI help before scripting advanced debugger or profiler workflows.

## 14.13 Language Server Protocol

The compiler includes an LSP command:

~~~sh
aksum lsp
~~~

It starts a JSON-RPC 2.0 language server. Editor integration requires an LSP-capable editor and a correct command/working-directory configuration. The language server process communicates over standard input/output; do not mix diagnostic print statements into the protocol stream.

## 14.14 Package and installation commands

The CLI advertises package-management operations through pkg and aliases such as install, update, package, publish, add, and remove. It also has project-level package, install, and publish commands.

~~~sh
aksum pkg --help
aksum package
aksum install
aksum publish
~~~

Package operations can involve network access, signing, dependency resolution, or installation. Review the exact operation and target before running commands that modify a system or publish artifacts. Use --offline when the CLI supports and the workflow requires offline resolution.

## 14.15 Build flags for low-level targets

The usage text includes options for freestanding builds, custom entry symbols, linker scripts, stack size, target triples, and extra link libraries.

~~~sh
aksum build kernel.ኣክ --target x86_64-none-elf --freestanding --entry _start -T linker.ld -o kernel.elf
~~~

This is a command-shape illustration. A real kernel build also needs a valid linker script, target-specific startup/entry code, and the correct runtime assumptions. Never run a bare-metal artifact as if it were an ordinary hosted Linux executable.

## 14.16 A disciplined daily workflow

For a small feature, use this sequence:

1. Edit one source file.
2. Run fmt in preview mode and inspect the output.
3. Run fmt -w if the formatting is acceptable.
4. Run check on the entry file.
5. Run lint on the changed source tree.
6. Build with the intended target and optimization profile.
7. Run the program and check expected output.
8. Run relevant tests.
9. Inspect the diff.
10. Record the compiler version and commit for a release.

### Implementation files for this chapter

- c-compiler/src/main.c — usage, argument parsing, command dispatch, check, fmt, lint, build/run, and target inspection.
- c-compiler/src/formatter.c — AST formatting.
- c-compiler/src/manifest.c — project manifest behavior.
- c-compiler/src/debugger.c — native debugging support.
- c-compiler/src/profiler.c — profiling support.
- c-compiler/src/lsp.c — JSON-RPC language server.
- c-compiler/Makefile — compiler and test build targets.
