# AKSUM OS 0.7 — Validation Report

**Release Qualification Status:** **NOT RELEASE-READY (BLOCKED on live QEMU / OVMF / Limine / physical hardware execution gates)**  
**Date:** 2026-12-22  
**Workspace:** `/app/applet` (note: `.git` repository metadata is absent in this container environment)  
**Canonical Source Extension:** `.ኣክ` preserved (including `os/tests/runtime_validation_test.ኣክ`, `npm test` Ge'ez conformance samples)

---

## 1. Qualification Gate Summary

| Gate | Status | Evidence |
|---|---|---|
| OS Unit & Integration Suite (12 tests) | **PASS** | `12 passed, 0 failed (total 12)` (`./c-compiler/build/aksum os test --dir os`) |
| Compiler Unit Suite (C11 `-Wall -Wextra -Werror`) | **PASS** | `All 47/47 C compiler tests passed.` (`make -C c-compiler test`) |
| Compiler Sanitizer Suite (ASan + UBSan) | **PASS** | `All 47/47 C compiler tests passed.` (`make -C c-compiler test-san`) |
| Studio / Conformance / Registry E2E (`npm test`) | **PASS** | `12/12` conformance + `1/1` Ed25519 HTTP package registry E2E |
| Mbed TLS v3.6.2 Acquisition & SHA-256 Verification | **PASS** | Archive downloaded & pinned in `os/scripts/fetch_mbedtls.sh` |
| Freestanding Mbed TLS v3.6.2 Bundle (`aksum_mbedtls_bundle.o`) | **PASS** | 105 objects compiled cleanly, zero warnings; linked into kernel ELF |
| `aksum_libc_freestanding.c` Strict Compile | **PASS** | Compiled with `-ffreestanding -Wall -Wextra -Werror` (8.4 KB object) |
| Host-Linked Mbed TLS v3.6.2 TLS 1.3 + X.509 Suite | **PASS** | `11/11` gates passed (`failures=0`, `delta=0`, `corrupt=0`) |
| Higher-Half Kernel ELF64 Build + W^X Segments | **PASS** | `1,003,248` bytes, entry `0xffffffff80000000`, 3 strict W^X segments (`R E`, `R`, `RW`), `limine=yes` |
| ECMA-119 ISO-9660 Packaging | **PARTIAL** | `target/aksum-os.iso` (`1,056,768` bytes) created; El-Torito BIOS/UEFI wrapping blocked (`xorriso=missing`, `limine=missing`) |
| Limine Boot Validation (`aksum os validate-boot`) | **BLOCKED** | Missing `limine-bios-cd.bin`, `limine-uefi-cd.bin`, `limine-bios.sys` |
| Live QEMU BIOS / UEFI Boot & SMP / On-Wire TCP / TLS 1.3 | **BLOCKED** | Missing `qemu-system-x86_64`, `OVMF`, `xorriso`, `limine` |
| Live UEFI NVMe Init / BAR64 >4 GiB / DMA Hardware Test | **BLOCKED** | Unit/regression checks pass in `security06_test.ak`; live QEMU/hardware run blocked |
| Physical Hardware Boot & Qualification | **BLOCKED** | No physical target machine attached |

Status legend: `PASS`, `FAIL`, `BLOCKED`, `PARTIAL`, `NOT IMPLEMENTED`.

---

## 2. Build Artifacts & SHA-256 Checksums

```text
78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd  os/target/aksum_mbedtls_bundle.o
a61b6a0522ddb95e9bb9eed14121555180e659d4ad560237206d2321d50e8672  os/target/aksum-kernel.elf
218fe26715279b32f4dbe137aa7e4e159735ce3f59e973f1b9d4ca08963f408a  os/target/aksum-os.iso
815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56  c-compiler/build/aksum
f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8  /tmp/mbedtls-3.6.2.tar.gz
```

Kernel ELF program headers (`readelf -lW os/target/aksum-kernel.elf`):

```text
Elf file type is EXEC (Executable file)
Entry point 0xffffffff80000000
There are 3 program headers, starting at offset 64

Program Headers:
  Type           Offset   VirtAddr           PhysAddr           FileSiz  MemSiz   Flg Align
  LOAD           0x001000 0xffffffff80000000 0xffffffff80000000 0x0cda9a 0x0cda9a R E 0x1000
  LOAD           0x0cf000 0xffffffff800ce000 0xffffffff800ce000 0x00b156 0x00b156 R   0x1000
  LOAD           0x0db000 0xffffffff800da000 0xffffffff800da000 0x0001d8 0x50a000 RW  0x1000

 Section to Segment mapping:
  Segment Sections...
   00     .text
   01     .rodata
   02     .limine_requests .data .bss
```

---

## 3. Defects Found and Fixed in OS 0.7

1. **Pre-0.5 failing OS tests (10/12 → 12/12):**
   - `os/src/fs/vfs.ak`: added `VFS_O_APPEND`, `cwd_ino` (replacing `pad` at identical struct offset), `vfs_resolve_ino`, `vfs_getcwd`, `vfs_chdir_cstr`, `vfs_copy_cstr`, `vfs_move_cstr`.
   - `os/src/drivers/fb.ak`: added `fb_console_putc_cp` (ASCII + Ethiopic `U+1200..U+137F`) and UTF-8 decoding in `fb_console_write`.
   - `os/src/shell/shell.ak`: switched `utf8_decode_next` → `utf8_next_cp` and corrected `vfs_mkdir_cstr(...) < 0`.
   - `os/src/security/sec.ak`: namespaced legacy `u32` capability constants to `SEC_CAP_*` to eliminate collision with canonical `u64` `CAP_*` masks in `os/src/sys/security.ak`.
   - `os/tests/shell_apps_test.ak` & `os/tests/security_test.ak`: updated to current `AcpiInfo` and `SecurityFramework`/`VfsState`/`SyscallState` APIs without skipping or deleting any checks.
2. **Compiler `--link-obj` bug blocking kernel + Mbed TLS linking:**
   - Passing `target/aksum_mbedtls_bundle.o` positionally to `aksum build` bypassed `aksum.toml` project compilation (leaving `_start` undefined). Added `--link-obj <file.o>` in `c-compiler/src/main.c` and updated `c-compiler/src/os_cmd.c`.
3. **Mbed TLS freestanding variadic prototype warning:**
   - Added `os/third_party/mbedtls/aksum_libc_protos.h` and `-include` in `os/scripts/build_mbedtls_freestanding.sh` so all 105 freestanding objects compile cleanly with no implicit `aksum_snprintf` declaration warning.
4. **Real SMP / concurrent race condition in `aksum_tls_shim.c`:**
   - Executing real concurrent client/server TLS 1.3 handshakes exposed unsynchronized access to the static 4 MiB TLS heap (`g_tls_head`) and `g_ctr_drbg`, causing `MBEDTLS_ERR_SSL_ALLOC_FAILED` (`-0x7F00`) and a segfault under concurrency. Added freestanding GCC atomic spinlocks (`g_tls_heap_lock`, `g_tls_rng_lock`) and `aksum_rng_wrap()` in `os/third_party/mbedtls/aksum_tls_shim.c`.
5. **Kernel BIO callbacks wired:**
   - Added `@no_mangle` `aksum_tls_bio_send_cb` and `aksum_tls_bio_recv_cb` in `os/src/main.ak`, backed by `tcp_live_send` and `tcp_live_recv`, and updated `tls_status`.

---

## 4. Verbatim Test Results

### 4.1 OS Test Suite (`./c-compiler/build/aksum os test --dir os`)

```text
Built target/aksum-kernel.elf (release, -O2)
OS check passed: src/main.ak (target=x86_64-none-elf, freestanding=true, no_stdlib=true)
Built kernel ELF: target/aksum-kernel.elf (1003248 bytes, entry=0xffffffff80000000, phdrs=3, shdrs=9, limine=yes)
Built ECMA-119 ISO-9660 image: target/aksum-os.iso (1056768 bytes)
Note: external host tools missing for El-Torito firmware wrapping (xorriso=missing, limine=missing).
      The ISO contains valid ECMA-119 PVD, directories, /boot/aksum-kernel.elf, and /boot/limine/limine.conf.
Running 12 AKSUM test file(s)...
[TEST] tests/security_test.ak        [PASS]
[TEST] tests/fat32_persist_test.ak   [PASS]
[TEST] tests/drivers_fs_test.ak      [PASS]
[TEST] tests/arch_sched_test.ak      [PASS]
[TEST] tests/net_sys_gui_test.ak     [PASS]
[TEST] tests/mm_test.ak              [PASS]
[TEST] tests/shell_apps_test.ak      [PASS]
[TEST] tests/phase68_storage_drv_net_test.ak [PASS]
[TEST] tests/runtime_validation_test.ኣክ [PASS]
[TEST] tests/phase12_boot_mm_sec_test.ak [PASS]
[TEST] tests/phase35_sched_ipc_sys_test.ak [PASS]
[TEST] tests/security06_test.ak      [PASS]
Test summary: 12 passed, 0 failed (total 12)
```

### 4.2 Mbed TLS v3.6.2 TLS 1.3 & X.509 Suite (`os/scripts/test_tls13_mbedtls.c`)

Real ECDSA P-256 Root CA → Intermediate CA → Leaf (`SAN DNS:aksum.local`), short-lived leaf (clock shifted +10y), and untrusted rogue CA generated with `openssl`. Linked directly against genuine Mbed TLS v3.6.2 + `os/third_party/mbedtls/aksum_tls_shim.c` + `aksum_mbedtls_config.h`:

```text
[INFO] Library: Mbed TLS 3.6.2
[INFO] TLS heap post-init baseline (PSA Crypto): used=448
[PASS] 1. Valid TLS 1.3 chain + encrypted echo (rc=0, vflags=0x0)
[INFO] Negotiated: TLSv1.3 / TLS1-3-CHACHA20-POLY1305-SHA256
[PASS] 2. Strict TLSv1.3 protocol version asserted (rc=0, vflags=0x0)
[PASS] 3. Empty CA store rejected (fail-closed) (rc=-9984, vflags=0x0)
[PASS] 4. Untrusted rogue CA certificate rejected (rc=-9984, vflags=0x8)
[PASS] 5. Expired X.509 certificate rejected (rc=-9984, vflags=0x1)
[PASS] 6. Hostname mismatch rejected (SAN/CN) (rc=-9984, vflags=0x4)
[PASS] 7. Malformed PEM CA certificate rejected (rc=-4396, vflags=0x0)
[PASS] 8. Abrupt disconnect returns error cleanly (rc=-27648, vflags=0x0)
[PASS] 9. Concurrent 3-session TLS 1.3 exchange (3/3) (rc=3, vflags=0x0)
[PASS] 10. TLS 1.2 downgrade attempt rejected (rc=-28288, vflags=0x0)
[INFO] TLS heap: baseline=448 final=448 delta=0 peak=272640 corrupt=0
[PASS] 11. Static TLS heap zero per-session leak & zero corruption (rc=0, vflags=0x0)
[SUMMARY] TLS 1.3 verification failures=0
```

Note: The `448`-byte baseline after `aksum_tls_init()` is the persistent PSA Crypto global table allocated once; all 10 sessions (peak `272,640` bytes) returned cleanly to `448` bytes (`delta=0`, `corrupt=0`).

### 4.3 Live Execution Probe (`python3 os/scripts/test_os06_qemu.py`)

```json
{
  "suite": "aksum-os-0.6-qemu",
  "env": {
    "tools": {
      "qemu-system-x86_64": null,
      "xorriso": null,
      "limine": null
    },
    "ovmf_code": null,
    "kernel_elf": "/app/applet/os/target/aksum-kernel.elf",
    "kernel_exists": true,
    "mbedtls_bundle_exists": true
  },
  "results": [],
  "status": "BLOCKED",
  "reason": "Missing host tools: ['qemu-system-x86_64', 'xorriso', 'limine']"
}
```

Additional missing host tools: `mkfs.fat`, `mtools`, `sgdisk`, `OVMF`. Host system packages were **not** silently modified.

### 4.4 `aksum os validate-boot --dir os`

```text
os:0:0: error [toolchain]: Missing Limine BIOS/UEFI CD images (limine-bios-cd.bin / limine-uefi-cd.bin); set LIMINE_DIR
os:0:0: error [toolchain]: Missing Limine BIOS stage file (limine-bios.sys)
Limine boot validation: FAIL
```

### 4.5 Compiler, Sanitizer & Studio Regressions

- `make -C c-compiler test`: `All 47/47 C compiler tests passed.` (includes `test_v304_distribution_cli_and_app_bundles`).
- `make -C c-compiler test-san`: `All 47/47 C compiler tests passed.` (ASan + UBSan clean).
- `npm test`: `12/12` AKSUM Studio/conformance tests + `1/1` HTTP Package Registry E2E (`Ed25519 publish, search, verified download, tamper rejection`).

---

## 5. Reproducibility Instructions

```bash
# 1. Build compiler and run unit + sanitizer tests
make -C c-compiler -j$(nproc)
make -C c-compiler test
make -C c-compiler test-san

# 2. Fetch pinned Mbed TLS v3.6.2 (SHA-256 verified) & build freestanding bundle
bash os/scripts/fetch_mbedtls.sh
bash os/scripts/build_mbedtls_freestanding.sh

# 3. Verify real TLS 1.3 + X.509 suite on host sockets
bash os/scripts/run_tls13_verification.sh

# 4. Build kernel ELF + ISO and run all 12 OS tests
./c-compiler/build/aksum os check --dir os
./c-compiler/build/aksum os build --dir os --force
./c-compiler/build/aksum os image --dir os
./c-compiler/build/aksum os test --dir os

# 5. Run Studio / conformance / registry E2E tests
npm test
```

To unblock live QEMU / UEFI / El-Torito boot gates on a Debian/Ubuntu host (requires user permission to install system packages):

```bash
sudo apt-get update
sudo apt-get install -y qemu-system-x86 ovmf xorriso mtools dosfstools gdisk
# Install Limine v8.x binaries and set LIMINE_DIR, then:
./c-compiler/build/aksum os validate-boot --dir os
python3 os/scripts/test_os06_qemu.py
```
