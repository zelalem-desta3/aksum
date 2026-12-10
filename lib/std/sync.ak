/// AKSUM Standard Library: sync
/// OS threads, atomics, and futex-backed mutex synchronization primitives.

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
