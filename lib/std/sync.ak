/// AKSUM Standard Library: sync
/// OS threads, atomics, futex mutexes, RwLock, Condvar, WaitGroup, bounded channels, and ThreadPool.

func thread_spawn(fn_ptr: int, arg: int): int {
    return __ak_thread_spawn(fn_ptr, arg);
}

func thread_join(handle: int): int {
    return __ak_thread_join(handle);
}

func atomic_new(init_val: int): int {
    var a = __ak_alloc(8);
    __ak_atomic_store(a, init_val);
    return a;
}

func atomic_free(a: int): void {
    if (a != 0) { __ak_free(a); }
}

func atomic_get(a: int): int {
    return __ak_atomic_load(a);
}

func atomic_set(a: int, val: int): void {
    __ak_atomic_store(a, val);
}

func atomic_add(a: int, delta: int): int {
    return __ak_atomic_add(a, delta);
}

func atomic_cas(a: int, expected: int, desired: int): bool {
    return __ak_atomic_cas(a, expected, desired) != 0;
}

/// Futex-backed mutex: state 0=unlocked, 1=locked(uncontended), 2=contended
func mutex_new(): int {
    var m = __ak_alloc(8);
    __ak_atomic_store(m, 0);
    return m;
}

func mutex_lock(m: int): void {
    if (__ak_atomic_cas(m, 0, 1) != 0) {
        return;
    }
    while (true) {
        var cur = __ak_atomic_load(m);
        if (cur == 2 || __ak_atomic_cas(m, 1, 2) != 0) {
            __ak_syscall6(202, m, 0, 2, 0, 0, 0);
        }
        if (__ak_atomic_cas(m, 0, 2) != 0) {
            return;
        }
    }
}

func mutex_unlock(m: int): void {
    var prev = __ak_atomic_add(m, -1);
    if (prev != 1) {
        __ak_atomic_store(m, 0);
        __ak_syscall6(202, m, 1, 1, 0, 0, 0);
    }
}

func mutex_free(m: int): void {
    if (m != 0) { __ak_free(m); }
}

/// Futex-backed condition variable (8-byte sequence counter)
func condvar_new(): int {
    var cv = __ak_alloc(8);
    __ak_atomic_store(cv, 0);
    return cv;
}

func condvar_wait(cv: int, mtx: int): void {
    var seq = __ak_atomic_load(cv);
    mutex_unlock(mtx);
    __ak_syscall6(202, cv, 0, seq, 0, 0, 0);
    mutex_lock(mtx);
}

func condvar_signal(cv: int): void {
    __ak_atomic_add(cv, 1);
    __ak_syscall6(202, cv, 1, 1, 0, 0, 0);
}

func condvar_broadcast(cv: int): void {
    __ak_atomic_add(cv, 1);
    __ak_syscall6(202, cv, 1, 0x7FFFFFFF, 0, 0, 0);
}

func condvar_free(cv: int): void {
    if (cv != 0) { __ak_free(cv); }
}

func sync_monotonic_ms(): int {
    var ts = __ak_alloc(16);
    __ak_syscall6(228, 1, ts, 0, 0, 0, 0);
    var sec = __ak_mem_read64(ts, 0);
    var nsec = __ak_mem_read64(ts, 8);
    __ak_free(ts);
    return sec * 1000 + nsec / 1000000;
}

/// Wait on condvar with a relative timeout in milliseconds.
/// Returns true if woken before timeout, false on timeout (-ETIMEDOUT).
func condvar_wait_timeout_ms(cv: int, mtx: int, timeout_ms: int): bool {
    if (timeout_ms <= 0) {
        return false;
    }
    var seq = __ak_atomic_load(cv);
    var ts = __ak_alloc(16);
    __ak_mem_write64(ts, 0, timeout_ms / 1000);
    __ak_mem_write64(ts, 8, (timeout_ms % 1000) * 1000000);
    mutex_unlock(mtx);
    var rc = __ak_syscall6(202, cv, 0, seq, ts, 0, 0);
    __ak_free(ts);
    mutex_lock(mtx);
    return rc != -110;
}

/// Cooperative atomic cancellation token.
func cancel_token_new(): int {
    var tok = __ak_alloc(8);
    __ak_atomic_store(tok, 0);
    return tok;
}

func cancel_token_cancel(tok: int): void {
    if (tok != 0) {
        __ak_atomic_store(tok, 1);
    }
}

