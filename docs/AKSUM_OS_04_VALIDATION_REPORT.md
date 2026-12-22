# AKSUM OS 0.4 — Validation Report

**Release:** AKSUM OS 0.4.0 (`x86-64` higher-half kernel, Limine v2)  
**Canonical Source Extension:** `.ኣክ` (preserved across userspace demos, tests, and compiler)  
**Validation Date:** 2026-12-22  
**Overall Automated & Virtualized Status:** **G1–G10 PASS** (physical bare-metal hardware boot remains **NOT IMPLEMENTED**)

## 1. Acceptance Gates (G1–G10)

| Gate | Requirement | Status | Key Evidence |
| :--- | :--- | :--- | :--- |
| **G1** | BIOS and UEFI boot operational | **PASS** | Both QEMU SeaBIOS (`bios_boot1`, `bios_boot2_persist`, `bios_tcp_loss`) and OVMF UEFI (`uefi_boot1`) reach `[AKSUM OS 0.4.0] READY.` and clean shutdown. |
| **G2** | 3+ independently compiled ELF64 apps dynamically load from ISO-9660 (`/apps/*.elf`) | **PASS** | `lsiso` listed 7 ELFs; 5 canonical `.ኣክ` ELFs (`selam_demo.elf`, `system_info.elf`, `memory_test.elf`, `process_test.elf`, `file_test.elf`) loaded from ATAPI ISO-9660, ran in Ring-3, exited `0`, and freed all pages (`pmm_delta=0` on every run). |
| **G3** | Live TCP connection (`SYN/SYN-ACK/ACK`) + bidirectional TX/RX vs host server | **PASS** | Real Linux `SOCK_STREAM` server on `127.0.0.1:18080` via QEMU SLIRP: `ESTABLISHED`, `TX bytes=24`, `RX bytes=38 data=HOST-TCP-ECHO:HELLO-FROM-AKSUM-OS-0.4`, `CLOSED (FIN/ACK) tx_segs=4 rx_segs=3 retx=0 bad=0 [PASS]`. |
| **G4** | Live TCP retransmission after packet loss + graceful `FIN` teardown | **PASS** | QEMU `-netdev socket` Ethernet-frame proxy intentionally dropped 1st `SYN` and 1st `PSH+ACK`. Guest retransmitted both (`retx=2 bad=0`), received `LOSS-PROXY-ECHO:AKSUM04-RETX-PROOF`, and completed `FIN`/`FIN+ACK`/`ACK` teardown. Wire trace & PCAP saved at `os/target/logs_04/tcp_loss.pcap`. |
| **G5** | Built-in Limine boot path validation (positive + negative/corrupted tests) | **PASS** | `aksum os validate-boot` passed 1/1 positive + 7/7 negative cases (`neg_missing_conf`, `neg_traversal_path`, `neg_bad_protocol`, `neg_missing_kernel`, `neg_corrupt_kernel`, `neg_truncated_iso`, `neg_iso_missing_uefi`). |
| **G6** | 10 independent user processes execute, isolate, account memory, reap with zero leak | **PASS** | `[PROC10] passed=10/10 leak_pages=0 [PASS]` (PIDs `7..16`, `ppid=1`, `mem=2p`, exit codes `10..19`). |
| **G7** | Filesystem persistence, hardening, corruption detection, and recovery | **PASS** | `[FSTEST] 7/7 [PASS]` (mkdir+`..` guard, concurrent multi-FD, unlink+root guard, AKFS create/mkdir/delete, LBA 17 backup SB recovery, torn inode CRC `fsck` repair, disk-full rejection). `/p04.txt` persisted `PERSIST04-BOOT1` across BIOS reboot (`bios_boot2_persist`) and UEFI boot (`uefi_boot1`), with `fsck` reporting `repaired=0 files=1`. |
| **G8** | Security regression tests (8 vectors incl. live Ring-3 `#PF`) | **PASS** | `[SECTEST] 8/8 [PASS]` (invalid syscall, bad/kernel/overflow pointers, W^X `mmap`/`mprotect`, 6/6 malformed ELF64 vectors, heap exhaustion/overflow, malformed Ethernet/IPv4/TCP packets, path traversal `..`, live Ring-3 kernel-write `#PF` isolated `rc=142`). |
| **G9** | OS 0.3 & full ecosystem regressions green | **PASS** | C compiler tests `47/47`, ASan/UBSan `47/47`, reproducible build bit-exact match, `aksum os test` `8/8`, tooling v2, LSP E2E, WASM E2E, Studio E2E, `npm test`, distribution E2E (`.tar.gz` + `.deb`), and W^X audit (`0` RWX on kernel and `21/21` userspace ELFs). |
| **G10** | Reproducible build, hardware readiness doc, and validation report | **PASS** | `docs/AKSUM_OS_04_HARDWARE_READINESS.md` and this report written with exact SHA-256 digests and verbatim executed logs. |

