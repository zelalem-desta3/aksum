# macOS Code Signing, Notarization, and Architecture Support

## Verification Boundary

macOS `.pkg` and `.dmg` packaging scripts (`packaging/macos/build_macos_pkg.sh`) require an Apple macOS (`Darwin`) host with Xcode Command Line Tools (`pkgbuild`, `productbuild`, `hdiutil`, `codesign`, `xcrun notarytool`).

- **Linux hosts**: Cannot execute or sign Mach-O macOS installers. `aksum doctor` reports macOS packaging accordingly.
- **macOS CI (`macos-latest`)**: Compiles the `c-compiler` toolchain on Darwin (`arm64` Apple Silicon / `x86_64` Intel), builds `.pkg` and `.dmg`, installs silently via `installer -pkg ... -target /`, runs `aksum --version`, `aksum doctor`, `aksum new hello`, `aksum build --target wasm32-wasi`, and cleanly removes via `uninstall_macos.sh`.

## Release Signing & Apple Notarization Workflow

To distribute signed & Gatekeeper-notarized macOS installers outside CI:

1. **Sign CLI binaries with hardened runtime** (Developer ID Application):
   ```sh
   export AKSUM_SIGN_ID_APP="Developer ID Application: <Org> (<TeamID>)"
   export AKSUM_SIGN_ID_INSTALLER="Developer ID Installer: <Org> (<TeamID>)"
   bash packaging/macos/build_macos_pkg.sh
   ```
2. **Notarize `.pkg` and `.dmg`**:
   ```sh
   xcrun notarytool submit dist/aksum-3.0.1-macos-arm64.pkg \
     --apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID" --password "$APPLE_APP_PW" --wait
   xcrun stapler staple dist/aksum-3.0.1-macos-arm64.pkg
   ```
3. **Check Gatekeeper acceptance**:
   ```sh
   spctl -a -vvv -t install dist/aksum-3.0.1-macos-arm64.pkg
   ```

## Universal Binary (`arm64` + `x86_64`)

When both SDK targets are installed on macOS, compile each architecture slice (`CFLAGS="-arch arm64"` / `CFLAGS="-arch x86_64"`) and combine via `lipo -create` prior to packaging.