func cancel_token_is_cancelled(tok: int): bool {
    if (tok == 0) { return false; }
    return __ak_atomic_load(tok) != 0;
}

func cancel_token_free(tok: int): void {
    if (tok != 0) { __ak_free(tok); }
}

/// Reader-writer lock:
/// [0]=mutex, [8]=condvar, [16]=readers (>=0), [24]=writer_active (0/1)
func rwlock_new(): int {
    var rw = __ak_alloc(32);
    __ak_mem_write64(rw, 0, mutex_new());
    __ak_mem_write64(rw, 8, condvar_new());
    __ak_mem_write64(rw, 16, 0);
    __ak_mem_write64(rw, 24, 0);
    return rw;
}

func rwlock_rlock(rw: int): void {
    var mtx = __ak_mem_read64(rw, 0);
    var cv = __ak_mem_read64(rw, 8);
    mutex_lock(mtx);
    while (__ak_mem_read64(rw, 24) != 0) {
        condvar_wait(cv, mtx);
    }
    __ak_mem_write64(rw, 16, __ak_mem_read64(rw, 16) + 1);
    mutex_unlock(mtx);
}

func rwlock_runlock(rw: int): void {
    var mtx = __ak_mem_read64(rw, 0);
    var cv = __ak_mem_read64(rw, 8);
    mutex_lock(mtx);
    var r = __ak_mem_read64(rw, 16) - 1;
    if (r < 0) { r = 0; }
    __ak_mem_write64(rw, 16, r);
    if (r == 0) {
        condvar_broadcast(cv);
    }
    mutex_unlock(mtx);
}

func rwlock_wlock(rw: int): void {
    var mtx = __ak_mem_read64(rw, 0);
    var cv = __ak_mem_read64(rw, 8);
    mutex_lock(mtx);
    while (__ak_mem_read64(rw, 24) != 0 || __ak_mem_read64(rw, 16) > 0) {
        condvar_wait(cv, mtx);
    }
    __ak_mem_write64(rw, 24, 1);
    mutex_unlock(mtx);
}

func rwlock_wunlock(rw: int): void {
    var mtx = __ak_mem_read64(rw, 0);
    var cv = __ak_mem_read64(rw, 8);
    mutex_lock(mtx);
    __ak_mem_write64(rw, 24, 0);
    condvar_broadcast(cv);
    mutex_unlock(mtx);
}

func rwlock_free(rw: int): void {
    if (rw == 0) { return; }
    mutex_free(__ak_mem_read64(rw, 0));
    condvar_free(__ak_mem_read64(rw, 8));
    __ak_free(rw);
}

/// WaitGroup: [0]=mutex, [8]=condvar, [16]=count
func wg_new(): int {
    var wg = __ak_alloc(24);
    __ak_mem_write64(wg, 0, mutex_new());
    __ak_mem_write64(wg, 8, condvar_new());
    __ak_mem_write64(wg, 16, 0);
    return wg;
}

func wg_add(wg: int, delta: int): void {
    var mtx = __ak_mem_read64(wg, 0);
    mutex_lock(mtx);
    __ak_mem_write64(wg, 16, __ak_mem_read64(wg, 16) + delta);
    mutex_unlock(mtx);
}

func wg_done(wg: int): void {
    var mtx = __ak_mem_read64(wg, 0);
    var cv = __ak_mem_read64(wg, 8);
    mutex_lock(mtx);
    var c = __ak_mem_read64(wg, 16) - 1;
    if (c < 0) { c = 0; }
    __ak_mem_write64(wg, 16, c);
    if (c == 0) { condvar_broadcast(cv); }
    mutex_unlock(mtx);
}

func wg_wait(wg: int): void {
    var mtx = __ak_mem_read64(wg, 0);
    var cv = __ak_mem_read64(wg, 8);
    mutex_lock(mtx);
    while (__ak_mem_read64(wg, 16) > 0) {
        condvar_wait(cv, mtx);
    }
    mutex_unlock(mtx);
}

func wg_free(wg: int): void {
    if (wg == 0) { return; }
    mutex_free(__ak_mem_read64(wg, 0));
    condvar_free(__ak_mem_read64(wg, 8));
    __ak_free(wg);
}

