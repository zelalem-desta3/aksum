# Uninstalling AKSUM

AKSUM removes installed compiler binaries, standard library files, templates, documentation, and MIME registrations cleanly without leaving stale files.

## Linux

### Debian / Ubuntu (`.deb` package)
```sh
sudo dpkg -r aksum
# Or to purge:
sudo dpkg -P aksum
```

### Universal Prefix Install (`install.sh` / tarball / CLI)
```sh
aksum uninstall --yes
# Custom prefix:
aksum uninstall --prefix "$HOME/.local" --yes
# Preview exact paths before deletion:
aksum uninstall --prefix "$HOME/.local" --dry-run
# Also remove user ~/.aksum config & PATH entries:
./uninstall.sh --prefix "$HOME/.local" --purge --yes
```

### Installed Bundle Application Removal
```sh
aksum uninstall --app hello --yes
```

## Windows

- **Graphical**: Open **Settings → Apps → Installed apps → AKSUM → Uninstall**, or run `Uninstall AKSUM` from the Start Menu.
- **Silent**:
  ```powershell
  & "$env:LOCALAPPDATA\Programs\AKSUM\unins000.exe" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
  ```
- **Portable ZIP**:
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\AKSUM\uninstall.ps1 -Purge
  ```

Both installers automatically remove `{app}\bin` from `PATH` and clear `AKSUM_HOME` and `.ኣክ` / `.ak` registry keys.

## macOS

```sh
sudo bash /path/to/uninstall_macos.sh
```
This removes `/usr/local/aksum`, `/usr/local/bin/aksum`, `/etc/paths.d/aksum`, and forgets the installer receipt (`pkgutil --forget org.aksumlang.pkg.toolchain`).
