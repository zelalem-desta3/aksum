#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
OS_NAME="$(uname -s 2>/dev/null || echo unknown)"

FOUND=0
check_path() {
    if [ -f "$1" ]; then
        echo "OK: Found Ethiopic font: $1"
        FOUND=1
    fi
}

for p in \
    "$SCRIPT_DIR/NotoSansEthiopic-Regular.ttf" \
    "/usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf" \
    "/usr/share/fonts/truetype/abyssinica/AbyssinicaSIL-Regular.ttf" \
    "/usr/share/fonts/google-noto/NotoSansEthiopic-Regular.ttf" \
    "/usr/local/share/fonts/aksum/NotoSansEthiopic-Regular.ttf" \
    "${HOME:-}/Library/Fonts/NotoSansEthiopic-Regular.ttf" \
    "/Library/Fonts/Kefa.ttc" \
    "/System/Library/Fonts/Supplemental/Kefa.ttc"; do
    check_path "$p"
done

if command -v fc-list >/dev/null 2>&1; then
    FC_MATCH="$(fc-list :lang=gez file family 2>/dev/null | head -n 5 || true)"
    if [ -n "$FC_MATCH" ]; then
        echo "Fontconfig Ge'ez (gez) fonts detected:"
        echo "$FC_MATCH"
        FOUND=1
    fi
fi

if [ "$FOUND" -eq 0 ]; then
    echo "WARNING: No Ethiopic (Ge'ez) TrueType font detected."
    case "$OS_NAME" in
        Linux)
            echo "Install on Debian/Ubuntu: sudo apt-get install -y fonts-noto-core"
            echo "Install on Fedora/RHEL  : sudo dnf install -y google-noto-sans-ethiopic-fonts"
            ;;
        Darwin)
            echo "macOS includes Kefa; optionally copy NotoSansEthiopic-Regular.ttf into ~/Library/Fonts/"
            ;;
    esac
    exit 1
fi