/// Bounded MPMC Channel:
/// [0]=buf_ptr, [8]=cap, [16]=head, [24]=tail, [32]=len, [40]=closed, [48]=mtx, [56]=cv_send, [64]=cv_recv
func chan_new(cap: int): int {
    var c = cap;
    if (c < 1) { c = 1; }
    var ch = __ak_alloc(72);
    __ak_mem_write64(ch, 0, __ak_alloc(c * 8));
    __ak_mem_write64(ch, 8, c);
    __ak_mem_write64(ch, 16, 0);
    __ak_mem_write64(ch, 24, 0);
    __ak_mem_write64(ch, 32, 0);
    __ak_mem_write64(ch, 40, 0);
    __ak_mem_write64(ch, 48, mutex_new());
    __ak_mem_write64(ch, 56, condvar_new());
    __ak_mem_write64(ch, 64, condvar_new());
    return ch;
}

func chan_send(ch: int, val: int): bool {
    var mtx = __ak_mem_read64(ch, 48);
    var cv_send = __ak_mem_read64(ch, 56);
    var cv_recv = __ak_mem_read64(ch, 64);
    var cap = __ak_mem_read64(ch, 8);
    var buf = __ak_mem_read64(ch, 0);
    mutex_lock(mtx);
    while (__ak_mem_read64(ch, 32) >= cap && __ak_mem_read64(ch, 40) == 0) {
        condvar_wait(cv_send, mtx);
    }
    if (__ak_mem_read64(ch, 40) != 0) {
        mutex_unlock(mtx);
        return false;
    }
    var tail = __ak_mem_read64(ch, 24);
    __ak_mem_write64(buf, tail * 8, val);
    __ak_mem_write64(ch, 24, (tail + 1) % cap);
    __ak_mem_write64(ch, 32, __ak_mem_read64(ch, 32) + 1);
    condvar_signal(cv_recv);
    mutex_unlock(mtx);
    return true;
}

func chan_recv(ch: int): int {
    var mtx = __ak_mem_read64(ch, 48);
    var cv_send = __ak_mem_read64(ch, 56);
    var cv_recv = __ak_mem_read64(ch, 64);
    var cap = __ak_mem_read64(ch, 8);
    var buf = __ak_mem_read64(ch, 0);
    mutex_lock(mtx);
    while (__ak_mem_read64(ch, 32) == 0 && __ak_mem_read64(ch, 40) == 0) {
        condvar_wait(cv_recv, mtx);
    }
    if (__ak_mem_read64(ch, 32) == 0) {
        mutex_unlock(mtx);
        return 0;
    }
    var head = __ak_mem_read64(ch, 16);
    var val = __ak_mem_read64(buf, head * 8);
    __ak_mem_write64(ch, 16, (head + 1) % cap);
    __ak_mem_write64(ch, 32, __ak_mem_read64(ch, 32) - 1);
    condvar_signal(cv_send);
    mutex_unlock(mtx);
    return val;
}

func chan_close(ch: int): void {
    var mtx = __ak_mem_read64(ch, 48);
    var cv_send = __ak_mem_read64(ch, 56);
    var cv_recv = __ak_mem_read64(ch, 64);
    mutex_lock(mtx);
    __ak_mem_write64(ch, 40, 1);
    condvar_broadcast(cv_send);
    condvar_broadcast(cv_recv);
    mutex_unlock(mtx);
}

func chan_len(ch: int): int {
    var mtx = __ak_mem_read64(ch, 48);
    mutex_lock(mtx);
    var n = __ak_mem_read64(ch, 32);
    mutex_unlock(mtx);
    return n;
}

func chan_free(ch: int): void {
    if (ch == 0) { return; }
    __ak_free(__ak_mem_read64(ch, 0));
    mutex_free(__ak_mem_read64(ch, 48));
    condvar_free(__ak_mem_read64(ch, 56));
    condvar_free(__ak_mem_read64(ch, 64));
    __ak_free(ch);
}

/// Non-blocking bounded channel send. Returns true if enqueued, false if full or closed.
func chan_try_send(ch: int, val: int): bool {
    var mtx = __ak_mem_read64(ch, 48);
    var cv_recv = __ak_mem_read64(ch, 64);
    var cap = __ak_mem_read64(ch, 8);
    var buf = __ak_mem_read64(ch, 0);
    mutex_lock(mtx);
    if (__ak_mem_read64(ch, 40) != 0 || __ak_mem_read64(ch, 32) >= cap) {
        mutex_unlock(mtx);
        return false;
    }
    var tail = __ak_mem_read64(ch, 24);
    __ak_mem_write64(buf, tail * 8, val);
    __ak_mem_write64(ch, 24, (tail + 1) % cap);
    __ak_mem_write64(ch, 32, __ak_mem_read64(ch, 32) + 1);
    condvar_signal(cv_recv);
    mutex_unlock(mtx);
    return true;
}

