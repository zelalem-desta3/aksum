# AKSUM OS — x86-64 GDT Reload, Context Switch, Ring-3 Transition, and Halt
.section .text
.global gdt_reload
.global ctx_switch
.global enter_usermode_iret
.global halt_forever
.global kernel_idle_addr

# void gdt_reload(u16 code_sel, u16 data_sel)
gdt_reload:
    mov %si, %ds
    mov %si, %es
    mov %si, %fs
    mov %si, %gs
    mov %si, %ss
    movzwq %di, %rax
    pushq %rax
    lea 1f(%rip), %rax
    pushq %rax
    lretq
1:
    ret

# void ctx_switch(u64 old_rsp_ptr, u64 new_rsp)
# Frame layout: [r15, r14, r13, r12, rbp, rbx, ret_rip]
ctx_switch:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    test %rdi, %rdi
    jz 1f
    mov %rsp, (%rdi)
1:
    mov %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret

# never enter_usermode_iret(u64 entry_rip, u64 user_rsp, u64 user_cs, u64 user_ss)
enter_usermode_iret:
    cli
    mov %cx, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    pushq %rcx
    pushq %rsi
    pushq $0x202
    pushq %rdx
    pushq %rdi
    iretq

# never halt_forever()
halt_forever:
1:
    cli
    hlt
    jmp 1b

# u64 kernel_idle_addr() — returns interrupt-enabled Ring-0 idle loop RIP
kernel_idle_addr:
    lea kernel_idle_entry(%rip), %rax
    ret
kernel_idle_entry:
    sti
    hlt
    jmp kernel_idle_entry
