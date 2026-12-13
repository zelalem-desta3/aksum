#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOOLS="$ROOT/.tools"
DEST="$TOOLS/limine"
VERSION="v8.7.0"

mkdir -p "$TOOLS"
if [[ -d "$DEST/.git" ]]; then
  git -C "$DEST" fetch --depth 1 origin "refs/tags/$VERSION:refs/tags/$VERSION"
  git -C "$DEST" checkout --detach "$VERSION"
else
  git clone --depth 1 --branch "$VERSION" --recursive \
    https://github.com/limine-bootloader/limine.git "$DEST"
fi

make -C "$DEST"
for artifact in limine limine-bios.sys limine-bios-cd.bin limine-uefi-cd.bin BOOTX64.EFI; do
  test -f "$DEST/$artifact" || { echo "Limine build did not produce $artifact" >&2; exit 1; }
done
test -x "$DEST/limine"
echo "Limine $VERSION ready at $DEST"
