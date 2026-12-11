# AKSUM 2.1 — System Architecture Baseline (Phase 0)

## 1. End-to-End Compilation & Execution Pipeline

```
Source (.ak / .aksum / .አክ)
  │
  ▼
[source.c + utf8.c]       Load UTF-8, strip BOM, reject lone surrogates & NFD->NFC normalize
  │
  ▼
[lexer.c + token.c]       Ge'ez + English keywords, Ethiopic numerals, Unicode identifiers
  │
  ▼
[module.c]                Resolve "std/*" & relative/package imports, cycle detection
  │
  ▼
[parser.c + ast.c]        Recursive descent parser -> typed AST (structs, enums, traits, closures, match, async)
  │
  ▼
[semantic.c + symtab.c]   Type inference, borrow/move/Drop checks, trait/generic resolution, unsafe/C-ABI checks
  │
  ▼
[ir.c]                    Lower AST -> typed 3-address SSA-like CFG IR (IRModule / IRFunction / IRBasicBlock)
  │
  ▼
[ir_opt.c + ir_verify.c]  -O0..-O3/-Os/-Oz passes (inline, TCO, const fold, CFG, LICM, unroll, CSE, DCE)
  │
  ├───────────────────────┬──────────────────────────┐
  ▼                       ▼                          ▼
[codegen_x86_64.c]   [codegen_elf64.c + x86_64_enc.c]  [rt_x86_64.c]
AT&T asm (--emit-asm) Direct x86-64 machine bytes    Embedded syscall runtime obj
                          │                          │
                          ▼                          │
                     [elf_obj.c / elf64.c]           │
                     ET_REL (.o) / ar (.a)           │
                          │                          │
                          └──────────┬───────────────┘
                                     ▼
                                [linker.c]
                  Static ET_EXEC / Dynamic ET_EXEC / Shared ET_DYN (.so)
```

## 2. Repository Module Map

| Directory / File | Role | Status at 2.1 Baseline |
|------------------|------|------------------------|
| `c-compiler/src/{source,utf8,lexer,token,parser,ast}.c` | Compiler frontend | Functional (~6k LOC) |
| `c-compiler/src/{symtab,semantic,module}.c` | Type checker, borrow/move rules, module loader | Functional (~3.5k LOC) |
| `c-compiler/src/{ir,ir_verify,ir_opt}.c` | IR lowering, verifier, optimization passes | Verifier partial (~2.8k LOC) |
| `c-compiler/src/{x86_64_enc,codegen_elf64,codegen_x86_64,rt_x86_64}.c` | x86-64 machine code generator + embedded syscall runtime | Functional (~6k LOC) |
| `c-compiler/src/{elf64,elf_obj,linker}.c` | ELF64 exec/shared/relocatable emitter, parser, `ar`, linker | Needs security hardening (~2.1k LOC) |
| `c-compiler/src/{project,pkg,sha256,toolchain,docgen,debugger,lsp,fmt,diag,main}.c` | CLI, project build cache, `.akpkg`, debugger, profiler, LSP, docgen, fmt | Needs cache/pkg/tool hardening |
| `c-compiler/runtime/runtime.c` | C11 fallback runtime archive (`libaksum_rt.a`) | Functional |
| `lib/std/*.ak` | 23 standard library modules (`core`..`rand`) | Functional (~4.2k LOC) |
| `tools/aksum_selfhost/` | Self-hosting compiler workspace | **Placeholder evaluator (210 LOC)** |
| `apps/01..11/` | 11 native example applications + tests | 10 pass, `10_freestanding` test broken |
| `src-web/`, `server.ts`, `tests/*.test.ts` | Independent Web Workbench & TS test suite | Verified complete |
| `scripts/build_dist.sh` | Clean tarball & installer generator | Needs SBOM + 2.1 updates |

## 3. ELF64 Binary & Runtime Memory Layout

- **Static `ET_EXEC`**: Two `PT_LOAD` segments (`PF_R | PF_X` for `.text` / `.rodata` aligned at `0x401000`, `PF_R | PF_W` for `.data` / `.bss` page-aligned afterward). Entry `_start` in `rt_x86_64.c` saves `argc`/`argv`/`envp`, initializes runtime arena, invokes `aksum_entry` (user `main`), and calls `sys_exit_group` (syscall 231).
- **Dynamic `ET_EXEC` / `ET_DYN`**: Adds `PT_INTERP` (`/lib64/ld-linux-x86-64.so.2`), `PT_DYNAMIC` (`DT_NEEDED`, `DT_SYMTAB`, `DT_STRTAB`, `DT_HASH`, `DT_RELA`, `DT_PLTGOT`, `DT_JMPREL`), PLT stubs, and GOT slots.
- **Freestanding (`--freestanding`)**: Omits `rt_x86_64.c`, sets `e_entry` directly to user `_start`.
- **Debug Metadata (`.aksum_dbg`)**: Custom `AKDB` header followed by `line` mappings (`vaddr, line, col, fn_index`) and `var` frame offsets (`name_off, rbp_off, fn_index`) consumed by `aksum debug` and `aksum prof`.

## 4. Target Architecture for Phase 4 Self-Hosting

The 2.1 self-hosting compiler (`tools/aksum_selfhost/src/`) will run as a standalone multi-module AKSUM program compiled by the C11 `aksum` compiler (Stage 0 -> Stage 1), recompile itself into Stage 2, and recompile Stage 2 into Stage 3, proving deterministic binary equivalence (`sha256(stage2) == sha256(stage3)`) while directly generating native `x86_64-linux` ELF64 binaries without shelling out to `gcc` or `as`.
