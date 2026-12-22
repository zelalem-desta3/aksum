# AKSUM OS 0.4 — Hardware Readiness Assessment

**Version:** AKSUM OS 0.4.0 (`x86-64` higher-half kernel, Limine v2 protocol)  
**Validation Environment:** QEMU `pc` (`qemu64`) + OVMF UEFI + SeaBIOS (virtualized only)  
**Physical Hardware Boot Status:** **NOT IMPLEMENTED** (not yet tested on physical x86-64 hardware)

## 1. Minimum Target System Requirements

| Subsystem | Requirement | Notes / Verification Status |
| :--- | :--- | :--- |
| CPU Architecture | x86-64 (`LM=1`, `SSE2=1`, `NX=1`, `APIC=1`) | Verified in QEMU (`features=0x1f`, 1 CPU online). SMP AP startup beyond BSP is not exercised on multi-core hardware. |
| Memory (RAM) | >= 256 MiB (recommended >= 512 MiB) | Booted and validated with `-m 256M` (~63,227–64,682 free 4 KiB PMM pages at boot depending on firmware memory map). |
| Firmware | Legacy BIOS (El-Torito) or UEFI x86-64 (`BOOTX64.EFI`) | Both verified under QEMU SeaBIOS and OVMF (`OVMF_CODE.fd`). Secure Boot is **NOT IMPLEMENTED**. |
| Bootloader | Limine v8 (protocol v2, higher-half mapping) | Hybrid ISO contains `limine-bios.sys`, `limine-bios-cd.bin`, `limine-uefi-cd.bin`, and `/EFI/BOOT/BOOTX64.EFI`. Validated by `aksum os validate-boot`. |
| Primary Storage | IDE/ATA PIO disk (512-byte sectors) | Formatted/mounted with AKFSv4 (LBA 16 primary SB, LBA 17 backup SB, 16-slot inode table, FNV-1a CRC). AHCI/NVMe/USB mass storage are **NOT IMPLEMENTED**. |
| Optical / App Media | ATAPI CD-ROM (ISO-9660 + Rock Ridge `NM`) | Probes Secondary Master `0x170/0x376` first, then Secondary Slave, Primary Slave, Primary Master. Used to dynamically load `/apps/*.elf`. |
| Network Interface | Intel 82540EM / 82545EM (`0x8086:0x100E` / `0x100F`) | Real PCI MMIO driver (`e1000.ak`) with polling RX/TX rings. Virtio-net, Realtek, Wi-Fi, and DHCP are **NOT IMPLEMENTED** (static IP `10.0.2.15/24`, gateway `10.0.2.2`). |
| Console / Serial | COM1 UART (`0x3F8`, 115200 8N1) | Primary interactive shell and boot log transport. USB HID keyboard/mouse and GPU modesetting are **NOT IMPLEMENTED**. |

## 2. Boot Media Preparation

Build the kernel and hybrid BIOS+UEFI ISO image:

```bash
./c-compiler/build/aksum os build --dir os
LIMINE_DIR=/tmp/limine python3 os/scripts/test_os04_qemu.py
LIMINE_DIR=/tmp/limine ./c-compiler/build/aksum os validate-boot --dir os --iso os/target/aksum-os-0.4-bootable.iso
```

Current validated bootable ISO:
- Path: `os/target/aksum-os-0.4-bootable.iso`
- Size: `4,513,792` bytes
- SHA-256: `af85bd08227220aae00145391a5ac4b8b969e53b0c868ce3c19e8a111b506c86`
- Kernel ELF: `os/target/aksum-kernel.elf` (`517,608` bytes, SHA-256: `c59f4b75b87bed91968e46883335db5799beeced281b06351faa96f33c96c2ea`)

## 3. Known Gaps Before Bare-Metal Hardware Deployment

1. **Physical Firmware & Hardware Testing (`NOT IMPLEMENTED`):** No bare-metal motherboard, laptop, or physical USB boot test has been performed.
2. **Storage Drivers (`PARTIAL`):** Legacy IDE/ATA PIO and ATAPI PIO are functional; AHCI (SATA), NVMe, and USB xHCI storage are absent.
3. **Filesystem Scale (`PARTIAL`):** AKFSv4 supports persistence, backup superblock recovery, per-inode CRC repair (`fsck`), `mkdir`, `unlink`, and disk-full rejection, but is bounded to 16 inode slots and 460 bytes per file payload (no indirect blocks or FAT32/ext2/ext4 support).
4. **Network Drivers & Protocols (`PARTIAL`):** Real Intel e1000 + ARP/ICMP/UDP + RFC-793 TCP client (3-way handshake, bidirectional TX/RX, flow control, timeout retransmission, FIN teardown) are verified; DHCP, DNS, TLS, IPv6, TCP listen/accept server sockets, and non-Intel NIC drivers are not implemented.
5. **Multi-Core SMP (`PARTIAL`):** ACPI/SMP scaffolding initializes BSP (`CPUs online: 1`); AP bring-up across multiple hardware cores is not yet validated.
6. **Hardware Interrupt-Driven NIC (`NOT IMPLEMENTED`):** `e1000` operates in polling mode with PIT-tick (`100 Hz`) `hlt` pacing rather than IRQ/MSI-X completion interrupts.
7. **Secure Boot / Measured Boot (`NOT IMPLEMENTED`):** `BOOTX64.EFI` is unsigned.
