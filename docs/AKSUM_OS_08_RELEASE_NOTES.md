# AKSUM OS 0.8 — Release Notes (Release Candidate)

**QEMU Release Candidate Status:** **PASS** (BIOS + UEFI/OVMF live boot, 2/4-vCPU SMP, NVMe/AHCI, AKFSv4 persistence, live in-kernel TLS 1.3 + X.509)  
**Physical Hardware Status:** **BLOCKED** (no physical test machine attached; separate from QEMU qualification)

---

## Key Changes & Fixes in OS 0.8

1. **Restored Full Live Execution Environment**
   - Installed Debian 12 packages: `qemu-system-x86` (`7.2.22`), `ovmf`, `xorriso` (`1.5.4`), `mtools` (`4.0.32`), `dosfstools`, `gdisk` (`1.0.9`).
   - Installed Limine `8.7.0` binary release + compiled host CLI in `/opt/limine` (tarball SHA-256 verified).
   - Produced and validated both `os/target/aksum-os.iso` (`4,866,048` B, hybrid El-Torito BIOS+UEFI ISO) and `os/target/aksum-os-disk.img` (`64` MiB GPT+FAT32 ESP+Limine disk image).

2. **Fixed Real UEFI/OVMF NVMe 64-bit BAR0 (>4 GiB) Page Fault**
   - Live UEFI/OVMF testing caught a real `#PF` at `cr2=0xffff80e000000000` inside `nvme_init`.
   - Added `kernel_ensure_mmio_mapped()` in `os/src/main.ak` to map unmapped PCI MMIO BAR pages with uncacheable `PWT|PCD|NX` attributes before `nvme_init()`. Both UEFI/OVMF 2-vCPU and 4-vCPU now initialize NVMe cleanly and pass `[STORAGE05] 2/2 [PASS]`.

3. **Live In-Kernel TLS 1.3 + X.509 Validation Over Intel e1000 + TCP/SLIRP**
   - Updated `tcp_poll_one()` in `os/src/net/tcp_live.ak` to demux packets across all active sockets in `mgr.socks[]`.
   - Added `tls_clear_ca`, `tls_load_ca`, `tls_run <port> <host>`, and `tls_conc <port> <host>` in `os/src/main.ak` backed directly by the linked Mbed TLS v3.6.2 bundle (zero hardcoded certs/keys).
   - Fixed `con_i32()` sign formatting for negative Mbed TLS error codes and increased COM1 PEM receive idle wait with `hlt`.
   - Added `os/scripts/test_os08_qemu_e2e.py`, which passed **all 6/6 live in-kernel TLS 1.3 + X.509 gates** (empty CA rejection, valid TLS 1.3 chain + encrypted echo `TLS1-3-AES-256-GCM-SHA384`, hostname mismatch rejection, untrusted CA rejection, expired cert rejection, and `3/3` concurrent TLS 1.3 sessions with `corrupt=0` and `heap_delta=0`) under **both BIOS and UEFI/OVMF**.

4. **Regression Suites (All Passing)**
   - `aksum os test --dir os`: `12/12 PASS` (preserving `.ኣክ` canonical extension in `runtime_validation_test.ኣክ`)
   - `LIMINE_DIR=/opt/limine aksum os validate-boot --dir os`: `PASS`
   - `make -C c-compiler test` & `test-san`: `47/47 PASS` each
   - `bash os/scripts/run_tls13_verification.sh`: `11/11 PASS`
   - `npm test`: `12/12` Studio conformance + `1/1` Ed25519 registry E2E `PASS`
   - Web app build & lint (`tsc --noEmit`): `PASS`

---

## Remaining Limitations

- Physical hardware qualification has not been executed (`BLOCKED` — no physical PC attached).
- Kernel images are unsigned (Secure Boot must be disabled during physical testing).
- Only Intel `e1000` is currently supported for live networking (no VirtIO-net/Realtek/Wi-Fi drivers yet).
- `.git` metadata is absent in this container workspace; all artifact SHA-256 hashes are recorded in `docs/AKSUM_OS_08_VALIDATION_REPORT.md`.
