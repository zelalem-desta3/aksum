# AKSUM Native C11 Compiler (`c-compiler/`)

An independent, production-oriented native compiler for the **AKSUM** Ge'ez programming language written in portable C11 (`-std=c11 -Wall -Wextra -Werror`). It compiles `.ak` and `.አክ` source files directly into Linux x86-64 ELF executables without requiring the web workbench.

## Directory Layout

- `include/` — Public C module headers (`source.h`, `utf8.h`, `token.h`, `lexer.h`, `ast.h`, `parser.h`, `symtab.h`, `semantic.h`, `ir.h`, `codegen_x86_64.h`, `runtime.h`, `toolchain.h`, `diag.h`, `mem.h`)
- `src/` — Compiler frontend, middle-end, x86-64 backend, formatter, toolchain runner, and CLI (`main.c`)
- `runtime/` — Native C runtime (`runtime.c` -> `build/libaksum_rt.a`)
- `tests/` — Comprehensive C unit, negative, optimizer, fuzz/stress, runtime safety, and end-to-end ELF execution tests (`test_compiler.c`)

## Build & Test

```bash
cd c-compiler
make            # builds build/aksum and build/libaksum_rt.a
make test       # runs 10/10 C unit, fuzz, and native ELF execution tests
make test-san   # runs all tests with -fsanitize=address,undefined
```

## CLI Usage

```bash
./build/aksum doctor
./build/aksum version
./build/aksum check program.ak
./build/aksum fmt program.ak [-w]
./build/aksum build program.ak -o program [--emit-ir] [--emit-asm] [--dump-tokens] [--dump-ast] [--no-opt]
./build/aksum run program.ak [--no-opt]
```
