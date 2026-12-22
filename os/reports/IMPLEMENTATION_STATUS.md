# AKSUM OS — Implementation Status

**Version:** AKSUM OS `0.1.0` / AKSUM Compiler `3.0.1`  
**Audit Date:** 2026-12-17

Allowed status labels strictly enforced:
`IMPLEMENTED AND TESTED` | `IMPLEMENTED, NOT FULLY TESTED` | `PARTIALLY IMPLEMENTED` | `NOT IMPLEMENTED` | `BLOCKED`

---

| Subsystem | Files | Status | Notes & Evidence |
|---|---|---|---|
| Native C11 Compiler & Freestanding Target (`x86_64-none-elf`, `--freestanding`, `--no-stdlib`) | `c-compiler/src/*`, `c-compiler/include/*` | `IMPLEMENTED AND TESTED` | `46/46` C compiler tests, ASan/UBSan (`test-san`), and deterministic SHA-256 `repro-check` pass. |
| OS CLI (`init`, `check`, `build`, `image`, `iso`, `test`, `info`, `clean`, `run --dry-run`) | `c-compiler/src/os_cmd.c` | `IMPLEMENTED AND TESTED` | Produces verified higher-half ELF64 kernel (`target/aksum-kernel.elf`, `231448` bytes, entry `0xffffffff80000000`) and ECMA-119 ISO (`286720` bytes). Added `iso` alias. |
| Higher-Half Boot & Limine Protocol Requests | `os/linker.ld`, `os/limine.conf`, `os/src/boot/limine.ak`, `os/src/arch/x86_64/boot.s` | `IMPLEMENTED, NOT FULLY TESTED` | `.text.boot` entry `_start` with 128 KB stack + `.limine_requests` section verified in ELF PHDRs/SHDRs; live bootloader execution `BLOCKED` (no QEMU/OVMF/Limine on host). |
| x86-64 GDT, TSS, 256-Vector IDT, PIC, PIT | `os/src/arch/x86_64/{cpu.ak,isr.s,asm_bridge.ak}` | `IMPLEMENTED AND TESTED` | `gdt_init_table`, `idt_encode_gate`, `pit_calc_divisor`, 256-vector `isr.s` stub table & `InterruptFrame` layout verified in `arch_sched_test.ak` and linked kernel. |
| Physical Memory Manager (PMM) & Kernel Heap | `os/src/mm/{pmm.ak,heap.ak}` | `IMPLEMENTED AND TESTED` | Page bitmap allocator + coalescing `kmalloc`/`kfree`/`kcalloc` with double-free detection tested in `mm_test.ak`. |
| 4-Level x86-64 Paging (VMM) & W^X Protection | `os/src/mm/vmm.ak`, `os/src/sys/elf_loader.ak` | `IMPLEMENTED AND TESTED` | PML4→PDPT→PD→PT mapping/unmapping, NX enforcement, and W^X ELF64 rejection tested in `mm_test.ak` and `net_sys_gui_test.ak`. |
| Preemptive & Cooperative Multitasking Scheduler | `os/src/sched/sched.ak`, `os/src/arch/x86_64/{ctx.s,isr.s}` | `IMPLEMENTED AND TESTED` | `sched_spawn`, `sched_spawn_preempt` (`InterruptFrame` synthesis), `sched_on_timer_irq` CR3/`TSS.rsp0`/RSP switching, `SpinLock`, `Mutex`, `Semaphore` tested in `arch_sched_test.ak` and `security_test.ak`; live hardware timer IRQ preemption `BLOCKED` without QEMU. |
| ACPI RSDP/RSDT/XSDT/MADT & LAPIC Discovery | `os/src/drivers/acpi.ak` | `IMPLEMENTED AND TESTED` | Checksum validation, LAPIC & IOAPIC MADT parsing tested in `shell_apps_test.ak`; live hardware MMIO probe `BLOCKED` without QEMU. |
| COM1 Serial, PS/2 Keyboard & PCI Enumeration | `os/src/drivers/{serial.ak,keyboard.ak,pci.ak}` | `IMPLEMENTED AND TESTED` | Scancode Set-1 decoding (Shift/Ctrl/CapsLock), COM1 formatting, PCI config/ECAM decode verified in `drivers_fs_test.ak`. |
| Framebuffer Graphics, GUI Compositor & Ethiopic UTF-8 Font | `os/src/drivers/fb.ak`, `os/src/gui/desktop.ak` | `IMPLEMENTED AND TESTED` | Window Z-order compositor, UTF-8 decoder, and ASCII + Ethiopic `5x7` bitmap glyphs (`አክሱም ፩`) pixel-verified in `net_sys_gui_test.ak` and `shell_apps_test.ak`. |
| Block Device Driver (`BlkDevice` + ATA PIO + RAM Disk) | `os/src/drivers/blk.ak`, `os/src/drivers/virtio.ak` | `PARTIALLY IMPLEMENTED` | RAM disk R/W and split-virtqueue descriptor rings tested; ATA PIO register driver compiled in kernel (`blk_probe_ata`) but live hardware I/O `BLOCKED` without QEMU; VirtIO-blk PCI MMIO transport probe not yet wired. |
| Persistent Read/Write FAT32 Filesystem | `os/src/fs/fat32.ak` | `IMPLEMENTED AND TESTED` | Format, mount, cluster allocation/freeing, `mkdir`, write, read, `unlink`, and remount persistence verified across teardowns in `fat32_persist_test.ak`. (8.3 filenames; LFN write not implemented). |
| Hierarchical VFS & Security Hardening | `os/src/fs/vfs.ak`, `os/src/security/sec.ak` | `IMPLEMENTED AND TESTED` | Multi-dir tree, `cwd`, `mkdir`, `cd`, `pwd`, `cp`, `mv`, `rm`, DAC UID permissions, W^X PTE verify, stack canary, audit ring buffer tested in `drivers_fs_test.ak`, `shell_apps_test.ak`, `security_test.ak`. |
| Syscall ABI (`int 0x80`) & Ring-3 Userspace | `os/src/sys/syscall.ak`, `os/userspace/hello_ring3.ak`, `os/userspace/apps/*.ኣክ` | `IMPLEMENTED AND TESTED` | Canonical pointer checks, IPC, kernel-integrated `OPEN`/`READ`/`WRITE`/`CLOSE`/`GETPID`/`MEM_FREE` tested in `security_test.ak`; `hello_ring3.ak` compiles freestanding ELF64 (`0x401000`); all 6 `.ኣክ` apps compile and run on host; live Ring-3 `iretq` hardware transition `BLOCKED` without QEMU. |
| Interactive Kernel Shell (18 Commands) | `os/src/shell/shell.ak` | `IMPLEMENTED AND TESTED` | Quoting, `>`/`>>` redirection, line editing, and all 18 commands (`help`, `version`, `clear`, `ls`, `cd`, `pwd`, `mkdir`, `touch`, `cat`, `write`, `cp`, `mv`, `rm`, `ps`, `mem`, `uptime`, `reboot`, `shutdown`) verified in `shell_apps_test.ak`. |
| Freestanding TCP/IP Netstack & Firewall | `os/src/net/netstack.ak` | `IMPLEMENTED AND TESTED` | ARP, IPv4/checksum, ICMP, UDP, TCP FSM, DNS query, firewall ACL verified in `net_sys_gui_test.ak`; live NIC TX/RX `BLOCKED` without QEMU. |
| Live UEFI / QEMU Boot & Physical Hardware Boot | `os/target/aksum-os.iso` | `BLOCKED` | `qemu-system-x86_64`, `OVMF`, `xorriso`, and `limine` binaries (`BOOTX64.EFI`) are absent on this host container. |
| Self-Hosting Bootstrap (Linux Host vs Inside AKSUM OS) | `tools/aksum_selfhost/` | `PARTIALLY IMPLEMENTED` | Stage 2 self-hosting driver & tests pass on Linux x86-64 (`tests/selfhost_test.ak`, `test_tooling_v2.sh`); compiling AKSUM inside booted AKSUM OS userspace is `BLOCKED` pending live UEFI/QEMU Ring-3 execution and full userspace libc syscall runtime. |
