# AKSUM OS 1.0 Release Candidate (`v1.0.0-rc1`) — Release Notes

**Date:** 2026-12-22
**Frozen Baseline:** AKSUM OS `0.9.0`
**Canonical Source Extension:** `.ኣክ`
**Status:** Public Release Candidate (**not yet final GA `1.0.0`** pending external VirtualBox & physical hardware sign-off)

## What's New in `1.0.0-rc1`

- **Independent Reproducible Build (`os/scripts/clean_repro_build.sh`):**
  - Builds the compiler, fetches/verifies pinned Mbed TLS v3.6.2 (`f4a876b1...`), links the kernel ELF, generates the hybrid BIOS+UEFI ISO and 64 MiB GPT+ESP+DATA virtual disk, packages a clean source archive (`aksum-os-0.9.0-src.tar.gz`), and emits `SHA256SUMS` from an isolated clean source tree with `SOURCE_DATE_EPOCH=1797033600`.
  - Reproduced `aksum-compiler`, `aksum_mbedtls_bundle.o`, and `aksum-kernel.elf` **bit-for-bit** against the frozen `0.9.0` baseline.
- **Public GitHub Release Workflow (`.github/workflows/os-release.yml`):**
  - Builds, tests, and attaches ISO, GPT disk image, source archive, `SHA256SUMS`, and audit documentation as GitHub Release assets on `os-v*` / `v1.0.0-rc*` tags while keeping large binaries out of Git history (`.gitignore` updated).
- **Hardened Installer Security (`os/scripts/install_aksum_os.py`):**
  - Removed the `--allow-block-device` bypass option.
  - Added unconditional refusal for Windows physical/volume paths (`\\.\PhysicalDrive*`, drive letters, UNC paths, WSL `/mnt/[a-z]/`), symlinks, protected Linux system directories, oversized targets, insufficient disk space, and path traversal in bundled examples.
  - Fixed mounted-path prefix matching and added `SOURCE_DATE_EPOCH` timestamp determinism.
  - Expanded automated installer safety suite to **23/23 passing**.
- **Developer Experience Fix:**
  - Corrected `os/examples/README.md` to reference the actual 24-module `lib/std/` directory (instead of `stdlib/`).
  - Verified editing, type-checking (`aksum check`), compiling (`aksum build`), and running a `.ኣክ` program end-to-end.

## Verification Highlights

- Clean independent rebuild: **PASS** (3/3 compiled binaries bit-for-bit identical)
- Installer security & recovery suite: **23/23 PASS**
- OS tests (`12/12`), Limine boot validation (`PASS`), compiler & ASan/UBSan (`47/47` each), Studio (`12/12` + `1/1` Ed25519 E2E): **PASS**
- Host TLS 1.3 (`11/11`), live in-kernel BIOS & UEFI TLS 1.3 (`6/6 + 3/3` concurrent each), QEMU OS 0.9 suite (`5/5`): **PASS**
- Dependency audit (`bun audit`): **0 vulnerabilities** (235 packages)
- External gates still **BLOCKED**: Oracle VirtualBox 7.x live execution (`VBoxManage`/`qemu-img` absent), physical x86-64 bare-metal boot, and fresh remote Git clone check (no `.git` metadata in container).

See `docs/AKSUM_OS_10_VALIDATION_REPORT.md`, `docs/AKSUM_OS_10_INSTALLATION_GUIDE.md`, and `docs/AKSUM_OS_10_SECURITY_AUDIT.md` for full details.
