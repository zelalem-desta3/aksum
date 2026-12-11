# AKSUM 2.0 Implementation Roadmap & Delivery Status

All 8 phases of the AKSUM 2.0 roadmap have been delivered and verified on `x86_64-linux`:

| Phase | Scope | Status | Verification |
| :--- | :--- | :--- | :--- |
| **Phase 1: Audit & Spec** | Audit 1.0 baseline, document architecture & roadmap | **Completed** | `AKSUM_20_AUDIT.md`, `AKSUM_20_ARCHITECTURE.md`, `AKSUM_20_TEST_BASELINE.md` |
| **Phase 2: Advanced Type System & Functions** | Sized ints (`i8..u64`, `usize`, `f32`), tuples, tagged unions, `Option`/`Result`, `match`, generics + monomorphization, traits/impls, closures, defaults, overloading, `const func`, `async`/`await` | **Completed** | `test_v2_types_casts_tuples_arrays`, `test_v2_enums_option_result_and_match`, `test_v2_generics_traits_defaults_overloading_const`, `test_v2_closures_and_fn_pointers`, `test_v2_async_await_and_stdlib2` |
| **Phase 3: Memory Safety & Low-Level** | Safe `&T`/`&mut T` move/borrow rules, `*T`/`*mut T` raw pointers, `unsafe {}` gating, `@packed`/`@repr(C)`, RAII `Drop`, `std/arena` | **Completed** | `test_v2_borrows_and_lifetimes`, `test_v2_unsafe_raw_ptrs_and_layouts`, `test_v2_moves_and_raii_drop` |
| **Phase 4: ELF `.o` Emitter, Native Linker & C FFI** | `ET_REL` `.o`, `.a` archives, independent linker (`linker.c`) for static/dynamic `ET_EXEC` & `.so` (`ET_DYN`), `extern "C"`, `@export`, `--emit-header` | **Completed** | `test_v2_obj_archive_and_linker`, `test_v2_shared_lib_and_c_ffi`, `apps/11_c_ffi` |
| **Phase 5: Optimizer & Register Allocation** | Linear-scan regalloc (`RBX`, `R12..R15`), TCO, small-fn inlining, LICM, loop unrolling (`-O3`), CSE, CFG simplification, `-Os`/`-Oz` | **Completed** | `test_v2_opt2_regalloc_tco_inline_licm_unroll`, `test_optimization_levels`, GCC parity benchmarks |
| **Phase 6: Freestanding, Concurrency & Stdlib 2.0** | `--freestanding` ELF64 (`_start`, no runtime), `RwLock`, `WaitGroup`, channels, thread pool, 23 `lib/std/*.ak` modules | **Completed** | `test_v2_freestanding_elf`, `tests/std_tests.ak` (56/56), `tests/std2_tests.ak` (55/55), `apps/10_freestanding` |
| **Phase 7: Tooling 2.0** | Workspaces, SHA-256 content-hash cache, semver + `aksum pkg publish/audit`, LSP (`documentSymbol`, `definition`, `hover`, `rename`), debugger (`watch`, `x/`, `set`, cond `b`), `aksum prof`, Stage 2 frontend (`tools/aksum_selfhost/`) | **Completed** | End-to-end LSP JSON-RPC, `ptrace` debugger/profiler, `pkg` lifecycle, and `tools/aksum_selfhost` verified |
| **Phase 8: Showcase Apps, Benchmarks & Release** | 11 apps (`apps/01..11`), GCC benchmark suite (`benchmarks/`), updated `scripts/build_dist.sh` installer & docs | **Completed** | All 11 apps, 4 benchmarks, ASan+UBSan, and `compile_applet`/`lint_applet` green |

## Future Horizon (Post-2.0)
- Native ELF backends for `aarch64-linux` and `riscv64-linux`.
- SSA form with explicit `Phi` nodes and full self-hosting codegen (`Stage 3`).
- `sizeof`/`alignof` compile-time operators and ternary conditional expression if added to spec.
