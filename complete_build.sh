#!/bin/bash
echo "🚀 Building AKSUM program: $1"

# Step 1: Generate assembly
echo "📝 Generating assembly..."
./aksumc "$1" -o program.s -S

# Step 2: Assemble
echo "🔧 Assembling..."
as program.s -o program.o

# Step 3: Link with runtime
echo "🔗 Linking..."
gcc -no-pie program.o runtime.o -o program

# Step 4: Run
echo "▶️  Running..."
./program

# Cleanup
rm -f program.s program.o
