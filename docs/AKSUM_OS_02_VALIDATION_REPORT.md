# AKSUM OS 0.2 — Runtime Validation & Acceptance Report

**Date:** 2026-12-22
**Target Architecture:** `x86_64-none-elf` (higher-half Limine kernel at `0xffffffff80000000`)
**Overall Verdict:** **PARTIAL** — Compiler, OS subsystem tests, W^X kernel/userspace ELF builds, ISO-9660 packaging, canonical `.ኣክ` Ring-3 userspace app, and full ecosystem suites **PASS**. Live BIOS/UEFI VM boot execution is **BLOCKED** on this host because `qemu-system-x86_64`, `OVMF`, `xorriso`, `limine`, and `gdb` are not installed. Production readiness on physical or virtual hardware is **NOT** claimed until live QEMU/UEFI boot logs are captured.

---

## 1. Host Environment Tool Detection

| Tool / Component | Status | Path / Detail |
| :--- | :--- | :--- |
| `gcc` | PRESENT | `/usr/bin/gcc` |
| `as` / `ld` / `objcopy` / `readelf` / `objdump` | PRESENT | `/usr/bin/*` |
| `make` | PRESENT | `/usr/bin/make` |
| `node` / `npm` | PRESENT | `/usr/local/bin/node`, `/usr/local/bin/npm` |
| `qemu-system-x86_64` | **MISSING** | Required for live VM boot |
| `OVMF` (`OVMF_CODE.fd`) | **MISSING** | Required for UEFI boot |
| `xorriso` | **MISSING** | Required for El-Torito hybrid ISO wrapping |
| `limine` | **MISSING** | Required for `limine bios-install` & `BOOTX64.EFI` |
| `gdb` | **MISSING** | Required for kernel source debugging |

---

## 2. Genuine Defects Found & Fixed

| # | File | Root Cause | Fix Applied |
| :--- | :--- | :--- | :--- |
| 1 | `c-compiler/Makefile` | Missing header dependency tracking caused stale `.o` ABI mismatch and segfaults after header changes (`test_semantic_negative_cases`, `aksum os check`, conformance tests). | Added `-MMD -MP` to `CFLAGS`/`SAN_FLAGS` and `-include` for generated `.d` dependency files (37 `.d` files verified in `c-compiler/build/obj/`). |
| 2 | `os/src/main.ak` | PCI device iteration used stride `pi * 24` instead of `sizeof(PciDevice) == 20`, corrupting device enumeration after slot 0. | Corrected stride to `pi * 20`. |
| 3 | `os/src/main.ak` | `isr_dispatch` passed hardcoded `0` instead of faulting address `CR2` into `crash_record`, and lacked Ring-3 `#PF` isolation. | Wired `read_cr2()`, `#PF` serial logging (`cr2` and `err`), and Ring-3 user-fault termination (`proc_exit(..., 139)`) redirecting execution to `kernel_idle_addr()`. |
| 4 | `os/src/arch/x86_64/ctx.s`, `os/src/arch/x86_64/asm_bridge.ak` | No interrupt-enabled Ring-0 idle loop target for post-fault process isolation (`halt_forever` executes `cli; hlt`). | Added `kernel_idle_addr()` returning `kernel_idle_entry` (`sti; hlt; jmp`). |
| 5 | `os/src/main.ak` | `nexus_syscall_dispatch` lacked real dispatch handlers for core POSIX-style syscalls and `W|X` rejection on `mmap`/`mprotect`. | Wired `SYS_EXIT`, `SYS_WRITE` (serial + framebuffer console / VFS), `SYS_READ`, `SYS_OPEN` (`vfs_open_cstr`), `SYS_CLOSE`, `SYS_MMAP`/`SYS_MPROTECT` (`W|X` returns `SYSCALL_ERR_PERM`), `SYS_UNAME` (`"AKSUM OS 0.2 x86_64"`), `SYS_GETPID` (bounds-checked), and `SYS_KILL`. |
| 6 | `os/src/fs/vfs.ak` | `SYS_OPEN` received a raw userspace `*u8` pointer that cannot be validly cast to `str`. | Added `vfs_open_cstr(v, path: *u8, flags: u32) -> i32` operating directly on C-string pointers without invalid casts. |
| 7 | `os/src/main.ak` | Silent Limine fallbacks and unlogged CPU capabilities during boot. | Added `limine_revision_supported` check, CPUID feature logging, and explicit `[BOOT] WARN:` logs for missing HHDM/RSDP responses. |
| 8 | `os/src/arch/x86_64/cpu.ak` | Missing `io_wait()` (`outb(0x80, 0)`) between PIC ICW writes during `pic_remap`, and no CPUID feature helper. | Added `io_wait()` between ICW writes and `cpu_detect_features()` (`APIC`, `SSE2`, `LM`, `NX`, `SYSCALL`). |
| 9 | `os/src/mm/pmm.ak` | Potential `u64` integer overflow in `pmm_mark_free_range`, `pmm_mark_used_range`, and `pmm_init_from_limine`. | Added `u64` overflow guards and explicit `var end_raw: u64`. |
| 10 | `os/src/mm/vmm.ak` | `PTE_HUGE` (bit 7) could propagate onto 4KB PT entries; `vmm_virt_to_phys` did not decode huge-page physical addresses. | Masked `PTE_HUGE` out of 4KB PT flags (`& 0x8000000000000F7F`) and added huge-page address decoding in `vmm_virt_to_phys`. |
| 11 | `os/src/mm/heap.ak` | `align_up_pow2` broke on non-power-of-2 alignments; `kmalloc` only checked `payload % eff_align` without rounding `eff_align` to power-of-2; `kheap_coalesce` zeroed interior headers so double-frees on previously-aligned coalesced pointers bypassed `double_free_hits`. | Fixed `align_up_pow2` and `kmalloc` alignment normalization to next power of 2 (`24 -> 32`); added `HEAP_FREED_MAGIC` (`0x414B485046524545`) so coalesced double-frees increment `double_free_hits` while arbitrary invalid magic still fails safely. |
| 12 | `os/src/sys/elf_loader.ak` | Missing `u64` overflow guards for `e_phoff + e_phnum * e_phentsize` and `p_offset + p_filesz`. | Added overflow checks in `elf64_validate_user` and `elf64_load_user_vmm`. |
| 13 | `os/userspace/hello_ring3.ak` | Used `cpu_int(0x80)` with uninitialized `%rax`. | Switched to standalone `user_rt.ak` syscall helpers (`rt_getpid`, `rt_print`, `rt_fmt_u64`, `rt_exit(0)`). |
| 14 | `os/userspace/selam_demo.ኣክ` | New canonical `.ኣክ` Ring-3 app initially used non-canonical Ge'ez keywords. | Updated to canonical keywords from `c-compiler/src/token.c` (`ጨምር`, `ተግባር`, `ለውጥ`, `ከሆነ`, `ተመለስ`). |

