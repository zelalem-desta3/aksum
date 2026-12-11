#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="2.1.0"
DIST_DIR="$ROOT_DIR/dist/AKSUM"
TAR_NAME="aksum-${VERSION}-linux-x86_64.tar.gz"
TAR_PATH="$ROOT_DIR/dist/${TAR_NAME}"

echo "Building AKSUM ${VERSION} Native compiler..."
make -C "$ROOT_DIR/c-compiler" all

echo "Generating offline API documentation..."
"$ROOT_DIR/c-compiler/build/aksum" doc "$ROOT_DIR/lib/std" -o "$ROOT_DIR/docs/api"

echo "Assembling distributable bundle in $DIST_DIR..."
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR/bin" "$DIST_DIR/lib/std" "$DIST_DIR/docs/api" "$DIST_DIR/examples" "$DIST_DIR/benchmarks" "$DIST_DIR/tools/aksum_selfhost/src" "$DIST_DIR/tools/aksum_selfhost/tests"

cp "$ROOT_DIR/c-compiler/build/aksum" "$DIST_DIR/bin/aksum"
chmod 755 "$DIST_DIR/bin/aksum"
if [ -f "$ROOT_DIR/LICENSE" ]; then
    cp "$ROOT_DIR/LICENSE" "$DIST_DIR/LICENSE"
fi

