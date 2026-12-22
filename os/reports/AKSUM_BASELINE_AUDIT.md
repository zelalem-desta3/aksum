# AKSUM OS & Compiler — Phase Zero Baseline Audit

**Date:** 2026-12-17  
**Workspace:** `/app/applet` (`zelalem-desta3/aksum`, compiler version `3.0.1`, OS manifest `aksum-os 0.1.0`)

---

## 1. Compiler & Toolchain Capabilities (Verified)

The native C11 compiler (`c-compiler/`, `./c-compiler/build/aksum`) builds cleanly under `-std=c11 -Wall -Wextra -Werror` and passes `46/46` compiler test suites (`make -C c-compiler test`):

- **Frontend & Type System:** Lexer, parser, module resolver, semantic analyzer, generic instantiation, trait bounds, borrow/region checks, and both English/Latin (`func`, `struct`, `let`, `var`, `if`, `else`, `while`, `unsafe`, `import`) and Ge'ez/Ethiopic keyword/identifier identity (`.ak` and `.ኣክ`).
- **Mid-end & Backends:** SSA IR + optimizer (`ir.c`, `ir_opt.c`), x86-64 ELF64 codegen (`codegen_elf64.c`) + internal linker (`linker.c`) + AArch64 cross-target codegen (`codegen_arm64.c`) + LLVM IR emitter (`codegen_llvm.c`).
- **Bare-Metal / OS Language Features:**
  - Targets `--target=x86_64-none-elf`, `--freestanding`, `--no-stdlib`, custom `linker.ld` + `entry_symbol = "_start"`.
  - Struct layout attributes `@packed`, `@repr(C)`, `@align(N)`, `@section(".limine_requests")`, `@no_mangle`.
  - Hardware intrinsics: `inb`/`outb`/`inw`/`outw`/`inl`/`outl`, `cli`/`sti`/`hlt`, `lgdt`/`lidt`/`ltr`, `read_cr2`/`read_cr3`/`write_cr3`, `invlpg`, `rdmsr`/`wrmsr`, `cpuid_*`, `mfence`/`atomic_*`, `volatile_read*`/`volatile_write*`, `cpu_int`, inline `asm(...)`.
  - OS CLI (`c-compiler/src/os_cmd.c`): `init`, `check`, `build`, `image` (builtin ISO-9660/ECMA-119 generator), `run` (honestly blocks if `qemu-system-x86_64` or OVMF is absent), `debug`, `test`, `clean`, `info`.
- **Self-Hosting Compiler (`tools/aksum_selfhost/`):** Present and structured for deterministic Stage 2 == Stage 3 native Linux x86-64 ELF64 bootstrap.
- **Preserved Applications & Workbench:** `apps/01..11`, `demos/demo_a..d`, `server.ts`, `src-web/`, `lib/std/`.

---

## 2. Host Build & Runtime Environment Audit

Verified via direct tool probe on the host container:

| Tool / Firmware | Status | Path / Note |
|---|---|---|
| `gcc` / `cc` | Available | `/usr/bin/gcc`, `/usr/bin/cc` |
| GNU `as` / `ld` | Available | `/usr/bin/as`, `/usr/bin/ld` |
| `readelf` / `objdump` | Available | `/usr/bin/readelf`, `/usr/bin/objdump` |
| `python3` / `node` / `npm` | Available | `/usr/bin/python3`, `/usr/local/bin/node`, `/usr/local/bin/npm` |
| `nasm` | Missing | Not installed (kernel uses GNU `as --64` `.s` sources) |
| `clang` / `llc` | Missing | Native LLVM lowering unavailable on this container |
| `qemu-system-x86_64` | Missing | Live x86-64 UEFI/BIOS boot execution is `BLOCKED` on this host |
| `qemu-system-aarch64` | Missing | AArch64 emulation is `BLOCKED` on this host |
| `xorriso` | Missing | Compiler falls back to built-in ECMA-119 ISO-9660 builder |
| `limine` binary / `BOOTX64.EFI` | Missing | `/usr/share/limine` absent; UEFI El Torito ESP stage needs Limine files |
| OVMF UEFI Firmware | Missing | `/usr/share/OVMF`, `/usr/share/ovmf` absent |
| `gdb` | Missing | Interactive GDB stub debugging `BLOCKED` on this host |

