#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
VERSION="${AKSUM_VERSION:-3.0.1}"
PKG_REL="${AKSUM_PKG_REL:-1}"
ARCH="amd64"
SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1797033600}"

if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "Error: dpkg-deb is required to build Debian packages." >&2
    exit 1
fi

DIST_DIR="$ROOT_DIR/dist/AKSUM"
if [ ! -x "$DIST_DIR/bin/aksum" ]; then
    bash "$ROOT_DIR/scripts/build_dist.sh"
fi

DEB_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/aksum_deb_XXXXXX")"
trap 'rm -rf "$DEB_ROOT"' EXIT

PKG_STAGE="$DEB_ROOT/aksum_${VERSION}-${PKG_REL}_${ARCH}"
mkdir -p \
    "$PKG_STAGE/DEBIAN" \
    "$PKG_STAGE/usr/bin" \
    "$PKG_STAGE/usr/lib/aksum/std" \
    "$PKG_STAGE/usr/lib/aksum/runtime" \
    "$PKG_STAGE/usr/lib/aksum/templates" \
    "$PKG_STAGE/usr/lib/aksum/examples" \
    "$PKG_STAGE/usr/lib/aksum/config" \
    "$PKG_STAGE/usr/lib/aksum/fonts" \
    "$PKG_STAGE/usr/share/doc/aksum/api" \
    "$PKG_STAGE/usr/share/mime/packages"

install -m 0755 "$DIST_DIR/bin/aksum" "$PKG_STAGE/usr/bin/aksum"
if [ -f "$DIST_DIR/lib/libaksum_rt.a" ]; then
    install -m 0644 "$DIST_DIR/lib/libaksum_rt.a" "$PKG_STAGE/usr/lib/aksum/libaksum_rt.a"
fi
cp "$DIST_DIR"/std/*.ak "$PKG_STAGE/usr/lib/aksum/std/"
chmod 0644 "$PKG_STAGE/usr/lib/aksum/std"/*.ak
cp -r "$DIST_DIR/runtime/." "$PKG_STAGE/usr/lib/aksum/runtime/"
cp -r "$DIST_DIR/templates/." "$PKG_STAGE/usr/lib/aksum/templates/"
cp -r "$DIST_DIR/examples/." "$PKG_STAGE/usr/lib/aksum/examples/"
cp -r "$DIST_DIR/config/." "$PKG_STAGE/usr/lib/aksum/config/"
cp -r "$DIST_DIR/fonts/." "$PKG_STAGE/usr/lib/aksum/fonts/"

if ls "$DIST_DIR/fonts"/*.ttf >/dev/null 2>&1; then
    mkdir -p "$PKG_STAGE/usr/share/fonts/truetype/aksum"
    install -m 0644 "$DIST_DIR/fonts"/*.ttf "$PKG_STAGE/usr/share/fonts/truetype/aksum/"
fi

install -m 0644 "$ROOT_DIR/packaging/linux/aksum.xml" "$PKG_STAGE/usr/share/mime/packages/aksum.xml"
cp "$DIST_DIR"/docs/*.md "$PKG_STAGE/usr/share/doc/aksum/" 2>/dev/null || true
cp -r "$DIST_DIR/docs/api/." "$PKG_STAGE/usr/share/doc/aksum/api/"
for meta in VERSION LICENSE RELEASE_NOTES.md MANIFEST.json SBOM.spdx.json BUILD_METADATA.json SUPPORTED_TARGETS.json; do
    if [ -f "$DIST_DIR/$meta" ]; then
        install -m 0644 "$DIST_DIR/$meta" "$PKG_STAGE/usr/share/doc/aksum/$meta"
    fi
done
if [ -f "$ROOT_DIR/LICENSE" ]; then
    install -m 0644 "$ROOT_DIR/LICENSE" "$PKG_STAGE/usr/share/doc/aksum/copyright"
fi

INSTALLED_KB="$(du -sk "$PKG_STAGE/usr" | awk '{print $1}')"

cat > "$PKG_STAGE/DEBIAN/control" <<EOF
Package: aksum
Version: ${VERSION}-${PKG_REL}
Section: devel
Priority: optional
Architecture: ${ARCH}
Maintainer: AKSUM Project <maintainers@aksum-lang.org>
Homepage: https://github.com/zelalem-desta3/aksum
Depends: libc6 (>= 2.34)
Recommends: binutils, fonts-noto-core
Suggests: gcc, clang
Installed-Size: ${INSTALLED_KB}
Description: Native Ge'ez and multi-target AKSUM programming language toolchain
 AKSUM is a standalone compiled systems and application language supporting
 native Unicode Ge'ez keywords and .ኣክ source modules, direct ELF64
 code generation, built-in static Linux syscall runtime, WebAssembly (WASI),
 LSP server, DWARF/DAP debugger, profiler, and package manager.
EOF

cat > "$PKG_STAGE/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "configure" ]; then
    if command -v update-mime-database >/dev/null 2>&1 && [ -d /usr/share/mime ]; then
        update-mime-database /usr/share/mime >/dev/null 2>&1 || true
    fi
    if command -v fc-cache >/dev/null 2>&1 && [ -d /usr/share/fonts/truetype/aksum ]; then
        fc-cache -f /usr/share/fonts/truetype/aksum >/dev/null 2>&1 || true
    fi
fi
exit 0
EOF
chmod 0755 "$PKG_STAGE/DEBIAN/postinst"

cat > "$PKG_STAGE/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
exit 0
EOF
chmod 0755 "$PKG_STAGE/DEBIAN/prerm"

cat > "$PKG_STAGE/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
    if command -v update-mime-database >/dev/null 2>&1 && [ -d /usr/share/mime ]; then
        update-mime-database /usr/share/mime >/dev/null 2>&1 || true
    fi
    if command -v fc-cache >/dev/null 2>&1; then
        fc-cache -f >/dev/null 2>&1 || true
    fi
fi
exit 0
EOF
chmod 0755 "$PKG_STAGE/DEBIAN/postrm"

(
    cd "$PKG_STAGE"
    find usr -type f | sort | xargs md5sum > DEBIAN/md5sums
    chmod 0644 DEBIAN/md5sums
)

find "$PKG_STAGE" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} + 2>/dev/null || true

DEB_NAME="aksum_${VERSION}-${PKG_REL}_${ARCH}.deb"
DEB_PATH="$ROOT_DIR/dist/${DEB_NAME}"
mkdir -p "$ROOT_DIR/dist"
dpkg-deb --build --root-owner-group "$PKG_STAGE" "$DEB_PATH" >/dev/null
(cd "$ROOT_DIR/dist" && sha256sum "$DEB_NAME" > "${DEB_NAME}.sha256")

echo "Built Debian package: $DEB_PATH"
echo "  SHA-256: $(awk '{print $1}' "${DEB_PATH}.sha256")"
dpkg-deb -I "$DEB_PATH" | sed 's/^/  /'
