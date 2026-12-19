#!/usr/bin/env bash
set -euo pipefail

PREFIX="${AKSUM_PREFIX:-/usr/local}"
ADD_PATH=0
QUIET=0
SKIP_VERIFY=0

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
        --add-path)
            ADD_PATH=1
            shift
            ;;
        --no-path)
            ADD_PATH=0
            shift
            ;;
        --quiet|-q)
            QUIET=1
            shift
            ;;
        --skip-verify)
            SKIP_VERIFY=1
            shift
            ;;
        -h|--help)
            cat <<'USAGE'
AKSUM Universal Installer
Usage: ./install.sh [--prefix <dir>] [--add-path] [--quiet] [--skip-verify]

Options:
  --prefix <dir>   Target installation prefix (default: /usr/local)
  --add-path       Append <prefix>/bin to shell profile (~/.profile, ~/.bashrc)
  --quiet, -q      Minimal console output
  --skip-verify    Skip post-install compiler self-test
USAGE
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
done

case "$PREFIX" in
    ""|"/"|"/usr"|"/bin"|"/lib"|"/lib64"|"/etc"|"/var"|"/home")
        echo "Error: refusing unsafe install prefix '$PREFIX'" >&2
        exit 1
        ;;
esac
if [ -n "${HOME:-}" ] && [ "$PREFIX" = "$HOME" ]; then
    echo "Error: install directly into \$HOME ('$HOME') is disallowed; use '$HOME/.local' or '$HOME/.local/aksum'" >&2
    exit 1
fi

SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
# Allow invocation from packaging/linux/ during development or inside dist/AKSUM
if [ ! -f "$SRC_DIR/bin/aksum" ] && [ -f "$SRC_DIR/../../dist/AKSUM/bin/aksum" ]; then
    SRC_DIR="$(cd "$SRC_DIR/../../dist/AKSUM" && pwd)"
fi

if [ ! -x "$SRC_DIR/bin/aksum" ]; then
    echo "Error: AKSUM compiler binary missing at '$SRC_DIR/bin/aksum'." >&2
    exit 1
fi

STD_SRC=""
if [ -d "$SRC_DIR/std" ]; then
    STD_SRC="$SRC_DIR/std"
elif [ -d "$SRC_DIR/lib/std" ]; then
    STD_SRC="$SRC_DIR/lib/std"
else
    echo "Error: AKSUM standard library directory missing in '$SRC_DIR'." >&2
    exit 1
fi

mkdir -p \
    "$PREFIX/bin" \
    "$PREFIX/lib/std" \
    "$PREFIX/std" \
    "$PREFIX/runtime" \
    "$PREFIX/templates" \
    "$PREFIX/examples" \
    "$PREFIX/config" \
    "$PREFIX/fonts" \
    "$PREFIX/share/aksum" \
    "$PREFIX/share/doc/aksum/api" \
    "$PREFIX/share/mime/packages"

install -m 0755 "$SRC_DIR/bin/aksum" "$PREFIX/bin/aksum"

if [ -f "$SRC_DIR/lib/libaksum_rt.a" ]; then
    install -m 0644 "$SRC_DIR/lib/libaksum_rt.a" "$PREFIX/lib/libaksum_rt.a"
elif [ -f "$SRC_DIR/bin/libaksum_rt.a" ]; then
    install -m 0644 "$SRC_DIR/bin/libaksum_rt.a" "$PREFIX/lib/libaksum_rt.a"
fi

