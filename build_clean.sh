#!/bin/bash
# Clean AKSUM Build Script

SOURCE="$1"
OUTPUT="${2:-${SOURCE%.አክ}}"

if [ -z "$SOURCE" ]; then
    echo "Usage: ./build_clean.sh <source.አክ> [output]"
    exit 1
fi

echo "🔨 Building $SOURCE -> $OUTPUT"

# Clean old files
rm -f "$OUTPUT.s" "$OUTPUT.o" "$OUTPUT"

# Step 1: Compile to assembly
echo "📝 Compiling..."
./aksumc "$SOURCE" -o "$OUTPUT.s" -S

if [ ! -f "$OUTPUT.s" ]; then
    echo "❌ Compilation failed - no assembly generated"
    exit 1
fi

echo "✅ Assembly generated: $OUTPUT.s"

# Step 2: Assemble
echo "🔧 Assembling..."
as "$OUTPUT.s" -o "$OUTPUT.o"

if [ ! -f "$OUTPUT.o" ]; then
    echo "❌ Assembly failed"
    exit 1
fi

# Step 3: Link
echo "🔗 Linking..."
gcc -no-pie "$OUTPUT.o" runtime_minimal.o -o "$OUTPUT"

if [ ! -f "$OUTPUT" ]; then
    echo "❌ Linking failed"
    exit 1
fi

echo "✅ Build successful!"
echo ""
echo "▶️  Output:"
./"$OUTPUT"
