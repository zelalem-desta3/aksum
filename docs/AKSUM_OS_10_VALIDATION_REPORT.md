# AKSUM OS 1.0 RC (`v1.0.0-rc1`) — Final OS Integrity & Qualification Validation Report

**Date:** 2026-12-22
**Frozen Baseline:** AKSUM OS `0.9.0` -> `1.0.0-rc1`
**Canonical Language Extension:** `.ኣክ`
**Git State:** No `.git` metadata directory is present in `/app/applet` (`fatal: not a git repository`).
**Backup Preserved:** `/tmp/aksum_backup_integrity_20261222T195001Z`
**Release Assessment:** **`READY FOR LOCAL VIRTUALBOX TEST`** *(NOT GA `1.0.0` until live Oracle VirtualBox 7.x on Windows 10 and bare-metal x86-64 qualification pass.)*

---

## 1. Bit-for-Bit Verified Artifacts & SHA-256 Checksums

All compiled binaries reproduced **bit-for-bit identically** against the frozen `0.9.0` baseline after rebuilding the stale compiler binary, removing the stale non-existent `src/sys/user_bins.s` manifest entry from `os/aksum.toml`, fetching pinned Mbed TLS v3.6.2 (`f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8`), and installing Limine `v8.7.0-binary` (`aad3edd370955449717a334f0289dee10e2c5f01`):

| Artifact | Frozen Baseline SHA-256 | Current Verified SHA-256 | Size | Match |
|---|---|---|---|---|
| `c-compiler/build/aksum` | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` | 1,167,080 B | **BIT-FOR-BIT** |
| `c-compiler/build/libaksum_rt.a` | *(runtime archive)* | `cb290c708a5b5a18eddcf0948035494cd10bb5cda1d216d48fe64cf5650c2e98` | 23,610 B | **REPRO-IDENTICAL** |
| `os/target/aksum_mbedtls_bundle.o` | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` | 589,424 B | **BIT-FOR-BIT** |
| `os/target/aksum-kernel.elf` | `b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d` | `b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d` | 1,020,440 B | **BIT-FOR-BIT** |
| `os/target/aksum-os.iso` | *(varies per build timestamp/xorriso)* | `3f08b9926c9bf05220039553fef95e5093df1d95ed0f33eafc1b9bc3cf822e07` | 4,915,200 B | Built via `build_dist_09.sh` |
| `os/target/aksum-os-disk.img` | *(GPT GUIDs/FAT serials generated per install)* | `2ef30a88d30566f451a67c11368e47d823387930fa5e79bd56707a3a4d441a86` | 67,108,864 B | Built via safe installer |

*Pinned upstream Mbed TLS v3.6.2 source tarball verified: `f4a876b1f6921ad0aefb445f974ef62414d33928640b2c45555c5e64a196a1a8`.*

---

## 2. Resolution of `os/src/sys/user_bins.s` / `user_bins.ak`

- **Finding:** Grepping all of `os/`, `scripts/`, `c-compiler/`, `docs/`, and `.github/` confirmed **zero code or `extern "C"` symbol references** to `user_bins.s` or `user_bins.ak`. All kernel assembly trampolines reside in `boot.s`, `isr.s`, and `ctx.s` (`os/src/arch/x86_64/asm_bridge.ak`). Since OS 0.4, Ring-3 apps are built separately via `os/userspace/build_apps.sh` and loaded dynamically at runtime from ISO-9660 `/apps/*.elf` (`run_elf_from_iso()` in `os/src/main.ak`).
- **Fix:** Removed the stale non-existent `"src/sys/user_bins.s"` entry from `os/aksum.toml` (`asm_sources`). No placeholder file was fabricated.
- **Note:** Empty 0-byte legacy files `os/src/sys/user_bins.ak`, `os/userspace/lib/os_rt.ak`, and `os/userspace/lib/user.ld` are unreferenced leftovers (real files are `os/userspace/user_rt.ak` and `os/userspace/user.ld`).
- **Verification:** With `os/target/aksum_mbedtls_bundle.o` linked, `aksum os build` produced the exact bit-for-bit frozen kernel ELF (`b14e69a4...`) and `aksum os test --dir os` passed **12/12**.

---

## 3. Complete Verification Matrix (Exact Commands & Raw Results)

