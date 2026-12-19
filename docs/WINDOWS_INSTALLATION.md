# Installing AKSUM on Windows

## Installer (`AKSUM-Setup-x64.exe`)

1. Download `AKSUM-Setup-x64.exe` and `AKSUM-Setup-x64.exe.sha256` via HTTPS from Releases.
2. Verify checksum in PowerShell:
   ```powershell
   Get-FileHash .\AKSUM-Setup-x64.exe -Algorithm SHA256
   Get-Content .\AKSUM-Setup-x64.exe.sha256
   ```
3. Run `AKSUM-Setup-x64.exe` (supports both per-machine `Program Files\AKSUM` and non-admin `%LOCALAPPDATA%\Programs\AKSUM`).
4. Keep the default tasks checked:
   - Add `AKSUM\bin` to `PATH`
   - Associate `.ኣክ` and `.ak` source files with AKSUM
   - Install bundled Noto Sans Ethiopic TrueType fonts if missing
   - Optional: Create Desktop shortcut (`AKSUM Shell (UTF-8 Ge'ez)`)

### Silent / Automated Install & Upgrade

```powershell
.\AKSUM-Setup-x64.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
```

Upgrading over an existing installation preserves `%USERPROFILE%\.aksum\config.toml`.

## Portable ZIP Installation

```powershell
Expand-Archive .\aksum-3.0.1-windows-x64.zip -DestinationPath .\AKSUM
.\AKSUM\install.ps1
```

## First-Run Check & Ge'ez UTF-8 Console

Windows Terminal renders Ge'ez cleanly out-of-the-box with built-in **Nyala** / **Ebrima** or installed **Noto Sans Ethiopic**. If using legacy `cmd.exe`, set UTF-8 code page 65001 (the Start Menu **AKSUM Shell** shortcut does this automatically):

```cmd
chcp 65001
aksum --version
aksum doctor
```

## Current Windows Support Boundaries

- Windows `AKSUM-Setup-x64.exe` packages the AKSUM CLI, standard library, templates, docs, and Ge'ez fonts via Inno Setup and builds using MSYS2 POSIX runtime on Windows CI runners.
- Native Win64 PE code generation is not implemented directly in the C compiler yet; native compilation verification targets Linux `x86_64-linux-gnu` and portable `wasm32-wasi` / `wasm32`.
