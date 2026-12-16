// Kernel Synchronization (Spinlock/Mutex) and Preemptive/Cooperative Task Scheduler

pub const MAX_TASKS: u64 = 32;

pub const TASK_UNUSED: u64  = 0;
pub const TASK_READY: u64   = 1;
pub const TASK_RUNNING: u64 = 2;
pub const TASK_BLOCKED: u64 = 3;
pub const TASK_DEAD: u64    = 4;

@repr(C)
pub struct SpinLock {
    pub locked: u64,
}

pub func spinlock_init(lk: *mut SpinLock) -> void {
    if lk == null { return; }
    unsafe {
        atomic_store64(lk as *u8, 0);
    }
}

pub func spinlock_try_lock(lk: *mut SpinLock) -> bool {
    if lk == null { return false; }
    unsafe {
        return atomic_cas64(lk as *u8, 0, 1) == 0;
    }
}

pub func spinlock_lock(lk: *mut SpinLock) -> void {
    if lk == null { return; }
    unsafe {
        let p = lk as *u8;
        while atomic_cas64(p, 0, 1) != 0 {
            while atomic_load64(p) != 0 {
                asm("pause");
            }
        }
    }
}

pub func spinlock_unlock(lk: *mut SpinLock) -> void {
    if lk == null { return; }
    unsafe {
        atomic_store64(lk as *u8, 0);
    }
}

@repr(C)
pub struct Mutex {
    pub state: u64,
    pub owner_tid: u64,
}

pub func mutex_init(m: *mut Mutex) -> void {
    if m == null { return; }
    unsafe {
        atomic_store64(m as *u8, 0);
        (*m).owner_tid = 0;
    }
}

pub func mutex_try_lock(m: *mut Mutex, tid: u64) -> bool {
    if m == null { return false; }
    unsafe {
        if atomic_cas64(m as *u8, 0, 1) == 0 {
            (*m).owner_tid = tid;
            return true;
        }
    }
    return false;
}

pub func mutex_unlock(m: *mut Mutex, tid: u64) -> bool {
    if m == null { return false; }
    unsafe {
        if (*m).owner_tid != tid { return false; }
        (*m).owner_tid = 0;
        atomic_store64(m as *u8, 0);
        return true;
    }
}

@repr(C)
pub struct TaskControlBlock {
    pub tid: u64,
    pub state: u64,
    pub priority: u64,
    pub quantum_left: u64,
    pub total_ticks: u64,
    pub wake_tick: u64,
    pub rsp: u64,
    pub stack_base: u64,
    pub stack_size: u64,
    pub cr3: u64,
    pub exit_code: i64,
}

@repr(C)
pub struct Scheduler {
    pub tasks: [TaskControlBlock; 32],
    pub current_idx: u64,
    pub task_count: u64,
    pub next_tid: u64,
    pub tick_count: u64,
    pub switches: u64,
}

pub func sched_init(s: *mut Scheduler) -> void {
    if s == null { return; }
    unsafe {
        (*s).current_idx = 0;
        (*s).task_count = 0;
        (*s).next_tid = 1;
        (*s).tick_count = 0;
        (*s).switches = 0;
        var i: u64 = 0;
        while i < MAX_TASKS {
            (*s).tasks[i].tid = 0;
            (*s).tasks[i].state = TASK_UNUSED;
            (*s).tasks[i].priority = 1;
            (*s).tasks[i].quantum_left = 0;
            (*s).tasks[i].total_ticks = 0;
            (*s).tasks[i].wake_tick = 0;
            (*s).tasks[i].rsp = 0;
            (*s).tasks[i].stack_base = 0;
            (*s).tasks[i].stack_size = 0;
            (*s).tasks[i].cr3 = 0;
            (*s).tasks[i].exit_code = 0;
            i += 1;
        }
    }
}

