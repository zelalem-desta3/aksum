# AKSUM OS v1.0.0-rc1 — Release Integrity Repair & Qualification Report

**Date:** 2026-12-22
**Environment:** Linux container (`Linux localhost 4.19.0-gvisor #1 SMP x86_64 GNU/Linux`, GCC `12.2.0-14+deb12u1`, GNU ld `2.40`, QEMU `7.2`, OVMF, xorriso `1.5.4`, Limine `v8.7.0-binary`)
**Git State:** No `.git` metadata directory present in `/app/applet` (`fatal: not a git repository`)
**Canonical Source Extension:** `.ኣክ`
**Backup Preserved:** `/tmp/aksum_backup_integrity_20261222T195001Z`
**Release Assessment:** **`READY FOR LOCAL VIRTUALBOX TEST`** *(NOT GA `1.0.0`)*

---

## 1. Original Backups & Final SHA-256 Hashes

| File / Artifact | Pre-Repair SHA-256 | Post-Repair Verified SHA-256 | Status |
|---|---|---|---|
| `c-compiler/build/aksum` | `f3f1b6dfa07b2ba5de3b8237bb7757f1a04751094d485b30d9595061a86d851c` (stale `19:18:15 UTC`) | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` (`Build ID: 4109daa49c0be22e90a9e5673510b7b0f833c700`) | **BIT-FOR-BIT MATCH** |
| `c-compiler/build/libaksum_rt.a` | *(rebuilt with compiler)* | `cb290c708a5b5a18eddcf0948035494cd10bb5cda1d216d48fe64cf5650c2e98` | **REPRO-IDENTICAL** |
| `os/target/aksum_mbedtls_bundle.o` | *(absent)* | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` | **BIT-FOR-BIT MATCH** |
| `os/target/aksum-kernel.elf` | *(absent)* | `b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d` | **BIT-FOR-BIT MATCH** |
| `os/target/aksum-os.iso` | *(absent)* | `3f08b9926c9bf05220039553fef95e5093df1d95ed0f33eafc1b9bc3cf822e07` | **BUILT & QEMU-VERIFIED** |
| `os/target/aksum-os-disk.img` | *(absent)* | `2ef30a88d30566f451a67c11368e47d823387930fa5e79bd56707a3a4d441a86` | **BUILT & SHA-256 VERIFIED** |
| `os/aksum.toml` | *(contained stale `src/sys/user_bins.s`)* | Removed stale `src/sys/user_bins.s` entry | **FIXED** |
| `os/scripts/install_aksum_os.py` | `2a9ed4e1500453d773a1ad6400e46613017f5188f7960ab45fd13f4754c21ee4` | `0cf9d201d0208f8f88c7ba80c3ba6ee067f119fa62756997792eeee0771a12c6` | **HARDENED** |
| `os/scripts/test_installer.py` | `ee1e3be99c54b6374ebf7f948156e3c6aed266eb1f5236c12be7a86b5b8fa225` | `c5b25956e19a0bf7a7f878ef225cd24a3fc0807a22ab60ccc60bd897d496e71d` | **31/31 PASS** |
| `os/scripts/test_virtualbox.sh` | `3f3ce51c78eaa5da7052a1ed67304407304dea953373ea7b688682b1a368c00d` | `bdfa3bc62853ea3c6840ee850a7f73f0ec804ea1c836abd5fb5deeb3f3f22596` | **FIXED (live VBox BLOCKED)** |

*Official frozen checksums were NOT modified. Pre-repair files remain untouched in `/tmp/aksum_backup_integrity_20261222T195001Z`.*

---

## 2. Summary of Root Causes & Fixes

