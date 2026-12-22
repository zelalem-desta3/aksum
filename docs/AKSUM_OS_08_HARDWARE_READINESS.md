# AKSUM OS 0.8 — Hardware Readiness Guide

**QEMU Qualification:** **PASS** (BIOS + UEFI/OVMF, 2/4-vCPU SMP, NVMe BAR64 >4 GiB, AHCI, AKFSv4 persistence, e1000, live in-kernel TLS 1.3)  
**Physical Hardware Qualification:** **BLOCKED** (no physical target machine attached — must be run independently before production use)

---

## 1. Qualified OS 0.8 Artifacts

| Artifact | Size | SHA-256 |
|---|---|---|
| `os/target/aksum-kernel.elf` | `1,011,824` B | `f662fcf7d0b41b37e6b08c0e7456b1e4479df4b8cf1a978d4f72ad7b843f86a6` |
| `os/target/aksum_mbedtls_bundle.o` | `576` KB | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` |
| `os/target/aksum-os.iso` | `4,866,048` B | `d695e89b04344f71476ce3029475ba1398be6cfe94f5e21aa5a7f49818b822a7` |
| `os/target/aksum-os-disk.img` | `64` MiB | `aa06c1b1b09974099d7c9b7385a79ff5748c53f49998b7862b3df3a0c182058e` |
| `c-compiler/build/aksum` | — | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` |

Both `os/target/aksum-os.iso` (hybrid El-Torito BIOS + UEFI ISO) and `os/target/aksum-os-disk.img` (GPT + FAT32 ESP + Limine BIOS + UEFI) are bootable and validated live in QEMU.

---

## 2. Hardware Compatibility Matrix

| Subsystem | QEMU Status | Physical Hardware Status | Notes |
|---|---|---|---|
| Higher-Half x86-64 ELF64 + W^X | **PASS** | **BLOCKED** | Entry `0xffffffff80000000`; `R E`, `R`, `RW` segments |
| Legacy BIOS Limine v8.7.0 Boot | **PASS** | **BLOCKED** | Verified via ISO (2/4-vCPU) |
| UEFI/OVMF Limine v8.7.0 Boot | **PASS** | **BLOCKED** | Verified via ISO and GPT+ESP disk image (2/4-vCPU) |
| SMP AP Startup / IPI / Cross-Core Sync | **PASS** | **BLOCKED** | 2-vCPU & 4-vCPU verified live (`20000/20000`, `trace=0->1->2->3`) |
| Timer / Interrupts / Task Scheduling | **PASS** | **BLOCKED** | PIT ticks, LAPIC timers, preemption & Ring-3 `#PF` isolation verified |
| PCI Multi-Bus & 64-bit BAR0 >4 GiB | **PASS** | **BLOCKED** | `kernel_ensure_mmio_mapped` fixes OVMF BAR0 at `0xe0_0000_0000` |
| NVMe Controller & R/W | **PASS** | **BLOCKED** | `QEMU NVMe Ctrl` v1.4, 32768 sectors, bounds guard verified |
| AHCI SATA Controller & R/W | **PASS** | **BLOCKED** | `QEMU HARDDISK` port 5, 32768 sectors, bounds guard verified |
| AKFSv4 Persistence Across Reboot | **PASS** | **BLOCKED** | Verified across 2 QEMU boots (`fsck repaired=0`) |
| Intel e1000 / DHCP / TCP | **PASS** | **BLOCKED** | `10.0.2.15` lease & multi-socket demux verified; Realtek/Intel I219/Wi-Fi not yet implemented |
| TLS 1.3 + X.509 (Mbed TLS v3.6.2) | **PASS** | **BLOCKED** | 6/6 live in-kernel gates (BIOS & UEFI) + 3/3 concurrent sessions |
| USB Boot / Secure Boot Signing | **NOT IMPLEMENTED** | **BLOCKED** | Disable Secure Boot on test hardware; kernel is unsigned |

---

## 3. Non-Destructive Physical Hardware Qualification Procedure

> **Safety Rule:** Never target an internal drive or alter firmware settings permanently without explicit authorization. Always use a dedicated **spare** USB drive.

1. **Verify image checksum** matches Section 1 (`sha256sum os/target/aksum-os.iso`).
2. **Identify a spare USB drive** with `lsblk -o NAME,SIZE,TRAN,MODEL,MOUNTPOINTS` and verify it holds no needed data.
3. **Write ISO or disk image to the spare USB device only:**
   ```bash
   sudo dd if=os/target/aksum-os.iso of=/dev/sdX bs=4M status=progress conv=fsync
   sync
   ```
4. **Serial capture:** Attach a 3.3 V USB-to-UART adapter to COM1 (`0x3F8`, `115200 8N1`) and log output (`screen -L /dev/ttyUSB0 115200` or `minicom`).
5. **Boot from USB** via one-time UEFI/BIOS boot menu (temporarily disable Secure Boot if required; do not touch disk partitions).
6. **Run read-only / non-destructive checks at `aksum>` prompt:**
   - CPU & SMP: verify boot banner `cpus_online=N`, run `smp_test`.
   - Memory map & allocator: verify `PMM free pages`, run `mem`.
   - PCI discovery: run `pci` and record `vid:did:class:bar0:irq` for NVMe/AHCI/NIC devices.
   - Storage detection (skip write tests on real drives with data): verify `[AHCI] Ready` / `[NVME] Ready` boot lines.
   - Network detection: verify `[NET] Intel e1000 ready` or record missing NIC vendor/device ID.
   - Stability & security: run `sectest`, `sec05`, `bench05`, `tls_status`.
   - Fault reporting: verify no unexpected `[PF]`/`[PANIC]` lines occur; capture full serial log if one does.
7. **Restore host:** Power off, remove the USB drive, and re-enable Secure Boot if it was changed.
