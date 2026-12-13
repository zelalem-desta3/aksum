/* AKSUM OS x86-64 Limine entry shim. */
.intel_syntax noprefix

.section ".limine_requests_start","a"
.align 8
    .quad 0xf6b8f4b39de7d1ae
    .quad 0xfab91a6940fcb9cf
    .quad 0x785c6ed015d3e316

.section ".limine_requests","a"
.align 8
.global limine_base_revision
limine_base_revision:
    .quad 0xf9562b2d5c95a6c8
    .quad 0x6a7b384944536bdc
    .quad 3

.align 8
.global limine_memmap_request
limine_memmap_request:
    .quad 0x67cf3d9d378a806f
    .quad 0xe304acdfc50c3c62
    .quad 0
    .quad 0

.align 8
.global limine_framebuffer_request
limine_framebuffer_request:
    .quad 0x9d5827dcd881dd75
    .quad 0xa3148604f6fab11b
    .quad 0
    .quad 0

.section ".limine_requests_end","a"
.align 8
    .quad 0xadc0e0531bb10d03
    .quad 0x9572709f31764c62

.section .text.boot,"ax"
.global _start
.type _start, @function
.extern aksum_fn_kernel_main
_start:
    cli
    lea rsp, [rip + stack_top]
    and rsp, -16
    xor rbp, rbp

    /* Initialize COM1: 38400 baud, 8N1, FIFO enabled. */
    mov dx, 0x3f9
    xor al, al
    out dx, al
    mov dx, 0x3fb
    mov al, 0x80
    out dx, al
    mov dx, 0x3f8
    mov al, 0x03
    out dx, al
    mov dx, 0x3f9
    xor al, al
    out dx, al
    mov dx, 0x3fb
    mov al, 0x03
    out dx, al
    mov dx, 0x3fa
    mov al, 0xc7
    out dx, al
    mov dx, 0x3fc
    mov al, 0x0b
    out dx, al

    lea rsi, [rip + boot_banner]
    call serial_write

    call aksum_fn_kernel_main
    cmp rax, 42
    jne .Lkernel_failed

    lea rsi, [rip + pass_message]
    call serial_write
    mov dx, 0xf4
    mov eax, 0x10
    out dx, eax
.Lhalt:
    hlt
    jmp .Lhalt

.Lkernel_failed:
    lea rsi, [rip + fail_message]
    call serial_write
    mov dx, 0xf4
    mov eax, 0x11
    out dx, eax
    jmp .Lhalt
.size _start, .-_start

.type serial_write, @function
serial_write:
    push rbx
    mov rbx, rsi
.Lserial_next:
    mov al, byte ptr [rbx]
    test al, al
    jz .Lserial_done
.Lserial_wait:
    mov dx, 0x3fd
    in al, dx
    test al, 0x20
    jz .Lserial_wait
    mov dx, 0x3f8
    mov al, byte ptr [rbx]
    out dx, al
    inc rbx
    jmp .Lserial_next
.Lserial_done:
    pop rbx
    ret
.size serial_write, .-serial_write

.section .rodata
boot_banner:
    .asciz "AKSUM OS: booted via Limine\r\nAKSUM compiler: native freestanding object linked\r\n"
pass_message:
    .asciz "AKSUM kernel entry: PASS\r\n"
fail_message:
    .asciz "AKSUM kernel entry: FAIL\r\n"

.section .bss
.align 16
stack_bottom:
    .skip 16384
stack_top:

.section .note.GNU-stack,"",@progbits
