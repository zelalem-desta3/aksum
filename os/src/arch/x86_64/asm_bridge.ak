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
    pub func aksum_tls_init(unix_sec: u64) -> i32;
    pub func aksum_tls_set_time(unix_sec: u64) -> void;
    pub func aksum_tls_client_exchange(
        tcp_fd: i32,
        ca_pem: *u8,
        ca_pem_len: u64,
        hostname: *u8,
        tx_data: *u8,
        tx_len: u64,
        rx_buf: *mut u8,
        rx_cap: u64,
        out_rx_len: *mut u64
    ) -> i32;
    pub func aksum_tls_concurrent_exchange(
        tcp_fds: *i32,
        count: i32,
        ca_pem: *u8,
        ca_pem_len: u64,
        hostname: *u8,
        tx_data: *u8,
        tx_len: u64
    ) -> i32;
    pub func aksum_tls_last_verify_flags() -> u64;
    pub func aksum_tls_last_err() -> i32;
    pub func aksum_tls_heap_used() -> u64;
    pub func aksum_tls_heap_peak() -> u64;
    pub func aksum_tls_heap_corrupt() -> u64;
    pub func aksum_tls_last_version() -> *u8;
    pub func aksum_tls_last_cipher() -> *u8;
    pub func aksum_tls_library_version() -> *u8;
}
