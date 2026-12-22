# AKSUM OS — Build & Runtime Dependencies

## Currently Installed on Host Container
- `gcc` / `cc` — C11 compiler for `c-compiler/build/aksum`
- `as` / `ld` (GNU binutils) — x86-64 assembling (`as --64` for `boot.s`, `isr.s`, `ctx.s`)
- `readelf` / `objdump` — ELF64 inspection and verification
- `python3`, `node` (`>= 18`), `npm` — tooling harness and Web Workbench tests

## Required External Tools for Full ISO Wrapping & Live VM Boot (Missing Here)

### Debian / Ubuntu
```bash
sudo apt-get update
sudo apt-get install -y qemu-system-x86 ovmf xorriso mtools dosfstools gdb
```

### Limine Bootloader Binaries (for UEFI/BIOS El Torito ISO)
Clone or download Limine binary release (e.g., `v8.x-binary`):
```bash
git clone https://github.com/limine-bootloader/limine.git --branch=v8.x-binary --depth=1 /usr/local/share/limine
make -C /usr/local/share/limine
```
Ensure `/usr/share/limine` or `/usr/local/share/limine` contains:
- `BOOTX64.EFI`
- `limine-uefi-cd.bin`
- `limine-bios-cd.bin`
- `limine-bios.sys`
- `limine` CLI executable

### Optional Backends
- `clang` & `llc` (LLVM toolchain) — required only for native LLVM IR lowering tests (`--backend=llvm`).
- `qemu-system-aarch64` — required only to execute cross-compiled AArch64 binaries (`--target=aarch64-linux-gnu`).
