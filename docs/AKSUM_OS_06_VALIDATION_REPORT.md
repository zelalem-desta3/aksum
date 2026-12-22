# AKSUM OS 0.6 — Security, TLS 1.3 & Hardware Qualification Report

Date: 2026-12-22
Workspace: `/app/applet` (note: no `.git` metadata present in workspace)

## 1. Environment & Toolchain Availability

- **Available:** `gcc`, `ld`, `as`, `ar`, `openssl`, `curl`, `python3`, `./c-compiler/build/aksum` (1,217,800 bytes), `readelf`.
- **Missing (environment blockers):** `qemu-system-x86_64`, `OVMF` (`OVMF_CODE.fd`), `xorriso`, `limine`, `clang`, `llc`, `gdb`, and Mbed TLS v3.6.2 source tree (`/tmp/mbedtls_src`).
- **Physical hardware:** None attached in this build container.
- No custom TLS cryptography was invented, and no QEMU/UEFI/TLS 1.3/hardware results were fabricated.

## 2. Acceptance Gates Summary (G1–G10)

| Gate | Requirement | Status | Evidence / Blocker |
|---|---|---|---|
| G1 | Preserve OS 0.5 build, `.ኣክ` extension, higher-half W^X ELF64 kernel | **PASS** | Resolved 3 baseline symbol collisions; `os check` passed; `target/aksum-kernel.elf` built (655,304 bytes, entry `0xffffffff80000000`, 3 PT_LOAD segments: `R E`, `R`, `RW` — zero `RWX`). |
| G2 | Full TLS 1.3 client/server & X.509 validation (reviewed library) | **BLOCKED** | Reviewed Mbed TLS v3.6.2 (Apache-2.0) freestanding bridge hardened (`os/third_party/mbedtls/aksum_tls_shim.c`), `aksum_libc_freestanding.c` compiles cleanly with `-Wall -Wextra` and passes 4/4 host unit tests, `os/src/main.ak` `tls_status` honestly reports `NOT LINKED / BLOCKED` with live RTC epoch. Missing `/tmp/mbedtls_src` prevents compiling `target/aksum_mbedtls_bundle.o` and executing live TLS 1.3 handshakes / cert rejection tests. |
| G3 | UEFI/OVMF NVMe compatibility & root-cause repair | **PARTIAL** | Fixed 32-bit vs 64-bit BAR0 decoding (>4 GiB BAR support for OVMF), multi-bus PCI-to-PCI bridge scanning (`pci_scan_all_buses`, 64-slot buffer), PCI capability discovery (`pci_find_capability`), 4 KiB DMA alignment validation, `CAP.TO`/`MPSMIN`/`CSTS.CFS` checks, reset verification, CQE `CID` matching, and explicit stage diagnostics (`nvme_stage_name`). Verified by `security06_test.ak`. Live BIOS/UEFI QEMU NVMe boot is **BLOCKED** (missing `qemu-system-x86_64`, `OVMF`, `xorriso`, `limine`). |
| G4 | Kernel security hardening & isolation | **PASS** | Hardened `kmalloc` overflow guard + `kheap_verify_integrity`, `vm_add_vma` overflow guard + `vm_mprotect` PT checks, `elf64_validate_user_ex` (`e_ehsize >= 64`, `PT_LOAD` overlap, stack/guard overlap, `dyn_off`/`rela_sz` overflows, relocation target writable/alignment bounds), syscall length caps & `euid == 0` checks on `SYS_KILL`/`SYS_SVCCTL`/`SYS_PKGCTL`/`SYS_SEC_AUDIT`, DHCP/DNS `ihl` `u64` underflow fixes, TCP RFC-5961 RST window & strict in-order payload seq check. Verified by `security06_test.ak` (PASS). |
| G5 | Networking security regression (TCP/DHCP/DNS/TLS limits) | **PARTIAL** | Fixed real `u64` underflow bugs in `os/src/net/dhcp_dns.ak` (`ihl > 20` options / truncated packets) and added TCP RST window + payload seq checks in `os/src/net/tcp_live.ak`. Live TLS 1.3 concurrent connection & packet-capture testing **BLOCKED** (missing QEMU + Mbed TLS source). |
| G6 | BIOS & UEFI regression + 2-vCPU / 4-vCPU SMP QEMU boot | **BLOCKED** | `os/scripts/test_os06_qemu.py` added and executed; exited cleanly with `"status": "BLOCKED", "reason": "Missing host tools: ['qemu-system-x86_64', 'xorriso', 'limine']"`. |
| G7 | Physical hardware qualification & readiness plan | **BLOCKED** | No physical machine available. Comprehensive non-destructive checklist, flashing guide, serial debug procedure, and recovery guide written to `/docs/AKSUM_OS_06_HARDWARE_READINESS.md`. |
| G8 | Host & kernel regression suites | **PARTIAL** | `os test --dir os`: **10 passed, 2 failed (total 12)** including `runtime_validation_test.ኣክ` (PASS), `phase12`, `phase35`, `phase68`, `fat32_persist`, `drivers_fs`, `arch_sched`, `net_sys_gui`, `mm`, and new `security06_test.ak` (PASS). The 2 failures (`tests/security_test.ak`, `tests/shell_apps_test.ak`) are pre-existing stale pre-0.5 test files referencing removed APIs (`vfs_set_security`, `syscall_attach_kernel`, `SYS_MEM_FREE`, legacy `AcpiInfo` fields). |
| G9 | Reliability & microbenchmarks (retained raw data) | **PARTIAL** | Host-measured `aksum_libc_freestanding` benchmarks captured (see Section 5). In-guest `bench05`, TLS handshake latency, and NVMe BIOS/UEFI throughput are **BLOCKED** without QEMU and Mbed TLS source. |
| G10 | Honest reporting & zero fabricated claims | **PASS** | All blockers, stale tests, unlinked TLS bundle, and missing hardware/QEMU tools documented verbatim. |

