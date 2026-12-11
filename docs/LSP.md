# AKSUM 2.1 Language Server Protocol (`aksum lsp`)

`c-compiler/src/lsp.c` implements a JSON-RPC 2.0 Language Server over `stdin`/`stdout` with standard `Content-Length` framing.

## Supported Capabilities
- **Lifecycle:** `initialize` (`serverInfo.version = "2.1.0"`), `shutdown`, `exit`.
- **Document Sync (`textDocumentSync: 1`):** `textDocument/didOpen`, `textDocument/didChange`, `textDocument/didClose` over an unbounded dynamically-resized open document table (`ak_realloc`).
- **Real-Time Diagnostics (`textDocument/publishDiagnostics`):** Runs `lexer_tokenize` -> `parser_parse` -> `semantic_analyze` on open/change and publishes 0-based line/column errors and warnings.
- **Navigation & Editing:**
  - `textDocument/completion` (Ge'ez & English keywords + document symbols)
  - `textDocument/hover` (markdown signatures/types for functions, params, locals, structs, enums, traits, methods)
  - `textDocument/definition`
  - `textDocument/references`
  - `textDocument/rename`
  - `textDocument/documentSymbol`
  - `textDocument/semanticTokens/full`
  - `textDocument/formatting` (`aksum_format_ast`)

## Framing & Parsing Hardening (v2.1)
- Enforces full `Content-Length` reads (`fread` loop) capped at `16 MiB` to handle pipe fragmentation safely.
- Uses depth-aware structural JSON parsing for top-level `"id"` and `"method"` fields so nested `"id"` strings inside source document `"text"` never corrupt notification responses or string `"id"` values.
