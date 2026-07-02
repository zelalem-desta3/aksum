#!/bin/bash
echo "🚀 Building AKSUM program for Linux"

SOURCE="$1"
OUTPUT="${2:-program}"

if [ -z "$SOURCE" ]; then
    echo "Usage: ./build_aksum_linux.sh <source.አክ> [output]"
    exit 1
fi

# Generate assembly
echo "📝 Generating assembly..."
./aksumc "$SOURCE" -o "$OUTPUT.s" -S

# Convert to Linux format (if needed)
if [ -f "$OUTPUT.s" ]; then
    echo "🔧 Converting to Linux assembly..."
    sed -i 's/\.section __TEXT,__cstring,cstring_literals/.section .rodata/g' "$OUTPUT.s"
    sed -i 's/\.asciz/.asciz/g' "$OUTPUT.s"
    sed -i 's/_aksum_main/aksum_main/g' "$OUTPUT.s"
    sed -i 's/_aksum_print/aksum_print/g' "$OUTPUT.s"
    sed -i 's/_aksum_println/aksum_println/g' "$OUTPUT.s"
    sed -i 's/_aksum_print_int/aksum_print_int/g' "$OUTPUT.s"
fi

# Assemble
echo "🔧 Assembling..."
as "$OUTPUT.s" -o "$OUTPUT.o"

# Link
echo "🔗 Linking..."
gcc -no-pie "$OUTPUT.o" runtime.o -o "$OUTPUT"

# Run
echo "▶️  Running..."
./"$OUTPUT"
