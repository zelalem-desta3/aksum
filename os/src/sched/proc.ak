// WP2 — Advanced Process Management: PCB, Process Hierarchy, PGID/SID, Signals,
// Fair vruntime + Priority + Affinity Scheduling, Per-Process FD & Env Tables, fork/exec/waitpid

pub const MAX_PROCS: u64 = 32;
pub const MAX_PROC_FDS: u64 = 16;

pub const PROC_UNUSED: u32   = 0;
pub const PROC_RUNNABLE: u32 = 1;
pub const PROC_RUNNING: u32  = 2;
pub const PROC_SLEEPING: u32 = 3;
pub const PROC_STOPPED: u32  = 4;
pub const PROC_ZOMBIE: u32   = 5;

// POSIX / NEXUS Signal Numbers
pub const SIG_HUP: u32  = 1;
pub const SIG_INT: u32  = 2;
pub const SIG_QUIT: u32 = 3;
pub const SIG_ILL: u32  = 4;
pub const SIG_KILL: u32 = 9;
pub const SIG_SEGV: u32 = 11;
pub const SIG_PIPE: u32 = 13;
pub const SIG_TERM: u32 = 15;
pub const SIG_CHLD: u32 = 17;
pub const SIG_CONT: u32 = 18;
pub const SIG_STOP: u32 = 19;

@repr(C)
pub struct ProcessControlBlock {
    pub pid: u32,
    pub ppid: u32,
    pub pgid: u32,
    pub sid: u32,
    pub uid: u32,
    pub gid: u32,
    pub euid: u32,
    pub egid: u32,
    pub state: u32,
    pub nice: i32,
    pub caps: u64,
    pub cr3: u64,
    pub entry_rip: u64,
    pub user_rsp: u64,
    pub brk: u64,
    pub vruntime: u64,
    pub total_ticks: u64,
    pub cpu_affinity: u64,
    pub last_cpu: u32,
    pub exit_code: i32,
    pub wait_target_pid: i32,
    pub wake_tick: u64,
    pub sig_pending: u64,
    pub sig_mask: u64,
    pub sig_handlers: [u64; 24],
    pub fd_table: [i32; 16],
    pub rlim_mem_pages: u64,
    pub used_mem_pages: u64,
    pub name: [u8; 24],
    pub cwd: [u8; 48],
    pub env_buf: [u8; 256],
    pub env_len: u32,
    pub argc: u32,
}

@repr(C)
pub struct ProcTable {
    pub procs: [ProcessControlBlock; 32],
    pub current_idx: u64,
    pub next_pid: u32,
    pub active_count: u32,
    pub ticks: u64,
    pub context_switches: u64,
}

func p_copy_cstr(dst: *mut u8, src: *u8, cap: u64) -> void {
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap && src != null {
            let c = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + i) as *u8, 0);
    }
}

pub func proc_table_init(pt: *mut ProcTable) -> void {
    if pt == null { return; }
    unsafe {
        (*pt).current_idx = 0;
        (*pt).next_pid = 1;
        (*pt).active_count = 0;
        (*pt).ticks = 0;
        (*pt).context_switches = 0;
        var i: u64 = 0;
        while i < MAX_PROCS {
            (*pt).procs[i].pid = 0;
            (*pt).procs[i].state = PROC_UNUSED;
            (*pt).procs[i].cpu_affinity = 0xFFFFFFFFFFFFFFFF;
            var f: u64 = 0;
            while f < MAX_PROC_FDS {
                (*pt).procs[i].fd_table[f] = -1;
                f += 1;
            }
            var s: u64 = 0;
            while s < 24 {
                (*pt).procs[i].sig_handlers[s] = 0;
                s += 1;
            }
            i += 1;
        }
    }
}

pub func proc_find_idx(pt: *ProcTable, pid: u32) -> i64 {
    if pt == null || pid == 0 { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_PROCS {
            if (*pt).procs[i].state != PROC_UNUSED && (*pt).procs[i].pid == pid {
                return i as i64;
            }
            i += 1;
        }
    }
    return -1;
}

