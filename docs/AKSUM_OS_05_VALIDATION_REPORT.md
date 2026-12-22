# AKSUM OS 0.5 — Validation Report

**Execution Date:** 2026-12-22
**Environment:** Linux host, `qemu-system-x86_64` (TCG, `-cpu qemu64`, `-m 256M`), OVMF UEFI (`/usr/share/OVMF/OVMF_CODE.fd`), Limine `8.7.0`, `xorriso`.
**Preservation:** `.ኣክ` canonical extension, `selam_demo.ኣክ`, higher-half Limine kernel, ISO-9660 dynamic ELF64 loader, AKFSv4, TCP/IP retransmission, compiler, LSP, WASM, Studio, and distribution tooling all preserved.

---

## 1. Acceptance Gate Matrix (G1–G10)

| Gate | Requirement | Status | Evidence |
|---|---|---|---|
| **G1** | Two-vCPU boot (`-smp 2`, BIOS & UEFI) | `PASS` | `boot_a_smp2_bios.log` & `boot_c_smp2_uefi.log`: `cpus_online=2`, `[AKSUM OS 0.5.0] READY` |
| **G2** | Four-vCPU boot (`-smp 4`, BIOS) | `PASS` | `boot_b_smp4_bios.log`: `madt=1 lapics=4 ioapics=1 cpus_online=4`, `[AKSUM OS 0.5.0] READY` |
| **G3** | Real AP initialization (per-core GDT, TSS, IST1, IDT, LAPIC timer `0xEF`) | `PASS` | `[SMP-TEST] [PASS] cpus=2` (BIOS & UEFI) and `[SMP-TEST] [PASS] cpus=4`; every core recorded live timer ticks (`51–67`) |
| **G4** | Cross-core sync & synchronization (spinlock, atomic, mutex, barrier, deadlock inversion check) | `PASS` | 2-vCPU: `expected=10000 spin=10000 atomic=10000 mutex=10000 cpu_mask=0x3 contentions=3582`; 4-vCPU: `expected=20000 spin=20000 atomic=20000 mutex=20000 cpu_mask=0xf contentions=4314`; `[LOCK-ORDER] inversion_caught=1 violations=1` |
| **G5** | Real cross-core migration with `IPI_VEC_RESCHED` | `PASS` | 2-vCPU: `[MIGRATE] trace=0->1 [PASS]`, `cpu[1] ipi_rx=1`; 4-vCPU: `[MIGRATE] trace=0->1->2->3 [PASS]`, `cpu[1..3] ipi_rx=1` |
| **G6** | Storage drivers (AHCI SATA + NVMe PCIe, R/W integrity, bounds guard) | `PASS` (BIOS); `PARTIAL` (UEFI NVMe) | BIOS 2- & 4-vCPU: `[AHCI] present=1 ver=0x10000 sectors=4096 model=QEMU HARDDISK [PASS]`, `[NVME] present=1 ver=0x10400 sectors=4096 model=QEMU NVMe Ctrl [PASS]`, `[STORAGE05] 2/2 [PASS]`. UEFI OVMF: AHCI ready; NVMe logged `stage=1` graceful fallback |
| **G7** | DHCP lease (RFC-2131) & DNS A-record resolution (RFC-1035) | `PASS` | `[DHCP] LEASE ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3 lease_s=86400 [PASS]`; `[DNS] RESOLVED aksum.local -> 10.0.2.42 [PASS]` via live wire proxy with `0xC00C` compression pointer |
| **G8** | TCP server (`listen`/`accept`) with 3 simultaneous concurrent clients & `FIN` teardown | `PASS` | `[TCP-SRV] accepted=3 echoed=3 closed=3 [PASS]`; host threads verified `AKSUM05-SRV:CLIENT-0`, `CLIENT-1`, `CLIENT-2` |
| **G9** | TLS 1.3 & X.509 certificate verification | `NOT IMPLEMENTED` / `PARTIAL` | No custom TLS invented. `tls_status` reports honestly that ChaCha20 CSPRNG/SHA-256/HMAC-SHA256/Ed25519 curve checks exist, while full TLS 1.3 requires linking a reviewed external TLS library |
| **G10** | Security architecture (`sec05`) + OS 0.4 & full ecosystem regressions | `PASS` | `[SEC05] 6/6 [PASS]`, `[SECTEST] 8/8 [PASS]`, `[FSTEST] 7/7 [PASS]`, `[PROC10] 10/10 leak_pages=0 [PASS]`, 5 dynamic ISO ELFs, `tcp` + `tcp_loss` (`retx=2 bad=0`), persist across BIOS/UEFI, Limine validation, `47/47` C tests, `47/47` ASan/UBSan, `repro-check`, `8/8` OS unit tests, tooling/LSP/WASM/Studio/`npm test`/dist E2E, W^X `0` RWX |

