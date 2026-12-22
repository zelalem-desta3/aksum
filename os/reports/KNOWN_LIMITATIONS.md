# AKSUM OS — Known Limitations

1. **No Live Emulator or UEFI Firmware on Host Container:**
   `qemu-system-x86_64`, `OVMF`, `xorriso`, `limine` binaries (`BOOTX64.EFI`), and `gdb` are missing in this environment. Consequently, hardware execution inside a VM (bootloader handoff, live PIT/LAPIC timer interrupts, Ring-3 `iretq` hardware faults, PS/2 IRQ1 keystrokes, and ATA PIO real disk transactions) is unverified in live runtime (`BLOCKED`).

2. **ECMA-119 ISO Without El Torito Boot Stage:**
   The compiler's built-in ISO writer (`os_cmd.c`) creates a valid ECMA-119 filesystem containing `/boot/aksum-kernel.elf` and `/boot/limine/limine.conf`, but cannot wrap Limine's UEFI ESP / BIOS El Torito boot catalog until `xorriso` and Limine release files are present on the host.

3. **Storage & FAT32 Scope:**
   - `fat32.ak` supports full read/write/create/mkdir/unlink persistence over 512-byte sectors using 8.3 short filenames; VFAT Long File Names (LFN) and exFAT are not implemented.
   - `kernel_main` probes Primary Master ATA PIO (`0x1F0`) and falls back to an in-RAM 64 KB FAT32 ramdisk if no ATA disk responds; `VfsState` remains backed by in-memory `RamfsNode` entries while `Fat32Volume` provides separate block-level persistence (not yet unified into a single mounted `/mnt` VFS inode dispatcher).
   - VirtIO-blk (`virtio.ak`) provides descriptor-ring primitives but does not yet execute full PCI capability BAR negotiation against QEMU VirtIO devices.

4. **Userspace Ring-3 Dynamic Execution & Self-Hosting Inside AKSUM OS:**
   - `elf_loader.ak` validates ELF64 headers, enforces W^X, and maps user pages into `VmmSpace`, and `sched_spawn_preempt` constructs Ring-3 `InterruptFrame`s for `iretq`. However, `kernel_main` does not yet embed/read user `.ኣክ` ELF binaries from disk to spawn dynamic Ring-3 processes interactively from the shell.
   - `os/userspace/apps/*.ኣክ` execute as verified native AKSUM host programs today and need a freestanding `syscall` libc shim (replacing host `println`/alloc calls with `int $0x80` wrappers) to link as bare-metal AKSUM OS Ring-3 ELFs.
   - Stage 2 self-hosting works on Linux x86-64 (`tools/aksum_selfhost/`), whereas running `aksum_selfhost` *inside* booted AKSUM OS userspace requires a booted VM plus dynamic userland libc (`open`/`read`/`write`/`mmap`/`exit`) and `exec` support.

5. **SMP & APIC Routing:**
   `acpi.ak` parses RSDP/RSDT/XSDT/MADT to discover multi-core LAPIC IDs and IOAPIC base address, but the kernel currently boots and schedules on the BSP (single core) using legacy 8259 PIC (`pit_init(100)`) rather than SIPI AP bring-up or IOAPIC IRQ routing.
