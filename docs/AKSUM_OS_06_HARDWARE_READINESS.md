# AKSUM OS 0.6 — Physical Hardware Qualification & Readiness Plan

**Status:** `BLOCKED` (no physical x86-64 test machine, USB flash media, serial cable, or QEMU/OVMF virtualization host available inside this build container).

> **Safety Rule:** Never target production disks or overwrite an existing OS drive. Always confirm the removable USB device path (`lsblk -d -o NAME,SIZE,MODEL,TRAN,RM`) before writing.

## 1. Hardware Inventory Checklist (Fill In On Test Host)

| Subsystem | Fields to Record | Expected Compatibility |
|---|---|---|
| CPU / ISA | Vendor, model, cores/threads, `lm`, `nx`, `sse2`, `rdrand`, `rdtsc`, `x2apic`, `tsc_deadline` | x86-64-v1+ required; `rdrand` recommended for hardware CSPRNG |
| Firmware / ACPI | Vendor/version, BIOS vs UEFI 2.x, Secure Boot state, RSDP v1/v2, XSDT, MADT, MCFG | Disable Secure Boot for unsigned dev builds; record `RSDT`/`XSDT` & LAPIC IDs |
| RAM | Total MiB/GiB, usable E820/Limine regions, highest physical address | Minimum 256 MiB recommended (kernel + TLS 4 MiB arena + DMA buffers) |
| Storage (SATA / NVMe) | Controller VID:DID, class/subclass/prog_if, PCI bus:dev.fn, BAR0 (32-bit vs 64-bit >4 GiB), sector size (512/4K), namespace size | AHCI `01:06:01`, NVMe `01:08:02` (multi-bus PCI bridge scan enabled in 0.6) |
| PCI / PCIe | Full `lspci -nn -vv`, bridges (`06:04`), MSI/MSI-X/PCIe capabilities | Record secondary bus numbers behind PCI-to-PCI bridges |
| Ethernet | VID:DID, chipset (Intel e1000 `8086:100E`, VirtIO-Net `1AF4:1000`, etc.), link speed | Real e1000 supported in kernel; other NICs require additional drivers |
| USB | Controller type (xHCI/EHCI), keyboard boot-protocol support | Use PS/2 keyboard or serial console until native xHCI HID driver is added |
| Display | GOP/VBE framebuffer resolution, pixel format, pitch, address | Linear 32-bpp framebuffer supported (Ethiopic UTF-8 console active) |
| Serial Console | COM1 `0x3F8` 115200 8N1 (RS-232 or USB-TTL / SOL / IPMI) | Primary headless debugging & log capture channel |

## 2. Building Bootable Media (On Host With `xorriso`, `limine`, Optional `mbedtls`)

1. Build freestanding Mbed TLS v3.6.2 (required for live TLS 1.3):
   ```bash
   # Place verified Mbed TLS v3.6.2 source (Apache-2.0) at /tmp/mbedtls_src
   bash os/scripts/build_mbedtls_freestanding.sh
   ```
2. Rebuild kernel and ISO:
   ```bash
   ./c-compiler/build/aksum os check --dir os
   ./c-compiler/build/aksum os build --dir os --force
   ```
   When `os/target/aksum_mbedtls_bundle.o` exists, `c-compiler/src/os_cmd.c` automatically links it into `os/target/aksum-kernel.elf`.
3. Install hybrid BIOS+UEFI Limine bootloader onto ISO (on a host with `xorriso` and `limine`):
   - Copy `limine-bios.sys`, `limine-bios-cd.bin`, `limine-uefi-cd.bin`, and `BOOTX64.EFI` into the ISO tree.
   - Generate hybrid ISO with `xorriso -as mkisofs` and run `limine bios-install <iso>`.
4. Non-destructive USB test media creation (verify device path twice!):
   ```bash
   lsblk -d -o NAME,SIZE,MODEL,TRAN,RM
   # Only write to confirmed removable USB drive (example: /dev/sdX):
   # sudo dd if=os/target/aksum-os.iso of=/dev/sdX bs=4M status=progress conv=fsync
   ```

## 3. Headless Qualification & Serial Debugging Procedure

1. Connect serial console at **115200 8N1** (`picocom -b 115200 /dev/ttyUSB0` or `screen /dev/ttyUSB0 115200`).
2. Boot test machine in **UEFI mode** (Secure Boot off) and capture full serial log from power-on.
3. Run built-in shell qualification commands:
   - `sysinfo` — confirm CPU, memory, APIC/SMP core count, firmware mode.
   - `pci` — verify all devices across bus 0 and bridged secondary buses (`01:08:02` NVMe, `01:06:01` AHCI, `02:00:00` NIC).
   - `storage05` — verify native `[NVME] Ready` (never accept fallback stage output as native NVMe pass; record `stage` & `detail` if absent).
   - `sectest` & `sec05` — confirm all kernel security regression checks pass.
   - `tls_status` — confirm Mbed TLS v3.6.2 link status and live CMOS RTC Unix epoch.
   - `bench05` — record raw cycle measurements for scheduling, context switch, heap allocation, and storage I/O.
4. Repeat in **Legacy BIOS mode** and compare `[NVME]` BAR0/stage output and `[BENCH05]` results.
5. Repeat QEMU automation matrix when host tools are available:
   ```bash
   python3 os/scripts/test_os06_qemu.py
   ```

## 4. Recovery Procedure

- **Hung boot / early panic:** Reset machine and inspect last `[BOOT]` / `CPU Exception` line over COM1 (`0x3F8`). Record `vector`, `err_code`, `rip`, `rsp`, `cr2`, `cr3`.
- **Storage error (`[NVME]` stage 1..12):** Record `stage` name and hex `detail` printed by `nvme_stage_name()`:
  - `1 NODEV_OR_BAD_BAR`: Check PCI bridge hierarchy and BAR0 encoding (`32-bit` vs `64-bit` >4 GiB).
  - `8 DMA_UNALIGNED`: Check queue page allocation alignment (`4096` bytes).
  - `9 DISABLE_TIMEOUT` / `2 ENABLE_TIMEOUT` / `10 CONTROLLER_FATAL_CFS`: Check `CAP.TO`, `CSTS`, and IOMMU/VT-d settings in BIOS.
  - `11 MPS_4K_UNSUPPORTED`: Controller requires >4 KiB host memory page size.
  - `12 CQE_CID_MISMATCH`: Completion queue out-of-sync or hardware DMA aliasing.
- **No disk modification risk:** Live ISO boots read-only from optical/USB media; do not pass internal NVMe/SATA drives as writable targets until read-only `IDENTIFY` + scratch test namespace succeeds.
