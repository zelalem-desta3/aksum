// WP4 — AKSUM OS Native Userspace Runtime (Ring-3 ABI, Zero-Libc, Freestanding)
// Linked with crt0.s and user.ld for standalone x86_64-none-elf Ring-3 ELF64 executables

extern "C" {
    pub func aksum_syscall0(num: u64) -> i64;
    pub func aksum_syscall1(num: u64, a0: u64) -> i64;
    pub func aksum_syscall3(num: u64, a0: u64, a1: u64, a2: u64) -> i64;
    pub func aksum_syscall4(num: u64, a0: u64, a1: u64, a2: u64, a3: u64) -> i64;
}

pub const USYS_EXIT: u64          = 0;
pub const USYS_READ: u64          = 1;
pub const USYS_WRITE: u64         = 2;
pub const USYS_OPEN: u64          = 3;
pub const USYS_CLOSE: u64         = 4;
pub const USYS_MMAP: u64          = 5;
pub const USYS_SPAWN: u64         = 6;
pub const USYS_YIELD: u64         = 7;
pub const USYS_IPC_SEND: u64      = 8;
pub const USYS_IPC_RECV: u64      = 9;
pub const USYS_UNAME: u64         = 10;
pub const USYS_STAT: u64          = 11;
pub const USYS_LSEEK: u64         = 12;
pub const USYS_DUP2: u64          = 13;
pub const USYS_PIPE: u64          = 14;
pub const USYS_FORK: u64          = 15;
pub const USYS_WAITPID: u64       = 17;
pub const USYS_GETPID: u64        = 18;
pub const USYS_KILL: u64          = 19;
pub const USYS_MUNMAP: u64        = 23;
pub const USYS_SOCKET: u64        = 25;
pub const USYS_CONNECT: u64       = 26;
pub const USYS_SEND: u64          = 27;
pub const USYS_RECV: u64          = 28;
pub const USYS_CLOCK_GETTIME: u64 = 29;
pub const USYS_SVCCTL: u64        = 30;
pub const USYS_PKGCTL: u64        = 31;
pub const USYS_DEVINFO: u64       = 32;
pub const USYS_SEC_AUDIT: u64     = 33;

pub func rt_exit(code: i32) -> never {
    unsafe {
        aksum_syscall1(USYS_EXIT, code as u64);
        while true { asm("pause"); }
    }
}

pub func rt_write(fd: i32, buf: *u8, len: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_WRITE, fd as u64, buf as u64, len); }
}

pub func rt_read(fd: i32, buf: *mut u8, len: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_READ, fd as u64, buf as u64, len); }
}

pub func rt_open(path: str, flags: u32) -> i32 {
    unsafe { return aksum_syscall3(USYS_OPEN, path as *u8 as u64, flags as u64, 0x1A4) as i32; }
}

pub func rt_close(fd: i32) -> i32 {
    unsafe { return aksum_syscall1(USYS_CLOSE, fd as u64) as i32; }
}

pub func rt_yield() -> void {
    unsafe { aksum_syscall0(USYS_YIELD); }
}

pub func rt_getpid() -> u32 {
    unsafe { return aksum_syscall0(USYS_GETPID) as u32; }
}

pub func rt_kill(pid: u32, sig: u32) -> i32 {
    unsafe { return aksum_syscall3(USYS_KILL, pid as u64, sig as u64, 0) as i32; }
}

pub func rt_uname(buf: *mut u8, len: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_UNAME, buf as u64, len, 0); }
}

pub func rt_socket(sock_type: u32) -> i32 {
    unsafe { return aksum_syscall1(USYS_SOCKET, sock_type as u64) as i32; }
}

pub func rt_connect(fd: i32, ip: u32, port: u16) -> i32 {
    unsafe { return aksum_syscall3(USYS_CONNECT, fd as u64, ip as u64, port as u64) as i32; }
}

pub func rt_send(fd: i32, buf: *u8, len: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_SEND, fd as u64, buf as u64, len); }
}

pub func rt_recv(fd: i32, buf: *mut u8, len: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_RECV, fd as u64, buf as u64, len); }
}

pub func rt_svcctl(op: u64, svc_id: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_SVCCTL, op, svc_id, 0); }
}

pub func rt_pkgctl(op: u64, arg: u64) -> i64 {
    unsafe { return aksum_syscall3(USYS_PKGCTL, op, arg, 0); }
}

// Userspace freestanding helpers
pub func rt_strlen(s: *u8) -> u64 {
    if s == null { return 0; }
    var n: u64 = 0;
    unsafe {
        while volatile_read8((s as u64 + n) as *u8) != 0 { n += 1; }
    }
    return n;
}

pub func rt_print(s: str) -> i64 {
    let p = s as *u8;
    return rt_write(1, p, rt_strlen(p));
}

pub func rt_streq(a: *u8, b: *u8) -> bool {
    if a == null || b == null { return false; }
    var i: u64 = 0;
    unsafe {
        while true {
            let ca = volatile_read8((a as u64 + i) as *u8);
            let cb = volatile_read8((b as u64 + i) as *u8);
            if ca != cb { return false; }
            if ca == 0 { return true; }
            i += 1;
        }
    }
    return false;
}

pub func rt_memcpy(dst: *mut u8, src: *u8, n: u64) -> void {
    if dst == null || src == null { return; }
    var i: u64 = 0;
    unsafe {
        while i < n {
            volatile_write8((dst as u64 + i) as *u8, volatile_read8((src as u64 + i) as *u8));
            i += 1;
        }
    }
}

pub func rt_memset(dst: *mut u8, val: u8, n: u64) -> void {
    if dst == null { return; }
    var i: u64 = 0;
    unsafe {
        while i < n {
            volatile_write8((dst as u64 + i) as *u8, val);
            i += 1;
        }
    }
}

pub func rt_fmt_u64(v: u64, dst: *mut u8, cap: u64) -> u64 {
    if dst == null || cap < 2 { return 0; }
    unsafe {
        if v == 0 {
            volatile_write8(dst, 48);
            volatile_write8((dst as u64 + 1) as *u8, 0);
            return 1;
        }
        var tmp: [u8; 24] = [0; 24];
        var n: u64 = 0;
        var cur = v;
        while cur > 0 && n < 24 {
            tmp[n] = (48 + (cur % 10) as u8) as u8;
            cur = cur / 10;
            n += 1;
        }
        var out: u64 = 0;
        while n > 0 && out + 1 < cap {
            n -= 1;
            volatile_write8((dst as u64 + out) as *u8, tmp[n]);
            out += 1;
        }
        volatile_write8((dst as u64 + out) as *u8, 0);
        return out;
    }
}

// Userspace static 16KB bump/arena allocator (zero OS heap syscalls needed for small tools)
@no_mangle var g_rt_arena: [u8; 16384] = [0; 16384];
@no_mangle var g_rt_arena_off: u64 = 0;

pub func rt_alloc(sz: u64) -> u64 {
    let aligned = (sz + 15) & 0xFFFFFFFFFFFFFFF0;
    if g_rt_arena_off + aligned > 16384 { return 0; }
    let ptr = (&raw mut g_rt_arena[0] as u64) + g_rt_arena_off;
    g_rt_arena_off += aligned;
    return ptr;
}
