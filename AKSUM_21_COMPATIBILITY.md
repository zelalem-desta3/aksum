# AKSUM 2.1 — Compatibility & ABI Baseline (Phase 0)

## 1. Backward Compatibility Scope (1.0 -> 2.0 -> 2.1)

| Surface | Status at 2.1 Baseline | Guarantees & Notes |
|---------|------------------------|--------------------|
| Dual Syntax (Ge'ez & English keywords) | Preserved | `ተግባር`/`func`, `ለውጥ`/`var`, `ቋሚ`/`const`, `ተመለስ`/`return`, `ከሆነ`/`if`, `ካልሆነ`/`else`, `በተጨማሪ`/`while`, `ለ`/`for`, `መዋቅር`/`struct`, `ዝርዝር`/`enum`, `ወደ`/`switch`, `ግጥም`/`match`, `አስመጣ`/`import` all compile identically. |
| Ethiopic Numerals & UTF-8 Identifiers | Preserved | Tested in `test_utf8_and_normalization` and `tests/aksum_compiler.test.ts` (Ge'ez identifiers & Ethiopic digits). |
| Source Extensions | Preserved | `.ak`, `.aksum`, `.አክ` all supported seamlessly by CLI. |
| AKSUM 1.0 Legacy Constructs | Preserved | Old `func main(): int` colon return syntax coexists with 2.0 `func main() -> int` arrow syntax; `int`/`str`/`float` aliases map consistently to `i64`/`string`/`f64`. |
| Web Workbench Parity | Preserved | All workbench examples and shared conformance cases produce identical stdout and exit codes on both the TypeScript VM/compiler and native C11 compiler (`npm test`: 11/11). |
| `aksum.toml` Manifest | Preserved | Existing `[package]`, `[build]`, `[test]`, `[dependencies]`, `[workspace]` fields remain valid; 2.1 adds optional `[build] freestanding = true` support while preserving defaults. |
| Standard Library 23 Modules | Preserved | Public signatures verified in `tests/std_tests.ak` and `tests/std2_tests.ak`. Deprecated APIs, if any in future, require explicit migration notes in `docs/MIGRATION_GUIDE.md`. |

## 2. Target Platform & ABI Support Matrix (Honest Status)

| Target Triple | Compiler Support | Runtime / Linker | Verification Evidence | Classification |
|---------------|------------------|------------------|-----------------------|----------------|
| `x86_64-linux` | Direct x86-64 encoder + ELF64 | Embedded syscall runtime (`rt_x86_64.c`) + `libc` dynamic option | Native build & execution (`readelf`, 26/26 C tests, 11 apps, 4 benchmarks) | **Verified complete** (hardening in 2.1) |
| `aarch64-linux` | Not implemented in `c-compiler/` | Not implemented | No native emitter; no QEMU installed in build container | **Missing** |
| `riscv64-linux` | Not implemented in `c-compiler/` | Not implemented | No native emitter; no QEMU installed in build container | **Missing** |

## 3. Binary & Archive Format Compatibility

- **ELF64 Relocatables (`.o`)**: Compatible with GNU `ld` / `readelf` (`ET_REL`, `EM_X86_64`, `R_X86_64_PC32`/`PLT32`/`64`).
- **Static Archives (`.a`)**: System V `!<arch>\n` format readable by `aksum link` and `ar t`.
- **Shared Objects (`.so`)**: `ET_DYN` with `PT_DYNAMIC`, `.dynsym`, `.dynstr`, `.hash`, `DT_SONAME`.
- **`.akpkg` Archive Format**: Versioned custom package binary (`AKPKG`); 2.1 adds backward-compatible detached `.aksig` signature metadata and JSON SBOM audit output.
