# Debugging: DWARF-4 & Debug Adapter Protocol (DAP)

## Standard DWARF-4 Debug Sections (`c-compiler/src/elf64.c`)

When debug information is enabled (including `--profile debug` and default executable emission in `elf64.c`), AKSUM emits four standard non-allocatable DWARF-4 sections alongside `.aksum.dbg` and `.symtab`/`.strtab`:

| Section | Purpose | Details |
|---|---|---|
| `.debug_str` | Shared debug string pool | Null-terminated source filename, producer `"AKSUM 2.2 x86_64-linux"`, function names, local variable names |
| `.debug_abbrev` | DWARF-4 abbreviation table | `DW_TAG_compile_unit` (cu), `DW_TAG_subprogram` (`low_pc`, `high_pc`), `DW_TAG_variable` (`DW_OP_fbreg` SLEB128 offset from `RBP+16` / canonical CFA) |
| `.debug_info` | Compilation Unit DIE tree | Version 4 header (`pointer_size = 8`), `DW_LANG_C99` (`0x000c`), CU address bounds, subprograms, and local variable DIEs |
| `.debug_line` | DWARF-4 line number program | Standard opcode table (`DW_LNS_*` + `DW_LNE_set_address`, `DW_LNS_advance_line`, `DW_LNS_advance_pc`, `DW_LNS_copy`, `DW_LNE_end_sequence`) mapping `vaddr` to source line/column |

Section header count is 13 (`e_shstrndx = 12`) in debug builds.

## Debug Adapter Protocol (`aksum dap`, `c-compiler/src/dap.c`)

`aksum dap` implements the Microsoft Debug Adapter Protocol over `Content-Length`-framed JSON-RPC on `stdin`/`stdout`, driving native Linux `ptrace` execution on compiled `x86_64-linux` ELF64 binaries:

- **Lifecycle:** `initialize` (with `initialized` event), `launch` (forks `PTRACE_TRACEME` child and attaches), `configurationDone`, `disconnect` / `terminate`.
- **Execution Control:** `continue`, `next` (step over / `PTRACE_SINGLESTEP` loop to next source line), `stepIn`, `stepOut`, `pause`.
- **Breakpoints:** `setBreakpoints` patches `0xCC` (`INT3`) instructions at resolved `.aksum.dbg` line virtual addresses and restores original instruction bytes upon hit (`RIP - 1` rewind).
- **Inspection:** `threads`, `stackTrace`, `scopes` (`Locals`, `Registers`), and `variables` (reads `RBP`-relative local slots via `PTRACE_PEEKDATA` and x86-64 GPRs via `PTRACE_GETREGS`).
- **Verification:** End-to-end `initialize` -> `launch` -> `setBreakpoints` -> `configurationDone` -> `stopped` -> `stackTrace` -> `variables` -> `continue` -> `exited` lifecycle is verified in `test_v22_dwarf_dap_and_workspace_lsp`.