## 3. Exact Files Modified / Created

- **Baseline deduplication (fixing OS 0.5 compile errors):**
  - `os/src/sched/sync.ak` — renamed bounded semaphore to `SyncSemaphore`, `sync_sem_init`, `sync_sem_try_wait`, `sync_sem_post`.
  - `os/tests/phase35_sched_ipc_sys_test.ak` — updated callers to `SyncSemaphore`.
  - `os/src/fs/blk.ak` — renamed internal `BlkDevice` to `BlkSubDevice`.
  - `os/src/drivers/blk.ak` — imported `./ata.ak`, removed duplicate `ATA_CMD_*`, renamed private wait helpers to `blk_ata_wait_not_bsy` / `blk_ata_wait_drq`.
- **UEFI NVMe & PCI bridge support:**
  - `os/src/drivers/pci.ak` — added `PCI_CAP_ID_*`, `pci_decode_bar64`, `pci_enable_mem_bus_master`, `pci_find_capability`, `pci_scan_all_buses`.
  - `os/src/drivers/nvme.ak` — added `NVME_STAGE_*`, `nvme_validate_dma_pa`, `nvme_decode_bar0_phys`, `nvme_find_controller_pci`, `nvme_stage_name`, `nvme_reset_controller`, `CAP.TO`/`MPSMIN`/`CSTS.CFS` checks, and CQE `CID` verification.
- **Kernel security hardening:**
  - `os/src/mm/heap.ak` — `kmalloc` overflow guard and `kheap_verify_integrity` walker.
  - `os/src/mm/vm_adv.ak` — `vm_add_vma` `u64` wraparound guards and `vm_mprotect` intermediate PTE present/huge checks.
  - `os/src/sys/elf_loader.ak` — `e_ehsize >= 64`, `PT_LOAD` overlap rejection, user stack/guard overlap rejection, `dyn_off`/`rela_sz` overflow guards, and writable/aligned relocation target validation.
  - `os/src/net/dhcp_dns.ak` — `ihl >= 20` and packet offset bounds checks eliminating `u64` underflow on malformed IP-options/truncated packets, plus `rdlen` bounds check.
  - `os/src/net/tcp_live.ak` — `tcp_validate_rst_seq` (window check) and `tcp_validate_payload_seq` (strict in-order check).
  - `os/src/main.ak` — enlarged `g_pci_raw` to 1280 bytes (64 devices), switched to `pci_scan_all_buses`, added syscall length caps and `euid == 0` checks (`SYS_KILL` non-self, `SYS_SVCCTL`, `SYS_PKGCTL`, `SYS_SEC_AUDIT`), updated `shell_sectest` (7/7 ELF vectors + heap integrity), added explicit NVMe stage output, wired CMOS RTC epoch into `tls_status` with honest unlinked status.
- **TLS 1.3 bridge hardening (Mbed TLS v3.6.2, Apache-2.0):**
  - `os/third_party/mbedtls/aksum_tls_shim.c` — zeroize freed TLS heap payloads (`mbedtls_platform_zeroize`), fail closed on empty CA store (`MBEDTLS_ERR_X509_CERT_VERIFY_FAILED`), preserve non-EOF read errors instead of overwriting with `ret = 0`, added `aksum_tls_mix_entropy`.
- **Tests, scripts & documentation:**
  - `os/tests/security06_test.ak` (new)
  - `os/scripts/test_os06_qemu.py` (new)
  - `docs/AKSUM_OS_06_HARDWARE_READINESS.md` (new)
  - `docs/AKSUM_OS_06_VALIDATION_REPORT.md` (new)

## 4. Dependencies & Licenses

