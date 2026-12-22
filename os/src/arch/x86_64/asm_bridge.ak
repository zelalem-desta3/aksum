// Assembly trampoline bindings linked into aksum-kernel.elf

extern "C" {
    pub func gdt_reload(code_sel: u16, data_sel: u16) -> void;
    pub func isr_get_stub(vec: u64) -> u64;
    pub func ctx_switch(old_rsp_ptr: u64, new_rsp: u64) -> void;
    pub func enter_usermode_iret(entry_rip: u64, user_rsp: u64, user_cs: u64, user_ss: u64) -> never;
    pub func halt_forever() -> never;
    pub func kernel_idle_addr() -> u64;
}
