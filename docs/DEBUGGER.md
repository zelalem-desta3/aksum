# AKSUM Native Debugger (`akdb`), Profiler & Language Server (`aksum lsp`)

## Interactive `ptrace` Native Debugger (`aksum debug`)

AKSUM ELF64 binaries embed `.symtab`, `.strtab`, and `.aksum_dbg` (`AKDB`) mapping machine instruction addresses to source line/column numbers and stack-frame variable offsets (`rbp - offset`).

Compile with `-O0` / `--debug` so small helper functions are not inlined and exact source lines are preserved, then debug:

```sh
aksum build prog.ak -O0 -o prog
aksum debug prog
```

Supported `(akdb)` commands:

- `b <line|func> [if <var> <op> <val>]`: Insert software `INT3` (`0xCC`) breakpoint (optional condition)
- `watch <var|0xaddr>`: Watch variable or memory address for changes across stops
- `x/<n> <0xaddr|var|$rsp|$rbp|$rip>`: Hex + ASCII memory dump
- `set <var> = <val>`: Modify a local stack-frame variable
- `c` / `continue`, `s` / `step`, `n` / `next`, `si`: Execution control
- `regs`, `vars`, `bt`, `info`, `q` / `quit`: Inspect registers, locals, stack frames, symbols, or exit

## Statistical Profiler (`aksum prof`)

Sample instruction pointers via `ptrace` alongside `CLOCK_MONOTONIC` wall time and `getrusage` CPU/RSS counters:

```sh
aksum prof ./prog --freq 500
aksum prof prog.ak --out report.prof
```

## Language Server (`aksum lsp`)

`aksum lsp` runs a JSON-RPC 2.0 `Content-Length` server over stdin/stdout supporting:
- `initialize`, `shutdown`, `exit`
- `textDocument/didOpen`, `textDocument/didChange` -> `textDocument/publishDiagnostics` (UTF-8, lexer, parser, semantic errors)
- `textDocument/documentSymbol` (functions, structs, enums, traits)
- `textDocument/completion` (keywords, builtins, and semantically analyzed local/top-level symbols)
- `textDocument/hover`, `textDocument/definition`, `textDocument/rename`, `textDocument/formatting`
