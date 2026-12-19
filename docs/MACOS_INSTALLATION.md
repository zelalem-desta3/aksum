# Installing AKSUM on macOS

AKSUM provides a macOS installer package (`.pkg`) and disk image (`.dmg`) workflow for Apple Silicon (`arm64`) and Intel (`x86_64`) Macs running macOS 13+.

## Option 1: `.pkg` Installer

1. Verify checksum:
   ```sh
   shasum -a 256 -c aksum-3.0.1-macos-arm64.pkg.sha256
   ```
2. Double-click `aksum-3.0.1-macos-arm64.pkg` (or open via Finder from the `.dmg`), or install via terminal:
   ```sh
   sudo installer -pkg aksum-3.0.1-macos-arm64.pkg -target /
   ```
3. Open a new Terminal window (the installer writes `/etc/paths.d/aksum` and symlinks `/usr/local/bin/aksum`) and verify:
   ```sh
   aksum --version
   aksum doctor
   ```

## Option 2: Building from Source on macOS

Ensure Xcode Command Line Tools (`xcode-select --install`) are installed:

```sh
make -C c-compiler all
bash packaging/macos/build_macos_pkg.sh
```

## Notes on Apple Gatekeeper, Signing, & Platform Targets

- Signed/notarized release steps live in `packaging/macos/SIGNING_AND_NOTARIZATION.md`.
- On macOS, `aksum` compiles portable WebAssembly (`wasm32-wasi`, `wasm32`) and cross-emits Linux ELF64 targets (`x86_64-linux-gnu`, `aarch64-linux-gnu`). Native Mach-O binary emission is not yet implemented; run Linux binaries inside a Linux VM/container or run `.wasm` via `wasmtime` / Node.js.
- macOS includes **Kefa** natively for crisp Ge'ez `.ኣክ` rendering in Terminal, iTerm2, and editors.