## 2. Key Artifacts & SHA-256 Digests

| Artifact | Size | SHA-256 |
| :--- | ---: | :--- |
| `os/target/aksum-kernel.elf` | `517,608` B | `c59f4b75b87bed91968e46883335db5799beeced281b06351faa96f33c96c2ea` |
| `os/target/aksum-os-0.4-bootable.iso` | `4,513,792` B | `af85bd08227220aae00145391a5ac4b8b969e53b0c868ce3c19e8a111b506c86` |
| `os/target/logs_04/tcp_loss.pcap` | `1,089` B | `23880fe31f82d0ac38f9b5a08a470483d49a0a6ffd41427f4204d4470ddd3176` |
| `c-compiler/build/aksum` (repro-checked) | — | `0f347315c453d2262b5b9177077b4c9703f10d48ffb5f907044e550fd5a2de9c` |
| `c-compiler/build/libaksum_rt.a` (repro-checked) | — | `cb290c708a5b5a18eddcf0948035494cd10bb5cda1d216d48fe64cf5650c2e98` |

## 3. Defects Found & Fixed During Live Validation

1. **TCP/ARP Polling Under QEMU `-netdev socket`:**
   - *Symptom:* Initial `tcp_loss` run failed with `TCP_ERR_ARP (-101)` despite the Ethernet proxy replying to the ARP request.
   - *Root Cause:* Two issues: (a) Python proxy sent 42-byte unpadded Ethernet frames (below Ethernet 60-byte minimum) without `TCP_NODELAY`; (b) tight `pause` busy-wait loops in `e1000_arp_resolve` and `tcp_live_*` exhausted spins before QEMU TCG yielded the BQL to poll host sockets.
   - *Fix:* Padded proxy TX frames to >=60 bytes with `TCP_NODELAY` in `os/scripts/test_os04_qemu.py`, and replaced tight `pause` loops in `os/src/drivers/e1000.ak` and `os/src/net/tcp_live.ak` with fast micro-poll bursts followed by real PIT-tick (`100 Hz`) `hlt` pacing and retries. Result: `tcp_loss` passed with exact 2-retransmission wire trace (`retx=2 bad=0`).
2. **ECMA-119 ISO Verifier Regression (`os_verify_iso9660`):**
   - *Symptom:* `test_v303_os_cli_and_iso` asserted failure after `find_limine_cd_files` began locating `/tmp/limine` and producing real El-Torito bootable ISOs via `xorriso`.
   - *Root Cause:* `os_verify_iso9660` in `c-compiler/src/os_cmd.c` assumed the Volume Descriptor Set Terminator was always at sector 17 (ignoring El-Torito Boot Record sector 17) and only checked uppercase 8.3 `/BOOT/AKSUM_KERNEL.ELF`.
   - *Fix:* Updated `os_verify_iso9660` to scan volume descriptors across sectors `16..31` for PVD (`0x01`) and Terminator (`0xFF`), zero-initialize `pvd` for `-Werror=maybe-uninitialized`, and resolve both `/boot/aksum-kernel.elf` (Rock Ridge) and `/BOOT/AKSUM_KERNEL.ELF` (8.3) via `iso_resolve_path`. Result: `47/47` C compiler tests + ASan/UBSan pass cleanly.

## 4. Verbatim Live Evidence Excerpts

### 4.1 TCP Packet-Loss Wire Trace (`os/target/logs_04/tcp_pcap_trace.log`)

```text
[RX<-GUEST] len=42 ARP Request for 10.0.2.2
[TX->GUEST] len=60 ARP Reply 10.0.2.2 is 52:55:0a:00:02:02
[RX<-GUEST] len=54 TCP SYN 49152->18081 seq=270544960 [INTENTIONALLY DROPPED]
[RX<-GUEST] len=54 TCP SYN 49152->18081 seq=270544960 [RETRANSMIT RECEIVED]
[TX->GUEST] len=60 TCP SYN-ACK seq=1342181376 ack=270544961
[RX<-GUEST] len=54 TCP ACK 49152->18081 seq=270544961 ack=1342181377
[RX<-GUEST] len=73 TCP AP seq=270544961 len=19 [INTENTIONALLY DROPPED]
[RX<-GUEST] len=73 TCP AP seq=270544961 len=19 data=b'AKSUM04-RETX-PROOF\n' [RETRANSMIT RECEIVED]
[TX->GUEST] len=60 TCP ACK ack=270544980
[TX->GUEST] len=89 TCP PSH+ACK len=35 echo
[RX<-GUEST] len=54 TCP ACK 49152->18081 seq=270544980 ack=1342181412
[RX<-GUEST] len=54 TCP AF seq=270544980 ack=1342181412 [FIN RECEIVED]
[TX->GUEST] len=60 TCP FIN+ACK ack=270544981
[RX<-GUEST] len=54 TCP ACK 49152->18081 seq=270544981 ack=1342181413
```

