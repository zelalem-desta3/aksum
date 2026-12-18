// AKSUM OS Syscall ABI, Canonical User-Pointer Validation, and IPC Channel

pub const SYS_EXIT: u64          = 0;
pub const SYS_READ: u64          = 1;
pub const SYS_WRITE: u64         = 2;
pub const SYS_OPEN: u64          = 3;
pub const SYS_CLOSE: u64         = 4;
pub const SYS_MMAP: u64          = 5;
pub const SYS_SPAWN: u64         = 6;
pub const SYS_YIELD: u64         = 7;
pub const SYS_IPC_SEND: u64      = 8;
pub const SYS_IPC_RECV: u64      = 9;
pub const SYS_UNAME: u64         = 10;
pub const SYS_STAT: u64          = 11;
pub const SYS_LSEEK: u64         = 12;
pub const SYS_DUP2: u64          = 13;
pub const SYS_PIPE: u64          = 14;
pub const SYS_FORK: u64          = 15;
pub const SYS_EXECVE: u64        = 16;
pub const SYS_WAITPID: u64       = 17;
pub const SYS_GETPID: u64        = 18;
pub const SYS_KILL: u64          = 19;
pub const SYS_MKDIR: u64         = 20;
pub const SYS_UNLINK: u64        = 21;
pub const SYS_READDIR: u64       = 22;
pub const SYS_MUNMAP: u64        = 23;
pub const SYS_MPROTECT: u64      = 24;
pub const SYS_SOCKET: u64        = 25;
pub const SYS_CONNECT: u64       = 26;
pub const SYS_SEND: u64          = 27;
pub const SYS_RECV: u64          = 28;
pub const SYS_CLOCK_GETTIME: u64 = 29;
pub const SYS_SVCCTL: u64        = 30;
pub const SYS_PKGCTL: u64        = 31;
pub const SYS_DEVINFO: u64       = 32;
pub const SYS_SEC_AUDIT: u64     = 33;

pub const USER_ADDR_MAX: u64 = 0x00007FFFFFFFFFFF;

pub const SYSCALL_ERR_PERM: i64   = -1;
pub const SYSCALL_ERR_NOENT: i64  = -2;
pub const SYSCALL_ERR_AGAIN: i64  = -11;
pub const SYSCALL_ERR_NOMEM: i64  = -12;
pub const SYSCALL_ERR_FAULT: i64  = -14;
pub const SYSCALL_ERR_INVAL: i64  = -22;
pub const SYSCALL_ERR_NOSYS: i64  = -38;

pub func validate_user_ptr(addr: u64, len: u64) -> bool {
    if addr == 0 || len == 0 { return false; }
    if addr > USER_ADDR_MAX { return false; }
    if len > USER_ADDR_MAX - addr + 1 { return false; }
    return true;
}

@repr(C)
pub struct IpcMsg {
    pub src_tid: u64,
    pub dst_tid: u64,
    pub tag: u64,
    pub val0: u64,
    pub val1: u64,
}

@repr(C)
pub struct IpcQueue {
    pub msgs: [IpcMsg; 16],
    pub head: u32,
    pub tail: u32,
}

pub func ipc_init(q: *mut IpcQueue) -> void {
    if q == null { return; }
    unsafe {
        (*q).head = 0;
        (*q).tail = 0;
    }
}

pub func ipc_send(q: *mut IpcQueue, src_tid: u64, dst_tid: u64, tag: u64, v0: u64, v1: u64) -> bool {
    if q == null { return false; }
    unsafe {
        let next = ((*q).head + 1) & 15;
        if next == (*q).tail { return false; }
        let idx = (*q).head as u64;
        (*q).msgs[idx].src_tid = src_tid;
        (*q).msgs[idx].dst_tid = dst_tid;
        (*q).msgs[idx].tag = tag;
        (*q).msgs[idx].val0 = v0;
        (*q).msgs[idx].val1 = v1;
        (*q).head = next;
    }
    return true;
}

pub func ipc_recv(q: *mut IpcQueue, out_msg: *mut IpcMsg) -> bool {
    if q == null || out_msg == null { return false; }
    unsafe {
        if (*q).tail == (*q).head { return false; }
        let idx = (*q).tail as u64;
        (*out_msg).src_tid = (*q).msgs[idx].src_tid;
        (*out_msg).dst_tid = (*q).msgs[idx].dst_tid;
        (*out_msg).tag = (*q).msgs[idx].tag;
        (*out_msg).val0 = (*q).msgs[idx].val0;
        (*out_msg).val1 = (*q).msgs[idx].val1;
        (*q).tail = ((*q).tail + 1) & 15;
    }
    return true;
}

@repr(C)
pub struct SyscallState {
    pub total_calls: u64,
    pub last_num: u64,
    pub last_exit_code: i64,
    pub ipc: IpcQueue,
}

pub func syscall_state_init(st: *mut SyscallState) -> void {
    if st == null { return; }
    unsafe {
        (*st).total_calls = 0;
        (*st).last_num = 0;
        (*st).last_exit_code = 0;
        ipc_init(((st as u64) + 24) as *mut IpcQueue);
    }
}

pub func syscall_dispatch(
    st: *mut SyscallState,
    num: u64,
    a0: u64,
    a1: u64,
    a2: u64,
    a3: u64
) -> i64 {
    if st == null { return SYSCALL_ERR_INVAL; }
    unsafe {
        (*st).total_calls += 1;
        (*st).last_num = num;
        if num == SYS_EXIT {
            (*st).last_exit_code = a0 as i64;
            return 0;
        }
        if num == SYS_WRITE || num == SYS_READ {
            if !validate_user_ptr(a1, a2) { return SYSCALL_ERR_FAULT; }
            return a2 as i64;
        }
        if num == SYS_YIELD {
            return 0;
        }
        if num == SYS_IPC_SEND {
            if ipc_send(((st as u64) + 24) as *mut IpcQueue, a0, a1, a2, a3, 0) { return 0; }
            return SYSCALL_ERR_AGAIN;
        }
        if num == SYS_UNAME {
            if !validate_user_ptr(a0, 8) { return SYSCALL_ERR_FAULT; }
            return 8;
        }
    }
    return SYSCALL_ERR_NOSYS;
}
