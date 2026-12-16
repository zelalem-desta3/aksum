# AKSUM 2.1 — System Architecture (Verified)

## 1. End-to-End Compilation & Execution Pipeline

```
Source (.ኣክ / .ak / .aks / .aksum / .አክ)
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
[ir.c]                    Lower AST -> typed 3-address CFG IR (IRModule / IRFunction / IRBasicBlock)
  │
  ▼
[ir_opt.c + ir_verify.c]  -O0..-O3/-Os/-Oz passes + pre/post pass structural & CFG verification
  │
  ├───────────────────────┬──────────────────────────┐
  ▼                       ▼                          ▼
[codegen_x86_64.c]   [codegen_elf64.c + x86_64_enc.c]  [rt_x86_64.c]
AT&T asm (--emit-asm) Direct x86-64 machine bytes    Embedded syscall runtime + mem debug
                          │                          │
                          ▼                          │
                     [elf_obj.c / elf64.c]           │
                     Hardened ET_REL (.o) / ar (.a)  │
                          │                          │
                          └──────────┬───────────────┘
                                     ▼
                                [linker.c]
                  Static ET_EXEC / Dynamic ET_EXEC / Shared ET_DYN (.so)
```

## 2. Repository Module Map

| Directory / File | Role | Status in 2.1 |
|------------------|------|---------------|
| `c-compiler/src/{source,utf8,lexer,token,parser,ast}.c` | Compiler frontend | Verified Complete |
| `c-compiler/src/{symtab,semantic,module}.c` | Type checker, borrow/move rules, module loader | Verified Complete |
| `c-compiler/src/{ir,ir_verify,ir_opt}.c` | IR lowering, hardened verifier, pass-guarded optimizer | Verified Complete |
| `c-compiler/src/{x86_64_enc,codegen_elf64,codegen_x86_64,rt_x86_64}.c` | x86-64 machine codegen, linear-scan regalloc, syscall runtime | Verified Complete |
| `c-compiler/src/{elf64,elf_obj,linker}.c` | Overflow/bounds-hardened ELF64 reader/writer, `ar`, linker | Verified Complete |
| `c-compiler/src/{project,pkg,sha256,toolchain,docgen,debugger,lsp,fmt,diag,main}.c` | CLI, `cache_v=2`, hardened `.akpkg`, HMAC signing, debugger, profiler, LSP | Verified Complete |
| `c-compiler/runtime/runtime.c` | C11 fallback runtime archive (`libaksum_rt.a`) | Verified Complete |
| `lib/std/*.ak` | 23 standard library modules (`core`..`rand`) | Verified Complete |
| `tools/aksum_selfhost/` | 9-module AKSUM self-hosting compiler (`Stage 2 == Stage 3`) | Verified Complete |
| `apps/01..11/` | 11 native showcase applications + unit tests | Verified Complete |
| `src-web/`, `server.ts`, `tests/*.test.ts` | Independent Web Workbench & TS conformance suite | Verified Complete |
| `scripts/{build_dist,ci_verify}.sh` | `aksum-2.1.0` tarball, SPDX SBOM, offline install & 8-gate CI | Verified Complete |
