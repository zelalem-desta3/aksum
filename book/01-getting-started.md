# Part I — Getting Started with AKSUM

This part takes a new user from an installed compiler to a working AKSUM program. Commands and examples use the AKSUM 3.0.1 repository documentation as their baseline. Check `aksum help` or `aksum` on your installed release if a command differs.

## 1. What you are installing

The AKSUM installation is more than a syntax highlighter. The project documents a standalone C11 compiler and a command-line toolchain. Depending on the distribution, an installation can include:

- The `aksum` command-line compiler and project driver.
- The AKSUM standard library.
- Project templates and example programs.
- Formatter, checker, linter, test runner, and documentation generator.
- Debugging, profiling, language-server, and debug-adapter tools.
- Package-management and application-bundling commands.
- AKSUM OS build tools where included by the distribution.

The browser workbench is a separate development experience. It is not a requirement for compiling with the standalone command-line compiler.

## 2. Source files and the Ge'ez extension

Use **`.ኣክ`** for new AKSUM source files. For example:

```text
hello.ኣክ
src/main.ኣክ
tests/basic_test.ኣክ
```

Some compatibility paths accept older extensions such as `.ak`, `.aks`, `.aksum`, and `.አክ`. New projects and documentation should consistently use `.ኣክ`.

Save source as UTF-8. AKSUM's documented frontend validates UTF-8 and normalizes source text to Unicode NFC before tokenization. Use a terminal and editor with Ethiopic font support. On Windows, Windows Terminal and the fonts listed in the Windows installation guide are suitable starting points.

## 3. Install AKSUM

### Linux: build from source

The repository's installation guide documents a C11 compiler and Make as the source-build requirements:

```sh
make -C c-compiler
make -C c-compiler test
```

The resulting development compiler is:

```sh
./c-compiler/build/aksum version
./c-compiler/build/aksum doctor
```

To use it as `aksum` in your shell, either invoke that path or install a release distribution. The documented distribution workflow is:

```sh
bash scripts/build_dist.sh
./dist/AKSUM/install.sh --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
aksum doctor
```

The release archive includes checksums. Verify the downloaded or generated distribution using its supplied `SHA256SUMS` before installation.

### Windows

The project documents an x64 installer and portable ZIP. For the installer:

1. Obtain the installer and its SHA-256 checksum from the project's official release.
2. Verify the checksum in PowerShell.
3. Run the installer.
4. Keep the PATH and source-file association options enabled if desired.
5. Open a new terminal and verify the installation.

PowerShell verification:

```powershell
Get-FileHash .\AKSUM-Setup-x64.exe -Algorithm SHA256
Get-Content .\AKSUM-Setup-x64.exe.sha256
```

Then:

```powershell
aksum --version
aksum doctor
```

The repository's Windows installation guide documents the Windows CLI package. It also explicitly notes that native Win64 PE code generation is not implemented directly by the C compiler in that documented baseline. Do not interpret the availability of a Windows installer as proof that every compiler target emits native Windows executables.

### macOS

The repository's installation index lists macOS `.pkg` and `.dmg` distribution instructions. Follow the release-specific macOS guide and verify the installed compiler with:

```sh
aksum --version
aksum doctor
```

If a release does not publish a macOS binary, use the current source-build instructions only after confirming that the compiler and runtime support that host.

## 4. Verify the installation

Run:

```sh
aksum --version
aksum doctor
aksum target list
```

The version command identifies the compiler build. The doctor command checks the installation and environment. The target command is the place to inspect target information exposed by the installed release.

If `aksum` is not found, check that the installation's `bin` directory is on PATH. If the compiler cannot find the standard library, inspect the paths reported by `aksum doctor`; the repository documents `AKSUM_STD_DIR` and `--std-dir` as overrides.

## 5. Your first AKSUM program

Create a file named `hello.ኣክ`:

```aksum
import "std/io";

func main(): int {
    io_println("ሰላም ኣክሱም!");
    return 0;
}
```

Check it:

```sh
aksum check hello.ኣክ
```

Build it:

```sh
aksum build hello.ኣክ -o hello
```

Run the resulting executable on a compatible host:

```sh
./hello
```

Expected output:

```text
ሰላም ኣክሱም!
```

The program has four important pieces:

