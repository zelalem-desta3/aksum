# AKSUM Diagnostics Reference

Every compiler stage reports structured diagnostics (`DiagSeverity`, `DiagStage`, `line`, `column`, `message`) formatted as:

```text
<file>:<line>:<column>: <error|warning> [<stage>]: <message>
```

## Stages

- `source` — File I/O failures, unreadable paths, or files exceeding the 16 MiB source limit (`AKSUM_MAX_SOURCE_BYTES`).
- `utf8` — Invalid UTF-8 byte sequences, lone surrogates, overlong encodings, or `U+FFFD`.
- `lexer` — Unterminated strings/comments, invalid escape sequences, malformed numeric literals, unexpected characters.
- `parser` — Missing delimiters, malformed declarations/statements, or excessive expression nesting depth (`MAX_PARSE_DEPTH`).
- `semantic` — Undeclared identifiers/functions/structs/enums, immutable `ቋሚ` (`const`) reassignment, duplicate declarations, argument count/type mismatches, `break`/`continue` outside loops.
- `ir` — Internal IR structural verification failures caught before code generation.
- `codegen` — Assembly file creation/write errors.
- `toolchain` — Missing `as`/`gcc`/`libaksum_rt.a` or assembler/linker exit errors.
