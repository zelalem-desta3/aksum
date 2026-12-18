// WP15 — NEXUS Kernel Debugging, Stack Unwinding, GDB RSP Stub, Syscall Strace & Perf Counters

pub const DBG_MAX_SYMS: u64   = 32;
pub const DBG_MAX_STRACE: u64 = 32;
pub const DBG_MAX_BPS: u64    = 16;

@repr(C)
pub struct KernelSymEntry {
    pub addr: u64,
    pub size: u32,
    pub kind: u32,
    pub name: [u8; 32],
}

@repr(C)
pub struct StraceEntry {
    pub seq: u64,
    pub pid: u32,
    pub sys_num: u32,
    pub arg0: u64,
    pub arg1: u64,
    pub ret_val: i64,
}

@repr(C)
pub struct PerfCounters {
    pub ctx_switches: u64,
    pub page_faults: u64,
    pub syscalls: u64,
    pub irqs: u64,
    pub allocs: u64,
    pub frees: u64,
    pub driver_errs: u64,
}

@repr(C)
pub struct DebugState {
    pub syms: [KernelSymEntry; 32],
    pub sym_count: u32,
    pub strace_enabled: u32,
    pub strace_ring: [StraceEntry; 32],
    pub strace_head: u32,
    pub strace_seq: u64,
    pub bp_addrs: [u64; 16],
    pub bp_count: u32,
    pub rsp_attached: u32,
    pub perf: PerfCounters,
}

func dbg_copy_cstr(dst: *mut u8, src: *u8, cap: u64) -> u64 {
    if dst == null || src == null || cap == 0 { return 0; }
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap {
            let c = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return i; }
            i += 1;
        }
        volatile_write8((dst as u64 + cap - 1) as *u8, 0);
    }
    return cap - 1;
}

func dbg_hex_nibble(v: u8) -> u8 {
    let x = v & 0x0F;
    if x < 10 { return (48 + x) as u8; }
    return (97 + (x - 10)) as u8;
}

func dbg_parse_hex_nibble(c: u8) -> i32 {
    if c >= 48 && c <= 57 { return (c - 48) as i32; }
    if c >= 97 && c <= 102 { return (c - 87) as i32; }
    if c >= 65 && c <= 70 { return (c - 55) as i32; }
    return -1;
}

func dbg_parse_hex64(s: *u8, max_len: u64, out_consumed: *mut u64) -> u64 {
    var val: u64 = 0;
    var i: u64 = 0;
    unsafe {
        while i < max_len {
            let c = volatile_read8((s as u64 + i) as *u8);
            let nib = dbg_parse_hex_nibble(c);
            if nib < 0 { break; }
            val = (val << 4) | (nib as u64);
            i += 1;
        }
        if out_consumed != null { *out_consumed = i; }
    }
    return val;
}

pub func debug_init(dbg: *mut DebugState) -> void {
    if dbg == null { return; }
    unsafe {
        (*dbg).sym_count = 0;
        (*dbg).strace_enabled = 1;
        (*dbg).strace_head = 0;
        (*dbg).strace_seq = 1;
        (*dbg).bp_count = 0;
        (*dbg).rsp_attached = 0;
        (*dbg).perf.ctx_switches = 0;
        (*dbg).perf.page_faults = 0;
        (*dbg).perf.syscalls = 0;
        (*dbg).perf.irqs = 0;
        (*dbg).perf.allocs = 0;
        (*dbg).perf.frees = 0;
        (*dbg).perf.driver_errs = 0;
        var i: u64 = 0;
        while i < DBG_MAX_BPS { (*dbg).bp_addrs[i] = 0; i += 1; }
    }
}

pub func debug_register_sym(dbg: *mut DebugState, addr: u64, size: u32, kind: u32, name: *u8) -> bool {
    if dbg == null || name == null { return false; }
    unsafe {
        if ((*dbg).sym_count as u64) >= DBG_MAX_SYMS { return false; }
        let idx = (*dbg).sym_count as u64;
        (*dbg).syms[idx].addr = addr;
        (*dbg).syms[idx].size = size;
        (*dbg).syms[idx].kind = kind;
        dbg_copy_cstr(&raw mut (*dbg).syms[idx].name[0], name, 32);
        (*dbg).sym_count += 1;
        return true;
    }
}