---

## 3. Executed Validation Commands & Results

| Command | Result | Key Evidence |
| :--- | :--- | :--- |
| `make -C c-compiler all && make -C c-compiler test` | **PASS** | `All 47/47 C compiler tests passed.` |
| `make -C c-compiler test-san` | **PASS** | `All 47/47 C compiler tests passed.` under ASan + UBSan |
| `make -C c-compiler repro-check` | **PASS** | `aksum`: `47add183353d6b20ba4aac3c8b714f165a3ab243779487dd2269cb1aa0a05f99` (b1 == b2)<br>`rt_lib`: `cb290c708a5b5a18eddcf0948035494cd10bb5cda1d216d48fe64cf5650c2e98` (b1 == r2) |
| `./c-compiler/build/aksum os check --dir os` | **PASS** | `target=x86_64-none-elf, freestanding=true, no_stdlib=true` |
| `./c-compiler/build/aksum os build --dir os --force` | **PASS** | `os/target/aksum-kernel.elf` — **379,856 bytes**, `entry=0xffffffff80000000`, `phdrs=3`, `shdrs=9`, `limine=yes` |
| `./c-compiler/build/aksum os image --dir os` | **PASS** | `os/target/aksum-os.iso` — **434,176 bytes** ECMA-119 ISO-9660 (El-Torito skipped: `xorriso`/`limine` missing) |
| `./c-compiler/build/aksum os test --dir os` | **PASS** | **8/8 passed** (7 existing `.ak` suites + `tests/runtime_validation_test.ኣክ`) |
| `bash os/userspace/build_apps.sh` | **PASS** | **16/16 Ring-3 `.elf` binaries built** (including `hello_ring3.elf` 19,528 B and `selam_demo.elf` 19,528 B) |
| `readelf -lW` W^X audit (kernel + 16 userspace ELFs) | **PASS** | **17/17 ELF binaries**, each has **3 `PT_LOAD`** (`R E`, `R`, `RW`), **0 `RWX` violations** |
| `bash tests/test_tooling_v2.sh` | **PASS** | Exited 0 (all tooling checks passed) |
| `bash tests/test_distribution_e2e.sh` | **PASS** | `dist/aksum-3.0.1-linux-x86_64.tar.gz` (`9b1c0188da76c901...`), `dist/aksum_3.0.1-1_amd64.deb` (721,164 B, `abe346ae74e90072...`) |
| `node tests/lsp_e2e.test.mjs` | **PASS** | **3/3 passed** (including `.ኣክ` multi-file & Ge'ez hover/completions) |
| `node tests/wasm_e2e.test.mjs` | **PASS** | **9/9 passed** (Native O0/O2 == wasm32-wasi parity + standalone browser host) |
| `node tests/test_studio_e2e.mjs` | **PASS** | **3/3 passed** (Bearer auth, CSRF/Origin checks, `.ኣክ` multi-file workflow) |
| `npm test` | **PASS** | **12/12 unit & conformance + 1/1 registry E2E passed** |
| `npm run lint` / `compile_applet` | **PASS** | `tsc --noEmit` clean; production build succeeded |
| `ls c-compiler/build/obj/*.d \| wc -l` | **PASS** | **37** header dependency files generated |
| `bash os/scripts/verify_qemu.sh` | **BLOCKED** | Exit code **2** — missing `qemu-system-x86_64`, `OVMF`, `xorriso`, `limine`, `gdb` |

### Verified ELF Segment Layout Samples (`readelf -h -l`)

- `os/target/aksum-kernel.elf`: ELF64 x86-64, entry `0xffffffff80000000`
  - `LOAD 0xffffffff80000000` `.text` (`R E`, `FileSiz=0x4f02c`)
  - `LOAD 0xffffffff80050000` `.rodata` (`R`, `FileSiz=0x1300`)
  - `LOAD 0xffffffff80052000` `.limine_requests .bss` (`RW`, `FileSiz=0x108`, `MemSiz=0xa3000`)
- `os/userspace/build/selam_demo.elf`: ELF64 x86-64, entry `0x400000`
  - `LOAD 0x400000` `.text` (`R E`, `FileSiz=0x13ac`)
  - `LOAD 0x402000` `.rodata` (`R`, `FileSiz=0x130`)
  - `LOAD 0x403000` `.data .bss` (`RW`, `MemSiz=0x4010`)

---

## 4. 12 Required Runtime Demonstrations

| # | Demonstration | Host / Unit Harness (`runtime_validation_test.ኣክ`) | Live Bare-Metal / QEMU |
| :--- | :--- | :--- | :--- |
| 1 | Kernel boot & initialization logs | **PASS** (`demo01_boot_init`: Limine rev, hex formatting, 20B PCI stride) | **BLOCKED** (no QEMU/OVMF) |
| 2 | Memory alloc/dealloc, exhaustion, double-free, alignment & overflow | **PASS** (`demo02_memory_alloc_free`: PMM overflow, non-pow2 `24 -> 32`, coalesced double-free counter) | **BLOCKED** (no QEMU/OVMF) |
| 3 | Page fault handling & `PTE_HUGE` guard | **PASS** (`demo03_page_faults`: demand anon zero-fill, guard SIGSEGV, `PTE_HUGE` masked off 4KB PT) | **BLOCKED** (no QEMU/OVMF) |
| 4 | Timer interrupt & monotonic clock | **PASS** (`demo04_timer_interrupt`: PIT 100Hz divisor `11931`, ktimer firing, sched quantum) | **BLOCKED** (no QEMU/OVMF) |
| 5 | PS/2 keyboard input | **PASS** (`demo05_keyboard_input`: Shift, Ctrl+C, release ignored, FIFO) | **BLOCKED** (no QEMU/OVMF) |
| 6 | Ring-3 program launch & ELF64 validation | **PASS** (`demo06_ring3_launch`: valid R\|X load, `e_phoff` overflow reject, W\|X reject) | **BLOCKED** (no QEMU/OVMF) |
| 7 | System call dispatch | **PASS** (`demo07_syscalls`: valid `SYS_WRITE`, kernel-ptr fault reject, `ENOSYS`, `SYS_EXIT`) | **BLOCKED** (no QEMU/OVMF) |
| 8 | Two independent user processes with isolated memory | **PASS** (`demo08_09_two_procs_and_termination`: distinct CR3/PML4 & physical frames for identical VA `0x500000`) | **BLOCKED** (no QEMU/OVMF) |
| 9 | Process termination & reaping | **PASS** (`demo08_09_two_procs_and_termination`: `proc_kill` -> signal delivery -> `proc_exit` -> `proc_waitpid`) | **BLOCKED** (no QEMU/OVMF) |
| 10 | Kernel protection | **PASS** (`demo10_kernel_protection`: canonical user ptr bounds, DAC deny, cap check, W\|X reject) | **BLOCKED** (no QEMU/OVMF) |
| 11 | Filesystem read/write | **PASS** (`demo11_fs_read`: VFS create/write/close/open/read `/motd` + `vfs_open_cstr`) | **BLOCKED** (no QEMU/OVMF) |
| 12 | Shell command execution | **PASS** (`demo12_shell_exec`: `uname`, `help`, `mem`, `ls`, unknown command error code) | **BLOCKED** (no QEMU/OVMF) |

---

## 5. Feature-by-Feature Acceptance Table

| Capability | Status | Notes |
| :--- | :--- | :--- |
| Native C11 compiler & `-MMD -MP` dep tracking | **PASS** | 47/47 tests, ASan/UBSan 47/47, reproducible SHA-256 |
| Bare-metal x86-64 higher-half Limine kernel ELF | **PASS** | `aksum-kernel.elf` 379,856 B, W^X clean (`RWX=0`) |
| ECMA-119 ISO-9660 image generation | **PASS** | `aksum-os.iso` 434,176 B generated |
| Bootable El-Torito hybrid BIOS/UEFI ISO wrapping | **BLOCKED** | Requires `xorriso` and `limine` |
| Live QEMU BIOS boot & serial capture | **BLOCKED** | Requires `qemu-system-x86_64`, `xorriso`, `limine` |
| Live QEMU UEFI (OVMF) boot & serial capture | **BLOCKED** | Requires `qemu-system-x86_64`, `ovmf`, `xorriso`, `limine` |
| Real GDB kernel debugging session | **BLOCKED** | Requires `gdb` + `qemu-system-x86_64` |
| Ring-3 userspace ELF suite (16 apps incl. `.ኣክ` `selam_demo.elf`) | **PASS** | 16/16 built, zero `RWX` segments |
| OS subsystem unit & regression tests (incl. `.ኣክ` suite) | **PASS** | 8/8 passed via `aksum os test --dir os` |
| LSP, WASM, Studio E2E, Package Registry, Distribution | **PASS** | LSP 3/3, WASM 9/9, Studio 3/3, npm 12/12+1/1, dist E2E pass |
| Physical hardware boot validation | **NOT IMPLEMENTED** | Not executed in container environment |

---

## 6. Reproducible Build & Live BIOS/UEFI Boot Instructions

Run `bash os/scripts/verify_qemu.sh` to check host dependencies. On an Ubuntu/Debian Linux machine with virtualization/emulation tools:

```bash
# 1. Install external boot/debug dependencies
sudo apt-get update && sudo apt-get install -y qemu-system-x86 ovmf xorriso gdb git make gcc

# 2. Install Limine v8 binary release
git clone https://github.com/limine-bootloader/limine.git --branch=v8.x-binary --depth=1 /tmp/limine
make -C /tmp/limine
sudo cp /tmp/limine/limine /usr/local/bin/

# 3. Rebuild compiler, kernel ELF, and userspace apps
make -C c-compiler all
./c-compiler/build/aksum os build --dir os --force
bash os/userspace/build_apps.sh

# 4. Package bootable BIOS + UEFI Hybrid ISO
mkdir -p /tmp/iso_root/boot/limine /tmp/iso_root/EFI/BOOT
cp os/target/aksum-kernel.elf /tmp/iso_root/boot/
cp os/limine.conf /tmp/iso_root/boot/limine/
cp /tmp/limine/limine-bios.sys /tmp/limine/limine-bios-cd.bin /tmp/limine/limine-uefi-cd.bin /tmp/iso_root/boot/limine/
cp /tmp/limine/BOOTX64.EFI /tmp/iso_root/EFI/BOOT/
xorriso -as mkisofs \
  -b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
  --efi-boot boot/limine/limine-uefi-cd.bin -efi-boot-part --efi-boot-image --protective-msdos-label \
  /tmp/iso_root -o os/target/aksum-os-bootable.iso
limine bios-install os/target/aksum-os-bootable.iso

# 5. Live BIOS boot + serial capture
timeout 10 qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M \
  -cdrom os/target/aksum-os-bootable.iso \
  -serial file:os/target/qemu_bios_serial.log -display none -no-reboot

# 6. Live UEFI (OVMF) boot + serial capture
timeout 10 qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M \
  -bios /usr/share/OVMF/OVMF_CODE.fd \
  -cdrom os/target/aksum-os-bootable.iso \
  -serial file:os/target/qemu_uefi_serial.log -display none -no-reboot
```