---

## 3. Existing AKSUM OS Inventory & Identified Gaps

### Existing Kernel & Test Files
- Build & boot config: `os/aksum.toml`, `os/linker.ld`, `os/limine.conf`, `os/src/boot/limine.ak`
- Architecture: `os/src/arch/x86_64/asm_bridge.ak`, `os/src/arch/x86_64/cpu.ak`
- Memory: `os/src/mm/pmm.ak`, `os/src/mm/vmm.ak`, `os/src/mm/heap.ak`
- Scheduling: `os/src/sched/sched.ak` (SpinLock, Mutex, TCB array, priority round-robin metadata)
- Drivers: `os/src/drivers/serial.ak`, `fb.ak`, `pci.ak`, `keyboard.ak`, `virtio.ak`
- Filesystems: `os/src/fs/vfs.ak` (flat RAMFS), `os/src/fs/fat32.ak` (read-only BPB/FAT/dirent parser)
- Networking: `os/src/net/netstack.ak` (ARP cache, IPv4, RFC 1071 checksum, ICMP, UDP, TCP FSM, DNS, firewall ACL)
- Syscalls & Loader: `os/src/sys/syscall.ak`, `os/src/sys/elf_loader.ak` (ELF64 validation & W^X mapping)
- GUI & Userspace: `os/src/gui/desktop.ak`, `os/userspace/hello_ring3.ak`
- Existing OS Unit Tests (4 files): `os/tests/{mm_test,arch_sched_test,drivers_fs_test,net_sys_gui_test}.ak`

### Verified Gaps & Defects Found During Audit
1. **Deleted Assembly Trampolines (Build Blocker):** `os/src/arch/x86_64/boot.s`, `isr.s`, and `ctx.s` are missing on disk despite being referenced in `os/aksum.toml` (`asm_sources`) and `asm_bridge.ak`. `aksum os build --dir os` cannot link until restored.
2. **Preemptive Context Switching Not Wired:** `isr_dispatch` returns `0` (unused) and does not return a switched `InterruptFrame*` RSP or update `CR3`/`TSS.rsp0`. Page Fault (#14 `CR2`) and GPF (#13) diagnostic decoding is also absent.
3. **ACPI / APIC Hardware Discovery Missing:** `limine_rsdp_req` is declared in `os/src/main.ak` (`response` unused); no RSDP/RSDT/XSDT/MADT parser exists yet to discover LAPIC/IOAPIC addresses.
4. **CLI `aksum os iso` Alias Missing:** `c-compiler/src/os_cmd.c` handles `image` but does not accept `iso` as an alias.
5. **No Block Device Driver & Writeable Persistent FAT32:** No block device read/write abstraction (VirtIO-blk/ATA PIO/RAM disk backend), and `fat32.ak` lacks cluster allocation, file create/write/truncate/unlink/mkdir persistence. `vfs.ak` is flat single-directory RAMFS without `cwd`, nested paths, `cp`/`mv`/`stat`, or FAT32 mount support.
6. **Minimal Syscall Dispatch & Userspace Apps:** `syscall_dispatch` stubs `SYS_READ`/`SYS_WRITE`/`SYS_OPEN`/`SYS_CLOSE`/`SYS_SPAWN` without connecting to `vfs`, `sched`, or `pmm`; only one minimal `hello_ring3.ak` exists (`userspace/apps/*.ኣክ` missing).
7. **No Interactive Shell Loop & No Ethiopic Bitmap Glyphs:** `kernel_main` renders a static terminal banner and enters `hlt`; there is no interactive command line (`help`, `ls`, `cd`, `pwd`, `mkdir`, `touch`, `cat`, `write`, `cp`, `mv`, `rm`, `ps`, `mem`, `uptime`, `reboot`, `shutdown`, etc.) and `fb.ak` only renders ASCII `5x7` glyphs without UTF-8 / Ethiopic script support.
8. **No Security Hardening Module:** Permission checks, audit ring buffer, stack canary primitives, and W^X/fault regression tests are not yet centralized in a kernel security subsystem (`os/src/security/sec.ak`).
