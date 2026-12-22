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

# Preemptive kernel worker address getters (System V x86-64 ABI)
.global task_alpha_addr
.global task_beta_addr
.global task_gamma_addr
.global ring3_valid_blob_addr
.global ring3_fault_blob_addr
.global ring3_enter_saved
.global ring3_resume_saved
.extern task_worker_alpha
.extern task_worker_beta
.extern task_worker_gamma

task_alpha_addr:
    lea task_worker_alpha(%rip), %rax
    ret
task_beta_addr:
    lea task_worker_beta(%rip), %rax
    ret
task_gamma_addr:
    lea task_worker_gamma(%rip), %rax
    ret

# Real Ring-3 position-independent syscall payload:
# 1) SYS_GETPID (18) -> stores in r12
# 2) SYS_WRITE(1, "R3OK\n", 5)
# 3) SYS_EXIT(42)
ring3_valid_blob_addr:
    lea ring3_valid_blob(%rip), %rax
    ret
ring3_valid_blob:
    mov $18, %eax          # SYS_GETPID
    int $0x80
    mov %rax, %r12
    mov $2, %eax           # SYS_WRITE
    mov $1, %edi           # fd = 1 (stdout)
    lea 1f(%rip), %rsi     # buf = "R3OK\n"
    mov $5, %edx           # len = 5
    int $0x80
    mov $0, %eax           # SYS_EXIT
    mov $42, %edi          # exit_code = 42
    int $0x80
    jmp .
1:
    .ascii "R3OK\n"

# Real Ring-3 isolation fault payload:
# Attempts unauthorized write to higher-half kernel address 0xffffffff80000000 -> hardware #PF (U|W|P)
ring3_fault_blob_addr:
    lea ring3_fault_blob(%rip), %rax
    ret
ring3_fault_blob:
    movabs $0xffffffff80000000, %rax
    movl $0xDEADBEEF, (%rax)
    mov $0, %eax
    mov $99, %edi
    int $0x80
    jmp .

# Save kernel callee-saved context & enter Ring-3; ring3_resume_saved returns exit code in %rax
ring3_enter_saved:
    # rdi=user_rip, rsi=user_rsp, rdx=user_cs, rcx=user_ss, r8=save_rsp_ptr
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    mov %rsp, (%r8)
    cli
    mov %cx, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    pushq %rcx             # user SS
    pushq %rsi             # user RSP
    pushq $0x202           # user RFLAGS (IF=1)
    pushq %rdx             # user CS
    pushq %rdi             # user RIP
    iretq

ring3_resume_saved:
    # rdi=saved_rsp, rsi=exit_code
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %rdi, %rsp
    mov %rsi, %rax
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret

# Limine SMP Application Processor (AP) entry trampoline
# Limine calls goto_address(struct limine_smp_info *info) in 64-bit long mode with %rdi=info
.global ap_trampoline_entry_addr
.global hw_rdrand64
.extern ap_kernel_main

ap_trampoline_entry_addr:
    lea ap_entry_trampoline(%rip), %rax
    ret

ap_entry_trampoline:
    cli
    cld
    and $-16, %rsp
    xor %rbp, %rbp
    call ap_kernel_main
1:
    cli
    hlt
    jmp 1b

# bool/u64 hw_rdrand64() — returns 0 if unsupported or retry exhausted
hw_rdrand64:
    mov $1, %eax
    xor %ecx, %ecx
    cpuid
    test $(1 << 30), %ecx
    jz 2f
    mov $10, %ecx
3:
    rdrand %rax
    jc 4f
    dec %ecx
    jnz 3b
2:
    xor %eax, %eax
4:
    ret

