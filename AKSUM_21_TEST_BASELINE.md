# AKSUM 2.1 — Independent Test Baseline (Phase 0)

All commands below were executed from a clean build state (`make -C c-compiler clean && make -C c-compiler all`) during Phase 0 inspection.

| Suite / Command | Passed | Failed | Notes & Verified Reality |
|-----------------|--------|--------|--------------------------|
| `make -C c-compiler all` | Clean build | 0 warnings | `-std=c11 -Wall -Wextra -Werror` |
| `make -C c-compiler test` | 26 / 26 | 0 | All 26 C compiler unit/E2E suites pass |
| `npm test` (TS Workbench & Conformance) | 11 / 11 | 0 | `257ms`; shared valid & invalid parity tests pass |
| `tests/std_tests.ak` (without args) | 3 / 4 init checks | Fail on #4 | `core_argv_flag` expects `--hello` passed as `argv[1]` |
| `tests/std_tests.ak` (`--hello` passed) | 56 / 56 | 0 | `All stdlib suites passed!` |
| `tests/std2_tests.ak` | 55 / 55 | 0 | `All AKSUM 2.0 stdlib suites passed!` |
| `apps/01_task_cli` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/02_file_util` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/03_http_api` build + test | 1 / 1 | 0 | Note: `aksum run` starts blocking server; `aksum test` completes cleanly |
| `apps/04_net_diag` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/05_csv_proc` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/06_concurrent` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/07_pkg_consumer` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/08_db_rest_api` build + test | 1 / 1 | 0 | Builds & runs unit test |
| `apps/09_gui_app` build + test | 1 / 1 | 0 | Builds & runs unit test (ANSI TUI verified; X11 headless skip) |
| `apps/10_freestanding` build + test | build=0, **test=FAIL** | **1** | **Broken test path**: `freestanding_test.ak` runs `./c-compiler/build/aksum` which fails when executed from `apps/10_freestanding/` (`rc=127`). Explicit root build (`aksum build --freestanding ...`) produces valid 8,904 B binary (`rc=0`). |
| `apps/11_c_ffi` build + test | 1 / 1 | 0 | Shared C ABI FFI build & test pass |
| `aksum debug <exe>` (`ptrace`) | Functional | Limited | Attaches, hits breakpoint, prints `regs`/`bt`; `b <func>` halts before prologue so `vars` reports `No active source frame` until stepping |
| `aksum prof <exe> --freq 200` | Functional | Flag order bug | Attributed 10/10 samples to `aksum_fn_work`; fails with exit 1 if `--freq` precedes `<exe>` |
| `aksum lsp` (`JSON-RPC 2.0`) | Functional | Cap=32 docs | `initialize`, `didOpen`, `publishDiagnostics`, `documentSymbol`, `shutdown`, `exit` succeed |
| `tools/aksum_selfhost` | Eval=42 | Placeholder | 210-line mini-expression evaluator; cannot compile AKSUM programs |
| `readelf -h -S -r -l -d` on emitted ELF | Valid headers | Missing shdrs | Valid `ET_REL`, `ET_EXEC`, `ET_DYN` with `W^X`; dynamic ELF omits explicit `.rela.dyn`/`.plt`/`.got` shdrs |