1. **Compiler SHA-256 mismatch (`c-compiler/build/aksum`) — PASS:** Pre-existing binary was stale (`19:18:15` vs source `19:20:23`). Clean isolated rebuilds `c1`/`c2` and `make -C c-compiler repro-check` reproduced **`815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56`** bit-for-bit.
2. **Missing `os/src/sys/user_bins.s` / empty `user_bins.ak` — PASS:** Complete grep across `os/`, `scripts/`, `c-compiler/`, `docs/`, and `.github/` proved **zero symbol references** to `user_bins.s` or `user_bins.ak` (Ring-3 ELF64 apps load dynamically from ISO-9660 `/apps/*.elf` since OS 0.4). Removed the stale entry from `os/aksum.toml` without fabricating placeholders. With `aksum_mbedtls_bundle.o` built from pinned Mbed TLS v3.6.2, `aksum-kernel.elf` reproduced **`b14e69a4...` bit-for-bit** and `aksum os test --dir os` passed **12/12**.
3. **Installer 4096 MiB limit & security ordering (`os/scripts/install_aksum_os.py`) — PASS:** Moved `validate_safety()` unconditionally before `check_required_tools()`, added `compute_gpt_layout()` (type/overflow/LBA48/GPT-tail/non-overlap/FAT16-FAT32 ESP checks), kept `4096 MiB` default cap, added `--allow-large-disk` up to `65536 MiB` (sparse, validated live at **5120 MiB** in `5.69s`), preserved all host/Windows/UNC/WSL/symlink/system-dir/ISO/confirmation blocks with zero bypass flag.
4. **Installer test suite (`os/scripts/test_installer.py`) — PASS (`31/31`):** All 31 tests now pass including the 3 previously blocked live `sgdisk`/`mkfs.fat`/`limine` GPT+ESP+SHA-256 read-back E2E builds (`uefi`, `bios`, `hybrid`).
5. **VirtualBox duplicate ISO attachment (`os/scripts/test_virtualbox.sh`) — PASS (live VBox BLOCKED):** Fixed `aksum10-persist-ata` to attach exactly 1 IDE HDD + 1 IDE DVD ISO, added explicit boot order (`dvd,disk` for ISO, `disk,none` for VDI), idempotent VM checks, `2048 MiB` default RAM, and scoped `--cleanup`.

---

## 3. Exact Executed Regression Commands & Raw Results

| Suite | Exact Command | Status | Raw Result |
|---|---|---|---|
| Compiler + ASan/UBSan + repro | `make -C c-compiler -j$(nproc) test test-san repro-check` | **PASS** | `All 47/47 C compiler tests passed`; `b1==b2` exact |
| OS test suite | `./c-compiler/build/aksum os test --dir os` | **PASS** | `12 passed, 0 failed (total 12)` |
| Limine boot validation | `LIMINE_DIR=/opt/limine ./c-compiler/build/aksum os validate-boot --dir os` | **PASS** | `Limine boot validation: PASS` |
| Installer test suite | `python3 os/scripts/test_installer.py` | **PASS** | `31 passed, 0 failed, 0 blocked (total 31)` |
| Live 5 GiB sparse install | `install_aksum_os.py install --target /tmp/aksum_5g_verify.img --size-mb 5120 --allow-large-disk --mode hybrid ...` | **PASS** | `RC=0 elapsed=5.69s gpt=True fat32=True parts=[('AKSUM_EFI', '48.0 MiB'), ('AKSUM_DATA', '5.0 GiB')] files=10` |
| Host Mbed TLS v3.6.2 TLS 1.3 | `bash os/scripts/run_tls13_verification.sh` | **PASS** | `11/11 PASS`, `failures=0`, `delta=0`, `corrupt=0` |
| Live QEMU BIOS/UEFI OS 0.9 | `python3 os/scripts/test_os09_qemu.py` | **PASS** | `5 passed, 0 failed (total 5)` |
| Live In-Kernel TLS 1.3 (BIOS) | `python3 os/scripts/test_os08_qemu_e2e.py tls` | **PASS** | `6/6 + 3/3 concurrent PASS`, `heap_before=448 heap_after=448 corrupt=0` |
| Live In-Kernel TLS 1.3 (UEFI) | `python3 os/scripts/test_os08_qemu_e2e.py tls_uefi` | **PASS** | `6/6 + 3/3 concurrent PASS`, `heap_before=448 heap_after=448 corrupt=0` |
| Studio conformance & Ed25519 E2E | `npm test` | **PASS** | `12/12` conformance + `1/1` Ed25519 E2E |
| Web lint & build | `npm run lint && npm run build` | **PASS** | `0` TS errors; `vite build` `3.86s` |
| Bundled `.ኣክ` examples | `./c-compiler/build/aksum check/run os/examples/{selam,math_geez,mixed_sysinfo}.ኣክ` | **PASS** | `3/3 OK` |
| VirtualBox script dry-run | `bash -n os/scripts/test_virtualbox.sh` + `--dry-run` | **PASS** | `dvd=1` (5 ISO), `dvd=0` (2 VDI), boot order verified |
| Live VirtualBox (Windows 10) | `bash os/scripts/test_virtualbox.sh` | **BLOCKED** | `VBoxManage` absent in Linux container |
| Physical bare-metal x86-64 | N/A | **BLOCKED** | No physical test hardware attached |
| Remote Git clone | `git status` | **BLOCKED** | No `.git` metadata in `/app/applet` |

---

## 4. Final Decision

**`READY FOR LOCAL VIRTUALBOX TEST`** — Proceed to execute the PowerShell/VirtualBox 7.x commands in `docs/AKSUM_WINDOWS_VIRTUALBOX_INSTALLATION_REPORT.md` on your HP EliteBook 840 G3. Do **not** promote to GA `1.0.0` until live Windows VirtualBox and physical bare-metal qualifications pass.
