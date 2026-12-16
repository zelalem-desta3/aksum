# AKSUM 2.1 — Compatibility & ABI Matrix

## 1. Backward Compatibility Scope (1.0 -> 2.0 -> 2.1)

| Surface | Status in 2.1 | Guarantees & Notes |
|---------|---------------|--------------------|
| Dual Syntax (Ge'ez & English keywords) | **Preserved** | `ተግባር`/`func`, `ለውጥ`/`var`, `ቋሚ`/`const`, `ተመለስ`/`return`, `ከሆነ`/`if`, `ሌላ`/`else`, `በተጨማሪ`/`while`, `ለ`/`for`, `መዋቅር`/`struct`, `ዝርዝር`/`enum`, `ወደ`/`switch`, `ግጥም`/`match`, `አስመጣ`/`import`. |
| Ethiopic Numerals & UTF-8 Identifiers | **Preserved** | Verified in `test_utf8_and_normalization`, `tests/conformance_v21.ak`, and `tests/aksum_compiler.test.ts`. |
| Source Extensions | **Preserved** | `.ኣክ` (primary native), `.ak`, `.aks`, `.aksum`, `.አክ` (legacy aliases). |
| AKSUM 1.0 Legacy Constructs | **Preserved** | `func main(): int` colon return syntax coexists with `func main() -> int`; `int`/`str`/`float` alias `i64`/`string`/`f64`. |
| Web Workbench Parity | **Preserved** | All workbench samples & shared conformance programs produce identical output on `src-web/` and native compiler (`npm test`: 11/11). |
| `aksum.toml` Manifest | **Preserved** | `2.1` adds `[build] freestanding = true` and `[build] target` validation while preserving 1.0/2.0 manifests. |
| Standard Library 23 Modules | **Preserved** | Public APIs verified in `std_tests.ak`, `std2_tests.ak`, and `stdlib_stability.ak`. |

## 2. Target Platform & ABI Support Matrix (Honest Status)

| Target Triple | Compiler Support | Runtime / Linker | Verification Evidence | Classification |
|---------------|------------------|------------------|-----------------------|----------------|
| `x86_64-linux` | Direct x86-64 encoder + ELF64 | Embedded syscall runtime (`rt_x86_64.c`) + `libc` dynamic | `make test` (`30/30`), `make test-san`, 3-stage bootstrap, 11 apps, 4 benchmarks | **Verified Complete** |
| `aarch64-linux` | CLI rejects `--target aarch64-linux` in 2.1; experimental encoder/design tracked in 2.2 | None executed in container | No QEMU / ARM64 hardware execution in container | **Not Supported in 2.1** |
| `riscv64-linux` | Rejected cleanly by CLI | None | Not implemented | **Missing** |

## 3. Binary & Archive Format Compatibility
- **ELF64 Relocatables (`.o`)**: `ET_REL`, `EM_X86_64`, `R_X86_64_PC32`/`PLT32`/`GOTPCREL`/`64`/`32`/`32S`.
- **Static Archives (`.a`)**: System V `!<arch>\n` with GNU `/` symbol index table.
- **Shared Objects (`.so`)**: `ET_DYN` with `PT_DYNAMIC`, `.dynsym`, `.dynstr`, `.hash`, `.rela.dyn`, `.plt`, `.got`, `DT_SONAME`.
- **`.akpkg` Archive Format**: POSIX `ustar` archive with strict traversal/symlink/size caps and detached `.sig` metadata.
