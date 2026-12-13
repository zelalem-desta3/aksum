#!/usr/bin/env bash
set -euo pipefail

iso="$1"
qemu="qemu-system-x86_64"
log="$(mktemp)"
trap 'rm -f "$log"' EXIT

command -v "$qemu" >/dev/null || { echo "Missing QEMU executable: $qemu" >&2; exit 1; }
test -s "$iso"

set +e
"$qemu" -M q35 -m 256M -cdrom "$iso" \
    -serial "file:$log" -display none -no-reboot -no-shutdown \
    -device isa-debug-exit,iobase=0xf4,iosize=0x04
rc=$?
set -e

cat "$log"
if [[ "$rc" -ne 33 ]]; then
    echo "Expected QEMU debug-exit status 33 (kernel PASS), got $rc" >&2
    exit 1
fi

grep -Fq "AKSUM OS: booted via Limine" "$log"
grep -Fq "AKSUM compiler: native freestanding object linked" "$log"
grep -Fq "AKSUM kernel entry: PASS" "$log"
if grep -Fq "AKSUM kernel entry: FAIL" "$log"; then
    echo "AKSUM kernel reported a failed entry check." >&2
    exit 1
fi

echo "AKSUM OS QEMU boot smoke test: PASS"
