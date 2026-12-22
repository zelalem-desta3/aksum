# AKSUM OS 0.7 — Hardware Readiness Guide

**Status:** **NOT YET QUALIFIED FOR UNATTENDED PHYSICAL BOOT** (blocked on live QEMU + OVMF + Limine + hardware validation).  
This guide documents current 0.7 artifact hashes, known compatibility boundaries, non-destructive boot setup, serial debugging, and recovery procedures.

---

## 1. Current OS 0.7 Artifacts

| Artifact | Size | SHA-256 |
|---|---|---|
| `os/target/aksum-kernel.elf` | `1,003,248` B | `a61b6a0522ddb95e9bb9eed14121555180e659d4ad560237206d2321d50e8672` |
| `os/target/aksum_mbedtls_bundle.o` | `576` KB | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` |
| `os/target/aksum-os.iso` | `1,056,768` B | `218fe26715279b32f4dbe137aa7e4e159735ce3f59e973f1b9d4ca08963f408a` |
| `c-compiler/build/aksum` | — | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` |

> **Important:** `os/target/aksum-os.iso` is currently a valid ECMA-119 ISO-9660 image containing `/boot/aksum-kernel.elf` and `/boot/limine/limine.conf`, **without** El-Torito BIOS/UEFI boot wrappers because `xorriso` and `limine` are absent in this build environment. Wrap with Limine + `xorriso` before writing bootable media.

---

## 2. Subsystem Compatibility Matrix

| Subsystem | Current Status | Notes |
|---|---|---|
| x86-64 Higher-Half ELF64 + W^X | **PASS (static)** | Entry `0xffffffff80000000`; `.text` `R E`, `.rodata` `R`, `.limine_requests/.data/.bss` `RW` |
| BIOS / UEFI Limine Boot | **BLOCKED (runtime)** | Config & kernel section present (`limine=yes`); missing `limine-bios-cd.bin`, `limine-uefi-cd.bin`, `limine-bios.sys`, `OVMF`, `qemu-system-x86_64` |
| SMP & Multicore Scheduling | **PARTIAL** | Logic validated in host OS tests (`arch_sched_test.ak`, `phase35_sched_ipc_sys_test.ak`); live multi-vCPU AP startup awaits QEMU |
| PCI Multi-Bus & 64-bit BAR >4 GiB | **PASS (unit)** | Validated in `security06_test.ak`; flat byte arena avoids compiler struct-array stride quirk |
| NVMe Controller Init & DMA Bounds | **PASS (unit)** / **BLOCKED (live)** | `CAP.TO`/`MPSMIN`/`CSTS.CFS`, DMA alignment, CQE `CID` checks unit-tested; live NVMe QEMU/hardware test blocked |
| AHCI / ATA / FAT32 / AKFSv4 | **PASS (unit)** / **BLOCKED (live)** | Unit tests pass (`drivers_fs_test.ak`, `fat32_persist_test.ak`, `phase68_storage_drv_net_test.ak`) |
| e1000 / DHCP / DNS / TCP | **PASS (unit)** / **BLOCKED (live)** | Unit tests pass (`net_sys_gui_test.ak`); on-wire SLIRP/NIC test awaits QEMU |
| TLS 1.3 + X.509 (Mbed TLS v3.6.2) | **PASS (host-linked)** / **BLOCKED (in-kernel live)** | Linked directly into `aksum-kernel.elf` with SMP spinlocks & TCP BIO callbacks; 11/11 TLS 1.3/X.509 gates pass on host sockets; live in-kernel handshake awaits QEMU |
| Physical Hardware (UEFI/BIOS PC) | **BLOCKED** | Not yet executed on real hardware |

---

## 3. Non-Destructive Bootable USB Preparation (After Limine + `xorriso` Wrapping)

On a workstation with `xorriso`, `limine`, `dosfstools`, and `mtools`:

1. Verify `aksum-kernel.elf` SHA-256 matches Section 1.
2. Wrap ISO with El-Torito BIOS + UEFI boot images and verify with `./c-compiler/build/aksum os validate-boot --dir os`.
3. Identify a **spare** USB drive carefully using `lsblk` (never target an OS/data disk).
4. Write the wrapped ISO only to the verified spare device:
   ```bash
   sudo dd if=os/target/aksum-os.iso of=/dev/sdX bs=4M status=progress conv=fsync
   sync
   ```
5. Disable Secure Boot temporarily in target UEFI firmware (OS 0.7 is unsigned). Do not alter existing partition tables or internal drives.

---

## 4. Serial Debugging & Diagnostics

- **QEMU serial:** `-serial stdio -display none -no-reboot`
- **Physical hardware:** Connect a 3.3 V USB-to-UART adapter to COM1 (`0x3F8`, `115200 8N1`).
- **Key shell diagnostic commands once booted:** `pci`, `nvme`, `sec05`, `sectest`, `tls_status`, `tcp_srv`, `bench05`.
- **Known limitation on QEMU/hardware without RTC:** `tls_status` reads CMOS RTC epoch; if RTC is unset or pre-2020, X.509 validity checks will reject certificates as not-yet-valid or expired (expected fail-closed behavior).

---

## 5. Recovery & Fallback

- Keep internal storage untouched during initial testing; AKSUM OS does not automatically format disks.
- If a UEFI system hangs before serial output, re-test with CSM/Legacy BIOS disabled vs enabled, capture firmware version + PCI device IDs (`lspci -nn`), and boot the host back into its primary OS by removing the USB device.
- Keep a known-good OS 0.6/0.7 ELF backup when iterating on kernel changes.
