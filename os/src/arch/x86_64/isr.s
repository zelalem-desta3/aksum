# AKSUM OS — x86-64 Interrupt Service Routine Stubs (0..255) & Common Dispatcher
.section .text
.global isr_get_stub
.extern isr_dispatch

.macro ISR_NOERR num
isr_stub_\num:
    pushq $0
    pushq $\num
    jmp isr_common
.endm

.macro ISR_ERR num
isr_stub_\num:
    pushq $\num
    jmp isr_common
.endm

.altmacro
.macro GEN_ISR_NOERR_RANGE from, to
    ISR_NOERR \from
    .if \to - \from
        GEN_ISR_NOERR_RANGE %(\from+1), \to
    .endif
.endm

# CPU Exceptions 0..31 (error code pushed by hardware on 8,10,11,12,13,14,17,21,29,30)
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

# IRQs & Software Vectors 32..255
GEN_ISR_NOERR_RANGE 32, 95
GEN_ISR_NOERR_RANGE 96, 159
GEN_ISR_NOERR_RANGE 160, 223
GEN_ISR_NOERR_RANGE 224, 255

isr_common:
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    mov %rsp, %rdi
    cld
    call isr_dispatch
    test %rax, %rax
    jz 1f
    mov %rax, %rsp
1:
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    popq %rdx
    popq %rcx
    popq %rax
    addq $16, %rsp
    iretq

# u64 isr_get_stub(u64 vec)
isr_get_stub:
    cmp $256, %rdi
    jb 2f
    xor %eax, %eax
    ret
2:
    lea isr_stub_table(%rip), %rax
    mov (%rax, %rdi, 8), %rax
    ret

.section .rodata
.align 8
.macro PTR_ENTRY n
    .quad isr_stub_\n
.endm
.macro GEN_PTR_RANGE from, to
    PTR_ENTRY \from
    .if \to - \from
        GEN_PTR_RANGE %(\from+1), \to
    .endif
.endm

isr_stub_table:
    GEN_PTR_RANGE 0, 63
    GEN_PTR_RANGE 64, 127
    GEN_PTR_RANGE 128, 191
    GEN_PTR_RANGE 192, 255
