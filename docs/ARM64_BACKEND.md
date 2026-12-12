# Experimental AArch64 (`arm64`) Backend

## Status & Target Honesty Policy

The AArch64 backend (`c-compiler/include/arm64_enc.h`, `c-compiler/src/arm64_enc.c`, `c-compiler/src/codegen_arm64.c`) is an **experimental ELF64 foundation** gated explicitly behind `--emit-arm64-elf-experimental`.

- **Default `--target` Policy Preserved:** Passing `--target aarch64-linux` or `--target riscv64-linux` to `aksum build` continues to fail with an explicit unsupported-target diagnostic (verified by Gate 5 of `scripts/ci_verify.sh`).
- **Why Gated:** Neither AArch64 hardware nor `qemu-aarch64` user-mode emulation is installed in the verification environment; emitting unexecuted binaries as production `--target aarch64-linux` support would violate target honesty.

## Instruction Encoder (`arm64_enc.c`)

Encodes fixed-width 32-bit little-endian A64 machine instructions with label/fixup resolution (`a64_resolve_fixups`):

- **Constants & Moves:** `MOVZ`, `MOVK` (`a64_mov_imm64` for arbitrary 64-bit immediates), `MOV` (`ORR Xd, XZR, Xm`).
- **ALU & Logic:** `ADD`, `SUB`, `MUL` (`MADD`), `SDIV`, `AND`, `ORR`, `EOR` (register and `imm12` forms).
- **Comparisons & Predication:** `CMP`, `CSET` (`CSINC`), `B.cond` (`imm19`), unconditional `B` (`imm26`), `BL` (`imm26`), `ADR` (`imm21`).
- **Stack & Memory (AAPCS64):** `STP` pre-indexed frame setup, `LDP` post-indexed teardown, `LDR`/`STR` scaled unsigned 64-bit offsets (`SP`/`FP`-relative local/temp slots), and `RET`.
- **Syscalls:** `SVC #0` for Linux AArch64 ABI (`x8` = syscall number, `x0..x5` = arguments: `write=64`, `exit_group=94`).

## ELF64 Emitter (`codegen_arm64.c`)

Emits a freestanding static `ET_EXEC` ELF64 image with `e_machine = 183` (`EM_AARCH64`), loadable `PT_LOAD` segments (`RWX`/RX+RO `.rodata`), `_start` entry stub invoking user `main`/`ዋና` and exiting via `SVC #0` (`x8 = 94`), plus internal helpers for integer printing (`__ak_a64_print_i64`) and C-string printing (`__ak_a64_print_str`). Verified structurally via ELF header/program-header/machine inspection in `test_v22_backend_llvm_and_arm64_enc`.
