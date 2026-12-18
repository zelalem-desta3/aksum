# AKSUM OS — x86-64 Higher-Half Boot Entry (_start)
.section .text.boot, "ax"
.global _start
.global kernel_stack_top
.extern kernel_main

_start:
    cli
    lea kernel_stack_top(%rip), %rsp
    and $-16, %rsp
    xor %rbp, %rbp
    call kernel_main
1:
    cli
    hlt
    jmp 1b

.section .bss
.align 4096
kernel_stack_bottom:
    .skip 131072
kernel_stack_top:
