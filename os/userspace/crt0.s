# AKSUM OS Ring-3 Userspace Crt0 & Syscall ABI Bridge
.section .text.crt0, "ax"
.weak _start
.weak main
.global aksum_syscall0
.global aksum_syscall1
.global aksum_syscall3
.global aksum_syscall4

_start:
    # Stack at entry: [argc, argv0..argvN, NULL, envp0..envpM, NULL]
    mov (%rsp), %rdi
    lea 8(%rsp), %rsi
    lea 16(%rsp, %rdi, 8), %rdx
    and $-16, %rsp
    call main
    mov %rax, %rdi
    xor %rax, %rax      # SYS_EXIT = 0
    int $0x80
1:
    pause
    jmp 1b

main:
    xor %eax, %eax
    ret

# i64 aksum_syscall0(u64 num)
aksum_syscall0:
    mov %rdi, %rax
    int $0x80
    ret

# i64 aksum_syscall1(u64 num, u64 a0)
aksum_syscall1:
    mov %rdi, %rax
    mov %rsi, %rdi
    int $0x80
    ret

# i64 aksum_syscall3(u64 num, u64 a0, u64 a1, u64 a2)
aksum_syscall3:
    mov %rdi, %rax
    mov %rsi, %rdi
    mov %rdx, %rsi
    mov %rcx, %rdx
    int $0x80
    ret

# i64 aksum_syscall4(u64 num, u64 a0, u64 a1, u64 a2, u64 a3)
aksum_syscall4:
    mov %rdi, %rax
    mov %rsi, %rdi
    mov %rdx, %rsi
    mov %rcx, %rdx
    mov %r8, %r10
    int $0x80
    ret
