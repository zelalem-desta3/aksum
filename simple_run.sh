#!/bin/bash
echo "🚀 Running AKSUM (Simplified)"

# Create assembly directly (bypassing compiler for now)
cat > program.s << 'ASM'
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
ASM

# Assemble and link
as program.s -o program.o
gcc -no-pie program.o -o program
./program
