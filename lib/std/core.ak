/// AKSUM Standard Library: core
/// Core runtime helpers, assertions, process info, environment variables, and panics.

func core_eprintln(msg: str): void {
    var p = __ak_str_ptr(msg);
    var n = __ak_str_byte_len(msg);
    if (n > 0) {
        __ak_syscall6(1, 2, p, n, 0, 0, 0);
    }
    var nl = "\n";
    __ak_syscall6(1, 2, __ak_str_ptr(nl), 1, 0, 0, 0);
}

func exit_proc(code: int): void {
    __ak_syscall6(231, code, 0, 0, 0, 0, 0);
}

func panic(msg: str): void {
    core_eprintln("PANIC: " + msg);
    exit_proc(1);
}

func assert_true(cond: bool, msg: str): void {
    if (!cond) {
        panic("assertion failed: " + msg);
    }
}

func assert_eq_i(got: int, expected: int, msg: str): void {
    if (got != expected) {
        panic("assert_eq_i failed (" + msg + "): got " + __ak_i_to_str(got) + ", expected " + __ak_i_to_str(expected));
    }
}

func assert_eq_s(got: str, expected: str, msg: str): void {
    if (got != expected) {
        panic("assert_eq_s failed (" + msg + "): got \"" + got + "\", expected \"" + expected + "\"");
    }
}

func argc(): int {
    return __ak_argc();
}

func argv(idx: int): str {
    return __ak_argv(idx);
}

func getpid(): int {
    return __ak_syscall6(39, 0, 0, 0, 0, 0, 0);
}

func env_get(name: str): str {
    var nlen = __ak_str_byte_len(name);
    if (nlen <= 0) {
        return "";
    }
    var nptr = __ak_str_ptr(name);
    var path = "/proc/self/environ";
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), 0, 0, 0, 0);
    if (fd < 0) {
        return "";
    }
    var cap = 65536;
    var buf = __ak_alloc(cap);
    var total = 0;
    while (total < cap - 1) {
        var r = __ak_syscall6(0, fd, buf + total, cap - 1 - total, 0, 0, 0);
        if (r <= 0) {
            break;
        }
        total += r;
    }
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    __ak_mem_write8(buf, total, 0);

    var pos = 0;
    var found = "";
    while (pos < total) {
        var entry_start = pos;
        var entry_end = pos;
        while (entry_end < total && __ak_mem_read8(buf, entry_end) != 0) {
            entry_end += 1;
        }
        var entry_len = entry_end - entry_start;
        if (entry_len > nlen && __ak_mem_read8(buf, entry_start + nlen) == 61) {
            var match = true;
            var k = 0;
            while (k < nlen) {
                if (__ak_mem_read8(buf, entry_start + k) != __ak_mem_read8(nptr, k)) {
                    match = false;
                    break;
                }
                k += 1;
            }
            if (match) {
                var val_start = entry_start + nlen + 1;
                var val_len = entry_end - val_start;
                var out = __ak_alloc(val_len + 1);
                var j = 0;
                while (j < val_len) {
                    __ak_mem_write8(out, j, __ak_mem_read8(buf, val_start + j));
                    j += 1;
                }
                __ak_mem_write8(out, val_len, 0);
                found = __ak_ptr_to_str(out);
                break;
            }
        }
        pos = entry_end + 1;
    }
    __ak_free(buf);
    return found;
}

func env_has(name: str): bool {
    var nlen = __ak_str_byte_len(name);
    if (nlen <= 0) {
        return false;
    }
    var nptr = __ak_str_ptr(name);
    var path = "/proc/self/environ";
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), 0, 0, 0, 0);
    if (fd < 0) {
        return false;
    }
    var cap = 65536;
    var buf = __ak_alloc(cap);
    var total = 0;
    while (total < cap - 1) {
        var r = __ak_syscall6(0, fd, buf + total, cap - 1 - total, 0, 0, 0);
        if (r <= 0) {
            break;
        }
        total += r;
    }
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);

    var pos = 0;
    var exists = false;
    while (pos < total) {
        var entry_start = pos;
        var entry_end = pos;
        while (entry_end < total && __ak_mem_read8(buf, entry_end) != 0) {
            entry_end += 1;
        }
        var entry_len = entry_end - entry_start;
        if (entry_len > nlen && __ak_mem_read8(buf, entry_start + nlen) == 61) {
            var match = true;
            var k = 0;
            while (k < nlen) {
                if (__ak_mem_read8(buf, entry_start + k) != __ak_mem_read8(nptr, k)) {
                    match = false;
                    break;
                }
                k += 1;
            }
            if (match) {
                exists = true;
                break;
            }
        }
        pos = entry_end + 1;
    }
    __ak_free(buf);
    return exists;
}

func mem_live_bytes(): int {
    return __ak_mem_live_bytes();
}

func mem_peak_bytes(): int {
    return __ak_mem_peak_bytes();
}

func mem_alloc_count(): int {
    return __ak_mem_alloc_count();
}

func mem_free_count(): int {
    return __ak_mem_free_count();
}

