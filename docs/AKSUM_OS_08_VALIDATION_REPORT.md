# AKSUM OS 0.8 — Validation Report

**QEMU Qualification Status:** **PASS (BIOS + UEFI/OVMF Release Candidate)**  
**Physical Hardware Qualification Status:** **BLOCKED** (no physical target machine attached; reported separately from QEMU)  
**Date:** 2026-12-22  
**Workspace:** `/app/applet` (note: `.git` repository metadata is absent in this container environment)  
**Canonical Source Extension:** `.ኣክ` preserved (including `os/tests/runtime_validation_test.ኣክ` and `npm test` Ge'ez samples)

---

## 1. Qualification Gate Summary

| Gate | Status | Evidence |
|---|---|---|
| Host Execution Toolchain (`qemu`, `OVMF`, `xorriso`, `Limine`, `mkfs.fat`, `mtools`, `sgdisk`) | **PASS** | Installed via Debian 12 `apt-get` + Limine v8.7.0 binary tarball |
| Hybrid BIOS/UEFI ISO (`target/aksum-os.iso`) | **PASS** | `4,866,048` B; El-Torito BIOS + UEFI catalog, GPT ESP, `validate-boot: PASS` |
| GPT+ESP Raw Disk Image (`target/aksum-os-disk.img`) | **PASS** | `64 MiB`, FAT32 ESP `AKSUMESP`, `BOOTX64.EFI`, `limine-bios.sys`, booted live under UEFI/OVMF 4-vCPU |
| Live QEMU BIOS Boot (2-vCPU & 4-vCPU) | **PASS** | `SMP-TEST [PASS]`, `STORAGE05 2/2 [PASS]`, `SECTEST 8/8 [PASS]`, `SEC05 6/6 [PASS]`, `DHCP [PASS]` |
| Live QEMU UEFI/OVMF Boot (2-vCPU & 4-vCPU, ISO & GPT disk) | **PASS** | `SMP-TEST [PASS]`, `STORAGE05 2/2 [PASS]` (NVMe BAR0 >4 GiB mapped!), `SECTEST 8/8 [PASS]`, `SEC05 6/6 [PASS]` |
| SMP AP Startup, IPI, Cross-Core Sync & Migration | **PASS** | 2-vCPU (`10000/10000`), 4-vCPU (`20000/20000`, `cpu_mask=0x0f`, `trace=0->1->2->3`, `ipi_rx=1`) |
| NVMe & AHCI Live Discovery and R/W | **PASS** | Real `QEMU NVMe Ctrl` (v1.4, 32768 sectors) & `QEMU HARDDISK` AHCI port 5 (32768 sectors), bounds guard `1` |
| AKFSv4 Persistence Across Reboot | **PASS** | Boot 1 formatted & persisted `/persist.txt` (`seq=3`); Boot 2 mounted, read `AKFS-PERSIST-OK-08`, `fsck repaired=0` |
| Live In-Kernel TLS 1.3 + X.509 over BIOS & UEFI (`e1000`+TCP) | **PASS** | Both `tls` (BIOS) and `tls_uefi` (OVMF) passed 6/6 gates including `ok=3/3` concurrent TLS 1.3 sessions, `corrupt=0`, `heap_delta=0` |
| OS Unit & Integration Suite (12 tests) | **PASS** | `12 passed, 0 failed (total 12)` |
| Compiler Unit + ASan/UBSan Suites | **PASS** | `47/47 PASS` (`make -C c-compiler test` & `test-san`) |
| Host-Linked Mbed TLS v3.6.2 Suite | **PASS** | `11/11 PASS` (`failures=0`, `delta=0`, `corrupt=0`) |
| Studio Conformance & Ed25519 Registry E2E | **PASS** | `12/12` conformance + `1/1` Ed25519 HTTP registry E2E |
| Web Application Build & Lint | **PASS** | `compile_applet` + `lint_applet` (`tsc --noEmit`) |
| Physical Hardware Boot & Qualification | **BLOCKED** | No physical target machine attached |

Status legend: `PASS`, `FAIL`, `BLOCKED`, `PARTIAL`, `NOT IMPLEMENTED`.

---

## 2. Host Dependency Versions & Install Commands

OS: `Debian GNU/Linux 12 (bookworm)`

```bash
DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
  qemu-system-x86 ovmf xorriso mtools dosfstools gdisk
```

Limine v8.7.0 installed to `/opt/limine` (`/usr/local/bin/limine` symlink) from `https://github.com/limine-bootloader/limine/archive/refs/heads/v8.x-binary.tar.gz` (SHA-256: `7f2b7d510bfdac60603daf08623b6982f395cf6dd5fdc60c193af976d29c9383`), host CLI compiled with `gcc -O2 /opt/limine/limine.c -o /opt/limine/limine`.

| Tool | Exact Version |
|---|---|
| `qemu-system-x86_64` | `7.2.22 (Debian 1:7.2+dfsg-7+deb12u18+b3)` |
| `OVMF` | `/usr/share/OVMF/OVMF_CODE.fd` (1,966,080 B) |
| `xorriso` | `1.5.4` |
| `limine` | `8.7.0` |
| `sgdisk` | `1.0.9` |
| `mdir` (`mtools`) | `4.0.32` |

---

## 3. Build Artifacts & SHA-256 Checksums

```text
78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd  os/target/aksum_mbedtls_bundle.o
f662fcf7d0b41b37e6b08c0e7456b1e4479df4b8cf1a978d4f72ad7b843f86a6  os/target/aksum-kernel.elf
d695e89b04344f71476ce3029475ba1398be6cfe94f5e21aa5a7f49818b822a7  os/target/aksum-os.iso
aa06c1b1b09974099d7c9b7385a79ff5748c53f49998b7862b3df3a0c182058e  os/target/aksum-os-disk.img
815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56  c-compiler/build/aksum
f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8  /tmp/mbedtls-3.6.2.tar.gz
7f2b7d510bfdac60603daf08623b6982f395cf6dd5fdc60c193af976d29c9383  /tmp/limine-v8.tar.gz
```

Kernel ELF (`os/target/aksum-kernel.elf`, `1,011,824` B, entry `0xffffffff80000000`, `limine=yes`):

```text
  LOAD  0x001000  0xffffffff80000000  0x0cfdda  R E  .text
  LOAD  0x0d1000  0xffffffff800d0000  0x00b376  R    .rodata
  LOAD  0x0dd000  0xffffffff800dc000  0x50b000  RW   .limine_requests .data .bss
```

---

## 4. Real Defects Caught & Fixed by Live QEMU Testing

1. **UEFI/OVMF NVMe 64-bit BAR0 >4 GiB Page Fault (`cr2=0xffff80e000000000`):**
   - OVMF placed NVMe MMIO BAR0 above 4 GiB (`0xe0_0000_0000`), which Limine's default HHDM page tables did not map.
   - Added `kernel_ensure_mmio_mapped(phys_base, page_count, pmm, hhdm_off)` in `os/src/main.ak` to map unmapped PCI MMIO BAR pages with `PTE_WRITABLE | PTE_NX | 0x18` (`PWT|PCD` uncacheable MMIO) and `invlpg` before calling `nvme_init(...)`.
   - Verified live under UEFI/OVMF 2-vCPU & 4-vCPU (both ISO and GPT disk image): `[NVME] Ready sectors=32768 model=QEMU NVMe Ctrl` and `[STORAGE05] 2/2 [PASS]`.
2. **Concurrent TCP Segment Demuxing (`os/src/net/tcp_live.ak`):**
   - `tcp_poll_one()` previously dropped incoming segments belonging to sibling sockets while polling a single `fd`. Updated it to demux across all active sockets in `mgr.socks[0..TCP_MAX_SOCKETS]`, enabling real `3/3` simultaneous in-kernel TLS 1.3 sessions.
3. **Signed `i32` Serial Formatting & COM1 PEM Load Wait (`os/src/main.ak`):**
   - Fixed `con_i32()` so negative Mbed TLS error codes print as `-9984` instead of `4294957312`, and switched `shell_tls_load_ca()` idle wait to `hlt` so full PEM certificate bundles load cleanly over COM1.
4. **Live In-Kernel TLS 1.3 Commands (`os/src/main.ak`, `os/src/arch/x86_64/asm_bridge.ak`):**
   - Declared the linked `aksum_tls_*` shim API and added `tls_clear_ca`, `tls_load_ca`, `tls_run <port> <host>`, and `tls_conc <port> <host>` with zero hardcoded certificates or keys.

---

## 5. Verbatim Live QEMU Evidence

### 5.1 Image Validation (`aksum os validate-boot --dir os` & `xorriso`)

```text
Limine boot validation: PASS
  BIOS cd  : /opt/limine/limine-bios-cd.bin
  BIOS sys : /opt/limine/limine-bios.sys
  UEFI cd  : /opt/limine/limine-uefi-cd.bin
  BOOTX64  : /opt/limine/BOOTX64.EFI

El Torito boot img :   1  BIOS  y   none  0x0000  0x00      4        1474  /boot/limine/limine-bios-cd.bin
El Torito boot img :   2  UEFI  y   none  0x0000  0x00   5760          32  /boot/limine/limine-uefi-cd.bin
```

ISO files: `/EFI/BOOT/BOOTX64.EFI`, `/boot/aksum-kernel.elf`, `/boot/limine/limine-bios-cd.bin`, `/boot/limine/limine-bios.sys`, `/boot/limine/limine-uefi-cd.bin`, `/boot/limine/limine.conf`.

### 5.2 UEFI/OVMF 4-vCPU Boot from GPT+ESP Disk Image (`os/target/aksum-os-disk.img`)

```text
[BOOT] SMP + ACPI MADT ready (madt=1 lapics=4 ioapics=1 cpus_online=4)
[AHCI] Ready port=5 sectors=32768 model=QEMU HARDDISK
[NVME] Ready sectors=32768 model=QEMU NVMe Ctrl
[NET] Intel e1000 ready (mac=52:54:00:12:34:56)
[SMP] cpus_detected=4 cpus_online=4 smp_active=1
[SYNC] expected=20000 spin=20000 atomic=20000 mutex=20000 cpu_mask=0x000000000000000f contentions=167 cycles=22169152
[LOCK-ORDER] inversion_caught=1 violations=1
[MIGRATE] trace=0->1->2->3 [PASS]
[SMP-TEST] [PASS] cpus=4
[STORAGE05] 2/2 [PASS]  (AHCI rw_cycles=1688394, NVME rw_cycles=2637834, bounds_guard=1)
[SECTEST] 8/8 [PASS]
[SEC05] 6/6 [PASS]
spinlock_10k_cycles=1978494 avg_cycles=197 pmm_free_pages=61957 ctx_switches=188 irqs=376
```

### 5.3 BIOS 4-vCPU Boot (`os/target/aksum-os.iso`)

```text
[BOOT] SMP + ACPI MADT ready (madt=1 lapics=4 ioapics=1 cpus_online=4)
[AHCI] Ready port=5 sectors=32768 model=QEMU HARDDISK
[NVME] Ready sectors=32768 model=QEMU NVMe Ctrl
[NET] Intel e1000 ready (mac=52:54:00:12:34:56)
[SYNC] expected=20000 spin=20000 atomic=20000 mutex=20000 cpu_mask=0x000000000000000f contentions=332 cycles=21526786
[MIGRATE] trace=0->1->2->3 [PASS]
[SMP-TEST] [PASS] cpus=4
[STORAGE05] 2/2 [PASS]  (AHCI rw_cycles=2012188, NVME rw_cycles=1830474, bounds_guard=1)
[SECTEST] 8/8 [PASS]
[SEC05] 6/6 [PASS]
```

### 5.4 AKFSv4 Persistence Across Two Separate QEMU Boots

```text
Boot 1: [AKFS] Formatted new AKFSv4 persistent ATA disk (sectors=32768)
        [AKFS] persisted 18 B to /persist.txt
        [AKFS] synced (seq=3 files=1)
Boot 2: [AKFS] Mounted existing ATA disk (loaded 1 persistent file(s), seq=3)
        ls  -> /motd (35 B)  /persist.txt (18 B)
        cat -> AKFS-PERSIST-OK-08
        [AKFS] fsck complete (repaired=0 files=1 seq=3)
```

### 5.5 Live In-Kernel TLS 1.3 + X.509 (`os/scripts/test_os08_qemu_e2e.py`)

Both BIOS (`EXIT=0`) and UEFI/OVMF (`EXIT=0`) passed all gates over Intel `e1000` + TCP/SLIRP against real OpenSSL-generated ECDSA P-256 chains (`TLSv1.3` only):

```text
BIOS:
  [DHCP] LEASE ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3 lease_s=86400 [PASS]
  empty_ca_rejected          : PASS (rc=-9984, heap_before=448, heap_after=448, corrupt=0)
  ca_load                    : CA loaded bytes=619
  valid_tls13                : PASS (rc=0, ver=TLSv1.3, cipher=TLS1-3-AES-256-GCM-SHA384, rx=20, data=ACK:AKSUM-OS-08-LIVE, heap_peak=56464, corrupt=0)
  hostname_mismatch_rejected : PASS (rc=-9984, vflags=0x0000000000000004)
  untrusted_ca_rejected      : PASS (rc=-9984, vflags=0x0000000000000008)
  expired_cert_rejected      : PASS (rc=-9984, vflags=0x0000000000000001)
  concurrent_3_sessions      : PASS (ok=3/3, ver=TLSv1.3, cipher=TLS1-3-AES-256-GCM-SHA384, heap_before=448, heap_after=448, corrupt=0)

UEFI/OVMF:
  [DHCP] LEASE ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3 lease_s=86400 [PASS]
  empty_ca_rejected          : PASS (rc=-9984)
  valid_tls13                : PASS (rc=0, ver=TLSv1.3, cipher=TLS1-3-AES-256-GCM-SHA384, rx=20, data=ACK:AKSUM-OS-08-LIVE, heap_peak=56448, corrupt=0)
  hostname_mismatch_rejected : PASS (rc=-9984, vflags=0x0000000000000004)
  untrusted_ca_rejected      : PASS (rc=-9984, vflags=0x0000000000000008)
  expired_cert_rejected      : PASS (rc=-9984, vflags=0x0000000000000001)
  concurrent_3_sessions      : PASS (ok=3/3, ver=TLSv1.3, cipher=TLS1-3-AES-256-GCM-SHA384, heap_before=448, heap_after=448, corrupt=0)
```

---

## 6. Known Limitations

- `dns_test` targets host `10.0.2.2:5353` which has no DNS listener running in default QEMU SLIRP (expected; DHCP returned `dns=10.0.2.3`).
- `xorriso` emits a benign GPT backup-header note (`Implausible array LBA 9421`) after `limine bios-install` embeds BIOS stages; both QEMU BIOS and OVMF UEFI boot the ISO cleanly.
- Physical hardware qualification remains `BLOCKED` (no physical test PC attached).
- `.git` metadata is absent in `/app/applet`; artifact provenance is tracked via SHA-256 checksums above.
