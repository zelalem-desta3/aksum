# AKSUM Web Workbench vs. Native Compiler Compatibility

Both the browser/TypeScript implementation (`src-web/compiler/`) and the native C11 compiler (`c-compiler/`) implement the shared specification in `docs/language-specification.md`.

## Verified Parity (`tests/conformance.test.ts`)

- Lexing of all Ge'ez and English keywords, Ethiopic numerals (`፩`–`፼`), Ge'ez punctuation, NFC normalization, and invalid UTF-8 rejection.
- Semantics for functions, recursion, `struct` (`መዋቅር`), `enum` (`መረጃ`), dynamic arrays (`ድርድር`), `for`/`ለ`, `for..in`/`ለ..ውስጥ`, `while`/`እስከ`, `switch`/`ወደ`, and LIFO `defer`/`አስተናግድ`.
- Identical `stdout` formatting, Ge'ez numeral formatting (`ወደ_ግዕዝ_ቁጥር`), and process exit codes (modulo 8-bit POSIX exit status on Linux).

## Target & Environment Differences

- **Browser Workbench (`src-web/`):** Executes via a step-limited AST interpreter (`MAX_STEPS = 20000`) and generates preview assembly for `x86_64`, `arm64`, and `riscv64`. File I/O (`file_read`, `file_write`) and interactive `read_line` are native runtime features.
- **Native C11 Compiler (`c-compiler/`):** Compiles to real Linux x86-64 ELF binaries (System V AMD64 ABI) with native `read_line`/`file_read`/`file_write` and runtime trap diagnostics (division by zero, array/string bounds checks) instead of a step counter.
- **Integer Width:** Native compiled integers are 64-bit signed (`int64_t`), whereas the JS interpreter uses IEEE-754 numbers with 32-bit bitwise operations and `Math.trunc` division.