- `import "std/io";` makes the documented I/O module available.
- `func main(): int` declares the program entry function and its integer return type.
- `io_println(...)` writes a line to standard output.
- `return 0;` returns a successful process status.

A second example demonstrates a function and a UTF-8 string:

```aksum
import "std/io";

func greet(who: str): str {
    return "ሰላም " + who + "!";
}

func main(): int {
    io_println(greet("AKSUM"));
    return 0;
}
```

The repository's first-program guide uses this same function shape and string concatenation.

## 6. Use the project workflow

For an application project:

```sh
aksum new hello
cd hello
aksum run
aksum test
```

The documented default project contains a manifest, an entry source file under `src/`, a test file under `tests/`, and a README.

The default entry path is `src/main.ኣክ`. Keep source code, tests, and generated artifacts separate:

```text
hello/
├── aksum.toml
├── README.md
├── src/
│   └── main.ኣክ
├── tests/
│   └── basic_test.ኣክ
└── target/
```

The exact manifest fields are defined by the version of the project generator and the project's build-system specification. Generate a project with `aksum new` and inspect its manifest rather than inventing fields.

### Project templates

The repository's 3.0.1 README and build guide document these templates:

| Template | Intended use |
|---|---|
| `cli` | Command-line application |
| `lib` | Reusable library and tests |
| `net` | Networking application |
| `gui` | Text/canvas user interface |
| `sys` | Freestanding/system-oriented program |
| `shared` | Shared library and C header workflow |

Examples:

```sh
aksum new my_cli --template cli
aksum new my_library --template lib
aksum new my_network_app --template net
aksum new my_system_program --template sys
```

## 7. Check, build, run, test, and format

These commands represent the everyday development cycle:

```sh
aksum check src/main.ኣክ
aksum build
aksum run
aksum test
aksum fmt src/main.ኣክ
aksum fmt src/main.ኣክ -w
aksum clean
```

- **check** validates source without requiring the user to keep a generated executable.
- **build** compiles a file or project.
- **run** builds and executes a file or project.
- **test** discovers and executes test programs.
- **fmt** formats source; use `-w` to write the formatted result back to the file.
- **clean** removes generated build output and caches.

Use `aksum lint` for lint diagnostics. The exact strictness flags are release-dependent; consult `aksum lint --help` or the current CLI reference.

## 8. Inspect compiler stages

When a program does not compile, inspect the compiler's intermediate views rather than guessing:

```sh
aksum build hello.ኣክ --dump-tokens
aksum build hello.ኣክ --dump-ast
aksum build hello.ኣክ --emit-ir
aksum build hello.ኣክ --emit-asm
```

These options are documented by the compiler CLI. They help answer different questions:

- **Tokens:** Did the lexer recognize the Ge'ez or English spelling correctly?
- **AST:** Did the parser understand the declarations and expressions as intended?
- **IR:** Did semantic analysis and lowering produce the expected operations?
- **Assembly:** What low-level instructions were selected for the native backend?

The exact dump format is an implementation detail and may change between releases.

## 9. Common first-program problems

### The file is not found

Check the spelling and extension. Use `.ኣክ` and quote paths containing spaces.

### Ge'ez appears as boxes or question marks

Confirm that the file is UTF-8 and that the terminal/editor has an Ethiopic font. On Windows, the project guide recommends Windows Terminal and an Ethiopic-capable font.

### The standard library cannot be found

Run `aksum doctor`. Check the installed standard-library location and, if necessary, set `AKSUM_STD_DIR` or pass `--std-dir`.

### A target is rejected

A target listed in a roadmap or older specification is not necessarily enabled in the installed backend. Run `aksum target list` and read the current release's target documentation.

### A source program fails

First run `aksum check file.ኣክ`. Then inspect the token, AST, or IR output. Preserve the full diagnostic including file, line, and column when reporting a compiler defect.

## 10. Practice

1. Create `hello.ኣክ` and print a Ge'ez greeting.
2. Add a function named `greet` that accepts a `str` and returns a `str`.
3. Change the greeting to include the user's name.
4. Run `aksum check`, then build and execute the program.
5. Intentionally remove a closing brace. Record the compiler diagnostic.
6. Restore the brace and run the formatter.
7. Create a project with `aksum new` and compare its layout with the standalone file workflow.

**Checkpoint:** You should now be able to install and verify AKSUM, create a source file, compile it, run it, and start a project.