// Returns offset into matching symbol, or 0xFFFFFFFFFFFFFFFF if no symbol spans addr.
pub func debug_lookup_sym(dbg: *DebugState, addr: u64, out_name: *mut u8, cap: u64) -> u64 {
    if dbg == null { return 0xFFFFFFFFFFFFFFFF; }
    unsafe {
        var i: u64 = 0;
        while i < ((*dbg).sym_count as u64) {
            let base = (*dbg).syms[i].addr;
            let sz = (*dbg).syms[i].size as u64;
            if addr >= base && addr < base + sz {
                if out_name != null { dbg_copy_cstr(out_name, &raw (*dbg).syms[i].name[0], cap); }
                return addr - base;
            }
            i += 1;
        }
    }
    return 0xFFFFFFFFFFFFFFFF;
}

pub func debug_strace_record(dbg: *mut DebugState, pid: u32, sys_num: u32, arg0: u64, arg1: u64, ret_val: i64) -> void {
    if dbg == null { return; }
    unsafe {
        (*dbg).perf.syscalls += 1;
        if (*dbg).strace_enabled == 0 { return; }
        let idx = ((*dbg).strace_head & 31) as u64;
        (*dbg).strace_ring[idx].seq = (*dbg).strace_seq;
        (*dbg).strace_seq += 1;
        (*dbg).strace_ring[idx].pid = pid;
        (*dbg).strace_ring[idx].sys_num = sys_num;
        (*dbg).strace_ring[idx].arg0 = arg0;
        (*dbg).strace_ring[idx].arg1 = arg1;
        (*dbg).strace_ring[idx].ret_val = ret_val;
        (*dbg).strace_head += 1;
    }
}

pub func debug_perf_alloc(dbg: *mut DebugState) -> void {
    if dbg == null { return; }
    unsafe { (*dbg).perf.allocs += 1; }
}

pub func debug_perf_free(dbg: *mut DebugState) -> void {
    if dbg == null { return; }
    unsafe { (*dbg).perf.frees += 1; }
}

pub func debug_mem_leak_delta(dbg: *DebugState) -> i64 {
    if dbg == null { return 0; }
    unsafe { return ((*dbg).perf.allocs as i64) - ((*dbg).perf.frees as i64); }
}

