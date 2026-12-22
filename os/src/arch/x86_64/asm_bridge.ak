// Assembly trampoline bindings linked into aksum-kernel.elf

extern "C" {
    pub func gdt_reload(code_sel: u16, data_sel: u16) -> void;
    pub func isr_get_stub(vec: u64) -> u64;
    pub func ctx_switch(old_rsp_ptr: u64, new_rsp: u64) -> void;
    pub func enter_usermode_iret(entry_rip: u64, user_rsp: u64, user_cs: u64, user_ss: u64) -> never;
    pub func halt_forever() -> never;
    pub func kernel_idle_addr() -> u64;
    pub func task_alpha_addr() -> u64;
    pub func task_beta_addr() -> u64;
    pub func task_gamma_addr() -> u64;
    pub func ring3_valid_blob_addr() -> u64;
    pub func ring3_fault_blob_addr() -> u64;
    pub func ring3_enter_saved(entry_rip: u64, user_rsp: u64, user_cs: u64, user_ss: u64, save_rsp_ptr: u64) -> i64;
    pub func ring3_resume_saved(saved_rsp: u64, exit_code: i64) -> never;
    pub func ap_trampoline_entry_addr() -> u64;
    pub func hw_rdrand64() -> u64;
}
