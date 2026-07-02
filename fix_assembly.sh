#!/bin/bash
# Convert macOS assembly to Linux GNU as format

INPUT="$1"
OUTPUT="${INPUT%.s}_linux.s"

sed -e 's/\.section __TEXT,__cstring,cstring_literals/.section .rodata/g' \
    -e 's/\.asciz/.asciz/g' \
    -e 's/_aksum_main/aksum_main/g' \
    -e 's/_aksum_print/aksum_print/g' \
    -e 's/_aksum_println/aksum_println/g' \
    -e 's/_aksum_print_int/aksum_print_int/g' \
    "$INPUT" > "$OUTPUT"

echo "✅ Converted to: $OUTPUT"