**Physical bare-metal hardware boot:** `NOT IMPLEMENTED` (validated strictly in QEMU virtual hardware).

---

## 2. Exact Commands Executed

```bash
./c-compiler/build/aksum os build --dir os
python3 os/scripts/test_os05_qemu.py
make -C c-compiler test
make -C c-compiler test-san
make -C c-compiler repro-check
LIMINE_DIR=/tmp/limine ./c-compiler/build/aksum os validate-boot --dir os --iso os/target/aksum-os-0.5-bootable.iso
LIMINE_DIR=/tmp/limine ./c-compiler/build/aksum os test --dir os
bash tests/test_tooling_v2.sh
node tests/lsp_e2e.test.mjs
node tests/wasm_e2e.test.mjs
node tests/test_studio_e2e.mjs
npm test
bash tests/test_distribution_e2e.sh
```

---

## 3. Verbatim Key VM Logs

### Boot A — 2-vCPU BIOS (`os/target/logs_05/boot_a_smp2_bios.log`)
```text
[BOOT] SMP + ACPI MADT ready (madt=1 lapics=2 ioapics=1 cpus_online=2)
[AHCI] Ready port=0 sectors=4096 model=QEMU HARDDISK
[NVME] Ready sectors=4096 model=QEMU NVMe Ctrl
[AKSUM OS 0.5.0] READY. SMP + AHCI/NVMe + ISO-ELF64 + DHCP/DNS/TCP-SRV + shell active.
[ACPI] madt_found=1 lapics=2 ioapics=1 lapic_phys=0x00000000fee00000
[SMP] cpus_detected=2 cpus_online=2 smp_active=1
[SYNC] expected=10000 spin=10000 atomic=10000 mutex=10000 cpu_mask=0x0000000000000003 contentions=3582 cycles=9973276
[LOCK-ORDER] inversion_caught=1 violations=1
[MIGRATE] trace=0->1 [PASS]
  cpu[0] lapic=0 online=1 ticks=51 ipi_rx=0 jobs=5000
  cpu[1] lapic=1 online=1 ticks=57 ipi_rx=1 jobs=5001
[SMP-TEST] [PASS] cpus=2
[AHCI] present=1 ver=0x0000000000010000 sectors=4096 model=QEMU HARDDISK
  [AHCI] rw_cycles=1798854 bounds_guard=1 [PASS]
[NVME] present=1 ver=0x0000000000010400 sectors=4096 model=QEMU NVMe Ctrl
  [NVME] rw_cycles=2070728 bounds_guard=1 [PASS]
[STORAGE05] 2/2 [PASS]
[DHCP] LEASE ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3 lease_s=86400 [PASS]
[TCP-SRV] accepted=3 echoed=3 closed=3 [PASS]
[SEC05] 6/6 [PASS]
[TLS] Status: PARTIAL/NOT IMPLEMENTED — ChaCha20 CSPRNG (RDRAND-seeded), SHA-256, HMAC-SHA256, and Ed25519 curve checks are active; full TLS 1.3 handshake/X.509 chain requires linking a reviewed external TLS library (no custom TLS invented).
```

