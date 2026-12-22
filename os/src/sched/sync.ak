// WP1/WP2 Kernel Synchronization Primitives: RwLock, Semaphore, CondVar, Barrier

@repr(C)
pub struct RwLock {
    pub state: u64, // bit 63 = writer active, low 62 bits = reader count
}

pub func rwlock_init(rw: *mut RwLock) -> void {
    if rw == null { return; }
    unsafe { atomic_store64(rw as *u8, 0); }
}

pub func rwlock_try_read_lock(rw: *mut RwLock) -> bool {
    if rw == null { return false; }
    unsafe {
        let cur = atomic_load64(rw as *u8);
        if (cur & 0x8000000000000000) != 0 { return false; }
        return atomic_cas64(rw as *u8, cur, cur + 1) == cur;
    }
}

pub func rwlock_read_lock(rw: *mut RwLock) -> void {
    if rw == null { return; }
    while !rwlock_try_read_lock(rw) {
        unsafe { asm("pause"); }
    }
}

pub func rwlock_read_unlock(rw: *mut RwLock) -> bool {
    if rw == null { return false; }
    unsafe {
        while true {
            let cur = atomic_load64(rw as *u8);
            let cnt = cur & 0x7FFFFFFFFFFFFFFF;
            if cnt == 0 { return false; }
            if atomic_cas64(rw as *u8, cur, cur - 1) == cur {
                return true;
            }
        }
    }
}

pub func rwlock_try_write_lock(rw: *mut RwLock) -> bool {
    if rw == null { return false; }
    unsafe {
        return atomic_cas64(rw as *u8, 0, 0x8000000000000000) == 0;
    }
}

pub func rwlock_write_lock(rw: *mut RwLock) -> void {
    if rw == null { return; }
    while !rwlock_try_write_lock(rw) {
        unsafe { asm("pause"); }
    }
}

pub func rwlock_write_unlock(rw: *mut RwLock) -> bool {
    if rw == null { return false; }
    unsafe {
        if atomic_load64(rw as *u8) != 0x8000000000000000 { return false; }
        atomic_store64(rw as *u8, 0);
        return true;
    }
}

@repr(C)
pub struct SyncSemaphore {
    pub count: i64,
    pub max_count: i64,
    pub waiters_mask: u64,
}

pub func sync_sem_init(s: *mut SyncSemaphore, initial: i64, max_cnt: i64) -> void {
    if s == null { return; }
    unsafe {
        (*s).count = initial;
        (*s).max_count = max_cnt;
        (*s).waiters_mask = 0;
    }
}

pub func sync_sem_try_wait(s: *mut SyncSemaphore) -> bool {
    if s == null { return false; }
    unsafe {
        let cur = atomic_load64(s as *u8) as i64;
        if cur <= 0 { return false; }
        return atomic_cas64(s as *u8, cur as u64, (cur - 1) as u64) == (cur as u64);
    }
}

pub func sync_sem_post(s: *mut SyncSemaphore) -> bool {
    if s == null { return false; }
    unsafe {
        while true {
            let cur = atomic_load64(s as *u8) as i64;
            if (*s).max_count > 0 && cur >= (*s).max_count { return false; }
            if atomic_cas64(s as *u8, cur as u64, (cur + 1) as u64) == (cur as u64) {
                return true;
            }
        }
    }
}

@repr(C)
pub struct CondVar {
    pub seq: u64,
    pub waiters_mask: u64,
    pub wakeups: u64,
}

pub func condvar_init(cv: *mut CondVar) -> void {
    if cv == null { return; }
    unsafe {
        (*cv).seq = 0;
        (*cv).waiters_mask = 0;
        (*cv).wakeups = 0;
    }
}

pub func condvar_enqueue_waiter(cv: *mut CondVar, slot: u64) -> void {
    if cv == null || slot >= 64 { return; }
    unsafe {
        (*cv).waiters_mask = (*cv).waiters_mask | ((1 as u64) << slot);
    }
}

pub func condvar_signal(cv: *mut CondVar) -> u64 {
    if cv == null { return 0; }
    unsafe {
        (*cv).seq += 1;
        var bit: u64 = 0;
        while bit < 64 {
            let mask = (1 as u64) << bit;
            if ((*cv).waiters_mask & mask) != 0 {
                (*cv).waiters_mask = (*cv).waiters_mask & (mask ^ 0xFFFFFFFFFFFFFFFF);
                (*cv).wakeups += 1;
                return bit + 1;
            }
            bit += 1;
        }
    }
    return 0;
}

pub func condvar_broadcast(cv: *mut CondVar) -> u64 {
    if cv == null { return 0; }
    var woken: u64 = 0;
    unsafe {
        (*cv).seq += 1;
        var bit: u64 = 0;
        while bit < 64 {
            let mask = (1 as u64) << bit;
            if ((*cv).waiters_mask & mask) != 0 {
                woken += 1;
            }
            bit += 1;
        }
        (*cv).waiters_mask = 0;
        (*cv).wakeups += woken;
    }
    return woken;
}

// ---------- OS 0.5: Atomic Fetch-Add, Spinlock, IRQ-Safe Lock, KMutex, Lock Ordering & SMP Barrier ----------

pub unsafe func atomic_add64(ptr: *u8, delta: u64) -> u64 {
    while true {
        let cur = atomic_load64(ptr);
        if atomic_cas64(ptr, cur, cur + delta) == cur {
            return cur;
        }
        asm("pause");
    }
    return 0;
}

pub unsafe func irq_save_disable() -> u64 {
    let rf = rflags_read();
    cli();
    return rf;
}

pub unsafe func irq_restore(saved_rflags: u64) -> void {
    if (saved_rflags & (1 << 9)) != 0 {
        sti();
    }
}

