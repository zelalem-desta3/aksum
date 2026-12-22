// Host-executed security, preemptive frame switching, semaphore, and syscall-VFS integration tests

import "../src/arch/x86_64/cpu.ak";
import "../src/mm/pmm.ak";
import "../src/sched/sched.ak";
import "../src/security/sec.ak";
import "../src/sys/security.ak";
import "../src/fs/vfs.ak";
import "../src/sys/syscall.ak";

func test_preemptive_and_semaphore() -> i32 {
    unsafe {
        var sem: Semaphore = Semaphore { count: 0, lock: SpinLock { locked: 0 } };
        sem_init(&raw mut sem, 2);
        if !sem_try_wait(&raw mut sem) { return 1; }
        if !sem_try_wait(&raw mut sem) { return 2; }
        if sem_try_wait(&raw mut sem) { return 3; }
        sem_signal(&raw mut sem);
        if !sem_try_wait(&raw mut sem) { return 4; }

        let s = __ak_alloc(4096) as *mut Scheduler;
        sched_init(s);

        let kstk0 = __ak_alloc(4096) as u64;
        let ustk1 = __ak_alloc(4096) as u64;
        let krsp0 = (__ak_alloc(4096) as u64) + 4096;

        let t0 = sched_spawn(s, 0xffffffff80001000, kstk0, 4096, 1, 0x11000);
        let t1 = sched_spawn_preempt(s, 0x400500, ustk1, 4096, 2, 0x22000, true, krsp0, 1000, "uapp");
        if t0 != 1 || t1 != 2 { return 5; }

        // Check synthesized Ring-3 InterruptFrame at (*s).tasks[1].preempt_rsp
        let f1 = (*s).tasks[1].preempt_rsp as *InterruptFrame;
        if (*f1).rip != 0x400500 || (*f1).cs != 0x23 || (*f1).ss != 0x1B || (*f1).rflags != 0x202 { return 6; }

        // First timer tick saves cur frame on t0 (quantum_left 2 -> 1, no switch)
        var nxt_cr3: u64 = 0;
        var nxt_rsp0: u64 = 0;
        let r0 = sched_on_timer_irq(s, kstk0 + 3800, &raw mut nxt_cr3, &raw mut nxt_rsp0);
        if r0 != 0 { return 7; }

        // Second timer tick expires t0 quantum -> preemptively switches to Ring-3 t1 frame!
        let r1 = sched_on_timer_irq(s, kstk0 + 3800, &raw mut nxt_cr3, &raw mut nxt_rsp0);
        if r1 != (*s).tasks[1].preempt_rsp || nxt_cr3 != 0x22000 || nxt_rsp0 != krsp0 { return 8; }
        if (*s).switches != 1 || (*s).tasks[1].state != TASK_RUNNING { return 9; }
    }
    return 0;
}

func test_security_and_syscalls() -> i32 {
    unsafe {
        let sec = __ak_alloc(1024) as *mut SecurityState;
        sec_init(sec, true);

        // Canary protection check
        var slot: u64 = 0;
        let exp = sec_canary_init(&raw mut slot, 0x123456);
        if !sec_canary_verify(sec, &raw mut slot, exp, 1) { return 20; }
        slot = 0xDEADBEEF;
        if sec_canary_verify(sec, &raw mut slot, exp, 1) { return 21; }
        if (*sec).canary_trips != 1 || (*sec).denied_count != 1 { return 22; }

        // W^X PTE verification
        if !sec_check_wx_pte(sec, 1 | 2 | 0x8000000000000000, 0x401000) { return 23; } // RW+NX valid
        if sec_check_wx_pte(sec, 1 | 2, 0x402000) { return 24; } // RW+X invalid!

        // DAC & capability enforcement via current SecurityFramework
        let fw = __ak_alloc(2048) as *mut SecurityFramework;
        security_init(fw, 0xA5A5C3C312345678);
        // Unprivileged UID=1000 denied write (bit 2) on root-owned 0755 (0x1ED) object
        if sec_check_dac(fw, 2, 1000, 1000, 0, 0, 0, 0x1ED, 2) { return 25; }
        // Root UID=0 allowed write
        if !sec_check_dac(fw, 1, 0, 0, 0, 0, 0, 0x1ED, 2) { return 26; }
        // Non-root with CAP_DAC_OVERRIDE allowed write
        if !sec_check_dac(fw, 3, 1000, 1000, CAP_DAC_OVERRIDE, 0, 0, 0x1ED, 2) { return 27; }
        if (*fw).denied_count != 1 { return 28; }

        // VFS creation, write, read, append, close round-trip
        let vfs = __ak_alloc(40960) as *mut VfsState;
        vfs_init(vfs);
        if vfs_mkdir_cstr(vfs, "/etc" as *u8) < 0 { return 29; }
        let path_p = "/etc/hostname" as *u8;
        let fd = vfs_open_cstr(vfs, path_p, VFS_O_CREAT | VFS_O_RDWR);
        if fd < 0 { return 30; }
        let body_p = "aksum-node" as *u8;
        if vfs_write(vfs, fd, body_p, 10) != 10 { return 31; }
        vfs_close(vfs, fd);

        let fd2 = vfs_open_cstr(vfs, path_p, VFS_O_RDONLY);
        if fd2 < 0 { return 32; }
        let rbuf = __ak_alloc(32) as u64;
        if vfs_read(vfs, fd2, rbuf as *mut u8, 32) != 10 { return 33; }
        if volatile_read8(rbuf as *u8) != 97 || volatile_read8((rbuf + 9) as *u8) != 101 { return 34; }
        vfs_close(vfs, fd2);

        // Syscall ABI dispatch verification (valid calls, IPC, invalid syscall & pointer rejection)
        let sys = __ak_alloc(1024) as *mut SyscallState;
        syscall_state_init(sys);
        if syscall_dispatch(sys, SYS_YIELD, 0, 0, 0, 0) != 0 { return 35; }
        if syscall_dispatch(sys, SYS_WRITE, 1, body_p as u64, 10, 0) != 10 { return 36; }
        if syscall_dispatch(sys, SYS_WRITE, 1, 0, 8, 0) != SYSCALL_ERR_FAULT { return 37; }
        if syscall_dispatch(sys, SYS_WRITE, 1, 0xFFFFFFFF80000000, 8, 0) != SYSCALL_ERR_FAULT { return 38; }
        if syscall_dispatch(sys, SYS_IPC_SEND, 1, 2, 77, 99) != 0 { return 39; }
        if syscall_dispatch(sys, SYS_UNAME, rbuf, 32, 0, 0) != 8 { return 40; }
        if syscall_dispatch(sys, 9999, 0, 0, 0, 0) != SYSCALL_ERR_NOSYS { return 41; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_preemptive_and_semaphore();
    if r1 != 0 { return r1; }
    let r2 = test_security_and_syscalls();
    if r2 != 0 { return r2; }
    return 0;
}
