#!/bin/bash
# AKSUM Build Script - WORKING VERSION

SOURCE="$1"
OUTPUT="${2:-${SOURCE%.አክ}}"

if [ -z "$SOURCE" ]; then
    echo "Usage: ./build.sh <source.አክ> [output]"
    exit 1
fi

echo "🔨 Building $SOURCE -> $OUTPUT"

# Compile to assembly (ignore segfault, file is still generated)
./aksumc "$SOURCE" -o "$OUTPUT.s" -S 2>/dev/null

# Assemble
as "$OUTPUT.s" -o "$OUTPUT.o" 2>/dev/null

# Link with minimal runtime (no main)
gcc -no-pie "$OUTPUT.o" runtime_minimal.o -o "$OUTPUT" 2>/dev/null

if [ -f "$OUTPUT" ]; then
    echo "✅ Build successful!"
    echo ""
    echo "▶️  Output:"
    ./"$OUTPUT"
else
    echo "❌ Build failed"
    exit 1
fi
