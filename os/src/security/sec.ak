// AKSUM OS Kernel Security Hardening, Capability/Permission Checks & Audit Log

pub const SEC_CANARY_VALUE: u64 = 0x5952414E41434B41; // "AKCANARY"

pub const SEC_EVT_BOOT: u32         = 1;
pub const SEC_EVT_PERM_DENIED: u32  = 2;
pub const SEC_EVT_WX_VIOLATION: u32 = 3;
pub const SEC_EVT_BAD_PTR: u32      = 4;
pub const SEC_EVT_CANARY_TRIP: u32  = 5;
pub const SEC_EVT_PAGE_FAULT: u32   = 6;
pub const SEC_EVT_SYSCALL_ERR: u32  = 7;

pub const SEC_CAP_SYS_ADMIN: u32 = 1;
pub const SEC_CAP_NET_RAW: u32   = 2;
pub const SEC_CAP_FS_MOUNT: u32  = 4;
pub const SEC_CAP_EXEC_ELF: u32  = 8;

@repr(C)
pub struct AuditEvent {
    pub tick: u64,
    pub tid: u32,
    pub uid: u32,
    pub kind: u32,
    pub allowed: u32,
    pub detail: u64,
}

@repr(C)
pub struct SecurityState {
    pub initialized: u32,
    pub strict_wx: u32,
    pub denied_count: u64,
    pub fault_count: u64,
    pub canary_trips: u64,
    pub head: u32,
    pub total_events: u32,
    pub events: [AuditEvent; 32],
}

pub func sec_init(st: *mut SecurityState, strict_wx: bool) -> void {
    if st == null { return; }
    unsafe {
        (*st).initialized = 1;
        if strict_wx { (*st).strict_wx = 1; } else { (*st).strict_wx = 0; }
        (*st).denied_count = 0;
        (*st).fault_count = 0;
        (*st).canary_trips = 0;
        (*st).head = 0;
        (*st).total_events = 0;
        var i: u64 = 0;
        while i < 32 {
            (*st).events[i].tick = 0;
            (*st).events[i].tid = 0;
            (*st).events[i].uid = 0;
            (*st).events[i].kind = 0;
            (*st).events[i].allowed = 0;
            (*st).events[i].detail = 0;
            i += 1;
        }
    }
    sec_log_event(st, 0, 0, 0, SEC_EVT_BOOT, true, 0);
}

pub func sec_log_event(
    st: *mut SecurityState,
    tick: u64,
    tid: u32,
    uid: u32,
    kind: u32,
    allowed: bool,
    detail: u64
) -> void {
    if st == null { return; }
    unsafe {
        let idx = ((*st).head & 31) as u64;
        (*st).events[idx].tick = tick;
        (*st).events[idx].tid = tid;
        (*st).events[idx].uid = uid;
        (*st).events[idx].kind = kind;
        if allowed { (*st).events[idx].allowed = 1; } else { (*st).events[idx].allowed = 0; }
        (*st).events[idx].detail = detail;
        (*st).head = ((*st).head + 1) & 31;
        (*st).total_events += 1;
        if !allowed { (*st).denied_count += 1; }
    }
}

pub func sec_canary_init(slot: *mut u64, seed: u64) -> u64 {
    let val = SEC_CANARY_VALUE ^ seed;
    if slot != null {
        unsafe { volatile_write64(slot as *u8, val); }
    }
    return val;
}

pub func sec_canary_verify(st: *mut SecurityState, slot: *u64, expected: u64, tid: u32) -> bool {
    if slot == null { return false; }
    unsafe {
        let got = volatile_read64(slot as *u8);
        if got != expected {
            if st != null {
                (*st).canary_trips += 1;
                sec_log_event(st, 0, tid, 0, SEC_EVT_CANARY_TRIP, false, got);
            }
            return false;
        }
    }
    return true;
}

pub func sec_check_wx_pte(st: *mut SecurityState, pte: u64, va: u64) -> bool {
    // Reject present writable+executable mappings (W^X): PTE_PRESENT=1, PTE_WRITABLE=2, PTE_NX=(1<<63)
    if (pte & 1) == 0 { return true; }
    let writable = (pte & 2) != 0;
    let executable = (pte & 0x8000000000000000) == 0;
    if writable && executable {
        if st != null {
            sec_log_event(st, 0, 0, 0, SEC_EVT_WX_VIOLATION, false, va);
        }
        return false;
    }
    return true;
}

pub func sec_check_perm(
    st: *mut SecurityState,
    uid: u32,
    owner_uid: u32,
    mode: u32,
    want_read: bool,
    want_write: bool,
    want_exec: bool
) -> bool {
    if uid == 0 { return true; } // root bypasses DAC checks
    var shift: u32 = 0;
    if uid == owner_uid { shift = 6; }
    let rwx = (mode >> shift) & 7;
    if want_read && (rwx & 4) == 0 {
        sec_log_event(st, 0, 0, uid, SEC_EVT_PERM_DENIED, false, mode as u64);
        return false;
    }
    if want_write && (rwx & 2) == 0 {
        sec_log_event(st, 0, 0, uid, SEC_EVT_PERM_DENIED, false, mode as u64);
        return false;
    }
    if want_exec && (rwx & 1) == 0 {
        sec_log_event(st, 0, 0, uid, SEC_EVT_PERM_DENIED, false, mode as u64);
        return false;
    }
    return true;
}

pub func sec_check_cap(caps: u32, req_cap: u32, uid: u32, st: *mut SecurityState) -> bool {
    if uid == 0 || (caps & req_cap) == req_cap { return true; }
    sec_log_event(st, 0, 0, uid, SEC_EVT_PERM_DENIED, false, req_cap as u64);
    return false;
}
