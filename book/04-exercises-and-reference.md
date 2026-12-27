# Part IV — Exercises, Reference, and Maintenance

## 1. A repeatable testing method

A language manual is only useful when its examples work. Every example should be tested with the compiler release named by the book.

For each program, record:

- Source filename and contents.
- Compiler version from `aksum --version`.
- Host operating system and architecture.
- Exact compile/check/run/test commands.
- Expected standard output and exit status.
- Actual output and exit status.
- Whether the example passed on every platform claimed by the book.

Use a small test matrix. A program that compiles on Linux is not automatically verified on Windows, macOS, WebAssembly, or bare metal.

## 2. Starter programs

The following examples use constructs documented by the language and standard-library references. Compile each one before using it as a teaching example for a particular release.

### Example A — Arithmetic

```aksum
import "std/io";
import "std/str";

func main(): int {
    var a: i64 = 21;
    var b: i64 = 21;
    var total = a + b;

    io_println("The answer is " + int_to_str(total));
    return 0;
}
```

If the compiler does not make `int_to_str` available through the imported module, import the documented string module as well. The standard-library reference lists `int_to_str` under string conversion utilities.

### Example B — A function

```aksum
import "std/io";
import "std/str";

func square(value: i64) -> i64 {
    return value * value;
}

func main(): int {
    io_println(int_to_str(square(12)));
    return 0;
}
```

### Example C — A loop

```aksum
import "std/io";
import "std/str";

func main(): int {
    var counter: i64 = 1;

    while (counter <= 5) {
        io_println(int_to_str(counter));
        counter += 1;
    }

    return 0;
}
```

### Example D — A string operation

```aksum
import "std/io";
import "std/str";

func main(): int {
    var word = "ኣክሱም";
    io_println(word);
    io_println(int_to_str(str_char_len(word)));
    io_println(int_to_str(str_byte_len(word)));
    return 0;
}
```

This example teaches an important Unicode distinction: the number of Unicode characters and the number of UTF-8 bytes are not necessarily the same.

### Example E — A standard-library test

```aksum
import "std/test";

func main(): int {
    test_suite_begin("basic_math");
    test_eq_i("addition", 20 + 22, 42);
    test_eq_i("multiplication", 6 * 7, 42);
    test_check("comparison", 42 > 0);
    return 0;
}
```

Run it with `aksum test` from the project root or compile and run the test file directly as supported by the current compiler.

## 3. Practical project exercises

### Project 1 — Ge'ez number utility

Build a command-line program that accepts numeric input and prints a result. Include validation for empty input, invalid characters, and boundary values. Do not assume that an Ethiopic numeral parser exists unless it is present in the standard library or implemented in the project.

### Project 2 — File report generator

Use the file and string modules to read a text file, count lines, and write a report. Test missing files, empty files, and files containing UTF-8 Ge'ez text. Release every owned handle according to the API's ownership rules.

### Project 3 — JSON configuration reader

Use `std/json` to parse a configuration document. Validate required keys and value types. Test malformed JSON, missing fields, unexpected types, and valid configuration.

### Project 4 — CSV processor

Use `std/csv` to parse a CSV document, inspect rows and cells, and serialize a result. Include quoted fields, embedded commas, empty cells, and line endings in tests.

### Project 5 — HTTP service

Use the documented HTTP router and networking modules. Start with a deterministic raw-request dispatch test before opening a listening socket. Test normal routes, missing routes, malformed requests, and error responses.

### Project 6 — Concurrent worker pool

Use the synchronization APIs only after understanding thread lifetime, shared state, atomics, mutexes, channels, and cleanup. Test data races through carefully designed invariants and run the project's sanitizer and stress suites.

### Project 7 — A system-level program

Study the freestanding build path, ELF entry point, linker script, and target ABI. Begin with a minimal serial or console output program in a controlled emulator. Do not test experimental low-level code on a production machine.

## 4. Negative tests and compiler diagnostics

A complete compiler test suite includes programs that must fail. Examples of useful negative cases:

- Invalid UTF-8 input.
- Unterminated string or comment.
- Unknown identifier.
- Duplicate declaration.
- Wrong number of function arguments.
- Incompatible types.
- Invalid return type.
- Invalid reference or borrow use.
- Unsafe operation outside an allowed context.
- Import cycle.
- Unsupported target.
- Malformed or truncated object file.

For each negative test, assert that compilation fails and that the diagnostic points to the relevant source location. Avoid depending on the exact wording unless the diagnostic text is part of a stable compatibility contract.

## 5. Command reference

The top-level README and compiler source document a broad CLI. This table is an orientation guide; use the installed compiler's help output for exact subcommands and flags.

| Command | Purpose |
|---|---|
| `aksum new` | Create a project from a template |
| `aksum init` | Initialize a project in an existing directory |
| `aksum build` | Compile a file or project |
| `aksum run` | Build and execute a program |
| `aksum check` | Check source without normal executable output |
| `aksum test` | Discover and run tests |
| `aksum fmt` | Format source code |
| `aksum lint` | Run lint diagnostics |
| `aksum clean` | Remove generated outputs and caches |
| `aksum link` | Link object files and libraries |
| `aksum ar` | Create an archive |
| `aksum target` | Inspect target information |
| `aksum doc` | Generate API documentation |
| `aksum debug` | Start the native debugger |
| `aksum dap` | Start the debug adapter |
| `aksum prof` | Profile a program |
| `aksum lsp` | Start the language server |
| `aksum pkg` | Use package-management commands |
| `aksum os` | Build, test, and inspect AKSUM OS |
| `aksum doctor` | Diagnose installation and environment |
| `aksum version` | Print compiler version |