pub func proc_spawn(
    pt: *mut ProcTable,
    ppid: u32,
    uid: u32,
    gid: u32,
    cr3: u64,
    entry_rip: u64,
    user_rsp: u64,
    name: str
) -> u32 {
    if pt == null { return 0; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_PROCS {
            if (*pt).procs[i].state == PROC_UNUSED {
                let pid = (*pt).next_pid;
                (*pt).next_pid += 1;
                (*pt).procs[i].pid = pid;
                (*pt).procs[i].ppid = ppid;
                (*pt).procs[i].pgid = pid;
                (*pt).procs[i].sid = pid;
                (*pt).procs[i].uid = uid;
                (*pt).procs[i].gid = gid;
                (*pt).procs[i].euid = uid;
                (*pt).procs[i].egid = gid;
                if (*pt).active_count == 0 {
                    (*pt).procs[i].state = PROC_RUNNING;
                    (*pt).current_idx = i;
                } else {
                    (*pt).procs[i].state = PROC_RUNNABLE;
                }
                (*pt).procs[i].nice = 0;
                if uid == 0 { (*pt).procs[i].caps = 0xFFFFFFFF; } else { (*pt).procs[i].caps = 0; }
                (*pt).procs[i].cr3 = cr3;
                (*pt).procs[i].entry_rip = entry_rip;
                (*pt).procs[i].user_rsp = user_rsp;
                (*pt).procs[i].brk = 0x0000000010000000;
                (*pt).procs[i].vruntime = (*pt).ticks * 10;
                (*pt).procs[i].total_ticks = 0;
                (*pt).procs[i].cpu_affinity = 0xFFFFFFFFFFFFFFFF;
                (*pt).procs[i].last_cpu = 0;
                (*pt).procs[i].exit_code = 0;
                (*pt).procs[i].wait_target_pid = 0;
                (*pt).procs[i].wake_tick = 0;
                (*pt).procs[i].sig_pending = 0;
                (*pt).procs[i].sig_mask = 0;
                (*pt).procs[i].rlim_mem_pages = 4096;
                (*pt).procs[i].used_mem_pages = 0;
                (*pt).procs[i].env_len = 0;
                (*pt).procs[i].argc = 1;
                (*pt).procs[i].fd_table[0] = 0; // stdin
                (*pt).procs[i].fd_table[1] = 1; // stdout
                (*pt).procs[i].fd_table[2] = 2; // stderr
                var f: u64 = 3;
                while f < MAX_PROC_FDS { (*pt).procs[i].fd_table[f] = -1; f += 1; }
                let nm_dst = &raw mut (*pt).procs[i].name[0];
                p_copy_cstr(nm_dst, name as *u8, 24);
                let cwd_dst = &raw mut (*pt).procs[i].cwd[0];
                p_copy_cstr(cwd_dst, "/" as *u8, 48);
                (*pt).active_count += 1;
                return pid;
            }
            i += 1;
        }
    }
    return 0;
}

pub func proc_fork(pt: *mut ProcTable, parent_pid: u32, child_cr3: u64) -> u32 {
    let pidx = proc_find_idx(pt as *ProcTable, parent_pid);
    if pidx < 0 { return 0; }
    unsafe {
        let p = pidx as u64;
        var c: u64 = 0;
        while c < MAX_PROCS {
            if (*pt).procs[c].state == PROC_UNUSED {
                let cpid = (*pt).next_pid;
                (*pt).next_pid += 1;
                (*pt).procs[c].pid = cpid;
                (*pt).procs[c].ppid = parent_pid;
                (*pt).procs[c].pgid = (*pt).procs[p].pgid;
                (*pt).procs[c].sid = (*pt).procs[p].sid;
                (*pt).procs[c].uid = (*pt).procs[p].uid;
                (*pt).procs[c].gid = (*pt).procs[p].gid;
                (*pt).procs[c].euid = (*pt).procs[p].euid;
                (*pt).procs[c].egid = (*pt).procs[p].egid;
                (*pt).procs[c].state = PROC_RUNNABLE;
                (*pt).procs[c].nice = (*pt).procs[p].nice;
                (*pt).procs[c].caps = (*pt).procs[p].caps;
                (*pt).procs[c].cr3 = child_cr3;
                (*pt).procs[c].entry_rip = (*pt).procs[p].entry_rip;
                (*pt).procs[c].user_rsp = (*pt).procs[p].user_rsp;
                (*pt).procs[c].brk = (*pt).procs[p].brk;
                (*pt).procs[c].vruntime = (*pt).procs[p].vruntime;
                (*pt).procs[c].total_ticks = 0;
                (*pt).procs[c].cpu_affinity = (*pt).procs[p].cpu_affinity;
                (*pt).procs[c].sig_pending = 0;
                (*pt).procs[c].sig_mask = (*pt).procs[p].sig_mask;
                (*pt).procs[c].rlim_mem_pages = (*pt).procs[p].rlim_mem_pages;
                (*pt).procs[c].used_mem_pages = (*pt).procs[p].used_mem_pages;
                var k: u64 = 0;
                while k < 24 {
                    (*pt).procs[c].sig_handlers[k] = (*pt).procs[p].sig_handlers[k];
                    (*pt).procs[c].name[k] = (*pt).procs[p].name[k];
                    k += 1;
                }
                k = 0;
                while k < MAX_PROC_FDS {
                    (*pt).procs[c].fd_table[k] = (*pt).procs[p].fd_table[k];
                    k += 1;
                }
                k = 0;
                while k < 48 {
                    (*pt).procs[c].cwd[k] = (*pt).procs[p].cwd[k];
                    k += 1;
                }
                (*pt).procs[c].env_len = (*pt).procs[p].env_len;
                k = 0;
                while k < ((*pt).procs[p].env_len as u64) && k < 256 {
                    (*pt).procs[c].env_buf[k] = (*pt).procs[p].env_buf[k];
                    k += 1;
                }
                (*pt).active_count += 1;
                return cpid;
            }
            c += 1;
        }
    }
    return 0;
}

pub func proc_exec_replace(pt: *mut ProcTable, pid: u32, new_cr3: u64, entry_rip: u64, user_rsp: u64, name: str) -> bool {
    let idx = proc_find_idx(pt as *ProcTable, pid);
    if idx < 0 { return false; }
    unsafe {
        let i = idx as u64;
        (*pt).procs[i].cr3 = new_cr3;
        (*pt).procs[i].entry_rip = entry_rip;
        (*pt).procs[i].user_rsp = user_rsp;
        (*pt).procs[i].sig_pending = 0;
        var s: u64 = 0;
        while s < 24 {
            (*pt).procs[i].sig_handlers[s] = 0;
            s += 1;
        }
        p_copy_cstr(&raw mut (*pt).procs[i].name[0], name as *u8, 24);
    }
    return true;
}

pub func proc_kill(pt: *mut ProcTable, pid: u32, sig: u32) -> bool {
    if sig == 0 || sig >= 24 { return false; }
    let idx = proc_find_idx(pt as *ProcTable, pid);
    if idx < 0 { return false; }
    unsafe {
        let i = idx as u64;
        if (*pt).procs[i].state == PROC_ZOMBIE { return false; }
        if sig == SIG_KILL {
            (*pt).procs[i].state = PROC_ZOMBIE;
            (*pt).procs[i].exit_code = 128 + (sig as i32);
            return true;
        }
        if sig == SIG_STOP {
            (*pt).procs[i].state = PROC_STOPPED;
            return true;
        }
        if sig == SIG_CONT {
            if (*pt).procs[i].state == PROC_STOPPED {
                (*pt).procs[i].state = PROC_RUNNABLE;
            }
            return true;
        }
        let bit = (1 as u64) << (sig as u64);
        (*pt).procs[i].sig_pending = (*pt).procs[i].sig_pending | bit;
        if (*pt).procs[i].state == PROC_SLEEPING && ((*pt).procs[i].sig_mask & bit) == 0 {
            (*pt).procs[i].state = PROC_RUNNABLE;
        }
    }
    return true;
}

pub func proc_deliver_signals(pt: *mut ProcTable, pid: u32) -> u32 {
    let idx = proc_find_idx(pt as *ProcTable, pid);
    if idx < 0 { return 0; }
    unsafe {
        let i = idx as u64;
        let deliverable = (*pt).procs[i].sig_pending & ((*pt).procs[i].sig_mask ^ 0xFFFFFFFFFFFFFFFF);
        if deliverable == 0 { return 0; }
        var sig: u32 = 1;
        while sig < 24 {
            let bit = (1 as u64) << (sig as u64);
            if (deliverable & bit) != 0 {
                (*pt).procs[i].sig_pending = (*pt).procs[i].sig_pending & (bit ^ 0xFFFFFFFFFFFFFFFF);
                let handler = (*pt).procs[i].sig_handlers[sig as u64];
                if handler == 0 && (sig == SIG_TERM || sig == SIG_INT || sig == SIG_SEGV || sig == SIG_ILL || sig == SIG_QUIT || sig == SIG_PIPE) {
                    (*pt).procs[i].state = PROC_ZOMBIE;
                    (*pt).procs[i].exit_code = 128 + (sig as i32);
                }
                return sig;
            }
            sig += 1;
        }
    }
    return 0;
}

