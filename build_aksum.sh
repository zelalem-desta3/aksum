#!/bin/bash
# AKSUM Build Script - Complete Working Version

SOURCE="$1"
OUTPUT="${2:-${SOURCE%.አክ}}"

if [ -z "$SOURCE" ]; then
    echo "Usage: ./build_aksum.sh <source.አክ> [output]"
    echo "Example: ./build_aksum.sh program.አክ"
    exit 1
fi

echo "🔨 Building $SOURCE -> $OUTPUT"

# Step 1: Compile to assembly
./aksumc "$SOURCE" -o "$OUTPUT.s" -S 2>/dev/null

# Step 2: Assemble
as "$OUTPUT.s" -o "$OUTPUT.o" 2>/dev/null

# Step 3: Link with runtime
gcc -no-pie "$OUTPUT.o" runtime_clean.o -o "$OUTPUT" 2>/dev/null

if [ -f "$OUTPUT" ]; then
    echo "✅ Build successful!"
    echo ""
    echo "▶️  Output:"
    ./"$OUTPUT"
else
    echo "❌ Build failed"
    echo "Check:"
    echo "  - $SOURCE exists"
    echo "  - runtime_clean.o exists"
    echo "  - aksumc works"
    exit 1
fi