@repr(C)
pub struct Spinlock {
    pub locked: u64,
    pub owner_cpu: u64,
    pub rank: u64,
    pub contentions: u64,
}

pub func spinlock_init(lk: *mut Spinlock, rank: u64) -> void {
    if lk == null { return; }
    unsafe {
        atomic_store64(lk as *u8, 0);
        (*lk).owner_cpu = 0xFFFFFFFFFFFFFFFF;
        (*lk).rank = rank;
        (*lk).contentions = 0;
    }
}

pub unsafe func spinlock_lock(lk: *mut Spinlock, cpu_id: u64) -> void {
    if lk == null { return; }
    while atomic_cas64(lk as *u8, 0, 1) != 0 {
        atomic_add64(((lk as u64) + 24) as *u8, 1);
        while atomic_load64(lk as *u8) != 0 {
            asm("pause");
        }
    }
    (*lk).owner_cpu = cpu_id;
}

pub unsafe func spinlock_unlock(lk: *mut Spinlock) -> void {
    if lk == null { return; }
    (*lk).owner_cpu = 0xFFFFFFFFFFFFFFFF;
    mfence();
    atomic_store64(lk as *u8, 0);
}

pub unsafe func spinlock_lock_irqsave(lk: *mut Spinlock, cpu_id: u64) -> u64 {
    let rf = irq_save_disable();
    spinlock_lock(lk, cpu_id);
    return rf;
}

pub unsafe func spinlock_unlock_irqrestore(lk: *mut Spinlock, saved_rf: u64) -> void {
    spinlock_unlock(lk);
    irq_restore(saved_rf);
}

@repr(C)
pub struct KMutex {
    pub locked: u64,
    pub owner_tid: u64,
    pub rank: u64,
    pub acquisitions: u64,
}

pub func kmutex_init(m: *mut KMutex, rank: u64) -> void {
    if m == null { return; }
    unsafe {
        atomic_store64(m as *u8, 0);
        (*m).owner_tid = 0;
        (*m).rank = rank;
        (*m).acquisitions = 0;
    }
}

pub unsafe func kmutex_lock(m: *mut KMutex, tid: u64) -> bool {
    if m == null { return false; }
    if (*m).owner_tid == tid && atomic_load64(m as *u8) != 0 { return false; } // recursive deadlock guard
    while atomic_cas64(m as *u8, 0, 1) != 0 {
        asm("pause");
    }
    (*m).owner_tid = tid;
    atomic_add64(((m as u64) + 24) as *u8, 1);
    return true;
}

pub unsafe func kmutex_unlock(m: *mut KMutex, tid: u64) -> bool {
    if m == null || (*m).owner_tid != tid { return false; }
    (*m).owner_tid = 0;
    mfence();
    atomic_store64(m as *u8, 0);
    return true;
}

// Per-CPU lock-order rank validator (detects lock inversion deadlocks)
@repr(C)
pub struct LockOrderTracker {
    pub held_mask: [u64; 16],
    pub violations: u64,
}

pub func lock_tracker_init(tr: *mut LockOrderTracker) -> void {
    if tr == null { return; }
    unsafe {
        var i: u64 = 0;
        while i < 16 { (*tr).held_mask[i] = 0; i += 1; }
        (*tr).violations = 0;
    }
}

pub func lock_tracker_acquire(tr: *mut LockOrderTracker, cpu_id: u64, rank: u64) -> bool {
    if tr == null || cpu_id >= 16 || rank >= 64 { return false; }
    unsafe {
        let mask = (*tr).held_mask[cpu_id];
        // Any currently held lock with rank >= new rank is a lock-order violation (potential deadlock)
        var r: u64 = rank;
        while r < 64 {
            if (mask & ((1 as u64) << r)) != 0 {
                atomic_add64(((tr as u64) + 128) as *u8, 1);
                return false;
            }
            r += 1;
        }
        (*tr).held_mask[cpu_id] = mask | ((1 as u64) << rank);
        return true;
    }
}

pub func lock_tracker_release(tr: *mut LockOrderTracker, cpu_id: u64, rank: u64) -> void {
    if tr == null || cpu_id >= 16 || rank >= 64 { return; }
    unsafe {
        (*tr).held_mask[cpu_id] = (*tr).held_mask[cpu_id] & (((1 as u64) << rank) ^ 0xFFFFFFFFFFFFFFFF);
    }
}

// Generation-counted SMP Barrier (synchronizes N online CPUs simultaneously)
@repr(C)
pub struct SmpBarrier {
    pub count: u64,
    pub gen: u64,
    pub target: u64,
}

pub func smp_barrier_init(b: *mut SmpBarrier, target: u64) -> void {
    if b == null { return; }
    unsafe {
        atomic_store64((b as u64) as *u8, 0);
        atomic_store64(((b as u64) + 8) as *u8, 0);
        atomic_store64(((b as u64) + 16) as *u8, target);
    }
}

pub unsafe func smp_barrier_wait(b: *mut SmpBarrier) -> void {
    if b == null { return; }
    let tgt = atomic_load64(((b as u64) + 16) as *u8);
    if tgt <= 1 { return; }
    let my_gen = atomic_load64(((b as u64) + 8) as *u8);
    let arrived = atomic_add64((b as u64) as *u8, 1) + 1;
    if arrived >= tgt {
        atomic_store64((b as u64) as *u8, 0);
        mfence();
        atomic_add64(((b as u64) + 8) as *u8, 1);
        return;
    }
    var spins: u64 = 0;
    while atomic_load64(((b as u64) + 8) as *u8) == my_gen && spins < 50000000 {
        asm("pause");
        spins += 1;
    }
}
