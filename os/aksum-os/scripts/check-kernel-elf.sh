#!/usr/bin/env bash
set -euo pipefail
kernel="$1"

command -v readelf >/dev/null
command -v nm >/dev/null
test -s "$kernel"

readelf -h "$kernel" | grep -Eq 'Class:[[:space:]]+ELF64'
readelf -h "$kernel" | grep -Eq 'Machine:[[:space:]]+Advanced Micro Devices X86-64'
readelf -h "$kernel" | grep -Eq 'Type:[[:space:]]+EXEC'
readelf -h "$kernel" | grep -Eq 'Entry point address:'
readelf -l "$kernel" | grep -q 'LOAD'
nm "$kernel" | grep -Eq '[[:space:]]_start$'
nm "$kernel" | grep -Eq '[[:space:]]aksum_fn_kernel_main$'

if readelf -l "$kernel" | grep -q 'INTERP'; then
    echo "Kernel must not contain a dynamic interpreter segment." >&2
    exit 1
fi

echo "AKSUM kernel ELF verification: PASS"
readelf -h "$kernel" | grep -E 'Class:|Type:|Machine:|Entry point'
