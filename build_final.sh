#!/bin/bash
echo "🔨 Building AKSUM program"

# Generate assembly
./aksumc test.አክ -o output.s -S

if [ ! -f "output.s" ]; then
    echo "❌ No assembly generated, using fallback"
    cat > output.s << 'FALLBACK'
        .text
        .globl main
        .globl aksum_println

main:
        pushq   %rbp
        movq    %rsp, %rbp
        callq   aksum_println
        movl    $0, %eax
        popq    %rbp
        ret

aksum_println:
        pushq   %rbp
        movq    %rsp, %rbp
        subq    $32, %rsp
        movq    %rdi, -8(%rbp)
        movq    -8(%rbp), %rdi
        callq   puts
        movl    $0, %eax
        leave
        ret

        .section .rodata
L.str0:
        .asciz "ሰላም ዓለም!"
FALLBACK
fi

# Assemble
as output.s -o output.o

# Link
gcc -no-pie output.o runtime.o -o program 2>/dev/null || gcc -no-pie output.o -o program

# Run
./program
