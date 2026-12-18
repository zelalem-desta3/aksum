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
pub struct Semaphore {
    pub count: i64,
    pub max_count: i64,
    pub waiters_mask: u64,
}

pub func sem_init(s: *mut Semaphore, initial: i64, max_cnt: i64) -> void {
    if s == null { return; }
    unsafe {
        (*s).count = initial;
        (*s).max_count = max_cnt;
        (*s).waiters_mask = 0;
    }
}

pub func sem_try_wait(s: *mut Semaphore) -> bool {
    if s == null { return false; }
    unsafe {
        let cur = atomic_load64(s as *u8) as i64;
        if cur <= 0 { return false; }
        return atomic_cas64(s as *u8, cur as u64, (cur - 1) as u64) == (cur as u64);
    }
}

pub func sem_post(s: *mut Semaphore) -> bool {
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
