# Troubleshooting AKSUM Installations

Start every diagnosis with:

```sh
aksum doctor
# Or machine-readable output:
aksum doctor --json
```

## Common Issues & Fixes

### 1. `aksum: command not found`
- **Linux / macOS**: Run `aksum setup --add-path` (using the full binary path, e.g., `$HOME/.local/bin/aksum setup --add-path`) or export manually:
  ```sh
  export PATH="$HOME/.local/bin:$PATH"
  ```
- **Windows**: Re-run `AKSUM-Setup-x64.exe` with the **Add AKSUM\bin to PATH** task checked, or launch **AKSUM Shell (UTF-8 Ge'ez)** from the Start Menu and open a new PowerShell window so updated registry `Path` entries load.

### 2. `Cannot find AKSUM stdlib directory`
Ensure `std/` (or `lib/std/`) exists beside your installation prefix, or pass/set explicitly:
```sh
export AKSUM_STD_DIR="/usr/lib/aksum/std"
# Or per invocation:
aksum build --std-dir /path/to/std src/main.ኣክ
```

### 3. Ge'ez Characters Show as Boxes (`□□□`) in Terminal or Editor
- Run `./fonts/check_fonts.sh` to see whether an Ethiopic TrueType font is detected.
- **Ubuntu/Debian**: `sudo apt-get install -y fonts-noto-core && fc-cache -fv`
- **Fedora**: `sudo dnf install -y google-noto-sans-ethiopic-fonts`
- **Windows**: Run `chcp 65001` in `cmd.exe` or use Windows Terminal with **Noto Sans Ethiopic** / **Nyala** / **Ebrima**.

### 4. Dynamic Shared Libraries Missing for Net/TLS/GUI Programs
- Pure AKSUM CLI programs on `x86_64-linux-gnu` compile as static standalone ELF64 binaries using built-in Linux syscalls.
- Programs using `std/net` (TLS), `std/gui` (FreeType/HarfBuzz/X11), or `extern "C"` require host shared libraries (`libc.so.6`, `libssl.so.3`, `libfreetype.so.6`, `libX11.so.6`). Check dynamic dependencies of any generated binary with:
  ```sh
  readelf -d ./your_binary | grep NEEDED
  ```

### 5. `aksum install` / `aksum update` Security Rejections
- AKSUM enforces HTTPS URLs (`https://`) for remote manifests/registries and refuses `http://` URLs.
- Checksum mismatches (`SHA-256 mismatch`) and unsafe archive traversal paths (`..` or symlinks) abort installation before touching target directories.
