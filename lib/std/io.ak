/// AKSUM Standard Library: io
/// Standard input, output, error, and file-descriptor I/O.

import "std/str";

func io_write_fd(fd: int, s: str): int {
    var n = __ak_str_byte_len(s);
    if (n <= 0) { return 0; }
    var p = __ak_str_ptr(s);
    var sent = 0;
    while (sent < n) {
        var w = __ak_syscall6(1, fd, p + sent, n - sent, 0, 0, 0);
        if (w <= 0) {
            if (sent == 0) { return w; }
            break;
        }
        sent += w;
    }
    return sent;
}

func io_print(s: str): void {
    io_write_fd(1, s);
}

func io_println(s: str): void {
    io_write_fd(1, s);
    io_write_fd(1, "\n");
}

func io_eprint(s: str): void {
    io_write_fd(2, s);
}

func io_eprintln(s: str): void {
    io_write_fd(2, s);
    io_write_fd(2, "\n");
}

func io_read_fd(fd: int, max_bytes: int): str {
    if (max_bytes <= 0) { return ""; }
    var buf = __ak_alloc(max_bytes + 1);
    var r = __ak_syscall6(0, fd, buf, max_bytes, 0, 0, 0);
    if (r <= 0) {
        __ak_free(buf);
        return "";
    }
    __ak_mem_write8(buf, r, 0);
    return __ak_ptr_to_str(buf);
}

func io_read_line(): str {
    return read_line();
}