### 4.2 BIOS Boot 1 Key Output (`os/target/logs_04/bios_boot1.log`)

```text
[AKSUM OS 0.4.0] Booting x86-64 Higher-Half Kernel...
[ISO9660] Mounted optical volume (root_lba=19, vol_blocks=2204)
[NET] Intel e1000 ready (mac=52:54:00:12:34:56)
aksum> exec selam_demo.elf
[ELF] Loaded /apps/selam_demo.elf (19528 B, segs=3, pages=9, entry=0x0000000000400000, relocs=0)
ሰላም! AKSUM OS 0.2 Ring-3 .ኣክ መተግበሪያ (pid=2)
uname: AKSUM OS 0.4 x86_64
[ELF] PID=2 exit=0 pmm_delta=0
[PROC10] passed=10/10 leak_pages=0 [PASS]
[FSTEST] 7/7 [PASS]
[RING3-ISOLATED] Exception vec=14 cr2=0xffffffff80000000 err=0x0000000000000007 rip=0x000000000040000a -> terminating user process
[SECTEST] 8/8 [PASS]
[TCP] ESTABLISHED (SYN/SYN-ACK/ACK)
[TCP] TX bytes=24
[TCP] RX bytes=38 data=HOST-TCP-ECHO:HELLO-FROM-AKSUM-OS-0.4
[TCP] CLOSED (FIN/ACK) tx_segs=4 rx_segs=3 retx=0 bad=0 [PASS]
```

### 4.3 Kernel W^X Audit (`readelf -lW os/target/aksum-kernel.elf`)

```text
LOAD  0x001000 0xffffffff80000000 0x06dd3f 0x06dd3f R E 0x1000  (.text)
LOAD  0x06f000 0xffffffff8006e000 0x002708 0x002708 R   0x1000  (.rodata)
LOAD  0x072000 0xffffffff80071000 0x000120 0x0dc000 RW  0x1000  (.limine_requests .data .bss)
Userspace ELFs checked: 21, RWX violations: 0
```

## 5. Exact Commands Executed & Results

- `./c-compiler/build/aksum os build --dir os` — PASS (`517,608` B)
- `timeout 240 python3 os/scripts/test_os04_qemu.py` — PASS (`G1–G8` all PASS, exit `0`)
- `LIMINE_DIR=/tmp/limine ./c-compiler/build/aksum os validate-boot --dir os --iso os/target/aksum-os-0.4-bootable.iso` — PASS
- `make -C c-compiler && make -C c-compiler test` — PASS (`47/47`)
- `make -C c-compiler test-san` — PASS (`47/47` ASan/UBSan)
- `make -C c-compiler repro-check` — PASS (bit-exact `aksum` and `libaksum_rt.a`)
- `LIMINE_DIR=/tmp/limine ./c-compiler/build/aksum os test --dir os` — PASS (`8/8` incl. `runtime_validation_test.ኣክ`)
- `bash tests/test_tooling_v2.sh` — PASS
- `node tests/lsp_e2e.test.mjs` — PASS
- `node tests/wasm_e2e.test.mjs` — PASS
- `node tests/test_studio_e2e.mjs` — PASS
- `npm test` — PASS
- `bash tests/test_distribution_e2e.sh` — PASS (`.tar.gz` + `.deb`)

## 6. Remaining Limitations

- **Physical hardware boot:** `NOT IMPLEMENTED` (validated strictly on QEMU SeaBIOS and OVMF UEFI).
- **Networking:** TCP client-side only (`connect`/`send`/`recv`/`close`), static IP configuration, no DHCP/DNS/TLS/IPv6/server sockets, Intel `e1000` polling mode only.
- **Filesystem:** AKFSv4 is bounded to 16 inode slots / 460 B max payload per file; no indirect blocks or ext2/FAT32.
- **Storage & Peripherals:** Legacy IDE/ATAPI PIO only (no AHCI/NVMe/USB/GPU/audio).
- **SMP:** Single active CPU online (`CPUs online: 1`) in QEMU validation.
