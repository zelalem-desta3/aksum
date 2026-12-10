/// AKSUM Standard Library: time
/// Monotonic and realtime clocks and nanosecond sleep via Linux syscalls.

func time_now_ms(): int {
    var ts = __ak_alloc(16);
    __ak_syscall6(228, 0, ts, 0, 0, 0, 0);
    var sec = __ak_mem_read64(ts, 0);
    var nsec = __ak_mem_read64(ts, 8);
    __ak_free(ts);
    return sec * 1000 + nsec / 1000000;
}

func time_monotonic_ms(): int {
    var ts = __ak_alloc(16);
    __ak_syscall6(228, 1, ts, 0, 0, 0, 0);
    var sec = __ak_mem_read64(ts, 0);
    var nsec = __ak_mem_read64(ts, 8);
    __ak_free(ts);
    return sec * 1000 + nsec / 1000000;
}

func time_monotonic_us(): int {
    var ts = __ak_alloc(16);
    __ak_syscall6(228, 1, ts, 0, 0, 0, 0);
    var sec = __ak_mem_read64(ts, 0);
    var nsec = __ak_mem_read64(ts, 8);
    __ak_free(ts);
    return sec * 1000000 + nsec / 1000;
}

func time_sleep_ms(ms: int): void {
    if (ms <= 0) { return; }
    var ts = __ak_alloc(16);
    __ak_mem_write64(ts, 0, ms / 1000);
    __ak_mem_write64(ts, 8, (ms % 1000) * 1000000);
    __ak_syscall6(35, ts, 0, 0, 0, 0, 0);
    __ak_free(ts);
}