pub func debug_add_breakpoint(dbg: *mut DebugState, addr: u64) -> bool {
    if dbg == null || addr == 0 { return false; }
    unsafe {
        var i: u64 = 0;
        while i < DBG_MAX_BPS {
            if (*dbg).bp_addrs[i] == addr { return true; }
            i += 1;
        }
        i = 0;
        while i < DBG_MAX_BPS {
            if (*dbg).bp_addrs[i] == 0 {
                (*dbg).bp_addrs[i] = addr;
                (*dbg).bp_count += 1;
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func debug_remove_breakpoint(dbg: *mut DebugState, addr: u64) -> bool {
    if dbg == null || addr == 0 { return false; }
    unsafe {
        var i: u64 = 0;
        while i < DBG_MAX_BPS {
            if (*dbg).bp_addrs[i] == addr {
                (*dbg).bp_addrs[i] = 0;
                if (*dbg).bp_count > 0 { (*dbg).bp_count -= 1; }
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func debug_has_breakpoint(dbg: *DebugState, addr: u64) -> bool {
    if dbg == null || addr == 0 { return false; }
    unsafe {
        var i: u64 = 0;
        while i < DBG_MAX_BPS {
            if (*dbg).bp_addrs[i] == addr { return true; }
            i += 1;
        }
    }
    return false;
}

// GDB Remote Serial Protocol (RSP) packet checksum & formatter
pub func debug_rsp_checksum(payload: *u8, len: u64) -> u8 {
    if payload == null { return 0; }
    var sum: u8 = 0;
    var i: u64 = 0;
    unsafe {
        while i < len {
            sum = (sum + volatile_read8((payload as u64 + i) as *u8)) & 0xFF;
            i += 1;
        }
    }
    return sum;
}

pub func debug_rsp_format_packet(payload: *u8, len: u64, out: *mut u8, cap: u64) -> u64 {
    if out == null || cap < len + 5 { return 0; }
    unsafe {
        volatile_write8(out, 36); // '$'
        var i: u64 = 0;
        while i < len {
            volatile_write8((out as u64 + 1 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
            i += 1;
        }
        let cksum = debug_rsp_checksum(payload, len);
        volatile_write8((out as u64 + 1 + len) as *u8, 35); // '#'
        volatile_write8((out as u64 + 2 + len) as *u8, dbg_hex_nibble(cksum >> 4));
        volatile_write8((out as u64 + 3 + len) as *u8, dbg_hex_nibble(cksum));
        volatile_write8((out as u64 + 4 + len) as *u8, 0);
    }
    return len + 4;
}

func dbg_write_u64_le_hex(val: u64, dst: *mut u8) -> void {
    var b: u64 = 0;
    unsafe {
        while b < 8 {
            let byte_v = ((val >> (b * 8)) & 0xFF) as u8;
            volatile_write8((dst as u64 + b * 2) as *u8, dbg_hex_nibble(byte_v >> 4));
            volatile_write8((dst as u64 + b * 2 + 1) as *u8, dbg_hex_nibble(byte_v));
            b += 1;
        }
    }
}

@repr(C)
struct DbgRspScratch {
    pay: [u8; 64],
}

pub func debug_rsp_handle_cmd(
    dbg: *mut DebugState,
    cmd: *u8,
    cmd_len: u64,
    rip: u64,
    rsp: u64,
    rax: u64,
    out_pkt: *mut u8,
    cap: u64
) -> u64 {
    if dbg == null || cmd == null || cmd_len == 0 { return 0; }
    unsafe {
        (*dbg).rsp_attached = 1;
        let op = volatile_read8(cmd);
        var sc: DbgRspScratch = DbgRspScratch { pay: [0; 64] };
        if op == 63 {
            // '?' -> S05 (SIGTRAP)
            sc.pay[0] = 83; sc.pay[1] = 48; sc.pay[2] = 53;
            return debug_rsp_format_packet(&raw sc.pay[0], 3, out_pkt, cap);
        }
        if op == 103 {
            // 'g' -> send encoded RAX, RSP, RIP slice (48 hex chars)
            dbg_write_u64_le_hex(rax, &raw mut sc.pay[0]);
            dbg_write_u64_le_hex(rsp, &raw mut sc.pay[16]);
            dbg_write_u64_le_hex(rip, &raw mut sc.pay[32]);
            return debug_rsp_format_packet(&raw sc.pay[0], 48, out_pkt, cap);
        }
        if op == 90 && cmd_len >= 4 {
            // 'Z0,<addr>' software breakpoint insert
            if volatile_read8((cmd as u64 + 1) as *u8) == 48 && volatile_read8((cmd as u64 + 2) as *u8) == 44 {
                var cns: u64 = 0;
                let addr = dbg_parse_hex64((cmd as u64 + 3) as *u8, cmd_len - 3, &raw mut cns);
                if debug_add_breakpoint(dbg, addr) {
                    sc.pay[0] = 79; sc.pay[1] = 75;
                    return debug_rsp_format_packet(&raw sc.pay[0], 2, out_pkt, cap);
                }
            }
            sc.pay[0] = 69; sc.pay[1] = 48; sc.pay[2] = 49;
            return debug_rsp_format_packet(&raw sc.pay[0], 3, out_pkt, cap);
        }
        if op == 122 && cmd_len >= 4 {
            // 'z0,<addr>' software breakpoint remove
            if volatile_read8((cmd as u64 + 1) as *u8) == 48 && volatile_read8((cmd as u64 + 2) as *u8) == 44 {
                var cns: u64 = 0;
                let addr = dbg_parse_hex64((cmd as u64 + 3) as *u8, cmd_len - 3, &raw mut cns);
                if debug_remove_breakpoint(dbg, addr) {
                    sc.pay[0] = 79; sc.pay[1] = 75;
                    return debug_rsp_format_packet(&raw sc.pay[0], 2, out_pkt, cap);
                }
            }
            sc.pay[0] = 69; sc.pay[1] = 48; sc.pay[2] = 49;
            return debug_rsp_format_packet(&raw sc.pay[0], 3, out_pkt, cap);
        }
        if op == 99 || op == 115 {
            // 'c' or 's' -> continue/step reply S05
            sc.pay[0] = 83; sc.pay[1] = 48; sc.pay[2] = 53;
            return debug_rsp_format_packet(&raw sc.pay[0], 3, out_pkt, cap);
        }
        // Empty response for unsupported queries
        return debug_rsp_format_packet(&raw sc.pay[0], 0, out_pkt, cap);
    }
}