/// Non-blocking bounded channel receive. Writes received value to out_val_ptr and returns true,
/// or returns false if empty.
func chan_try_recv(ch: int, out_val_ptr: int): bool {
    var mtx = __ak_mem_read64(ch, 48);
    var cv_send = __ak_mem_read64(ch, 56);
    var cap = __ak_mem_read64(ch, 8);
    var buf = __ak_mem_read64(ch, 0);
    mutex_lock(mtx);
    if (__ak_mem_read64(ch, 32) == 0) {
        mutex_unlock(mtx);
        return false;
    }
    var head = __ak_mem_read64(ch, 16);
    var val = __ak_mem_read64(buf, head * 8);
    if (out_val_ptr != 0) { __ak_mem_write64(out_val_ptr, 0, val); }
    __ak_mem_write64(ch, 16, (head + 1) % cap);
    __ak_mem_write64(ch, 32, __ak_mem_read64(ch, 32) - 1);
    condvar_signal(cv_send);
    mutex_unlock(mtx);
    return true;
}

/// Bounded channel receive with timeout in milliseconds.
func chan_recv_timeout_ms(ch: int, timeout_ms: int, out_val_ptr: int): bool {
    var mtx = __ak_mem_read64(ch, 48);
    var cv_send = __ak_mem_read64(ch, 56);
    var cv_recv = __ak_mem_read64(ch, 64);
    var cap = __ak_mem_read64(ch, 8);
    var buf = __ak_mem_read64(ch, 0);
    var deadline = sync_monotonic_ms() + timeout_ms;
    mutex_lock(mtx);
    while (__ak_mem_read64(ch, 32) == 0 && __ak_mem_read64(ch, 40) == 0) {
        var now = sync_monotonic_ms();
        if (now >= deadline) {
            mutex_unlock(mtx);
            return false;
        }
        condvar_wait_timeout_ms(cv_recv, mtx, deadline - now);
    }
    if (__ak_mem_read64(ch, 32) == 0) {
        mutex_unlock(mtx);
        return false;
    }
    var head = __ak_mem_read64(ch, 16);
    var val = __ak_mem_read64(buf, head * 8);
    if (out_val_ptr != 0) { __ak_mem_write64(out_val_ptr, 0, val); }
    __ak_mem_write64(ch, 16, (head + 1) % cap);
    __ak_mem_write64(ch, 32, __ak_mem_read64(ch, 32) - 1);
    condvar_signal(cv_send);
    mutex_unlock(mtx);
    return true;
}

/// ThreadPool job wrapper
struct PoolJob {
    cb: fn(i64) -> i64,
    arg: i64,
}

func pool_noop(x: i64): i64 {
    return x;
}

/// ThreadPool layout (64 bytes):
/// [0]=mtx, [8]=cv_work, [16]=cv_done, [24]=queue_buf, [32]=queue_cap,
/// [40]=queue_len, [48]=active_jobs, [56]=stop, [64]=threads_buf, [72]=num_threads
func pool_worker_loop(pool: int): int {
    var mtx = __ak_mem_read64(pool, 0);
    var cv_work = __ak_mem_read64(pool, 8);
    var cv_done = __ak_mem_read64(pool, 16);
    while (true) {
        mutex_lock(mtx);
        while (__ak_mem_read64(pool, 40) == 0 && __ak_mem_read64(pool, 56) == 0) {
            condvar_wait(cv_work, mtx);
        }
        if (__ak_mem_read64(pool, 40) == 0 && __ak_mem_read64(pool, 56) != 0) {
            mutex_unlock(mtx);
            break;
        }
        var qbuf = __ak_mem_read64(pool, 24);
        var qlen = __ak_mem_read64(pool, 40);
        var job_addr = __ak_mem_read64(qbuf, 0);
        var k = 1;
        while (k < qlen) {
            __ak_mem_write64(qbuf, (k - 1) * 8, __ak_mem_read64(qbuf, k * 8));
            k += 1;
        }
        __ak_mem_write64(pool, 40, qlen - 1);
        __ak_mem_write64(pool, 48, __ak_mem_read64(pool, 48) + 1);
        mutex_unlock(mtx);

        var job_holder = PoolJob { cb: pool_noop, arg: 0 };
        unsafe {
            var slot_p: *mut i64 = &raw mut job_holder as *mut i64;
            *slot_p = job_addr;
        }
        var f = job_holder.cb;
        var a = job_holder.arg;
        f(a);

        mutex_lock(mtx);
        var rem_active = __ak_mem_read64(pool, 48) - 1;
        __ak_mem_write64(pool, 48, rem_active);
        if (rem_active == 0 && __ak_mem_read64(pool, 40) == 0) {
            condvar_broadcast(cv_done);
        }
        mutex_unlock(mtx);
    }
    return 0;
}

