# AKSUM OS 0.9 — Validation Report

**Date:** 2026-12-22
**Baseline:** AKSUM OS 0.8 (preserved intact; no working kernel subsystems rewritten)
**Canonical Source Extension:** `.ኣክ`
**Environment:** Debian 12 Linux (`qemu-system-x86_64 7.2.22`, `OVMF`, `xorriso 1.5.4`, `limine 8.7.0`, `sgdisk 1.0.9`, `dosfstools`, `mtools 4.0.32`). No `.git` metadata on workspace; artifacts tracked by SHA-256 checksums.

---

## 1. Release Artifacts & SHA-256 Checksums

Recorded in `os/target/SHA256SUMS`:

| Artifact | Size / Layout | SHA-256 |
|---|---|---|
| `os/target/aksum-kernel.elf` | 1,020,440 B (`entry=0xffffffff80000000`, 3 phdrs, 9 shdrs, Limine v8 + Mbed TLS v3.6.2) | `b14e69a446483a477bcc308c86e40b685cf83649f41f921fb71920903aeec56d` |
| `os/target/aksum_mbedtls_bundle.o` | 589,424 B (freestanding Mbed TLS v3.6.2 bundle) | `78332a8d1b30bb5971e4ab602cddc97dd7086e1994854e4c36352cdc7db575bd` |
| `os/target/aksum-os.iso` | Hybrid BIOS + UEFI El-Torito ISO-9660 (2,400 sectors, 17 files incl. `/examples/*.ኣክ`) | `b95ddc7a7caccde8e1bb1fd11b4061c3327d3a2140efd9c3c4b95f093a729a0b` |
| `os/target/aksum-os-disk.img` | 64 MiB GPT (`p1: AKSUM_EFI EF00 48 MiB FAT32`, `p2: AKSUM_DATA 8300 14 MiB`), built & verified by `install_aksum_os.py` | `4e6df6795681410d214e844ad84c0617056c9e23d1aa9aa659f72ef05e6e1f88` |
| `c-compiler/build/aksum` | AKSUM compiler CLI (`3.0.1`) | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` |

---

## 2. Verification Matrix

| Gate / Suite | Command | Result | Key Evidence |
|---|---|---|---|
| OS Unit & Subsystem Suite | `./c-compiler/build/aksum os test --dir os` | **PASS** | `12 passed, 0 failed (total 12)` |
| Limine Boot Validation | `LIMINE_DIR=/opt/limine ./c-compiler/build/aksum os validate-boot --dir os` | **PASS** | BIOS + UEFI boot files verified |
| C Compiler Tests | `make -C c-compiler test` | **PASS** | `47/47` passed |
| C Compiler Sanitizers (ASan+UBSan) | `make -C c-compiler test-san` | **PASS** | `47/47` passed |
| Host Mbed TLS v3.6.2 TLS 1.3 Suite | `bash os/scripts/run_tls13_verification.sh` | **PASS** | `11/11` passed (`failures=0`, `delta=0`, `corrupt=0`) |
| Studio Conformance & Registry E2E | `npm test` | **PASS** | `12/12` conformance + `1/1` Ed25519 E2E |
| Safe Installer Suite | `python3 os/scripts/test_installer.py` | **PASS** | `14/14` passed (device separation, `/dev/*` & ISO refusal, confirmation token, BIOS/UEFI/hybrid GPT, SHA-256 read-back, rollback on 4 failure stages) |
| Ge'ez `.ኣክ` Example Execution | `./c-compiler/build/aksum run os/examples/*.ኣክ` | **PASS** | `3/3` passed (`selam.ኣክ`, `math_geez.ኣክ`, `mixed_sysinfo.ኣክ`) |
| QEMU Live ISO (BIOS, 4 vCPU) | `python3 os/scripts/test_os09_qemu.py` | **PASS** | `welcome`, `sysinfo`, `lsblk`, `whoami`, `cpus_online=4`, `SMP-TEST`, `2/2 [PASS]` storage, `dhcp`, `8/8` `sectest`, `6/6` `sec05` |
| QEMU Live ISO (UEFI/OVMF, 4 vCPU) | `python3 os/scripts/test_os09_qemu.py` | **PASS** | `welcome`, `cpus_online=4`, `2/2 [PASS]` storage (incl. NVMe), `8/8` `sectest`, `6/6` `sec05` |
| QEMU Installed Disk (BIOS, 2 vCPU, no ISO) | `python3 os/scripts/test_os09_qemu.py` | **PASS** | Boots GPT+ESP+DATA image directly via Limine BIOS (`sata0`, `cpus_online=2`, `6/6` `sec05`) |
| QEMU Installed Disk (UEFI/OVMF, 2 vCPU, no ISO) | `python3 os/scripts/test_os09_qemu.py` | **PASS** | Boots GPT+ESP+DATA image directly via `BOOTX64.EFI` (`nvme0`, `cpus_online=2`, `6/6` `sec05`) |
| Two-Boot Setup & AKFSv4 Persistence | `python3 os/scripts/test_os09_qemu.py` | **PASS** | `setup dev aksum-09` + `/p09.txt` (`PERSIST-09-OK`) persisted across shutdown/reboot, `welcome` shows `dev@aksum-09 [saved]`, `fsck repaired=0` |
| In-Kernel Live TLS 1.3 (BIOS) | `python3 os/scripts/test_os08_qemu_e2e.py tls` | **PASS** | `6/6` + `3/3` concurrent (`TLS1-3-AES-256-GCM-SHA384`, `heap_before=448`, `heap_after=448`, `corrupt=0`) |
| In-Kernel Live TLS 1.3 (UEFI/OVMF) | `python3 os/scripts/test_os08_qemu_e2e.py tls_uefi` | **PASS** | `6/6` + `3/3` concurrent (`TLS1-3-AES-256-GCM-SHA384`, `heap_before=448`, `heap_after=448`, `corrupt=0`) |
| VirtualBox Dry-Run Script Syntax | `bash -n os/scripts/test_virtualbox.sh && bash os/scripts/test_virtualbox.sh --dry-run` | **PASS** | Reproducible `VBoxManage` commands validated (script only) |
| **Oracle VirtualBox Live Execution** | `bash os/scripts/test_virtualbox.sh` | **BLOCKED** | `VBoxManage` is not installed in this container; not claimed as verified |
| **Physical Hardware Qualification** | Bare-metal boot | **BLOCKED** | No physical x86-64 test hardware attached in this container |

---

## 3. Defects Found & Fixed During OS 0.9

1. **Small-image FAT32 formatting failure in `install_aksum_os.py`:** On 32 MiB BIOS images (`< 34 MiB` ESP), `mkfs.fat -F 32` created volumes rejected by `mtools`. Fixed by selecting `mkfs.fat -F 16` for `< 34 MiB` compact BIOS boot partitions, `-F 32 -s 1` for `34–48 MiB` ESPs, and reserving the optional `AKSUM_DATA` GPT partition for `>= 64 MiB` disks.
2. **`copy_str_to_ptr` signature mismatch in `os/src/main.ak`:** `shell_setup_identity` passed `*u8` buffers instead of `string` literals. Fixed by using `copy_token_lim` directly for buffer-to-buffer copies.
3. **`aksum os test` ISO overwrite side effect:** Running `aksum os test --dir os` regenerates `os/target/aksum-os.iso` with the compiler's minimal 10-file tree. Distribution builds now finalize through `os/scripts/build_dist_09.sh` so the released ISO retains `/examples/*.ኣክ` and `/etc/aksum-release`.

---

## 4. Known Limitations

- **Live VirtualBox verification is `BLOCKED`** (`VBoxManage` and `qemu-img` unavailable here). Follow `docs/AKSUM_OS_09_INSTALLATION_GUIDE.md` on a host with VirtualBox 7.x.
- **Physical hardware boot is `BLOCKED`** until tested on bare-metal x86-64 systems.
- **Interactive installer is host-driven:** In-guest `lsblk` is strictly read-only for safety; destructive partitioning/installation executes via `os/scripts/install_aksum_os.py` on virtual disk image files with explicit confirmation.
- **AKFSv4 file/name limits:** Current AKFSv4 supports up to 16 entries, 40-byte filenames, and 460-byte data records per inode (sufficient for config and small persistence verification).

---

## 5. Addendum — PS/2 Input Subsystem & VirtualBox Compatibility Repair (2026-12-22)

### Root Causes Repaired
1. Missing i8042 PS/2 mouse driver and auxiliary-port initialization (`os/src/drivers/mouse.ak`).
2. 8259 PIC masked IRQ2 (cascade) and IRQ12 (`0x21=0xFC`, `0xA1=0xFF`); added `pic_enable_timer_kbd_mouse()` (`0x21=0xF8`, `0xA1=0xEF`).
3. IRQ12 (vector 44) handler only sent EOI without reading port `0x60`.
4. `kbd_poll_ps2()` read port `0x60` whenever status bit `0x01` was set without checking AUX bit `0x20`, stealing mouse bytes; replaced with strict `ps2_drain_controller()` demultiplexing on bit `0x20`. Also added `0xE0` extended scancode handling, punctuation keys, and overflow tracking.
5. `WmDesktop` rendered once at boot with a static square cursor; added save-under 12×16 arrow cursor, centered bounds, title-bar dragging, launcher toggle, close button handling, and live `shell_loop()` mouse event processing.
6. Console output mirrored exclusively to COM1; added `FbTerminal` windowed scrolling terminal with backspace and ANSI CSI filtering, plus completed missing `glyph_5x7` ASCII punctuation.
7. `os/scripts/test_virtualbox.sh` omitted `--mouse ps2 --keyboard ps2`; added to all VM profiles. **Note:** USB host controllers (UHCI/OHCI/EHCI/xHCI) and **USB HID Tablet are NOT implemented**; VirtualBox must use **PS/2 Mouse**.

### Updated Artifacts (`dist/os-release/SHA256SUMS`, `-D_FORTIFY_SOURCE=3`, `SOURCE_DATE_EPOCH=1797033600`)
| Artifact | Size | SHA-256 |
|---|---|---|
| `aksum-kernel.elf` | 1,051,552 B | `f2e266af5e1c0be03e4adb507703565f52dc4b671f66dca5f000913147cfa974` |
| `aksum_mbedtls_bundle.o` | 556 KiB | `0248e4cfaf8b788009693d68f6e9ed99c3f457e7596d9e55cd1ffdbbb3076996` |
| `aksum-os.iso` | 4.8 MiB (2,415 sectors) | `82b46707a1d5da538d8c194411c054d81276c4c6e2e8148c0078fe12b20d6971` |
| `aksum-os-disk.img` | 64 MiB GPT+ESP+DATA | `c8b0df95a25fea4e0a8c305b08fda67757be97d5707e4a1eaa8e5eb9de53d538` |
| `aksum-compiler` | 1.2 MiB | `815086cc5b933a485ab5dfe8dc2f41291955674075469a6b0e3c1893d3f73b56` |
| `aksum-os-0.9.0-src.tar.gz` | 1.2 MiB | `7ee070ff5af51baa892c2fb08deb1045939d05bdb3a53961a44edfa7c52bdf73` |

### Updated Verification Results
- `aksum os test --dir os`: **PASS** (13/13 incl. `tests/input_ps2_gui_test.ak`)
- `clean_repro_build.sh` (`-D_FORTIFY_SOURCE=3`): **PASS** (0 disallowed unresolved symbols; `nm -u aksum-kernel.elf` empty)
- `test_freestanding_fortify.sh`: **PASS**
- `test_installer.py`: **PASS** (31/31)
- `test_input_qemu.py` (BIOS, `-vga std`, `1024x768x32`): **PASS** (`(512,384) -> (612,324)`, `irq1=23`, `irq12=13`, `pkts=6`, `fb_typed=True`, `fb_mouse=True`)
- `test_input_qemu.py` (UEFI/OVMF, `-vga std`, `1024x768x32`): **PASS** (`(512,384) -> (612,324)`, `irq1=23`, `irq12=13`, `pkts=6`, `fb_typed=True`, `fb_mouse=True`)
- `test_os09_qemu.py`: **PASS** (5/5: BIOS ISO, UEFI ISO, BIOS disk, UEFI disk, first-boot + AKFSv4 persistence)
- `test_os08_qemu_e2e.py tls` (BIOS) & `tls_uefi` (UEFI): **PASS** (all checks + 3/3 concurrent, `corrupt=0`)
- `run_tls13_verification.sh`: **PASS** (11/11)
- `aksum os validate-boot --dir os`: **PASS**
- `test_virtualbox.sh --dry-run`: **PASS** (`--mouse ps2 --keyboard ps2` emitted)
- Oracle VirtualBox 7.x live execution (Windows 10 host): **BLOCKED** (`VBoxManage` unavailable in container)
- Physical bare-metal x86-64 hardware: **NOT TESTED**
- USB HID Tablet / UHCI / OHCI / EHCI / xHCI driver stack: **NOT IMPLEMENTED**

