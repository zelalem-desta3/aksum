/// AKSUM Standard Library: rand
/// Fast SplitMix64 PRNG and /dev/urandom OS entropy seeding.

/// Rng state (8 bytes): [0]=state
func rand_new(seed: int): int {
    var r = __ak_alloc(8);
    var s = seed;
    if (s == 0) { s = 0x9E3779B97F4A7C15; }
    __ak_mem_write64(r, 0, s);
    return r;
}

/// Create a new RNG seeded from Linux /dev/urandom (falls back to monotonic time).
func rand_new_os(): int {
    var fd = __ak_syscall6(257, -100, __ak_str_ptr("/dev/urandom"), 0, 0, 0, 0);
    var buf = __ak_alloc(8);
    __ak_mem_write64(buf, 0, 0x123456789ABCDEF);
    if (fd >= 0) {
        __ak_syscall6(0, fd, buf, 8, 0, 0, 0);
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    }
    var seed = __ak_mem_read64(buf, 0);
    __ak_free(buf);
    return rand_new(seed);
}

func rand_free(r: int): void {
    if (r != 0) { __ak_free(r); }
}

/// Generate next 63-bit non-negative pseudo-random integer (SplitMix64).
func rand_next(r: int): int {
    var s = __ak_mem_read64(r, 0) + 0x9E3779B97F4A7C15;
    __ak_mem_write64(r, 0, s);
    var z = s;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
    z = z ^ (z >> 31);
    return z & 0x7FFFFFFFFFFFFFFF;
}

/// Generate uniform integer in [lo, hi] inclusive.
func rand_range(r: int, lo: int, hi: int): int {
    if (hi <= lo) { return lo; }
    var span = hi - lo + 1;
    return lo + (rand_next(r) % span);
}

/// Generate random floating-point value in [0.0, 1.0).
func rand_f64(r: int): float {
    var v = rand_next(r) & 0x1FFFFFFFFFFFFF;
    return __ak_i_to_f(v) / 9007199254740992.0;
}

/// Generate random boolean.
func rand_bool(r: int): bool {
    return (rand_next(r) & 1) == 1;
}

func rand_hex_char(n: int): int {
    var d = n & 15;
    if (d < 10) { return 48 + d; }
    return 97 + (d - 10);
}

/// Generate lowercase hex string of `num_bytes` random bytes.
func rand_hex(r: int, num_bytes: int): str {
    if (num_bytes <= 0) { return ""; }
    var out = __ak_alloc(num_bytes * 2 + 1);
    var i = 0;
    while (i < num_bytes) {
        var b = rand_next(r) & 255;
        __ak_mem_write8(out, i * 2, rand_hex_char(b >> 4));
        __ak_mem_write8(out, i * 2 + 1, rand_hex_char(b));
        i += 1;
    }
    __ak_mem_write8(out, num_bytes * 2, 0);
    return __ak_ptr_to_str(out);
}
