/// Pure freestanding AKSUM 2.0 ELF64 binary (compile with `--freestanding`).
/// Zero runtime startup, zero libc linkage, direct x86_64 Linux syscalls.

func fs_sum_upto(n: i64) -> i64 {
    var acc: i64 = 0;
    var i: i64 = 1;
    while i <= n {
        acc += i;
        i += 1;
    }
    return acc;
}

func _start() -> void {
    unsafe {
        var msg = "AKSUM 2.0 freestanding ELF64 OK\n";
        __ak_syscall6(1, 1, (msg as *u8) as i64, 32, 0, 0, 0);
        var code = fs_sum_upto(9) % 100;
        __ak_syscall6(60, code - 45, 0, 0, 0, 0, 0);
    }
}
