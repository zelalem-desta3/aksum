# AKSUM Native Debugger (`akdb`) & Language Server (`aksum lsp`)

## Interactive `ptrace` Native Debugger (`aksum debug`)

AKSUM ELF64 binaries embed `.symtab`, `.strtab`, and a compact `.aksum_dbg` (`AKDB`) section mapping machine instruction addresses to source line/column numbers and stack-frame variable offsets (`rbp - offset`).

Compile with `-O0` / `--debug` for exact source-line preservation, then debug:

```sh
aksum build prog.ak -O0 -o prog
aksum debug prog
```

Supported `(akdb)` commands:

- `b <line|func>` / `break <line|func>`: Insert software `INT3` (`0xCC`) breakpoint
- `c` / `continue`: Continue execution
- `s` / `step`, `n` / `next`: Step to next source line
- `si`: Single-step one x86-64 instruction
- `regs`: Inspect `RIP`, `RSP`, `RBP`, `RAX`, `RDI`, `RSI`, `RDX`, `RCX`
- `vars`: Inspect active function's stack-frame variables
- `bt`: Walk `[rbp]` frame chain and resolve symbols + source lines
- `info`: List ELF `.symtab` function symbols and address ranges
- `q` / `quit`: Terminate tracee and exit

## Language Server (`aksum lsp`)

`aksum lsp` runs a JSON-RPC 2.0 `Content-Length` server over stdin/stdout supporting:
- `initialize`, `shutdown`, `exit`
- `textDocument/didOpen`, `textDocument/didChange` -> publishes live `textDocument/publishDiagnostics` (lexer, parser, and semantic errors)
- `textDocument/completion` (Ge'ez & English keywords + builtins)
- `textDocument/hover`, `textDocument/definition`
- `textDocument/formatting` (canonical AST formatter)
