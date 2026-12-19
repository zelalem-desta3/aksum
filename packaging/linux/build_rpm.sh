#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
VERSION="${AKSUM_VERSION:-3.0.1}"

if ! command -v rpmbuild >/dev/null 2>&1; then
    echo "rpmbuild is not installed on this host (required only to build .rpm packages)." >&2
    exit 1
fi

TAR_PATH="$ROOT_DIR/dist/aksum-${VERSION}-linux-x86_64.tar.gz"
if [ ! -f "$TAR_PATH" ]; then
    bash "$ROOT_DIR/scripts/build_dist.sh"
fi

TOPDIR="$(mktemp -d "${TMPDIR:-/tmp}/aksum_rpm_XXXXXX")"
trap 'rm -rf "$TOPDIR"' EXIT
mkdir -p "$TOPDIR"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}

cp "$TAR_PATH" "$TOPDIR/SOURCES/"
cp "$ROOT_DIR/packaging/linux/aksum.spec" "$TOPDIR/SPECS/"

rpmbuild --define "_topdir $TOPDIR" -bb "$TOPDIR/SPECS/aksum.spec"
find "$TOPDIR/RPMS" -name '*.rpm' -exec cp {} "$ROOT_DIR/dist/" \;
for r in "$ROOT_DIR/dist"/*.rpm; do
    [ -f "$r" ] && (cd "$ROOT_DIR/dist" && sha256sum "$(basename "$r")" > "$(basename "$r").sha256")
done
echo "Built RPM package(s) in $ROOT_DIR/dist"