# Atomic replacement of stdlib (preserving user files outside PREFIX)
rm -rf "$PREFIX/std.new" "$PREFIX/lib/std.new"
mkdir -p "$PREFIX/std.new" "$PREFIX/lib/std.new"
cp "$STD_SRC"/*.ak "$PREFIX/std.new/"
cp "$STD_SRC"/*.ak "$PREFIX/lib/std.new/"
chmod 0644 "$PREFIX/std.new"/*.ak "$PREFIX/lib/std.new"/*.ak
rm -rf "$PREFIX/std" "$PREFIX/lib/std"
mv "$PREFIX/std.new" "$PREFIX/std"
mv "$PREFIX/lib/std.new" "$PREFIX/lib/std"

if [ -d "$SRC_DIR/runtime" ]; then
    cp -r "$SRC_DIR/runtime/." "$PREFIX/runtime/"
fi
if [ -d "$SRC_DIR/templates" ]; then
    rm -rf "$PREFIX/templates"
    cp -r "$SRC_DIR/templates" "$PREFIX/templates"
fi
if [ -d "$SRC_DIR/examples" ]; then
    rm -rf "$PREFIX/examples" "$PREFIX/share/aksum/examples"
    cp -r "$SRC_DIR/examples" "$PREFIX/examples"
    cp -r "$SRC_DIR/examples" "$PREFIX/share/aksum/examples"
fi
if [ -d "$SRC_DIR/config" ]; then
    cp -r "$SRC_DIR/config/." "$PREFIX/config/"
fi
if [ -d "$SRC_DIR/fonts" ]; then
    cp -r "$SRC_DIR/fonts/." "$PREFIX/fonts/"
    if ls "$SRC_DIR/fonts"/*.ttf >/dev/null 2>&1; then
        FONT_DST="$PREFIX/share/fonts/truetype/aksum"
        if [ -n "${HOME:-}" ] && [ "${PREFIX#${HOME}}" != "$PREFIX" ]; then
            FONT_DST="$HOME/.local/share/fonts/aksum"
        fi
        mkdir -p "$FONT_DST"
        cp "$SRC_DIR/fonts"/*.ttf "$FONT_DST/"
        if command -v fc-cache >/dev/null 2>&1; then
            fc-cache -f "$FONT_DST" >/dev/null 2>&1 || true
        fi
    fi
fi

if [ -d "$SRC_DIR/docs" ]; then
    cp "$SRC_DIR"/docs/*.md "$PREFIX/share/doc/aksum/" 2>/dev/null || true
    if [ -d "$SRC_DIR/docs/api" ]; then
        cp -r "$SRC_DIR/docs/api/." "$PREFIX/share/doc/aksum/api/"
    fi
fi
for meta in VERSION LICENSE RELEASE_NOTES.md MANIFEST.json SBOM.spdx.json BUILD_METADATA.json SUPPORTED_TARGETS.json SHA256SUMS; do
    if [ -f "$SRC_DIR/$meta" ]; then
        install -m 0644 "$SRC_DIR/$meta" "$PREFIX/share/doc/aksum/$meta"
    fi
done

# Register .ኣክ / .ak MIME type
if [ -f "$SRC_DIR/config/aksum.xml" ]; then
    install -m 0644 "$SRC_DIR/config/aksum.xml" "$PREFIX/share/mime/packages/aksum.xml"
elif [ -f "$(dirname "$0")/aksum.xml" ]; then
    install -m 0644 "$(dirname "$0")/aksum.xml" "$PREFIX/share/mime/packages/aksum.xml"
fi
if command -v update-mime-database >/dev/null 2>&1 && [ -w "$PREFIX/share/mime" ]; then
    update-mime-database "$PREFIX/share/mime" >/dev/null 2>&1 || true
fi

if [ "$ADD_PATH" -eq 1 ] && [ -n "${HOME:-}" ] && [ -w "$HOME" ]; then
    add_to_rc() {
        local rc="$1"
        if [ -f "$rc" ] && grep -q "# >>> AKSUM >>>" "$rc" 2>/dev/null; then
            return 0
        fi
        {
            echo ""
            echo "# >>> AKSUM >>>"
            echo "export AKSUM_HOME=\"$PREFIX\""
            echo "export PATH=\"$PREFIX/bin:\$PATH\""
            echo "# <<< AKSUM <<<"
        } >> "$rc"
    }
    add_to_rc "$HOME/.profile"
    if [ -f "$HOME/.bashrc" ]; then
        add_to_rc "$HOME/.bashrc"
    fi
fi

if [ "$SKIP_VERIFY" -eq 0 ]; then
    "$PREFIX/bin/aksum" --version >/dev/null
    "$PREFIX/bin/aksum" doctor --std-dir "$PREFIX/std" >/dev/null 2>&1 || true
fi

if [ "$QUIET" -eq 0 ]; then
    echo "Installed AKSUM 3.0.1 to $PREFIX"
    echo "  Compiler : $PREFIX/bin/aksum"
    echo "  Stdlib   : $PREFIX/std"
    echo "  Runtime  : $PREFIX/lib/libaksum_rt.a"
    echo "  Templates: $PREFIX/templates"
    echo "  Docs     : $PREFIX/share/doc/aksum"
    case ":$PATH:" in
        *":$PREFIX/bin:"*) ;;
        *) echo "  PATH     : export PATH=\"$PREFIX/bin:\$PATH\" (or run './install.sh --prefix \"$PREFIX\" --add-path')" ;;
    esac
fi