Common build options documented by the compiler include:

- `-o <path>` — choose output path.
- `-c` or `--emit-obj` — request object output.
- `--shared` — request shared-library output.
- `--lib` — request static archive output.
- `--freestanding` — omit normal hosted runtime startup.
- `--no-stdlib` — disable automatic standard-library resolution.
- `--target <triple>` — choose a target.
- `--entry <symbol>` or `-e <symbol>` — select entry symbol.
- `-T <file>` or `--linker-script <file>` — use a linker script.
- `--stack-size <bytes>` — configure stack size where supported.
- `-O0`, `-O1`, `-O2`, `-O3`, `-Os`, `-Oz` — optimization levels.
- `--emit-ir`, `--emit-asm`, `--dump-tokens`, `--dump-ast` — inspect compiler stages.
- `--std-dir <path>` and `-I <path>` — add module or standard-library search paths.

## 6. Troubleshooting checklist

When a program fails:

1. Confirm the compiler version.
2. Confirm the source extension and UTF-8 encoding.
3. Run `aksum doctor`.
4. Run `aksum check file.ኣክ`.
5. Check imports and standard-library paths.
6. Inspect tokens and AST if parsing appears wrong.
7. Inspect IR if type checking succeeds but lowering fails.
8. Reduce the program to the smallest reproducible case.
9. Record the exact command, full diagnostic, platform, and expected behavior.
10. Run the relevant regression test after a fix.

When a generated executable fails:

1. Confirm the target triple and host architecture.
2. Inspect the output file format.
3. Check whether the executable bit and permissions are correct.
4. Confirm runtime and dynamic-library requirements.
5. For a freestanding binary, verify the entry point, linker script, memory map, and boot protocol.
6. Do not confuse successful compilation with successful execution.

## 7. How to report a compiler bug

A useful bug report contains:

- AKSUM version and source commit.
- Host OS and CPU architecture.
- Target triple.
- Minimal source file.
- Exact compiler command.
- Complete diagnostic or crash output.
- Expected behavior.
- Actual behavior.
- Whether the issue reproduces on the current release.
- Whether the relevant compiler tests pass before and after the change.

Do not include passwords, private keys, access tokens, or confidential source code in public reports.

## 8. Maintaining this book with every release

This book is intended to remain permanently available in the AKSUM repository and to evolve with the compiler. Every release must update the book as part of the release process, not as an occasional cleanup task.

### Release documentation checklist

- [ ] Update the book's compiler version and edition.
- [ ] Review the actual CLI help and source for added, changed, and removed commands.
- [ ] Review the lexer/parser and conformance tests for syntax changes.
- [ ] Review the type checker and type-system implementation for type and ownership changes.
- [ ] Review the standard-library source and tests for module/API changes.
- [ ] Review target resolution and backend tests; publish only verified target claims.
- [ ] Review runtime, ABI, linker, and object-format changes.
- [ ] Review installation instructions and actual release artifact names.
- [ ] Add examples for new features and migration examples for breaking changes.
- [ ] Compile and run all book examples using the release candidate.
- [ ] Run compiler tests and sanitizer tests.
- [ ] Run the complete CI verification workflow.
- [ ] Update known limitations and security notes.
- [ ] Tag the documentation revision with the same release version as the compiler.

### Suggested release workflow

```sh
# Build and test the native compiler
make -C c-compiler
make -C c-compiler test
make -C c-compiler test-san

# Run the repository's unified verification
bash scripts/ci_verify.sh

# Inspect the CLI from the release candidate
aksum version
aksum doctor
aksum target list

# Build the distributable release
bash scripts/build_dist.sh
```

Run the commands from the correct repository revision and retain the actual logs. The list above is a release workflow guide; it does not claim that these commands have been executed as part of editing this book.

### Permanent online publication

The canonical online copy should live in this repository under `book/`. Git history preserves the changes, and each tagged AKSUM release can point to the matching book edition.

Recommended public entry points:

- Book landing page: `book/README.md`
- Getting started: `book/01-getting-started.md`
- Language guide: `book/02-language-guide.md`
- Compiler internals: `book/03-compiler-and-toolchain.md`
- Exercises and reference: `book/04-exercises-and-reference.md`

A future documentation website can render these Markdown files directly. The website should build from the same version-controlled source rather than becoming a separate, manually maintained copy.

## 9. Further reading in the repository

- `README.md` — project overview and current release summary.
- `c-compiler/README.md` — native C11 compiler layout and build instructions.
- `docs/LANGUAGE_SPEC.md` — language syntax and lexical specification.
- `docs/TYPE_SYSTEM.md` — types, composites, generics, references, and pointers.
- `docs/CLI_REFERENCE.md` — existing CLI reference; verify its version against the compiler.
- `docs/STANDARD_LIBRARY.md` — standard-library module overview.
- `docs/ABI_SPECIFICATION.md` — ABI and data layout.
- `docs/OBJECT_FORMAT.md` — ELF object and archive formats.
- `docs/BOOTSTRAP.md` — self-hosting compiler design and bootstrap.
- `docs/KNOWN_LIMITATIONS.md` — known implementation boundaries; check for release freshness.
- `docs/INSTALLATION.md` — installation index.
- `docs/RELEASE_PROCESS.md` — release verification process.

---

**End of the first book edition.** The book is a living technical manual. Update it when implementation behavior changes, and keep examples tied to tested compiler releases.