| Check / Suite | Exact Command | Status | Raw Output / Totals |
|---|---|---|---|
| Compiler + ASan/UBSan + repro | `make -C c-compiler -j$(nproc) test test-san repro-check` | **PASS** | `All 47/47 C compiler tests passed`; `aksum b1==b2==815086cc...`; `rt_lib b1==b2==cb290c70...` |
| Mbed TLS v3.6.2 fetch & build | `bash os/scripts/fetch_mbedtls.sh && bash os/scripts/build_mbedtls_freestanding.sh` | **PASS** | `105 objects`, `576K`, SHA-256 `78332a8d...` |
| Release ISO + GPT disk build | `LIMINE_DIR=/opt/limine SOURCE_DATE_EPOCH=1797033600 bash os/scripts/build_dist_09.sh` | **PASS** | Kernel `1020440 B`, ISO `4915200 B` (17 files), GPT 64 MiB (`AKSUM_EFI 48 MiB`, `AKSUM_DATA 14 MiB`), 10/10 files SHA-256 verified |
| Limine boot validation | `LIMINE_DIR=/opt/limine ./c-compiler/build/aksum os validate-boot --dir os` | **PASS** | `Limine boot validation: PASS` (`BOOTX64.EFI`, `limine-bios-cd.bin`, `limine-bios.sys`, `limine-uefi-cd.bin`) |
| OS unit/subsystem suite | `./c-compiler/build/aksum os test --dir os` | **PASS** | `Test summary: 12 passed, 0 failed (total 12)` |
| Installer full safety + E2E suite | `python3 os/scripts/test_installer.py` | **PASS** | **`31 passed, 0 failed, 0 blocked (total 31)`** |
| Live 5 GiB (`--allow-large-disk`) install | `install_aksum_os.py install --target /tmp/aksum_5g_verify.img --size-mb 5120 --allow-large-disk --mode hybrid ...` | **PASS** | `elapsed=5.69s`, `gpt=True`, `fat32=True`, `parts=[('AKSUM_EFI', '48.0 MiB'), ('AKSUM_DATA', '5.0 GiB')]`, `10/10` files SHA-256 verified, deleted temp file after check |
| Host Mbed TLS v3.6.2 TLS 1.3 | `bash os/scripts/run_tls13_verification.sh` | **PASS** | **`11/11 PASS`**, `failures=0`, `TLSv1.3 / TLS1-3-CHACHA20-POLY1305-SHA256`, `baseline=448 final=448 delta=0 peak=280464 corrupt=0` |
| Live QEMU BIOS/UEFI OS 0.9 suite | `python3 os/scripts/test_os09_qemu.py` | **PASS** | **`5 passed, 0 failed (total 5)`**: `iso-bios-4vcpu-full`, `iso-uefi-4vcpu-full`, `installed-disk-bios-2vcpu`, `installed-disk-uefi-2vcpu`, `firstboot-setup-and-akfs-persist` |
| Live In-Kernel TLS 1.3 (BIOS) | `python3 os/scripts/test_os08_qemu_e2e.py tls` | **PASS** | **`6/6 + 3/3 concurrent PASS`**, `TLSv1.3 / TLS1-3-AES-256-GCM-SHA384`, `heap_before=448 heap_after=448 peak=56448 corrupt=0` |
| Live In-Kernel TLS 1.3 (UEFI/OVMF) | `python3 os/scripts/test_os08_qemu_e2e.py tls_uefi` | **PASS** | **`6/6 + 3/3 concurrent PASS`**, `TLSv1.3 / TLS1-3-AES-256-GCM-SHA384`, `heap_before=448 heap_after=448 peak=56464 corrupt=0` |
| Studio conformance & Ed25519 E2E | `npm test` | **PASS** | `12/12` conformance + `1/1` Ed25519 registry E2E |
| Web lint & production build | `npm run lint && npm run build` | **PASS** | `tsc --noEmit` 0 errors; `vite build` built in `3.86s` |
| Bundled `.ኣክ` examples (3/3) | `./c-compiler/build/aksum check/run os/examples/*.ኣክ` | **PASS** | `selam.ኣክ`, `math_geez.ኣክ`, `mixed_sysinfo.ኣክ` all `OK` |
| VirtualBox script syntax & ISO check | `bash -n os/scripts/test_virtualbox.sh` + `--dry-run` | **PASS** | `dvd=1` on 5 ISO profiles, `dvd=0` on 2 VDI profiles, `boot1,boot2` verified |
| Oracle VirtualBox 7.x live execution (Windows 10) | `bash os/scripts/test_virtualbox.sh` | **BLOCKED** | `VBoxManage` absent in Linux container; no Windows 10 host access |
| Remote Git clone verification | `git status` / clone | **BLOCKED** | No `.git` metadata in `/app/applet` |
| Physical bare-metal x86-64 hardware boot | N/A | **BLOCKED** | No physical test hardware attached |

---

## 4. Final Qualification Decision

**Decision: `READY FOR LOCAL VIRTUALBOX TEST`** *(Approved as Release Candidate `v1.0.0-rc1`; NOT yet GA `1.0.0`.)*

- Every build, reproducibility, OS (`12/12`), installer (`31/31` + live 5 GiB `--allow-large-disk`), compiler/sanitizer (`47/47`), Studio (`12/12 + 1/1`), web lint/build, `.ኣክ` example (`3/3`), host TLS 1.3 (`11/11`), live QEMU BIOS/UEFI (`5/5`), and live in-kernel BIOS & UEFI TLS 1.3 (`6/6 + 3/3` each) test **PASSED** in this session with zero fabrication.
- Two external qualification gates remain **BLOCKED** and require your physical Windows 10 laptop: **Oracle VirtualBox 7.x live boot/install/persistence test** and **physical bare-metal x86-64 hardware boot**.