/// Create a fixed-size OS thread pool with `num_threads` workers.
func pool_new(num_threads: int): int {
    var nt = num_threads;
    if (nt < 1) { nt = 1; }
    var pool = __ak_alloc(80);
    __ak_mem_write64(pool, 0, mutex_new());
    __ak_mem_write64(pool, 8, condvar_new());
    __ak_mem_write64(pool, 16, condvar_new());
    __ak_mem_write64(pool, 24, __ak_alloc(64 * 8));
    __ak_mem_write64(pool, 32, 64);
    __ak_mem_write64(pool, 40, 0);
    __ak_mem_write64(pool, 48, 0);
    __ak_mem_write64(pool, 56, 0);
    var tbuf = __ak_alloc(nt * 8);
    __ak_mem_write64(pool, 64, tbuf);
    __ak_mem_write64(pool, 72, nt);
    var i = 0;
    while (i < nt) {
        var th = thread_spawn(pool_worker_loop, pool);
        __ak_mem_write64(tbuf, i * 8, th);
        i += 1;
    }
    return pool;
}

/// Submit a job function/closure and integer argument to the thread pool.
func pool_submit(pool: int, fn_cb: fn(i64) -> i64, arg: int): void {
    var job = PoolJob { cb: fn_cb, arg: arg };
    var job_addr: i64 = 0;
    unsafe {
        var slot_p: *i64 = &raw job as *i64;
        job_addr = *slot_p;
    }
    var mtx = __ak_mem_read64(pool, 0);
    var cv_work = __ak_mem_read64(pool, 8);
    mutex_lock(mtx);
    var qlen = __ak_mem_read64(pool, 40);
    var qcap = __ak_mem_read64(pool, 32);
    var qbuf = __ak_mem_read64(pool, 24);
    if (qlen >= qcap) {
        var ncap = qcap * 2;
        var nbuf = __ak_alloc(ncap * 8);
        var i = 0;
        while (i < qlen) {
            __ak_mem_write64(nbuf, i * 8, __ak_mem_read64(qbuf, i * 8));
            i += 1;
        }
        __ak_free(qbuf);
        qbuf = nbuf;
        __ak_mem_write64(pool, 24, qbuf);
        __ak_mem_write64(pool, 32, ncap);
    }
    __ak_mem_write64(qbuf, qlen * 8, job_addr);
    __ak_mem_write64(pool, 40, qlen + 1);
    condvar_signal(cv_work);
    mutex_unlock(mtx);
}

/// Block until all queued and active jobs in the thread pool finish.
func pool_wait(pool: int): void {
    var mtx = __ak_mem_read64(pool, 0);
    var cv_done = __ak_mem_read64(pool, 16);
    mutex_lock(mtx);
    while (__ak_mem_read64(pool, 40) > 0 || __ak_mem_read64(pool, 48) > 0) {
        condvar_wait(cv_done, mtx);
    }
    mutex_unlock(mtx);
}

/// Gracefully stop all worker threads, join them, and free pool resources.
func pool_shutdown(pool: int): void {
    if (pool == 0) { return; }
    var mtx = __ak_mem_read64(pool, 0);
    var cv_work = __ak_mem_read64(pool, 8);
    mutex_lock(mtx);
    __ak_mem_write64(pool, 56, 1);
    condvar_broadcast(cv_work);
    mutex_unlock(mtx);

    var tbuf = __ak_mem_read64(pool, 64);
    var nt = __ak_mem_read64(pool, 72);
    var i = 0;
    while (i < nt) {
        thread_join(__ak_mem_read64(tbuf, i * 8));
        i += 1;
    }
    __ak_free(tbuf);
    __ak_free(__ak_mem_read64(pool, 24));
    mutex_free(mtx);
    condvar_free(cv_work);
    condvar_free(__ak_mem_read64(pool, 16));
    __ak_free(pool);
}
