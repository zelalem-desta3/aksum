// WP2, WP4, WP12, WP14, WP15 Verification: Sync/Proc/Signals/Affinity, Pipes/Stack/Elf, Services, Self-Hosting, Debugger

import "../src/drivers/serial.ak";
import "../src/mm/pmm.ak";
import "../src/mm/vmm.ak";
import "../src/sched/sync.ak";
import "../src/sched/proc.ak";
import "../src/sys/ipc.ak";
import "../src/sys/elf_loader.ak";
import "../src/sys/services.ak";
import "../src/sys/debug.ak";

func test_wp2_sync_and_procs() -> i32 {
    unsafe {
        var rwl: RwLock = RwLock { state: 0 };
        rwlock_init(&raw mut rwl);
        if !rwlock_try_read_lock(&raw mut rwl) { return 101; }
        if !rwlock_try_read_lock(&raw mut rwl) { return 102; }
        if rwlock_try_write_lock(&raw mut rwl) { return 103; } // Blocked while readers active
        if !rwlock_read_unlock(&raw mut rwl) { return 104; }
        if !rwlock_read_unlock(&raw mut rwl) { return 105; }
        if !rwlock_try_write_lock(&raw mut rwl) { return 106; }
        if !rwlock_write_unlock(&raw mut rwl) { return 107; }

        var sem: SyncSemaphore = SyncSemaphore { count: 0, max_count: 0, waiters_mask: 0 };
        sync_sem_init(&raw mut sem, 1, 2);
        if !sync_sem_try_wait(&raw mut sem) { return 108; }
        if sync_sem_try_wait(&raw mut sem) { return 109; }
        if !sync_sem_post(&raw mut sem) { return 110; }

        var cv: CondVar = CondVar { seq: 0, waiters_mask: 0, wakeups: 0 };
        condvar_init(&raw mut cv);
        condvar_enqueue_waiter(&raw mut cv, 5);
        if condvar_signal(&raw mut cv) != 6 { return 111; }

        // Process table: spawn, fork, exec, signals, exit, waitpid, fair vruntime
        let pt = __ak_alloc(32768) as *mut ProcTable;
        proc_table_init(pt);
        let p1 = proc_spawn(pt, 0, 0, 0, 0x1000, 0x400000, 0x7FFF000, "init");
        if p1 != 1 { return 112; }
        let p2 = proc_fork(pt, p1, 0x2000);
        if p2 != 2 { return 113; }
        if !proc_exec_replace(pt, p2, 0x3000, 0x400100, 0x7FFF100, "worker") { return 114; }
        if !proc_set_env(pt, p2, "PATH=/bin" as *u8) { return 115; }

        // Signal delivery & child exit + waitpid reap
        if !proc_kill(pt, p2, SIG_HUP) { return 116; }
        if proc_deliver_signals(pt, p2) != SIG_HUP { return 117; }
        if !proc_exit(pt, p2, 42) { return 118; }
        var status: i32 = 0;
        if proc_waitpid(pt, p1, p2 as i32, &raw mut status) != (p2 as i32) { return 119; }
        if status != 42 { return 120; }

        // Fair vruntime scheduling picks lowest vruntime runnable task
        let p3 = proc_spawn(pt, p1, 1000, 1000, 0x4000, 0x400000, 0x7FFF000, "app3");
        if proc_schedule_next(pt, 0) != p3 { return 121; }
    }
    return 0;
}

func test_wp4_ipc_and_user_stack() -> i32 {
    unsafe {
        let pipes = __ak_alloc(24576) as *mut PipeTable;
        pipe_table_init(pipes);
        let pfd = pipe_create(pipes);
        if pfd < 0 { return 201; }
        let msg = "NEXUS-PIPE";
        if pipe_write(pipes, pfd, msg as *u8, 10) != 10 { return 202; }
        let out = __ak_alloc(16);
        if pipe_read(pipes, pfd, out as *mut u8, 16) != 10 { return 203; }
        if volatile_read8(out as *u8) != 78 || volatile_read8((out + 9) as *u8) != 69 { return 204; }
        // Closing reader triggers EPIPE (-32) on write
        pipe_close(pipes, pfd, true, false);
        if pipe_write(pipes, pfd, msg as *u8, 4) != -32 { return 205; }

        let chans = __ak_alloc(1024) as *mut ChannelTable;
        chan_table_init(chans);
        let cid = chan_open(chans, 0x12345);
        if cid < 0 { return 206; }
        if !chan_send(chans, cid, 9, 0xDEAD) { return 207; }
        var tag: u64 = 0;
        var pay: u64 = 0;
        if !chan_recv(chans, cid, &raw mut tag, &raw mut pay) { return 208; }
        if tag != 9 || pay != 0xDEAD { return 209; }

        // SysV ABI Ring-3 startup stack builder
        let stk_page = __ak_alloc(4096) as u64;
        let user_rsp = elf64_build_startup_stack(stk_page, 0x7FFFFFFFD000, "calc", "1+2", "HOME=/", 0x400000);
        if user_rsp != 0x7FFFFFFFD000 + 3328 { return 210; }
        if volatile_read64((stk_page + 3328) as *u8) != 2 { return 211; } // argc == 2
    }
    return 0;
}

func test_wp12_services() -> i32 {
    unsafe {
        let sm = __ak_alloc(2048) as *mut ServiceManager;
        svc_init(sm);
        let up = svc_register_defaults(sm);
        if up != 6 { return 301; } // syslogd, timesyncd, devmgrd, vfsd, netd, sessiond
        // Crash & auto-restart on netd (id=5, policy=ON_FAIL, max=3)
        if svc_report_crash(sm, 5) != SVC_RUNNING { return 302; }
        if svc_ctl(sm, 0, 0) != 6 { return 303; }
    }
    return 0;
}

