# Workspace-Aware LSP & IDE Platform (`aksum lsp`)

## Language Server Capabilities (`c-compiler/src/lsp.c`)

`aksum lsp` communicates over `Content-Length`-framed JSON-RPC 2.0 on `stdin`/`stdout` and indexes `.ak`, `.aksum`, and `.አክ` workspace files automatically on `initialize`.

| Method | Behavior |
|---|---|
| `initialize` | Records `rootUri`/`rootPath`, scans workspace directories (skipping `target/`, `.aksum/`, `node_modules/`, `.git/`), indexes up to 512 workspace documents |
| `textDocument/didOpen`, `didChange`, `didClose` | Updates in-memory normalized UTF-8 document store and runs full lexer + parser + semantic + IR diagnostic checks |
| `textDocument/publishDiagnostics` | Emits compiler diagnostics with bilingual messages and accurate 0-based UTF-8 line/character ranges |
| `textDocument/completion` | Bilingual Ge'ez + English keywords, snippet completions (e.g. `for` loop), and declared symbols |
| `textDocument/hover` | Type/signature information for functions, structs, enums, traits, and locals |
| `textDocument/definition` | Cross-file symbol lookup across open + workspace-indexed documents |
| `textDocument/references` | Multi-file identifier occurrences across workspace documents (`includeDeclaration` honored) |
| `textDocument/rename` | Multi-file `WorkspaceEdit` (`changes` map keyed by document URI) renaming symbol across all indexed workspace files |
| `textDocument/documentSymbol` | Structured outline of functions, structs, enums, and traits per document |
| `workspace/symbol` | Substring search (`SymbolInformation[]` with container location) across all workspace documents |
| `textDocument/codeAction` | Context-aware quick fixes (e.g. inserting missing trailing `;` when diagnostic spans suggest semicolon omission) |
| `textDocument/semanticTokens/full` | Delta-encoded semantic token stream covering keywords, types, functions, numbers, strings, and comments |
| `textDocument/formatting` | Canonical formatter (`fmt.c`) returning whole-document `TextEdit` |

**Verification:** Workspace indexing, cross-file `definition`/`references`/`rename`, `workspace/symbol`, and `codeAction` quick-fix edits are verified in `test_v22_dwarf_dap_and_workspace_lsp`.
