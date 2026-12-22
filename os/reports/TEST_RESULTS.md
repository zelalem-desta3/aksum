# AKSUM OS & Compiler — Executed Test Results

**Execution Date:** 2026-12-17  
**Host:** Linux x86-64 container (`/app/applet`)

---

## 1. Compiler & Core Ecosystem Tests (Executed & Passing)

| Command | Scope | Result |
|---|---|---|
| `make -C c-compiler clean && make -C c-compiler test` | Full C11 compiler suite (lexer, parser, semantic, IR, optimizer, x86-64/AArch64/LLVM/WASM backends, linker, DAP, LSP, pkg security, Ge'ez syntax, bare-metal OS CLI) | **PASS — 46/46 suites** |
| `make -C c-compiler test-san` | Full suite compiled with `-fsanitize=address,undefined` | **PASS — 0 ASan/UBSan errors or leaks** |
| `make -C c-compiler repro-check` | Deterministic build reproducibility (`aksum` & `rt_lib` SHA-256) | **PASS — `02eb2032...` / `470562a6...` bit-exact** |
| `bash tests/test_tooling_v2.sh` | Doctor, LSP JSON-RPC 2.0, workspace build/test, pkg Ed25519 audit, profiler, ptrace debugger, docgen, `aksum_selfhost` Stage 2 driver | **PASS — All 13 tooling checks passed** |
| `./c-compiler/build/aksum test` (in `tools/aksum_selfhost`) | Self-hosting compiler unit tests (`selfhost_compiler_v21`) | **PASS — 1/1 suite (6 assertions)** |
| `npm run lint && npm test` | Web IDE TypeScript check + Web/Native conformance + Unicode security + HTTP package registry E2E | **PASS — `tsc --noEmit` clean, 12/12 + 1/1 tests passed** |

---

## 2. Kernel Build, ISO & OS Unit Test Suites (Executed & Passing)

| Command | Scope | Verified Output |
|---|---|---|
| `./c-compiler/build/aksum os check --dir os` | Freestanding `x86_64-none-elf` semantic & module check (`src/main.ak`) | **PASS** (`freestanding=true, no_stdlib=true`) |
| `./c-compiler/build/aksum os build --dir os --force` | Assembles `boot.s`, `isr.s`, `ctx.s` via `as --64` and links `target/aksum-kernel.elf` | **PASS** (`231448` bytes, `entry=0xffffffff80000000`, `phdrs=3`, `shdrs=9`, `limine=yes`) |
| `./c-compiler/build/aksum os iso --dir os` | Generates ECMA-119 ISO-9660 image (`target/aksum-os.iso`) | **PASS** (`286720` bytes, valid ECMA-119 PVD + `/boot/aksum-kernel.elf` + `/boot/limine/limine.conf`) |
| `./c-compiler/build/aksum os test --dir os` | Executes all 7 host-compiled AKSUM OS test suites | **PASS — 7/7 passed**: `mm_test.ak`, `arch_sched_test.ak`, `drivers_fs_test.ak`, `net_sys_gui_test.ak`, `fat32_persist_test.ak`, `shell_apps_test.ak`, `security_test.ak` |
| `./c-compiler/build/aksum build os/userspace/hello_ring3.ak --target=x86_64-none-elf --freestanding --no-stdlib --emit=elf` | Compiles freestanding Ring-3 binary | **PASS** (ELF64 x86-64 `EXEC`, entry `0x401000`) |
| `for f in os/userspace/apps/*.ኣክ; do ./c-compiler/build/aksum run "$f"; done` | Native Ge'ez `.ኣክ` apps (`calc`, `editor`, `files`, `netdiag`, `ps`, `sysmon`) | **PASS — 6/6 built & executed** |
| `./c-compiler/build/aksum os info --dir os` | Manifest, SHA-256 ELF/ISO verification, host tool probe | **PASS** (`as`/`readelf`/`objdump` found; `qemu`/`ovmf`/`xorriso`/`gdb` reported `missing`) |
| `./c-compiler/build/aksum os run --dir os --dry-run` | Prints planned QEMU invocation & reports missing runtime tools | **PASS (honest blocker check)** |

---

## 3. Blocked Runtime Tests (Honest Environment Reporting)

| Test | Status | Blocker Reason |
|---|---|---|
| Live QEMU x86-64 UEFI Boot (`aksum os run --dir os`) | **BLOCKED** | `qemu-system-x86_64` and `OVMF_CODE.fd` are not installed in this container. |
| Interactive GDB Kernel Debugging (`aksum os debug --dir os`) | **BLOCKED** | `qemu-system-x86_64` and `gdb` are absent. |
| Hybrid UEFI/BIOS El Torito ISO Boot Wrapping | **BLOCKED** | `xorriso` and Limine (`BOOTX64.EFI`, `limine-bios-cd.bin`) are not installed. |
| Physical UEFI Hardware Boot | **BLOCKED** | Virtualized container environment without physical disk/UEFI firmware access. |
