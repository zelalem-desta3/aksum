# AKSUM OS 0.7 — Release Notes

**Qualification Status:** **NOT RELEASE-READY (Candidate / Validation Build)**  
Live QEMU/OVMF/Limine boot execution and physical hardware validation remain `BLOCKED` due to missing host virtualization/packaging tools (`qemu-system-x86_64`, `OVMF`, `xorriso`, `limine`). Do not deploy as a production operating system until all blocked gates in `docs/AKSUM_OS_07_VALIDATION_REPORT.md` pass.

---

## Highlights & Verified Improvements

1. **OS Test Suite Restored to 12/12 PASS (was 10/12 in OS 0.6)**
   - Fixed missing VFS operations (`VFS_O_APPEND`, `cwd_ino`, `vfs_resolve_ino`, `vfs_getcwd`, `vfs_chdir_cstr`, `vfs_copy_cstr`, `vfs_move_cstr`) in `os/src/fs/vfs.ak`.
   - Added Unicode/Ethiopic framebuffer rendering (`fb_console_putc_cp`, UTF-8 decoding in `fb_console_write`) in `os/src/drivers/fb.ak`.
   - Updated `os/src/shell/shell.ak` (`utf8_next_cp`, `vfs_mkdir_cstr` error check).
   - Resolved capability constant collision by namespacing legacy `u32` masks in `os/src/security/sec.ak` as `SEC_CAP_*`.
   - Aligned `os/tests/shell_apps_test.ak` and `os/tests/security_test.ak` with current kernel APIs without removing or skipping assertions.

2. **Real Mbed TLS v3.6.2 (Apache-2.0) Linked Directly into `aksum-kernel.elf`**
   - Added reproducible fetch + SHA-256 verification script `os/scripts/fetch_mbedtls.sh` (pinned archive SHA-256: `f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8`).
   - Added `os/third_party/mbedtls/aksum_libc_protos.h` to remove implicit variadic declaration warnings in freestanding builds.
   - Fixed `c-compiler/src/main.c` (`--link-obj`) and `c-compiler/src/os_cmd.c` so `aksum os build` compiles `aksum.toml` sources and links `target/aksum_mbedtls_bundle.o` cleanly together.
   - Fixed a real SMP/concurrency race condition in `os/third_party/mbedtls/aksum_tls_shim.c` by adding freestanding GCC atomic spinlocks around the 4 MiB TLS heap and `CTR_DRBG` RNG.
   - Wired `@no_mangle` `aksum_tls_bio_send_cb` and `aksum_tls_bio_recv_cb` in `os/src/main.ak` to the kernel live TCP stack (`tcp_live_send`/`tcp_live_recv`).
   - Verified **11/11** real TLS 1.3 + X.509 gates using OpenSSL-generated ECDSA P-256 chains (`os/scripts/run_tls13_verification.sh`), including strict TLS 1.3 negotiation (`TLS1-3-CHACHA20-POLY1305-SHA256`), empty CA fail-closed rejection, untrusted CA rejection, expired cert rejection, SAN/CN hostname mismatch rejection, malformed PEM rejection, abrupt disconnect cleanup, 3-session concurrent TLS 1.3 exchange, TLS 1.2 downgrade rejection, and zero per-session heap leak/corruption (`delta=0`, `corrupt=0`).

3. **Full Available Regression Protection**
   - `make -C c-compiler test`: `47/47 PASS`
   - `make -C c-compiler test-san` (ASan + UBSan): `47/47 PASS`
   - `aksum os test --dir os`: `12/12 PASS` (including `runtime_validation_test.ኣክ`)
   - `npm test`: `12/12` conformance + `1/1` Ed25519 HTTP registry E2E `PASS`

---

## Known Limitations & Blocked Gates

- **Missing Host Tools:** `qemu-system-x86_64`, `OVMF`, `xorriso`, `limine`, `mkfs.fat`, `mtools`, `sgdisk` are not installed in this container environment.
- **ISO Packaging:** `os/target/aksum-os.iso` (`1,056,768` B) is a valid ECMA-119 ISO-9660 image without El-Torito BIOS/UEFI boot wrapping.
- **Live Execution Blocked:** Live BIOS/UEFI boot, multi-core AP bring-up under QEMU, live NVMe/BAR64 >4 GiB I/O, on-wire TCP/TLS 1.3 kernel handshakes, and physical hardware validation could not run in this environment.
- **No Git Metadata:** `.git` is not present in `/app/applet`; SHA-256 hashes of built artifacts are recorded in `docs/AKSUM_OS_07_VALIDATION_REPORT.md`.

---

## Compatibility & Preservation

- Canonical `.ኣክ` source extension and Ge'ez/Ethiopic language identity are preserved across the compiler, OS tests, and Studio conformance suite.
- Kernel ELF preserves strict W^X segments (`R E`, `R`, `RW`) and higher-half entry (`0xffffffff80000000`).