### Boot B — 4-vCPU BIOS (`os/target/logs_05/boot_b_smp4_bios.log`)
```text
[BOOT] SMP + ACPI MADT ready (madt=1 lapics=4 ioapics=1 cpus_online=4)
[ACPI] madt_found=1 lapics=4 ioapics=1 lapic_phys=0x00000000fee00000
[SMP] cpus_detected=4 cpus_online=4 smp_active=1
[SYNC] expected=20000 spin=20000 atomic=20000 mutex=20000 cpu_mask=0x000000000000000f contentions=4314 cycles=140804766
[LOCK-ORDER] inversion_caught=1 violations=1
[MIGRATE] trace=0->1->2->3 [PASS]
  cpu[0] lapic=0 online=1 ticks=56 ipi_rx=0 jobs=5000
  cpu[1] lapic=1 online=1 ticks=67 ipi_rx=1 jobs=5001
  cpu[2] lapic=2 online=1 ticks=67 ipi_rx=1 jobs=5001
  cpu[3] lapic=3 online=1 ticks=67 ipi_rx=1 jobs=5001
[SMP-TEST] [PASS] cpus=4
[STORAGE05] 2/2 [PASS]
```

### Boot C — 2-vCPU UEFI/OVMF (`os/target/logs_05/boot_c_smp2_uefi.log`)
```text
[BOOT] SMP + ACPI MADT ready (madt=1 lapics=2 ioapics=1 cpus_online=2)
[AHCI] Ready port=0 sectors=4096 model=QEMU HARDDISK
[NVME] No NVMe namespace detected (stage=1 status=0x0000000000000000)
[SMP-TEST] [PASS] cpus=2
PERSIST05-BOOT-A
```

### Boot D — Wire Proxy Trace (`os/target/logs_05/wire_trace.log`, PCAP: `os/target/logs_05/tcp_loss.pcap`)
```text
[RX<-GUEST] len=42 ARP Request for 10.0.2.2
[TX->GUEST] len=60 ARP Reply 10.0.2.2 is 52:55:0a:00:02:02
[RX<-GUEST] len=71 DNS Query txid=0x18bb name=aksum.local
[TX->GUEST] len=87 DNS Reply aksum.local -> 10.0.2.42 (ptr 0xC00C)
[RX<-GUEST] len=54 TCP SYN 49152->18081 seq=249290574 [INTENTIONALLY DROPPED]
[RX<-GUEST] len=54 TCP SYN 49152->18081 seq=249290574 [RETRANSMIT RECEIVED]
[TX->GUEST] len=60 TCP SYN-ACK seq=1342181376 ack=249290575
[RX<-GUEST] len=54 TCP ACK 49152->18081 seq=249290575 ack=1342181377
[RX<-GUEST] len=73 TCP AP seq=249290575 len=19 [INTENTIONALLY DROPPED]
[RX<-GUEST] len=73 TCP AP seq=249290575 len=19 data=b'AKSUM04-RETX-PROOF\n' [RETRANSMIT RECEIVED]
[TX->GUEST] len=60 TCP ACK ack=249290594
[TX->GUEST] len=89 TCP PSH+ACK len=35 echo
[RX<-GUEST] len=54 TCP ACK 49152->18081 seq=249290594 ack=1342181412
[RX<-GUEST] len=54 TCP AF seq=249290594 ack=1342181412 [FIN RECEIVED]
[TX->GUEST] len=60 TCP FIN+ACK ack=249290595
[RX<-GUEST] len=54 TCP ACK 49152->18081 seq=249290595 ack=1342181413
```

---

## 4. Measured Benchmarks (`bench05` under QEMU TCG)