cp "$ROOT_DIR"/lib/std/*.ak "$DIST_DIR/lib/std/"
cp "$ROOT_DIR"/examples/*.ak "$DIST_DIR/examples/"
cp "$ROOT_DIR"/benchmarks/*.ak "$ROOT_DIR"/benchmarks/*.c "$ROOT_DIR"/benchmarks/*.sh "$DIST_DIR/benchmarks/" 2>/dev/null || true
cp "$ROOT_DIR"/tools/aksum_selfhost/aksum.toml "$DIST_DIR/tools/aksum_selfhost/" 2>/dev/null || true
cp "$ROOT_DIR"/tools/aksum_selfhost/src/*.ak "$DIST_DIR/tools/aksum_selfhost/src/" 2>/dev/null || true
cp "$ROOT_DIR"/tools/aksum_selfhost/tests/*.ak "$DIST_DIR/tools/aksum_selfhost/tests/" 2>/dev/null || true

for docfile in "$ROOT_DIR"/*.md "$ROOT_DIR"/docs/*.md; do
    if [ -f "$docfile" ]; then
        cp "$docfile" "$DIST_DIR/docs/"
    fi
done
cp "$ROOT_DIR"/docs/api/* "$DIST_DIR/docs/api/"

cat > "$DIST_DIR/install.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

PREFIX="/usr/local"
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --prefix=*)
            PREFIX="${1#*=}"
            shift
            ;;
        -h|--help)
            echo "Usage: ./install.sh [--prefix <dir>]"
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
done

SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$PREFIX/bin" "$PREFIX/lib/std" "$PREFIX/share/doc/aksum/api" "$PREFIX/share/aksum/examples"

cp "$SRC_DIR/bin/aksum" "$PREFIX/bin/aksum"
chmod 755 "$PREFIX/bin/aksum"
cp "$SRC_DIR"/lib/std/*.ak "$PREFIX/lib/std/"
cp "$SRC_DIR"/examples/*.ak "$PREFIX/share/aksum/examples/"
cp "$SRC_DIR"/docs/*.md "$PREFIX/share/doc/aksum/" 2>/dev/null || true
cp "$SRC_DIR"/docs/api/* "$PREFIX/share/doc/aksum/api/"
if [ -f "$SRC_DIR/MANIFEST.json" ]; then
    cp "$SRC_DIR/MANIFEST.json" "$PREFIX/share/doc/aksum/MANIFEST.json"
fi
if [ -f "$SRC_DIR/SBOM.spdx.json" ]; then
    cp "$SRC_DIR/SBOM.spdx.json" "$PREFIX/share/doc/aksum/SBOM.spdx.json"
fi

echo "Installed AKSUM 2.1.0 Native to $PREFIX"
echo "  Binary : $PREFIX/bin/aksum"
echo "  Stdlib : $PREFIX/lib/std"
echo "  Docs   : $PREFIX/share/doc/aksum"
echo "Add to PATH if needed: export PATH=\"$PREFIX/bin:\$PATH\""
EOF
chmod 755 "$DIST_DIR/install.sh"

cat > "$DIST_DIR/uninstall.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail

PREFIX="/usr/local"
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --prefix=*)
            PREFIX="${1#*=}"
            shift
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
done

rm -f "$PREFIX/bin/aksum"
rm -rf "$PREFIX/lib/std" "$PREFIX/share/doc/aksum" "$PREFIX/share/aksum"
echo "Uninstalled AKSUM 2.1.0 Native from $PREFIX"
EOF
chmod 755 "$DIST_DIR/uninstall.sh"

# Generate SHA256SUMS, MANIFEST.json, and SBOM.spdx.json deterministically
(
    cd "$DIST_DIR"
    find bin lib docs examples benchmarks tools install.sh uninstall.sh LICENSE -type f 2>/dev/null | sort | xargs sha256sum > SHA256SUMS
    python3 - "$VERSION" <<'PY'
import hashlib, json, os, sys

ver = sys.argv[1]
files = []
for root, _, names in os.walk("."):
    for nm in names:
        rel = os.path.normpath(os.path.join(root, nm))
        if rel in ("MANIFEST.json", "SBOM.spdx.json", "SHA256SUMS"):
            continue
        with open(rel, "rb") as f:
            data = f.read()
        files.append({
            "path": rel,
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        })
files.sort(key=lambda x: x["path"])

manifest = {
    "name": "aksum-native",
    "version": ver,
    "target": "x86_64-linux",
    "license": "MIT",
    "compiler": {"binary": "bin/aksum", "arch": "x86_64-linux"},
    "fileCount": len(files),
    "files": files,
}
with open("MANIFEST.json", "w", encoding="utf-8") as mf:
    json.dump(manifest, mf, indent=2)
    mf.write("\n")

spdx = {
    "spdxVersion": "SPDX-2.3",
    "dataLicense": "CC0-1.0",
    "SPDXID": "SPDXRef-DOCUMENT",
    "name": f"AKSUM-Native-{ver}",
    "documentNamespace": f"https://aksum-lang.org/spdx/aksum-{ver}-x86_64-linux",
    "creationInfo": {
        "created": "2026-12-11T00:00:00Z",
        "creators": ["Tool: aksum-build-dist-2.1.0"],
    },
    "packages": [
        {
            "name": "aksum-compiler",
            "SPDXID": "SPDXRef-Package-Compiler",
            "versionInfo": ver,
            "downloadLocation": "NOASSERTION",
            "licenseConcluded": "MIT",
            "licenseDeclared": "MIT",
            "filesAnalyzed": True,
            "description": "Standalone C11 AKSUM compiler, x86-64 ELF64 assembler/linker, debugger, profiler, LSP, and pkg manager",
        },
        {
            "name": "aksum-stdlib",
            "SPDXID": "SPDXRef-Package-Stdlib",
            "versionInfo": ver,
            "downloadLocation": "NOASSERTION",
            "licenseConcluded": "MIT",
            "licenseDeclared": "MIT",
            "filesAnalyzed": True,
            "description": "23 AKSUM standard library modules (lib/std/*.ak)",
        },
        {
            "name": "aksum-selfhost-frontend",
            "SPDXID": "SPDXRef-Package-Selfhost",
            "versionInfo": ver,
            "downloadLocation": "NOASSERTION",
            "licenseConcluded": "MIT",
            "licenseDeclared": "MIT",
            "filesAnalyzed": True,
            "description": "Self-hosted AKSUM compiler stages (tools/aksum_selfhost)",
        },
    ],
    "relationships": [
        {"spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES", "relatedSpdxElement": "SPDXRef-Package-Compiler"},
        {"spdxElementId": "SPDXRef-Package-Compiler", "relationshipType": "DEPENDS_ON", "relatedSpdxElement": "SPDXRef-Package-Stdlib"},
        {"spdxElementId": "SPDXRef-Package-Compiler", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-Package-Selfhost"},
    ],
}
with open("SBOM.spdx.json", "w", encoding="utf-8") as sf:
    json.dump(spdx, sf, indent=2)
    sf.write("\n")
PY
)

tar -C "$ROOT_DIR/dist" -czf "$TAR_PATH" AKSUM
(cd "$ROOT_DIR/dist" && sha256sum "$TAR_NAME" > "${TAR_NAME}.sha256")

# Offline clean-machine install & uninstall verification
VERIFY_TMP="$(mktemp -d /tmp/ak_dist_verify_XXXXXX)"
trap 'rm -rf "$VERIFY_TMP"' EXIT
tar -C "$VERIFY_TMP" -xzf "$TAR_PATH"
(cd "$VERIFY_TMP/AKSUM" && sha256sum -c SHA256SUMS >/dev/null)
mkdir -p "$VERIFY_TMP/prefix"
env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP" bash "$VERIFY_TMP/AKSUM/install.sh" --prefix "$VERIFY_TMP/prefix"
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" version
env -i PATH="$VERIFY_TMP/prefix/bin:/usr/bin:/bin" HOME="$VERIFY_TMP" "$VERIFY_TMP/prefix/bin/aksum" build "$VERIFY_TMP/prefix/share/aksum/examples/hello_geez.ak" -o "$VERIFY_TMP/hello_out"
"$VERIFY_TMP/hello_out" >/dev/null
env -i PATH="/usr/bin:/bin" HOME="$VERIFY_TMP" bash "$VERIFY_TMP/AKSUM/uninstall.sh" --prefix "$VERIFY_TMP/prefix"
test ! -e "$VERIFY_TMP/prefix/bin/aksum"
test ! -e "$VERIFY_TMP/prefix/lib/std"

echo "Distributable bundle ready & offline install/uninstall verified:"
echo "  Directory : $DIST_DIR"
echo "  Tarball   : $TAR_PATH"
echo "  Manifest  : $DIST_DIR/MANIFEST.json"
echo "  SBOM      : $DIST_DIR/SBOM.spdx.json"
