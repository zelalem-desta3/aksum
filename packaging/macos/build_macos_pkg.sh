#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
VERSION="${AKSUM_VERSION:-3.0.1}"

if [ "$(uname -s)" != "Darwin" ]; then
    echo "Error: macOS .pkg/.dmg packaging must run on a macOS (Darwin) host (Apple Silicon arm64 or Intel x86_64)." >&2
    echo "See packaging/macos/SIGNING_AND_NOTARIZATION.md or .github/workflows/release.yml." >&2
    exit 1
fi

ARCH="$(uname -m)"
make -C "$ROOT_DIR/c-compiler" clean >/dev/null
make -C "$ROOT_DIR/c-compiler" all
"$ROOT_DIR/c-compiler/build/aksum" doc "$ROOT_DIR/lib/std" -o "$ROOT_DIR/docs/api"

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/aksum_macos_XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT

PKG_ROOT="$STAGE/root"
PKG_SCRIPTS="$STAGE/scripts"
PKG_RES="$STAGE/resources"
DIST_OUT="$ROOT_DIR/dist"
mkdir -p "$DIST_OUT" "$PKG_SCRIPTS" "$PKG_RES"
mkdir -p "$PKG_ROOT/usr/local/aksum/"{bin,lib,std,runtime,templates,examples,docs/api,fonts,config} \
         "$PKG_ROOT/usr/local/bin" \
         "$PKG_ROOT/etc/paths.d"

install -m 0755 "$ROOT_DIR/c-compiler/build/aksum" "$PKG_ROOT/usr/local/aksum/bin/aksum"
if [ -n "${AKSUM_SIGN_ID_APP:-}" ]; then
    codesign --force --options runtime --timestamp --sign "$AKSUM_SIGN_ID_APP" "$PKG_ROOT/usr/local/aksum/bin/aksum"
fi

install -m 0644 "$ROOT_DIR/c-compiler/build/libaksum_rt.a" "$PKG_ROOT/usr/local/aksum/lib/libaksum_rt.a"
cp "$ROOT_DIR"/lib/std/*.ak "$PKG_ROOT/usr/local/aksum/std/"
cp "$ROOT_DIR/c-compiler/runtime/runtime.c" "$PKG_ROOT/usr/local/aksum/runtime/runtime.c"
cp "$ROOT_DIR/c-compiler/include/runtime.h" "$PKG_ROOT/usr/local/aksum/runtime/runtime.h"
cp -R "$ROOT_DIR/templates/." "$PKG_ROOT/usr/local/aksum/templates/" 2>/dev/null || true
cp "$ROOT_DIR"/examples/*.ak "$PKG_ROOT/usr/local/aksum/examples/"
cp -R "$ROOT_DIR/examples/geez_native" "$PKG_ROOT/usr/local/aksum/examples/" 2>/dev/null || true
cp "$ROOT_DIR"/docs/*.md "$PKG_ROOT/usr/local/aksum/docs/" 2>/dev/null || true
cp -R "$ROOT_DIR/docs/api/." "$PKG_ROOT/usr/local/aksum/docs/api/"
cp -R "$ROOT_DIR/fonts/." "$PKG_ROOT/usr/local/aksum/fonts/"
cp -R "$ROOT_DIR/config/." "$PKG_ROOT/usr/local/aksum/config/"
cp "$ROOT_DIR/VERSION" "$ROOT_DIR/LICENSE" "$ROOT_DIR/RELEASE_NOTES.md" "$PKG_ROOT/usr/local/aksum/"

ln -sf /usr/local/aksum/bin/aksum "$PKG_ROOT/usr/local/bin/aksum"
echo "/usr/local/aksum/bin" > "$PKG_ROOT/etc/paths.d/aksum"

cp "$ROOT_DIR/LICENSE" "$PKG_RES/LICENSE"
cp "$ROOT_DIR/packaging/macos/postinstall" "$PKG_SCRIPTS/postinstall"
chmod 0755 "$PKG_SCRIPTS/postinstall"

pkgbuild \
    --root "$PKG_ROOT" \
    --scripts "$PKG_SCRIPTS" \
    --identifier "org.aksumlang.pkg.toolchain" \
    --version "$VERSION" \
    --install-location "/" \
    "$STAGE/aksum-component.pkg"

PKG_NAME="aksum-${VERSION}-macos-${ARCH}.pkg"
PKG_PATH="$DIST_OUT/$PKG_NAME"
productbuild \
    --distribution "$ROOT_DIR/packaging/macos/Distribution.xml" \
    --resources "$PKG_RES" \
    --package-path "$STAGE" \
    "$PKG_PATH"

if [ -n "${AKSUM_SIGN_ID_INSTALLER:-}" ]; then
    productsign --sign "$AKSUM_SIGN_ID_INSTALLER" "$PKG_PATH" "${PKG_PATH}.signed"
    mv "${PKG_PATH}.signed" "$PKG_PATH"
fi

# Create macOS DMG image containing installer .pkg and uninstaller
DMG_SRC="$STAGE/dmg"
mkdir -p "$DMG_SRC"
cp "$PKG_PATH" "$DMG_SRC/"
cp "$ROOT_DIR/packaging/macos/uninstall_macos.sh" "$DMG_SRC/uninstall_macos.sh"
chmod 0755 "$DMG_SRC/uninstall_macos.sh"
cp "$ROOT_DIR/docs/MACOS_INSTALLATION.md" "$DMG_SRC/README_INSTALL.md" 2>/dev/null || true

DMG_NAME="aksum-${VERSION}-macos-${ARCH}.dmg"
DMG_PATH="$DIST_OUT/$DMG_NAME"
rm -f "$DMG_PATH"
hdiutil create -volname "AKSUM ${VERSION}" -srcfolder "$DMG_SRC" -ov -format UDZO "$DMG_PATH"

(cd "$DIST_OUT" && shasum -a 256 "$PKG_NAME" > "${PKG_NAME}.sha256" && shasum -a 256 "$DMG_NAME" > "${DMG_NAME}.sha256")
echo "Built macOS packages: $PKG_PATH and $DMG_PATH"