| Metric | 2-vCPU BIOS | 4-vCPU BIOS |
|---|---|---|
| `spinlock_10k_cycles` | `1,879,466` (`187` avg cycles/op) | `2,839,354` (`283` avg cycles/op) |
| `smp_stress` (`spin+atomic+mutex`, 5k/core) | `9,973,276` cycles (`contentions=3582`) | `140,804,766` cycles (`contentions=4314`) |
| `ahci_rw_cycles` (write+read+bounds) | `1,798,854` cycles | `3,441,276` cycles |
| `nvme_rw_cycles` (write+read+bounds) | `2,070,728` cycles | `2,688,670` cycles |
| `pmm_free_pages` (4 KiB pages) | `64,538` | `64,502` |
| `ctx_switches` / `irqs` | `236` / `473` | `136` / `272` |
| `e1000_frames` (`tx` / `rx`) | `11` / `14` | `0` / `0` |

---

## 5. Defects Found & Fixed During OS 0.5 Validation

1. **`&raw mut (*ptr).field` stack-copy bug:** Taking `&raw mut (*ptr).field` on a dereferenced struct pointer in AKSUM produced the address of a stack temporary instead of the actual field address. This broke `LimineSmpInfo.goto_address` AP wake-up (`cpus_online=1`), `LockOrderTracker.violations` (`0`), `Spinlock.contentions`, `KMutex.acquisitions`, and `SmpBarrier` counters. Fixed using explicit byte-offset pointer arithmetic in `os/src/main.ak` and `os/src/sched/sync.ak`.
2. **NVMe DMA queue misalignment (`stage=2`):** Compiler `@align(4096)` aligned BSS arrays relative to contribution start rather than virtual address (`0x...170`), violating NVMe's 4 KiB page-alignment requirement for `ASQ`/`ACQ`. Sized all AHCI/NVMe DMA buffers to `8192` bytes and rounded each VA up to a `4096`-byte boundary before translating VA→PA.
3. **Zero cycle counters (`cpu_rdtsc()`):** `cpu_rdtsc()` used `rdmsr(0x10)` which returned `0` under QEMU TCG; switched to the native `rdtsc()` intrinsic.
4. **Non-monotonic `g_smp_cmd` tag & missing `unsafe` on `halt_forever()`:** Added monotonic `g_smp_seq` and wrapped `halt_forever()` inside `unsafe` in `ap_kernel_main`.

---

## 6. Artifact Digests & Regression Summary

- `os/target/aksum-kernel.elf` (`598,016` B): `8341d62841a3800b14e718289ba4d70577ecaae4015f3c03a94aa7974149f300`
- `os/target/aksum-os-0.5-bootable.iso` (`4,593,664` B): `a58444f9e19cde151450e0625f9f079aab0860e0cd5726a7001c3f6d10b5c321`
- `os/target/logs_05/tcp_loss.pcap` (`1,413` B): `3e5afab989d8b4e168492a69a9aaafb8538d6d84e4d6537e441f50ae003fabab`
- C compiler tests: `47/47 PASS`; ASan/UBSan: `47/47 PASS`; `repro-check`: bit-exact `PASS`
- OS unit tests: `8/8 PASS`; Limine `validate-boot`: `PASS`
- Tooling v2 / LSP E2E / WASM E2E / Studio E2E / `npm test` / Distribution E2E: all `RC=0`
- W^X audit: `kernel_rwx=0`, `userspace_elfs=21`, `userspace_rwx=0`

---

## 7. Remaining Limitations

- **TLS 1.3 / X.509 (`G9`):** Not implemented (requires linking an audited external TLS library).
- **Physical bare-metal boot:** Not executed in this virtualized environment.
- **UEFI OVMF NVMe detection:** Reports `stage=1` under OVMF (AHCI works on both BIOS and UEFI; NVMe passes on BIOS).
- **`RDRAND` under QEMU TCG:** `rdrand=0` with `-cpu qemu64`; ChaCha20 CSPRNG falls back cleanly to seeded entropy.
