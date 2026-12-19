#!/usr/bin/env bash
set -euo pipefail

echo "Uninstalling AKSUM from macOS..."
rm -f /usr/local/bin/aksum /etc/paths.d/aksum
rm -rf /usr/local/aksum /Library/Application\ Support/AKSUM
if command -v pkgutil >/dev/null 2>&1; then
    pkgutil --forget org.aksumlang.pkg.toolchain >/dev/null 2>&1 || true
fi
echo "Uninstalled AKSUM cleanly."
