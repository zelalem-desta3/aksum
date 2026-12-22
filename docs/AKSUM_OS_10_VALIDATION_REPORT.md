# AKSUM OS 1.0 RC — Validation Report

**Date:** 2026-12-22
**Frozen Baseline:** AKSUM OS `0.9.0` (note: request header referenced `4.0`/`3.9`; repository source and Sections 1/7/8 govern the actual `0.9.0` -> `1.0.0-rc1` release milestone)
**Canonical Language Extension:** `.ኣክ`
**Git State:** No `.git` metadata directory is present in this workspace; integrity is tracked via SHA-256 digests and a clean deterministic source archive (`dist/os-release/aksum-os-0.9.0-src.tar.gz`).

---

## 1. Frozen 0.9 Baseline Checksums vs. Clean Independent Rebuild

The clean independent rebuild (`os/scripts/clean_repro_build.sh`, executed inside an isolated temporary checkout `/tmp/aksum_repro_*` with zero prebuilt binaries copied from the workspace and `SOURCE_DATE_EPOCH=1797033600`) reproduced **every compiled binary bit-for-bit**:

| Artifact | Frozen 0.9.0 Baseline SHA-256 | Clean Independent Rebuild SHA-256 | Match |
|---|---|---|---|
| `c-compiler/build/aksum` (`aksum-compiler`) | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` | **BIT-FOR-BIT** |
| `os/target/aksum_mbedtls_bundle.o` | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` | **BIT-FOR-BIT** |
| `os/target/aksum-kernel.elf` | `b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d` | `b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d` | **BIT-FOR-BIT** |
| `dist/os-release/aksum-os.iso` | *(pre-fix 0.9 ISO: `b95ddc7a...`)* | `3eefbe904943e14a71c0f2aadc6481ead8154ab293e6d1d29981fd752b4a8848` | Updated (`lib/std/` doc fix + `SOURCE_DATE_EPOCH`) |
| `dist/os-release/aksum-os-disk.img` | *(pre-fix 0.9 IMG: `4e6df679...`)* | `4f7efba326683a3a05699808606fd8515e91cdb0ce59e09916db3f15f6c43324` | Updated (GPT GUIDs & FAT serials are generated per install) |
| `dist/os-release/aksum-os-0.9.0-src.tar.gz` | N/A | `2fbb5ec32df2365cc1889ba84b834a4a9a2d2971af37ffd0bf12cc57ecb21fd6` | Exported clean source archive |

---

## 2. Full Verification Matrix

| Check / Gate | Status | Evidence |
|---|---|---|
| Freeze OS 0.9 baseline & checksums | **PASS** | `os/target/SHA256SUMS` recorded & matched |
| Public release workflow & `.gitignore` hygiene | **PASS** | `.github/workflows/os-release.yml`; `os/target/`, `*.iso`, `*.img`, `*.vdi` ignored |
| Clean independent rebuild (no workspace prebuilts) | **PASS** | `clean_repro_build.sh` compiled compiler, pinned Mbed TLS v3.6.2 (`f4a876b1...`), kernel, ISO, GPT disk, and source tarball from isolated `/tmp/aksum_repro_*` |
| Installer security hardening & tests | **PASS** | `test_installer.py` **23/23 PASS** (Windows `PhysicalDrive`, drive letters, UNC, WSL `/mnt/c/`, system dirs, symlinks, bypass flag removed, oversize bounds, rollback on 4 failure stages) |
| Web/Node dependency security audit | **PASS** | `bun audit` checked 235 packages, **0 vulnerabilities** |
| C compiler & sanitizer suites | **PASS** | `make -C c-compiler test` (`47/47`), `test-san` ASan+UBSan (`47/47`) |
| OS unit/subsystem suite | **PASS** | `./c-compiler/build/aksum os test --dir os` (`12/12 PASS`) |
| Limine boot validation | **PASS** | `LIMINE_DIR=/opt/limine ./c-compiler/build/aksum os validate-boot --dir os` (`PASS`) |
| Host Mbed TLS v3.6.2 TLS 1.3 suite | **PASS** | `run_tls13_verification.sh` (`11/11 PASS`, `delta=0`, `corrupt=0`) |
| Live QEMU BIOS & UEFI/OVMF OS 0.9 suite | **PASS** | `test_os09_qemu.py` (`5/5 PASS`: ISO BIOS/UEFI 4-vCPU, installed GPT+ESP+DATA disk BIOS/UEFI 2-vCPU, two-boot `setup` + AKFSv4 persistence) |
| Live In-Kernel TLS 1.3 (BIOS & UEFI/OVMF) | **PASS** | `test_os08_qemu_e2e.py tls` & `tls_uefi` (`6/6 + 3/3 concurrent PASS` each, `heap_before=448`, `heap_after=448`, `corrupt=0`) |
| Studio conformance & Ed25519 Registry E2E | **PASS** | `npm test` (`12/12` conformance + `1/1` Ed25519 E2E) |
| Developer experience (`.ኣክ` edit/check/build/run + `lib/std/`) | **PASS** | Edited `selam.ኣክ` copy -> `aksum check` (`OK`) -> `aksum build` -> executed cleanly; 24 `lib/std/*.ak` modules verified |
| Git cloning test from remote GitHub repo | **BLOCKED** | No `.git` metadata or remote URL present in this workspace |
| Oracle VirtualBox live tests (BIOS/EFI, 2/4 vCPU, NAT, VDI) | **BLOCKED** | `VBoxManage` and `qemu-img` not installed on this container (`test_virtualbox.sh --dry-run` verified script syntax only) |
| Physical bare-metal x86-64 hardware boot | **BLOCKED** | No physical test hardware attached in this container |

---

## 3. Release Decision Recommendation

**Recommendation: APPROVE as `AKSUM OS 1.0.0-rc1` (Public Release Candidate), NOT yet final GA `1.0.0`.**

Reasons:
1. All reproducible build, ISO/GPT/FAT32 integrity, installer security (`23/23`), persistence, compiler (`47/47`), Studio (`12/12 + 1/1`), OS (`12/12`), QEMU BIOS/UEFI (`5/5`), and TLS 1.3 (`11/11` host + `6/6+3/3` BIOS/UEFI in-kernel) checks **PASS**.
2. Two external qualification gates remain **BLOCKED** here: **Oracle VirtualBox 7.x live execution** and **physical bare-metal x86-64 hardware qualification**. Promote `1.0.0-rc1` to GA `1.0.0` only after those two external test passes are executed and attached to the GitHub Release.
