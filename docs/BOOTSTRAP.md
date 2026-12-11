# AKSUM 2.1 Self-Hosting Bootstrap Specification (`docs/BOOTSTRAP.md`)

## 1. Overview

The AKSUM 2.1 self-hosting compiler lives in `tools/aksum_selfhost/` and compiles AKSUM source programs directly into statically linked `x86_64-linux` ELF64 machine-code executables **without** delegating to the C11 `aksum` binary, `gcc`, `as`, or `ld`.

## 2. Module Architecture

| Module | File | Responsibility |
| :--- | :--- | :--- |
| Utilities & buffers | `tools/aksum_selfhost/src/common.ak` | `ByteBuf` growable byte emitter, alignment helpers, diagnostics, `sh_version()` |
| Lexer | `tools/aksum_selfhost/src/lexer.ak` | Full UTF-8 scanner for English & Ge'ez keywords, Ethiopic numerals (`፩`..`፼`), punctuation, strings, escapes |
| AST | `tools/aksum_selfhost/src/ast.ak` | Compact 96-byte node layout (`NK_*`) and accessors |
| Parser & Module Loader | `tools/aksum_selfhost/src/parser.ak` | Recursive-descent parser (`struct`, `enum`, `trait`, `impl`, `match`, closures, `defer`, `sizeof`/`alignof`) + recursive DFS import resolver with cycle detection |
| Semantic & Layout | `tools/aksum_selfhost/src/sema.ak` | `@repr(C)` / `@packed` size & alignment computation, field offset maps, enum tags, consts |
| x86-64 Encoder & Runtime | `tools/aksum_selfhost/src/x64_rt.ak` | Native x86-64 machine-code encoder, label/fixup patcher, and embedded Linux syscall runtime (`_start`, 64 KiB mmap arena/large allocator, futex threads, atomics, SSE2 float helpers) |
| Code Generator | `tools/aksum_selfhost/src/codegen.ak` | Direct stack-slot AST-to-x86-64 lowering (closures `{fn_ptr, env_ptr}` + named-fn wrappers, globals in `.bss`, `defer`/RAII `Drop` cleanups, loops, casts, intrinsics) |
| ELF64 Emitter | `tools/aksum_selfhost/src/elf64.ak` | `ET_EXEC` `EM_X86_64` ELF64 builder with strict `W^X` `PT_LOAD` segments (`.text`+`.rodata` `R E`, `.bss` `RW`) + `.symtab`/`.strtab`/`.shstrtab` |
| CLI Driver | `tools/aksum_selfhost/src/main.ak` | `build`, `check`, `run`, `version` commands (`-o`, `--std-dir`, `-I`, `--`) |

## 3. Reproducible 3-Stage Bootstrap Procedure

Run from the repository root after building the Stage 0 C11 compiler (`make -C c-compiler`):

```sh
# Stage 0 (C11 compiler) -> Stage 1
./c-compiler/build/aksum build tools/aksum_selfhost/src/main.ak -o /tmp/aksum_stage1

# Stage 1 -> Stage 2
/tmp/aksum_stage1 build tools/aksum_selfhost/src/main.ak -o /tmp/aksum_stage2

# Stage 2 -> Stage 3
/tmp/aksum_stage2 build tools/aksum_selfhost/src/main.ak -o /tmp/aksum_stage3

# Verify deterministic bit-for-bit fixpoint
sha256sum /tmp/aksum_stage1 /tmp/aksum_stage2 /tmp/aksum_stage3
```

### Verified Fixpoint Results (`x86_64-linux`)

- `stage2` and `stage3` produce **bit-for-bit identical** ELF64 binaries (`sha256(stage2) == sha256(stage3) = 729c66a85e5ec9221cdc9c92bb482e97390b4e45b8919d7167ca5568659d51f2`).
- Verified `stage3` outputs via `file` and `readelf -h -S -l`:
  - `ELF 64-bit LSB executable, x86-64, version 1 (SYSV), statically linked`
  - Strict `W^X` `LOAD` segments: `R E` (`.text`, `.rodata`) and `RW` (`.bss`).
- Verified `stage3` compiles and passes `tests/conformance_v21.ak` (`21/21` assertions) as well as representative showcase applications (`apps/01_task_cli`, `apps/02_file_util`, `apps/05_csv_proc`, `apps/06_concurrent`).
- Verified `tools/aksum_selfhost/tests/selfhost_test.ak` (`6/6` assertions via `aksum test`).

## 4. Supported Scope & Known Limitations

- **Supported**: Multi-module AKSUM programs, Ge'ez and English syntax, structs (`@repr(C)`, `@packed`), `impl` methods and `Drop`, `enum` + `match`, closures, `defer`, loops (`while`, `for..in`), integer/pointer/string/atomic/thread/SSE2-float intrinsics, static Linux `x86_64` ELF64 emission.
- **Limitations relative to the Stage 0 C11 compiler**:
  - Targets static `x86_64-linux` executables only (does not emit `.o` relocatable objects or dynamically link `libc` / `extern "C"` shared libraries).
  - Performs direct AST-to-machine-code lowering without the multi-pass SSA IR optimizer (`-O1..-O3`).
  - Floating-point expressions in non-intrinsic AST positions (`NK_FLOAT`) currently require the C11 compiler for full SSE2 arithmetic lowering; `__ak_sqrt`, `__ak_f_to_i`, `__ak_i_to_f`, and `__ak_f_to_str` are supported.