pub func proc_exit(pt: *mut ProcTable, pid: u32, code: i32) -> bool {
    let idx = proc_find_idx(pt as *ProcTable, pid);
    if idx < 0 { return false; }
    unsafe {
        let i = idx as u64;
        (*pt).procs[i].state = PROC_ZOMBIE;
        (*pt).procs[i].exit_code = code;
        let ppid = (*pt).procs[i].ppid;
        // Wake waiting parent & send SIGCHLD
        let pidx = proc_find_idx(pt as *ProcTable, ppid);
        if pidx >= 0 {
            let pi = pidx as u64;
            (*pt).procs[pi].sig_pending = (*pt).procs[pi].sig_pending | ((1 as u64) << (SIG_CHLD as u64));
            if (*pt).procs[pi].state == PROC_SLEEPING {
                (*pt).procs[pi].state = PROC_RUNNABLE;
            }
        }
        // Reparent orphan children to init (pid 1)
        var k: u64 = 0;
        while k < MAX_PROCS {
            if (*pt).procs[k].state != PROC_UNUSED && (*pt).procs[k].ppid == pid {
                (*pt).procs[k].ppid = 1;
            }
            k += 1;
        }
    }
    return true;
}

// Returns reaped child PID (>0), 0 if child exists but still running, -1 if no matching child
pub func proc_waitpid(pt: *mut ProcTable, parent_pid: u32, target_pid: i32, out_status: *mut i32) -> i32 {
    if pt == null { return -1; }
    unsafe {
        var found_child = false;
        var i: u64 = 0;
        while i < MAX_PROCS {
            if (*pt).procs[i].state != PROC_UNUSED && (*pt).procs[i].ppid == parent_pid {
                let match_pid = (target_pid <= 0) || ((*pt).procs[i].pid == (target_pid as u32));
                if match_pid {
                    found_child = true;
                    if (*pt).procs[i].state == PROC_ZOMBIE {
                        let cpid = (*pt).procs[i].pid as i32;
                        if out_status != null {
                            *out_status = (*pt).procs[i].exit_code;
                        }
                        (*pt).procs[i].state = PROC_UNUSED;
                        (*pt).procs[i].pid = 0;
                        if (*pt).active_count > 0 { (*pt).active_count -= 1; }
                        return cpid;
                    }
                }
            }
            i += 1;
        }
        if !found_child { return -1; }
    }
    return 0;
}

// Fair vruntime + nice weight + CPU affinity scheduler pick
pub func proc_schedule_next(pt: *mut ProcTable, cpu_id: u32) -> u32 {
    if pt == null { return 0; }
    unsafe {
        (*pt).ticks += 1;
        let cur = (*pt).current_idx;
        if cur < MAX_PROCS && (*pt).procs[cur].state == PROC_RUNNING {
            (*pt).procs[cur].total_ticks += 1;
            var weight_step: u64 = 10;
            if (*pt).procs[cur].nice < 0 { weight_step = 5; }
            else if (*pt).procs[cur].nice > 0 { weight_step = 20; }
            (*pt).procs[cur].vruntime += weight_step;
            (*pt).procs[cur].state = PROC_RUNNABLE;
        }

        let cpu_mask = (1 as u64) << ((cpu_id & 63) as u64);
        var best_idx: u64 = cur;
        var best_vrun: u64 = 0xFFFFFFFFFFFFFFFF;
        var found = false;
        var i: u64 = 0;
        while i < MAX_PROCS {
            if (*pt).procs[i].state == PROC_RUNNABLE && ((*pt).procs[i].cpu_affinity & cpu_mask) != 0 {
                if !found || (*pt).procs[i].vruntime < best_vrun {
                    best_idx = i;
                    best_vrun = (*pt).procs[i].vruntime;
                    found = true;
                }
            }
            i += 1;
        }

        if found {
            (*pt).procs[best_idx].state = PROC_RUNNING;
            (*pt).procs[best_idx].last_cpu = cpu_id;
            if best_idx != cur { (*pt).context_switches += 1; }
            (*pt).current_idx = best_idx;
            return (*pt).procs[best_idx].pid;
        }
        if cur < MAX_PROCS && (*pt).procs[cur].state == PROC_RUNNABLE {
            (*pt).procs[cur].state = PROC_RUNNING;
            return (*pt).procs[cur].pid;
        }
    }
    return 0;
}

pub func proc_set_env(pt: *mut ProcTable, pid: u32, kv_cstr: *u8) -> bool {
    let idx = proc_find_idx(pt as *ProcTable, pid);
    if idx < 0 || kv_cstr == null { return false; }
    unsafe {
        let i = idx as u64;
        var slen: u64 = 0;
        while slen < 128 && volatile_read8((kv_cstr as u64 + slen) as *u8) != 0 {
            slen += 1;
        }
        let pos = (*pt).procs[i].env_len as u64;
        if pos + slen + 1 > 256 { return false; }
        var k: u64 = 0;
        while k < slen {
            (*pt).procs[i].env_buf[pos + k] = volatile_read8((kv_cstr as u64 + k) as *u8);
            k += 1;
        }
        (*pt).procs[i].env_buf[pos + slen] = 0;
        (*pt).procs[i].env_len = (pos + slen + 1) as u32;
        return true;
    }
}
