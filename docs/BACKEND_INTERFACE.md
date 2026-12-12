# AKSUM 2.2 Backend Interface & Build Profiles (`backend.h`)

## Backend Abstraction (`c-compiler/include/backend.h`)

Compiler target dispatch and build configuration are defined centrally in `AksumBackendConfig`:

```c
typedef enum {
    AK_TARGET_X86_64_LINUX = 0,
    AK_TARGET_LLVM_IR,
    AK_TARGET_AARCH64_EXPERIMENTAL
} AksumTargetArch;

typedef enum {
    AK_PROFILE_DEBUG = 0,
    AK_PROFILE_RELEASE = 1
} AksumBuildProfile;

typedef struct {
    AksumTargetArch target;
    AksumBuildProfile profile;
    int opt_level;
    bool opt_size;
    bool emit_dwarf;
} AksumBackendConfig;
```

## Build Profiles (`--profile`)

- `--profile debug`: configures `opt_level = 0`, `opt_size = false`, and `emit_dwarf = true` so ELF64 outputs include `.aksum.dbg` and standard DWARF-4 debug sections (`.debug_str`, `.debug_abbrev`, `.debug_info`, `.debug_line`) for `aksum debug`, `aksum dap`, and `gdb`.
- `--profile release`: configures `opt_level = 2` (linear-scan register allocation, TCO, small-function inlining, LICM, CSE). Compatible with explicit `-O3` / `-Os` / `-Oz`.

## Typed LLVM IR Emitter (`--emit-llvm`)

`codegen_llvm_emit_string` and `codegen_llvm_emit_file` (`c-compiler/src/codegen_llvm.c`) emit textual LLVM IR targeting `x86_64-pc-linux-gnu` from a verified `IRModule`:

- Emits `@.str.<id>` private unnamed constant byte arrays for interned string literals.
- Declares external C runtime & FFI functions (`declare ...`) and AKSUM runtime helpers (`aksum_rt_alloc`, `aksum_rt_print_i64`, `aksum_rt_print_str`, `aksum_rt_str_concat`, etc.).
- Maps typed IR ops (`IR_ADD`, `IR_SUB`, `IR_MUL`, `IR_DIV`, `IR_MOD`, bitwise ops, comparisons, `IR_CMP`/`IR_BR`/`IR_JMP`, `IR_LOAD_VAR`/`IR_STORE_VAR`, `IR_CALL`, `IR_RET`, `IR_PRINT`, `IR_CAST`) into SSA register temporaries `%t<n>` with explicit basic-block labels.
- **Verification Scope:** Verified structurally by `test_v22_backend_llvm_and_arm64_enc` (`c-compiler/tests/test_compiler.c`). External `llvm-as` / `llc` compilation is not executed in this container because LLVM tools (`clang`, `llc`) are absent.
