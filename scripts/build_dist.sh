#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
DIST_DIR="$ROOT_DIR/dist/AKSUM"
TAR_PATH="$ROOT_DIR/dist/aksum-2.0.0-linux-x86_64.tar.gz"

echo "Building AKSUM 2.0 Native compiler..."
make -C "$ROOT_DIR/c-compiler" all

echo "Generating offline API documentation..."
"$ROOT_DIR/c-compiler/build/aksum" doc "$ROOT_DIR/lib/std" -o "$ROOT_DIR/docs/api"

echo "Assembling distributable bundle in $DIST_DIR..."
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR/bin" "$DIST_DIR/lib/std" "$DIST_DIR/docs/api" "$DIST_DIR/examples" "$DIST_DIR/benchmarks" "$DIST_DIR/tools/aksum_selfhost/src" "$DIST_DIR/tools/aksum_selfhost/tests"

cp "$ROOT_DIR/c-compiler/build/aksum" "$DIST_DIR/bin/aksum"
chmod 755 "$DIST_DIR/bin/aksum"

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

echo "Installed AKSUM 2.0 Native to $PREFIX"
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
echo "Uninstalled AKSUM 2.0 Native from $PREFIX"
EOF
chmod 755 "$DIST_DIR/uninstall.sh"

(
    cd "$DIST_DIR"
    find bin lib docs examples benchmarks tools install.sh uninstall.sh -type f | sort | xargs sha256sum > SHA256SUMS
)

tar -C "$ROOT_DIR/dist" -czf "$TAR_PATH" AKSUM
(cd "$ROOT_DIR/dist" && sha256sum aksum-2.0.0-linux-x86_64.tar.gz > aksum-2.0.0-linux-x86_64.tar.gz.sha256)

echo "Distributable bundle ready:"
echo "  Directory : $DIST_DIR"
echo "  Tarball   : $TAR_PATH"
