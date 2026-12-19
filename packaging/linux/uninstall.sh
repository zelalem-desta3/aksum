#!/usr/bin/env bash
set -euo pipefail

PREFIX="${AKSUM_PREFIX:-/usr/local}"
PURGE=0
YES=0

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
        --purge)
            PURGE=1
            shift
            ;;
        --yes|-y)
            YES=1
            shift
            ;;
        -h|--help)
            cat <<'USAGE'
AKSUM Uninstaller
Usage: ./uninstall.sh [--prefix <dir>] [--purge] [--yes]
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
        echo "Error: refusing unsafe uninstall prefix '$PREFIX'" >&2
        exit 1
        ;;
esac
if [ -n "${HOME:-}" ] && [ "$PREFIX" = "$HOME" ]; then
    echo "Error: refusing to uninstall directly from \$HOME ('$HOME')" >&2
    exit 1
fi

if [ "$YES" -eq 0 ] && [ -t 0 ]; then
    printf "Remove AKSUM from '%s'? [y/N]: " "$PREFIX"
    read -r ans
    case "$ans" in
        y|Y|yes|YES) ;;
        *) echo "Cancelled."; exit 1 ;;
    esac
fi

rm -f "$PREFIX/bin/aksum" "$PREFIX/lib/libaksum_rt.a" "$PREFIX/share/mime/packages/aksum.xml"
rm -rf \
    "$PREFIX/std" \
    "$PREFIX/lib/std" \
    "$PREFIX/runtime" \
    "$PREFIX/templates" \
    "$PREFIX/examples" \
    "$PREFIX/fonts" \
    "$PREFIX/config" \
    "$PREFIX/share/aksum" \
    "$PREFIX/share/doc/aksum" \
    "$PREFIX/share/fonts/truetype/aksum"

if command -v update-mime-database >/dev/null 2>&1 && [ -d "$PREFIX/share/mime" ]; then
    update-mime-database "$PREFIX/share/mime" >/dev/null 2>&1 || true
fi

if [ "$PURGE" -eq 1 ] && [ -n "${HOME:-}" ]; then
    rm -rf "$HOME/.aksum" "$HOME/.local/share/fonts/aksum"
    for rc in "$HOME/.profile" "$HOME/.bashrc"; do
        if [ -f "$rc" ] && grep -q "# >>> AKSUM >>>" "$rc" 2>/dev/null; then
            python3 - "$rc" <<'PY'
import sys
p = sys.argv[1]
lines = open(p, encoding="utf-8").read().splitlines(True)
out = []
skip = False
for ln in lines:
    if "# >>> AKSUM >>>" in ln:
        skip = True
        continue
    if "# <<< AKSUM <<<" in ln:
        skip = False
        continue
    if not skip:
        out.append(ln)
open(p, "w", encoding="utf-8").write("".join(out))
PY
        fi
    done
fi

echo "Uninstalled AKSUM from $PREFIX"