// WP14: Build a valid W^X Ring-3 ELF64 inside OS memory and load it through elf64_load_user_vmm
func test_wp14_selfhosting_elf_emit_and_load() -> i32 {
    unsafe {
        let elf = __ak_alloc(512) as u64;
        // ELF64 Header (64 bytes)
        volatile_write8(elf as *u8, 0x7F);
        volatile_write8((elf + 1) as *u8, 69);
        volatile_write8((elf + 2) as *u8, 76);
        volatile_write8((elf + 3) as *u8, 70);
        volatile_write8((elf + 4) as *u8, 2);
        volatile_write8((elf + 5) as *u8, 1);
        volatile_write8((elf + 6) as *u8, 1);
        volatile_write16((elf + 16) as *u8, 2);          // ET_EXEC
        volatile_write16((elf + 18) as *u8, 62);         // EM_X86_64
        volatile_write32((elf + 20) as *u8, 1);
        volatile_write64((elf + 24) as *u8, 0x400100);   // e_entry
        volatile_write64((elf + 32) as *u8, 64);         // e_phoff
        volatile_write16((elf + 52) as *u8, 64);
        volatile_write16((elf + 54) as *u8, 56);
        volatile_write16((elf + 56) as *u8, 1);

        // PT_LOAD R|X
        volatile_write32((elf + 64) as *u8, ELF_PT_LOAD);
        volatile_write32((elf + 68) as *u8, ELF_PF_R | ELF_PF_X);
        volatile_write64((elf + 72) as *u8, 0);
        volatile_write64((elf + 80) as *u8, 0x400000);
        volatile_write64((elf + 88) as *u8, 0x400000);
        volatile_write64((elf + 96) as *u8, 272);
        volatile_write64((elf + 104) as *u8, 272);
        volatile_write64((elf + 112) as *u8, 4096);

        // Emit x86-64: BF 2A 00 00 00 31 C0 CD 80 (mov edi, 42; xor eax, eax; int 0x80)
        volatile_write8((elf + 256) as *u8, 0xBF);
        volatile_write32((elf + 257) as *u8, 42);
        volatile_write32((elf + 261) as *u8, 0x80CDC031);

        if !elf64_validate_user(elf as *u8, 272) { return 401; }

        let ram = __ak_alloc(131072) as u64;
        let bm = __ak_alloc(512) as u64;
        var pmm: PmmState = PmmState { bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0, used_pages: 0, highest_addr: 0, next_hint: 0 };
        pmm_init(&raw mut pmm, bm, 512, 131072);
        pmm_mark_free_range(&raw mut pmm, 4096, 131072 - 4096);
        var vmm: VmmSpace = VmmSpace { pml4_phys: 0, hhdm_offset: 0, phys_bias: 0, table_allocs: 0, mapped_pages: 0 };
        if !vmm_init(&raw mut vmm, &raw mut pmm, 0, ram) { return 402; }

        var info: LoadedElfInfo = LoadedElfInfo { entry_rip: 0, user_stack_top: 0, segments_mapped: 0, pages_mapped: 0 };
        if !elf64_load_user_vmm(elf as *u8, 272, &raw mut vmm, &raw mut pmm, &raw mut info) { return 403; }
        let p = vmm_virt_to_phys(&raw vmm, 0x400100);
        if p == 0 || volatile_read8((ram + p) as *u8) != 0xBF { return 404; }
    }
    return 0;
}

func test_wp15_debug_rsp_strace() -> i32 {
    unsafe {
        let dbg = __ak_alloc(4096) as *mut DebugState;
        debug_init(dbg);
        if !debug_register_sym(dbg, 0xffffffff80001000, 128, 1, "kernel_main" as *u8) { return 501; }
        let sym_out = __ak_alloc(32) as u64;
        if debug_lookup_sym(dbg, 0xffffffff80001020, sym_out as *mut u8, 32) != 0x20 { return 502; }

        debug_strace_record(dbg, 1, 2, 1, 0x4000, 5);
        if (*dbg).perf.syscalls != 1 { return 503; }

        let pkt = __ak_alloc(96) as u64;
        let plen = debug_rsp_handle_cmd(dbg, "Z0,400100" as *u8, 9, 0x400000, 0x7FFF000, 0, pkt as *mut u8, 96);
        if plen != 6 { return 504; } // "$OK#9a"
        if volatile_read8(pkt as *u8) != 36 || volatile_read8((pkt + 1) as *u8) != 79 || volatile_read8((pkt + 2) as *u8) != 75 || volatile_read8((pkt + 3) as *u8) != 35 { return 505; }
        if !debug_has_breakpoint(dbg, 0x400100) { return 506; }
        let rlen = debug_rsp_handle_cmd(dbg, "z0,400100" as *u8, 9, 0x400000, 0x7FFF000, 0, pkt as *mut u8, 96);
        if rlen != 6 || debug_has_breakpoint(dbg, 0x400100) { return 507; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_wp2_sync_and_procs();
    if r1 != 0 { return r1; }
    let r2 = test_wp4_ipc_and_user_stack();
    if r2 != 0 { return r2; }
    let r3 = test_wp12_services();
    if r3 != 0 { return r3; }
    let r4 = test_wp14_selfhosting_elf_emit_and_load();
    if r4 != 0 { return r4; }
    let r5 = test_wp15_debug_rsp_strace();
    if r5 != 0 { return r5; }
    return 0;
}