- **Mbed TLS v3.6.2** (integration shim in `os/third_party/mbedtls/`): Apache License 2.0. Source tarball is **not vendored** in this workspace and must be supplied at `/tmp/mbedtls_src` when running `os/scripts/build_mbedtls_freestanding.sh`.
- **Limine boot protocol** (`limine.conf` referenced by ISO builder): BSD-2-Clause. External `limine` binary not installed in this container.

## 5. Verification Commands & Verbatim Results

1. **Freestanding kernel check & build:**
   - `./c-compiler/build/aksum os check --dir os` -> `OS check passed: src/main.ak (target=x86_64-none-elf, freestanding=true, no_stdlib=true)`
   - `./c-compiler/build/aksum os build --dir os --force` -> `Built kernel ELF: target/aksum-kernel.elf (655304 bytes, entry=0xffffffff80000000, phdrs=3, shdrs=9, limine=yes)`, `Built ECMA-119 ISO-9660 image: target/aksum-os.iso (708608 bytes)` (`xorriso=missing, limine=missing`).
2. **W^X ELF64 audit (`readelf -lW os/target/aksum-kernel.elf`):**
   - `LOAD 0x001000 0xffffffff80000000 0xffffffff80000000 0x08be8a 0x08be8a R E 0x1000` (`.text`)
   - `LOAD 0x08d000 0xffffffff8008c000 0xffffffff8008c000 0x003118 0x003118 R   0x1000` (`.rodata`)
   - `LOAD 0x091000 0xffffffff80090000 0xffffffff80090000 0x00016c 0x109000 RW  0x1000` (`.limine_requests .data .bss`)
3. **OS test suite (`./c-compiler/build/aksum os test --dir os`):**
   - `Test summary: 10 passed, 2 failed (total 12)`
   - Passing: `fat32_persist_test.ak`, `drivers_fs_test.ak`, `arch_sched_test.ak`, `net_sys_gui_test.ak`, `mm_test.ak`, `phase68_storage_drv_net_test.ak`, `runtime_validation_test.ኣክ`, `phase12_boot_mm_sec_test.ak`, `phase35_sched_ipc_sys_test.ak`, `security06_test.ak`.
   - Failing (pre-existing stale pre-0.5 tests): `security_test.ak`, `shell_apps_test.ak`.
4. **Freestanding TLS libc compile & host unit tests:**
   - `gcc -ffreestanding -fno-stack-protector -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mcmodel=kernel -fno-pic -fno-pie -O2 -std=c99 -Wall -Wextra -c os/third_party/mbedtls/aksum_libc_freestanding.c -o /tmp/aksum_libc_freestanding.o` -> exit `0`, zero warnings, `8.4K`.
   - Host unit test -> `aksum_libc_freestanding host unit tests: 4/4 PASS (zeroize, snprintf, inet_pton, gmtime_r 2026-12-22)`.
5. **Host microbenchmarks (raw output, `aksum_libc_freestanding` compiled `-O2`):**
   - `BENCH_ZEROIZE_4K_NS=1600.9`
   - `BENCH_ZEROIZE_MB_S=2440.0`
   - `BENCH_SNPRINTF_NS=83.3`
6. **QEMU BIOS/UEFI/SMP harness (`python3 os/scripts/test_os06_qemu.py`):**
   - `"status": "BLOCKED", "reason": "Missing host tools: ['qemu-system-x86_64', 'xorriso', 'limine']"`

## 6. Remaining Limitations & Next Steps On Full Host

1. Supply verified Mbed TLS v3.6.2 source at `/tmp/mbedtls_src`, run `os/scripts/build_mbedtls_freestanding.sh`, wire the kernel TCP BIO callbacks (`aksum_tls_bio_send_cb` / `aksum_tls_bio_recv_cb`) to `tcp_live.ak`, rebuild, and execute live TLS 1.3 valid-chain, expired-cert, hostname-mismatch, untrusted-CA, and concurrent session tests.
2. Install `qemu-system-x86_64`, `OVMF`, `xorriso`, and `limine`, then run `python3 os/scripts/test_os06_qemu.py` to execute the 1/2/4-vCPU BIOS & UEFI NVMe boot matrix and capture raw `bench05` / `storage05` / `sectest` serial logs.
3. Update or retire the 2 stale pre-0.5 tests (`os/tests/security_test.ak`, `os/tests/shell_apps_test.ak`) so `os test --dir os` reaches 12/12.
4. Execute the physical hardware qualification procedure documented in `docs/AKSUM_OS_06_HARDWARE_READINESS.md` on dedicated non-production hardware.
5. Note compiler quirk discovered during testing: local repeat-initialized struct arrays (`[PciDevice; 24]`) computed `stride = 0` on `&raw devs[1] - &raw devs[0]`; kernel code safely uses flat byte arenas with explicit pointer stride, and `security06_test.ak` matches that pattern.