pub func sched_spawn(
    s: *mut Scheduler,
    entry_rip: u64,
    stack_base: u64,
    stack_size: u64,
    priority: u64,
    cr3: u64
) -> u64 {
    if s == null { return 0; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_TASKS {
            if (*s).tasks[i].state == TASK_UNUSED || (*s).tasks[i].state == TASK_DEAD {
                let tid = (*s).next_tid;
                (*s).next_tid += 1;
                var prio = priority;
                if prio == 0 { prio = 1; }

                var sp: u64 = 0;
                if stack_base != 0 && stack_size >= 64 {
                    // Synthesize initial ctx_switch stack frame:
                    // [r15, r14, r13, r12, rbp, rbx, ret=entry_rip]
                    sp = (stack_base + stack_size) & 0xFFFFFFFFFFFFFFF0;
                    sp -= 8;
                    volatile_write64(sp as *u8, entry_rip);
                    var k: u64 = 0;
                    while k < 6 {
                        sp -= 8;
                        volatile_write64(sp as *u8, 0);
                        k += 1;
                    }
                }

                (*s).tasks[i].tid = tid;
                if i == 0 && (*s).task_count == 0 {
                    (*s).tasks[i].state = TASK_RUNNING;
                } else {
                    (*s).tasks[i].state = TASK_READY;
                }
                (*s).tasks[i].priority = prio;
                (*s).tasks[i].quantum_left = prio * 2;
                (*s).tasks[i].total_ticks = 0;
                (*s).tasks[i].wake_tick = 0;
                (*s).tasks[i].rsp = sp;
                (*s).tasks[i].stack_base = stack_base;
                (*s).tasks[i].stack_size = stack_size;
                (*s).tasks[i].cr3 = cr3;
                (*s).tasks[i].exit_code = 0;
                (*s).task_count += 1;
                return tid;
            }
            i += 1;
        }
    }
    return 0;
}

pub func sched_tick(s: *mut Scheduler) -> bool {
    if s == null { return false; }
    unsafe {
        (*s).tick_count += 1;
        let now = (*s).tick_count;
        var i: u64 = 0;
        while i < MAX_TASKS {
            if (*s).tasks[i].state == TASK_BLOCKED && (*s).tasks[i].wake_tick > 0 && now >= (*s).tasks[i].wake_tick {
                (*s).tasks[i].state = TASK_READY;
                (*s).tasks[i].wake_tick = 0;
            }
            i += 1;
        }

        let cur = (*s).current_idx;
        if cur < MAX_TASKS && (*s).tasks[cur].state == TASK_RUNNING {
            (*s).tasks[cur].total_ticks += 1;
            if (*s).tasks[cur].quantum_left > 0 {
                (*s).tasks[cur].quantum_left -= 1;
            }
            return (*s).tasks[cur].quantum_left == 0;
        }
    }
    return true;
}

pub func sched_pick_next(s: *mut Scheduler) -> u64 {
    if s == null { return 0; }
    unsafe {
        let cur = (*s).current_idx;
        if cur < MAX_TASKS && (*s).tasks[cur].state == TASK_RUNNING {
            (*s).tasks[cur].state = TASK_READY;
            (*s).tasks[cur].quantum_left = (*s).tasks[cur].priority * 2;
        }

        var best_idx: u64 = cur;
        var best_prio: u64 = 0;
        var found = false;

        var offset: u64 = 1;
        while offset <= MAX_TASKS {
            let idx = (cur + offset) % MAX_TASKS;
            if (*s).tasks[idx].state == TASK_READY {
                if !found || (*s).tasks[idx].priority > best_prio {
                    best_idx = idx;
                    best_prio = (*s).tasks[idx].priority;
                    found = true;
                }
            }
            offset += 1;
        }

        if found {
            (*s).tasks[best_idx].state = TASK_RUNNING;
            (*s).tasks[best_idx].quantum_left = (*s).tasks[best_idx].priority * 2;
            if best_idx != cur { (*s).switches += 1; }
            (*s).current_idx = best_idx;
            return best_idx;
        }
        if cur < MAX_TASKS && (*s).tasks[cur].state == TASK_READY {
            (*s).tasks[cur].state = TASK_RUNNING;
        }
        return cur;
    }
}

pub func sched_sleep_current(s: *mut Scheduler, ticks: u64) -> void {
    if s == null { return; }
    unsafe {
        let cur = (*s).current_idx;
        if cur < MAX_TASKS && (*s).tasks[cur].state == TASK_RUNNING {
            (*s).tasks[cur].state = TASK_BLOCKED;
            (*s).tasks[cur].wake_tick = (*s).tick_count + ticks;
        }
    }
}

pub func sched_exit_current(s: *mut Scheduler, code: i64) -> void {
    if s == null { return; }
    unsafe {
        let cur = (*s).current_idx;
        if cur < MAX_TASKS && (*s).tasks[cur].state != TASK_UNUSED {
            (*s).tasks[cur].state = TASK_DEAD;
            (*s).tasks[cur].exit_code = code;
            if (*s).task_count > 0 { (*s).task_count -= 1; }
        }
    }
}
