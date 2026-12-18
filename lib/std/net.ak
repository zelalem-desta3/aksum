/// AKSUM Standard Library: net
/// Native Linux TCP/UDP BSD socket syscalls and HTTP/1.1 helpers.

import "std/str";
import "std/collections";

/// Build a 16-byte struct sockaddr_in for IPv4 dotted quad and port (0..65535).
/// Returns heap ptr or 0 on invalid IPv4.
func net_make_sockaddr_in(ip: str, port: int): int {
    var parts = str_split(ip, ".");
    if (len(parts) != 4) { return 0; }
    var o0 = str_parse_int(str_split_get(parts, 0));
    var o1 = str_parse_int(str_split_get(parts, 1));
    var o2 = str_parse_int(str_split_get(parts, 2));
    var o3 = str_parse_int(str_split_get(parts, 3));
    if (o0 < 0 || o0 > 255 || o1 < 0 || o1 > 255 || o2 < 0 || o2 > 255 || o3 < 0 || o3 > 255) {
        return 0;
    }
    var sa = __ak_alloc(16);
    var i = 0;
    while (i < 16) {
        __ak_mem_write8(sa, i, 0);
        i += 1;
    }
    /* sin_family = AF_INET (2) LE uint16 */
    __ak_mem_write8(sa, 0, 2);
    __ak_mem_write8(sa, 1, 0);
    /* sin_port = htons(port) */
    __ak_mem_write8(sa, 2, (port >> 8) & 255);
    __ak_mem_write8(sa, 3, port & 255);
    /* sin_addr = network byte order */
    __ak_mem_write8(sa, 4, o0);
    __ak_mem_write8(sa, 5, o1);
    __ak_mem_write8(sa, 6, o2);
    __ak_mem_write8(sa, 7, o3);
    return sa;
}

func net_tcp_listen(ip: str, port: int, backlog: int): int {
    var fd = __ak_syscall6(41, 2, 1, 0, 0, 0, 0);
    if (fd < 0) { return fd; }

    var opt = __ak_alloc(8);
    __ak_mem_write64(opt, 0, 1);
    __ak_syscall6(54, fd, 1, 2, opt, 4, 0);
    __ak_free(opt);

    var sa = net_make_sockaddr_in(ip, port);
    if (sa == 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return -1;
    }
    var br = __ak_syscall6(49, fd, sa, 16, 0, 0, 0);
    __ak_free(sa);
    if (br < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return br;
    }
    var lr = __ak_syscall6(50, fd, backlog, 0, 0, 0, 0);
    if (lr < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return lr;
    }
    return fd;
}

func net_tcp_accept(server_fd: int): int {
    return __ak_syscall6(43, server_fd, 0, 0, 0, 0, 0);
}

func net_tcp_connect(ip: str, port: int): int {
    var fd = __ak_syscall6(41, 2, 1, 0, 0, 0, 0);
    if (fd < 0) { return fd; }
    var sa = net_make_sockaddr_in(ip, port);
    if (sa == 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return -1;
    }
    var cr = __ak_syscall6(42, fd, sa, 16, 0, 0, 0);
    __ak_free(sa);
    if (cr < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return cr;
    }
    return fd;
}

/// Poll a socket for readability (returns >0 if readable, 0 on timeout, <0 on error)
func net_poll_read(fd: int, timeout_ms: int): int {
    var pfd = __ak_alloc(8);
    __ak_mem_write8(pfd, 0, fd & 255);
    __ak_mem_write8(pfd, 1, (fd >> 8) & 255);
    __ak_mem_write8(pfd, 2, (fd >> 16) & 255);
    __ak_mem_write8(pfd, 3, (fd >> 24) & 255);
    __ak_mem_write8(pfd, 4, 1);
    __ak_mem_write8(pfd, 5, 0);
    __ak_mem_write8(pfd, 6, 0);
    __ak_mem_write8(pfd, 7, 0);
    var r = __ak_syscall6(7, pfd, 1, timeout_ms, 0, 0, 0);
    __ak_free(pfd);
    return r;
}

func net_send(fd: int, data: str): int {
    var n = __ak_str_byte_len(data);
    if (n <= 0) { return 0; }
    var p = __ak_str_ptr(data);
    var sent = 0;
    while (sent < n) {
        var w = __ak_syscall6(44, fd, p + sent, n - sent, 0, 0, 0);
        if (w <= 0) {
            if (sent == 0) { return w; }
            break;
        }
        sent += w;
    }
    return sent;
}

func net_recv(fd: int, max_bytes: int): str {
    if (max_bytes <= 0) { return ""; }
    var cap = max_bytes;
    if (cap > 67108864) { cap = 67108864; }
    var buf = __ak_alloc(cap + 1);
    var r = __ak_syscall6(45, fd, buf, cap, 0, 0, 0);
    if (r <= 0) {
        __ak_free(buf);
        return "";
    }
    __ak_mem_write8(buf, r, 0);
    return __ak_ptr_to_str(buf);
}

func net_recv_all(fd: int, max_bytes: int): str {
    var sb = sb_new();
    var chunk = 4096;
    var buf = __ak_alloc(chunk);
    var total = 0;
    while (total < max_bytes) {
        var want = chunk;
        if (max_bytes - total < want) { want = max_bytes - total; }
        var r = __ak_syscall6(45, fd, buf, want, 0, 0, 0);
        if (r <= 0) { break; }
        sb_append_bytes(sb, buf, r);
        total += r;
    }
    __ak_free(buf);
    return sb_finish(sb);
}

func net_close(fd: int): void {
    if (fd >= 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    }
}

/// Query locally bound TCP/UDP port via getsockname (works for IPv4 & IPv6).
func net_local_port(fd: int): int {
    if (fd < 0) { return -1; }
    var sa = __ak_alloc(32);
    var slen = __ak_alloc(8);
    __ak_mem_write64(slen, 0, 32);
    var r = __ak_syscall6(51, fd, sa, slen, 0, 0, 0);
    var p = -1;
    if (r == 0) {
        p = (__ak_mem_read8(sa, 2) << 8) + __ak_mem_read8(sa, 3);
    }
    __ak_free(sa);
    __ak_free(slen);
    return p;
}

extern "C" {
    func dlopen(filename: *u8, flags: i32) -> i64;
    func dlsym(handle: i64, symbol: *u8) -> i64;
    func dlclose(handle: i64) -> i32;
    func getaddrinfo(node: *u8, service: *u8, hints: i64, res: i64) -> i32;
    func freeaddrinfo(res: i64) -> void;
}

func _net_sext32(v: int): int {
    var lo = v & 0xFFFFFFFF;
    if ((lo & 0x80000000) != 0) {
        return lo - 0x100000000;
    }
    return lo;
}

func _net_read_u32(ptr: int, off: int): int {
    var b0 = __ak_mem_read8(ptr, off);
    var b1 = __ak_mem_read8(ptr, off + 1);
    var b2 = __ak_mem_read8(ptr, off + 2);
    var b3 = __ak_mem_read8(ptr, off + 3);
    return b0 + (b1 << 8) + (b2 << 16) + (b3 << 24);
}

func _net_read_i32(ptr: int, off: int): int {
    return _net_sext32(_net_read_u32(ptr, off));
}

func _net_write_u32(ptr: int, off: int, val: int): void {
    __ak_mem_write8(ptr, off, val & 255);
    __ak_mem_write8(ptr, off + 1, (val >> 8) & 255);
    __ak_mem_write8(ptr, off + 2, (val >> 16) & 255);
    __ak_mem_write8(ptr, off + 3, (val >> 24) & 255);
}

func _net_write_u64(ptr: int, off: int, val: int): void {
    var i = 0;
    while (i < 8) {
        __ak_mem_write8(ptr, off + i, (val >> (i * 8)) & 255);
        i += 1;
    }
}

func _net_read_u64(ptr: int, off: int): int {
    var v = 0;
    var i = 0;
    while (i < 8) {
        v = v | (__ak_mem_read8(ptr, off + i) << (i * 8));
        i += 1;
    }
    return v;
}

func _net_hex_val(ch: int): int {
    if (ch >= 48 && ch <= 57) { return ch - 48; }
    if (ch >= 97 && ch <= 102) { return 10 + (ch - 97); }
    if (ch >= 65 && ch <= 70) { return 10 + (ch - 65); }
    return -1;
}

func _net_parse_hex_u16(tok: str): int {
    var n = __ak_str_byte_len(tok);
    if (n <= 0 || n > 4) { return -1; }
    var p = __ak_str_ptr(tok);
    var v = 0;
    var i = 0;
    while (i < n) {
        var d = _net_hex_val(__ak_mem_read8(p, i));
        if (d < 0) { return -1; }
        v = (v << 4) + d;
        i += 1;
    }
    return v;
}

func _net_hex_u16(w: int): str {
    var digits = "0123456789abcdef";
    var dp = __ak_str_ptr(digits);
    var v = w & 65535;
    if (v == 0) { return "0"; }
    var out = __ak_alloc(5);
    var started = false;
    var len_out = 0;
    var sh = 12;
    while (sh >= 0) {
        var nib = (v >> sh) & 15;
        if (nib != 0 || started || sh == 0) {
            started = true;
            __ak_mem_write8(out, len_out, __ak_mem_read8(dp, nib));
            len_out += 1;
        }
        sh -= 4;
    }
    __ak_mem_write8(out, len_out, 0);
    return __ak_ptr_to_str(out);
}

/// Build a 28-byte struct sockaddr_in6 (in 32-byte zeroed alloc) for IPv6 address and port.
/// Supports compressed `::` notation, bracketed `[::1]`, `%scope` stripping, and 8-group hex.
/// Returns heap ptr or 0 on invalid IPv6 address.
func net_make_sockaddr_in6(ip: str, port: int): int {
    if (port < 0 || port > 65535) { return 0; }
    var s = str_trim(ip);
    var slen = __ak_str_byte_len(s);
    if (slen <= 0) { return 0; }
    if (str_starts_with(s, "[") && str_ends_with(s, "]") && slen >= 2) {
        s = str_slice_bytes(s, 1, slen - 1);
    }
    var pct = str_find(s, "%");
    if (pct >= 0) {
        s = str_slice_bytes(s, 0, pct);
    }
    slen = __ak_str_byte_len(s);
    if (slen <= 0) { return 0; }

    var words = __ak_alloc(16);
    var wi = 0;
    while (wi < 8) {
        __ak_mem_write8(words, wi * 2, 0);
        __ak_mem_write8(words, wi * 2 + 1, 0);
        wi += 1;
    }

    var dc = str_find(s, "::");
    if (dc >= 0) {
        if (str_find_from(s, "::", dc + 2) >= 0) {
            __ak_free(words);
            return 0;
        }
        var left_s = str_slice_bytes(s, 0, dc);
        var right_s = str_slice_bytes(s, dc + 2, slen);
        var lgroups = 0;
        if (__ak_str_byte_len(left_s) > 0) {
            var lp = str_split(left_s, ":");
            lgroups = len(lp);
            if (lgroups > 7) {
                __ak_free(words);
                return 0;
            }
            var li = 0;
            while (li < lgroups) {
                var tok = str_split_get(lp, li);
                var w = _net_parse_hex_u16(tok);
                if (w < 0) {
                    __ak_free(words);
                    return 0;
                }
                __ak_mem_write8(words, li * 2, (w >> 8) & 255);
                __ak_mem_write8(words, li * 2 + 1, w & 255);
                li += 1;
            }
        }
        var rgroups = 0;
        if (__ak_str_byte_len(right_s) > 0) {
            var rp = str_split(right_s, ":");
            rgroups = len(rp);
            if (lgroups + rgroups >= 8) {
                __ak_free(words);
                return 0;
            }
            var ri = 0;
            while (ri < rgroups) {
                var tok = str_split_get(rp, ri);
                if (ri == rgroups - 1 && str_contains(tok, ".")) {
                    var v4 = net_make_sockaddr_in(tok, 0);
                    if (v4 == 0 || lgroups + rgroups + 1 >= 8) {
                        if (v4 != 0) { __ak_free(v4); }
                        __ak_free(words);
                        return 0;
                    }
                    var dst = 8 - (rgroups + 1) + ri;
                    __ak_mem_write8(words, dst * 2, __ak_mem_read8(v4, 4));
                    __ak_mem_write8(words, dst * 2 + 1, __ak_mem_read8(v4, 5));
                    __ak_mem_write8(words, (dst + 1) * 2, __ak_mem_read8(v4, 6));
                    __ak_mem_write8(words, (dst + 1) * 2 + 1, __ak_mem_read8(v4, 7));
                    __ak_free(v4);
                    break;
                }
                var w = _net_parse_hex_u16(tok);
                if (w < 0) {
                    __ak_free(words);
                    return 0;
                }
                var dst_i = 8 - rgroups + ri;
                __ak_mem_write8(words, dst_i * 2, (w >> 8) & 255);
                __ak_mem_write8(words, dst_i * 2 + 1, w & 255);
                ri += 1;
            }
        }
    } else {
        var gp = str_split(s, ":");
        if (len(gp) != 8) {
            __ak_free(words);
            return 0;
        }
        var gi = 0;
        while (gi < 8) {
            var w = _net_parse_hex_u16(str_split_get(gp, gi));
            if (w < 0) {
                __ak_free(words);
                return 0;
            }
            __ak_mem_write8(words, gi * 2, (w >> 8) & 255);
            __ak_mem_write8(words, gi * 2 + 1, w & 255);
            gi += 1;
        }
    }

    var sa = __ak_alloc(32);
    var k = 0;
    while (k < 32) {
        __ak_mem_write8(sa, k, 0);
        k += 1;
    }
    /* sin6_family = AF_INET6 (10) LE uint16 */
    __ak_mem_write8(sa, 0, 10);
    __ak_mem_write8(sa, 1, 0);
    /* sin6_port = htons(port) */
    __ak_mem_write8(sa, 2, (port >> 8) & 255);
    __ak_mem_write8(sa, 3, port & 255);
    /* sin6_addr at offset 8 (16 bytes) */
    var bi = 0;
    while (bi < 16) {
        __ak_mem_write8(sa, 8 + bi, __ak_mem_read8(words, bi));
        bi += 1;
    }
    __ak_free(words);
    return sa;
}

func net_tcp6_listen(ip: str, port: int, backlog: int): int {
    var fd = __ak_syscall6(41, 10, 1, 0, 0, 0, 0);
    if (fd < 0) { return fd; }

    var opt = __ak_alloc(8);
    __ak_mem_write64(opt, 0, 1);
    __ak_syscall6(54, fd, 1, 2, opt, 4, 0);
    __ak_free(opt);

    var sa = net_make_sockaddr_in6(ip, port);
    if (sa == 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return -1;
    }
    var br = __ak_syscall6(49, fd, sa, 28, 0, 0, 0);
    __ak_free(sa);
    if (br < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return br;
    }
    var lr = __ak_syscall6(50, fd, backlog, 0, 0, 0, 0);
    if (lr < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return lr;
    }
    return fd;
}

func net_tcp6_connect(ip: str, port: int): int {
    var fd = __ak_syscall6(41, 10, 1, 0, 0, 0, 0);
    if (fd < 0) { return fd; }
    var sa = net_make_sockaddr_in6(ip, port);
    if (sa == 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return -1;
    }
    var cr = __ak_syscall6(42, fd, sa, 28, 0, 0, 0);
    __ak_free(sa);
    if (cr < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return cr;
    }
    return fd;
}

func net_udp6_socket(): int {
    return __ak_syscall6(41, 10, 2, 0, 0, 0, 0);
}

/// Bind an IPv6 UDP socket to `ip` and `port` (0 = ephemeral). Returns fd or <0 on error.
func net_udp6_bind(ip: str, port: int): int {
    var fd = net_udp6_socket();
    if (fd < 0) { return fd; }
    var sa = net_make_sockaddr_in6(ip, port);
    if (sa == 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return -1;
    }
    var br = __ak_syscall6(49, fd, sa, 28, 0, 0, 0);
    __ak_free(sa);
    if (br < 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        return br;
    }
    return fd;
}

/// Send UDP datagram over IPv6 socket `fd` to `(ip, port)`.
func net_udp6_sendto(fd: int, ip: str, port: int, data: str): int {
    if (fd < 0) { return -9; }
    var n = __ak_str_byte_len(data);
    if (n <= 0) { return 0; }
    var sa = net_make_sockaddr_in6(ip, port);
    if (sa == 0) { return -22; }
    var r = __ak_syscall6(44, fd, __ak_str_ptr(data), n, 0, sa, 28);
    __ak_free(sa);
    return r;
}

/// Receive UDP datagram from IPv6 socket `fd`. Returns "" if empty/error.
func net_udp6_recvfrom(fd: int, max_bytes: int): str {
    if (fd < 0 || max_bytes <= 0) { return ""; }
    var buf = __ak_alloc(max_bytes + 1);
    var r = __ak_syscall6(45, fd, buf, max_bytes, 0, 0, 0);
    if (r <= 0) {
        __ak_free(buf);
        return "";
    }
    __ak_mem_write8(buf, r, 0);
    return __ak_ptr_to_str(buf);
}

/// Set or clear O_NONBLOCK (2048) via fcntl(F_GETFL/F_SETFL).
func net_set_nonblock(fd: int, nonblock: bool): int {
    var flags = __ak_syscall6(72, fd, 3, 0, 0, 0, 0);
    if (flags < 0) { return flags; }
    if (nonblock) {
        flags = flags | 2048;
    } else {
        flags = flags - (flags & 2048);
    }
    return __ak_syscall6(72, fd, 4, flags, 0, 0, 0);
}

/// Check pending SO_ERROR on socket (0 on success, negative/positive errno otherwise).
func net_socket_so_error(fd: int): int {
    var val = __ak_alloc(8);
    var vlen = __ak_alloc(8);
    __ak_mem_write64(val, 0, 0);
    __ak_mem_write64(vlen, 0, 4);
    var r = __ak_syscall6(55, fd, 1, 4, val, vlen, 0); /* getsockopt(SOL_SOCKET=1, SO_ERROR=4) */
    var err = _net_read_i32(val, 0);
    __ak_free(val);
    __ak_free(vlen);
    if (r < 0) { return r; }
    return err;
}

/// Linux epoll primitives (SYS_epoll_create1=291, SYS_epoll_ctl=233, SYS_epoll_wait=232).
/// Constants: EPOLL_CLOEXEC=0x80000, EPOLL_CTL_ADD=1, DEL=2, MOD=3;
/// Events: EPOLLIN=1, EPOLLOUT=4, EPOLLERR=8, EPOLLHUP=16, EPOLLRDHUP=0x2000, EPOLLET=0x80000000.
func net_epoll_create(): int {
    return __ak_syscall6(291, 0x80000, 0, 0, 0, 0, 0);
}

func net_epoll_ctl(epfd: int, op: int, fd: int, events: int, user_data: int): int {
    if (epfd < 0 || fd < 0) { return -9; }
    if (op == 2) {
        return __ak_syscall6(233, epfd, 2, fd, 0, 0, 0);
    }
    var ev = __ak_alloc(12);
    _net_write_u32(ev, 0, events);
    _net_write_u64(ev, 4, user_data);
    var r = __ak_syscall6(233, epfd, op, fd, ev, 0, 0);
    __ak_free(ev);
    return r;
}

func net_epoll_ev_buf_new(max_events: int): int {
    var cap = max_events;
    if (cap < 1) { cap = 1; }
    return __ak_alloc(cap * 12);
}

func net_epoll_wait(epfd: int, evs_buf: int, max_events: int, timeout_ms: int): int {
    if (epfd < 0 || evs_buf == 0 || max_events <= 0) { return -22; }
    return __ak_syscall6(232, epfd, evs_buf, max_events, timeout_ms, 0, 0);
}

func net_epoll_ev_events(evs_buf: int, idx: int): int {
    return _net_read_u32(evs_buf, idx * 12);
}

func net_epoll_ev_data(evs_buf: int, idx: int): int {
    return _net_read_u64(evs_buf, idx * 12 + 4);
}

func net_epoll_close(epfd: int): void {
    if (epfd >= 0) { __ak_syscall6(3, epfd, 0, 0, 0, 0, 0); }
}

/// Convenience epoll single-fd readiness wait returning revents (>0), 0 on timeout, <0 on error.
func net_epoll_wait_fd(fd: int, events: int, timeout_ms: int): int {
    var epfd = net_epoll_create();
    if (epfd < 0) { return epfd; }
    var rc = net_epoll_ctl(epfd, 1, fd, events, fd);
    if (rc < 0) {
        net_epoll_close(epfd);
        return rc;
    }
    var evs = net_epoll_ev_buf_new(1);
    var n = net_epoll_wait(epfd, evs, 1, timeout_ms);
    var rev = 0;
    if (n > 0) {
        rev = net_epoll_ev_events(evs, 0);
    } else if (n < 0) {
        rev = n;
    }
    __ak_free(evs);
    net_epoll_ctl(epfd, 2, fd, 0, 0);
    net_epoll_close(epfd);
    return rev;
}

/// Linux timerfd primitives (SYS_timerfd_create=283, SYS_timerfd_settime=286, CLOCK_MONOTONIC=1).
func net_timerfd_create(): int {
    return __ak_syscall6(283, 1, 0x800 | 0x80000, 0, 0, 0, 0); /* TFD_NONBLOCK | TFD_CLOEXEC */
}

func net_timerfd_set_ms(tfd: int, initial_ms: int, interval_ms: int): int {
    if (tfd < 0) { return -9; }
    var its = __ak_alloc(32);
    var isec = interval_ms / 1000;
    var insec = (interval_ms % 1000) * 1000000;
    var vsec = initial_ms / 1000;
    var vnsec = (initial_ms % 1000) * 1000000;
    if (initial_ms > 0 && vsec == 0 && vnsec == 0) { vnsec = 1; }
    __ak_mem_write64(its, 0, isec);
    __ak_mem_write64(its, 8, insec);
    __ak_mem_write64(its, 16, vsec);
    __ak_mem_write64(its, 24, vnsec);
    var r = __ak_syscall6(286, tfd, 0, its, 0, 0, 0);
    __ak_free(its);
    return r;
}

func net_timerfd_read(tfd: int): int {
    if (tfd < 0) { return 0; }
    var box = __ak_alloc(8);
    __ak_mem_write64(box, 0, 0);
    var r = __ak_syscall6(0, tfd, box, 8, 0, 0, 0);
    var exp = __ak_mem_read64(box, 0);
    __ak_free(box);
    if (r < 0) { return r; }
    return exp;
}

func _net_tcp_connect_sa_nonblock(domain: int, sa: int, slen: int, timeout_ms: int): int {
    var fd = __ak_syscall6(41, domain, 1, 0, 0, 0, 0);
    if (fd < 0) { return fd; }
    if (net_set_nonblock(fd, true) < 0) {
        net_close(fd);
        return -1;
    }
    var cr = __ak_syscall6(42, fd, sa, slen, 0, 0, 0);
    if (cr == 0) {
        return fd;
    }
    /* EINPROGRESS == -115 */
    if (cr != -115) {
        net_close(fd);
        return cr;
    }
    var rev = net_epoll_wait_fd(fd, 4 | 8 | 16, timeout_ms); /* EPOLLOUT | EPOLLERR | EPOLLHUP */
    if (rev <= 0) {
        net_close(fd);
        if (rev == 0) { return -110; } /* -ETIMEDOUT */
        return rev;
    }
    var soe = net_socket_so_error(fd);
    if (soe != 0) {
        net_close(fd);
        return 0 - soe;
    }
    return fd;
}

/// Non-blocking TCP IPv4 connect with epoll EPOLLOUT + SO_ERROR completion check.
/// Returns non-blocking connected fd or <0 (-ETIMEDOUT / -errno) on failure.
func net_tcp_connect_nonblock(ip: str, port: int, timeout_ms: int): int {
    var sa = net_make_sockaddr_in(ip, port);
    if (sa == 0) { return -22; }
    var fd = _net_tcp_connect_sa_nonblock(2, sa, 16, timeout_ms);
    __ak_free(sa);
    return fd;
}

/// Non-blocking TCP IPv6 connect with epoll EPOLLOUT + SO_ERROR completion check.
/// Returns non-blocking connected fd or <0 (-ETIMEDOUT / -errno) on failure.
func net_tcp6_connect_nonblock(ip: str, port: int, timeout_ms: int): int {
    var sa = net_make_sockaddr_in6(ip, port);
    if (sa == 0) { return -22; }
    var fd = _net_tcp_connect_sa_nonblock(10, sa, 28, timeout_ms);
    __ak_free(sa);
    return fd;
}

/// Poll fd for requested events bitmask (POLLIN=1, POLLOUT=4).
/// Returns revents bitmask (>0), 0 on timeout, or <0 on error.
func net_poll_event(fd: int, events: int, timeout_ms: int): int {
    var pfd = __ak_alloc(8);
    _net_write_u32(pfd, 0, fd);
    __ak_mem_write8(pfd, 4, events & 255);
    __ak_mem_write8(pfd, 5, (events >> 8) & 255);
    __ak_mem_write8(pfd, 6, 0);
    __ak_mem_write8(pfd, 7, 0);
    var r = __ak_syscall6(7, pfd, 1, timeout_ms, 0, 0, 0);
    var rev = __ak_mem_read8(pfd, 6) + (__ak_mem_read8(pfd, 7) << 8);
    __ak_free(pfd);
    if (r <= 0) { return r; }
    return rev;
}

/// Non-blocking pipe cancel-pair: [0]=rfd, [8]=wfd.
func net_cancel_pair_new(): int {
    var fds = __ak_alloc(8);
    var r = __ak_syscall6(293, fds, 2048, 0, 0, 0, 0);
    if (r != 0) {
        __ak_free(fds);
        return 0;
    }
    var packed = __ak_mem_read64(fds, 0);
    __ak_free(fds);
    var rfd = packed & 0xFFFFFFFF;
    var wfd = (packed >> 32) & 0xFFFFFFFF;
    var pair = __ak_alloc(16);
    __ak_mem_write64(pair, 0, rfd);
    __ak_mem_write64(pair, 8, wfd);
    return pair;
}

func net_cancel_pair_signal(pair: int): void {
    if (pair == 0) { return; }
    var wfd = __ak_mem_read64(pair, 8);
    var b = __ak_alloc(4);
    __ak_mem_write8(b, 0, 1);
    __ak_syscall6(1, wfd, b, 1, 0, 0, 0);
    __ak_free(b);
}

func net_cancel_pair_reset(pair: int): void {
    if (pair == 0) { return; }
    var rfd = __ak_mem_read64(pair, 0);
    var b = __ak_alloc(64);
    while (true) {
        var nr = __ak_syscall6(0, rfd, b, 64, 0, 0, 0);
        if (nr <= 0) { break; }
    }
    __ak_free(b);
}

func net_cancel_pair_free(pair: int): void {
    if (pair == 0) { return; }
    var rfd = __ak_mem_read64(pair, 0);
    var wfd = __ak_mem_read64(pair, 8);
    if (rfd >= 0) { __ak_syscall6(3, rfd, 0, 0, 0, 0, 0); }
    if (wfd >= 0) { __ak_syscall6(3, wfd, 0, 0, 0, 0, 0); }
    __ak_free(pair);
}

/// Poll fd alongside a cancel-pair pipe. Returns -125 (-ECANCELED) if signaled,
/// 0 on timeout, <0 on error, or fd revents on readiness.
func net_poll_cancelable(fd: int, pair: int, events: int, timeout_ms: int): int {
    if (pair == 0) {
        return net_poll_event(fd, events, timeout_ms);
    }
    var crfd = __ak_mem_read64(pair, 0);
    var pfds = __ak_alloc(16);
    _net_write_u32(pfds, 0, fd);
    __ak_mem_write8(pfds, 4, events & 255);
    __ak_mem_write8(pfds, 5, (events >> 8) & 255);
    __ak_mem_write8(pfds, 6, 0);
    __ak_mem_write8(pfds, 7, 0);

    _net_write_u32(pfds, 8, crfd);
    __ak_mem_write8(pfds, 12, 1);
    __ak_mem_write8(pfds, 13, 0);
    __ak_mem_write8(pfds, 14, 0);
    __ak_mem_write8(pfds, 15, 0);

    var r = __ak_syscall6(7, pfds, 2, timeout_ms, 0, 0, 0);
    var rev0 = __ak_mem_read8(pfds, 6) + (__ak_mem_read8(pfds, 7) << 8);
    var rev1 = __ak_mem_read8(pfds, 14) + (__ak_mem_read8(pfds, 15) << 8);
    __ak_free(pfds);
    if (r < 0) { return r; }
    if (r == 0) { return 0; }
    if ((rev1 & 1) != 0) { return -125; }
    return rev0;
}

func _net_write_u64_unaligned(ptr: int, off: int, val: int): void {
    var i = 0;
    while (i < 8) {
        __ak_mem_write8(ptr, off + i, (val >> (i * 8)) & 255);
        i += 1;
    }
}

func _net_read_u64_unaligned(ptr: int, off: int): int {
    var v = 0;
    var i = 0;
    while (i < 8) {
        var b = __ak_mem_read8(ptr, off + i);
        v = v | (b << (i * 8));
        i += 1;
    }
    return v;
}


func _net_epoll_ctl(epfd: int, op: int, fd: int, events: int, tag: int): int {
    if (epfd < 0 || fd < 0) { return -9; }
    var ev = __ak_alloc(12);
    _net_write_u32(ev, 0, events);
    _net_write_u64_unaligned(ev, 4, tag);
    var r = __ak_syscall6(233, epfd, op, fd, ev, 0, 0);
    __ak_free(ev);
    return r;
}

/// Register fd with epoll instance (EPOLLIN=1, EPOLLOUT=4, EPOLLET=0x80000000).
func net_epoll_add(epfd: int, fd: int, events: int, tag: int): int {
    return _net_epoll_ctl(epfd, 1, fd, events, tag);
}

/// Modify epoll interest events and user tag for registered fd.
func net_epoll_mod(epfd: int, fd: int, events: int, tag: int): int {
    return _net_epoll_ctl(epfd, 3, fd, events, tag);
}

/// Remove fd from epoll instance.
func net_epoll_del(epfd: int, fd: int): int {
    if (epfd < 0 || fd < 0) { return -9; }
    return __ak_syscall6(233, epfd, 2, fd, 0, 0, 0);
}

/// Allocate an epoll_event batch buffer for `max_events` (12 bytes per struct epoll_event on x86_64).
func net_epoll_events_alloc(max_events: int): int {
    var cap = max_events;
    if (cap <= 0) { cap = 1; }
    return __ak_alloc(cap * 12);
}

func net_epoll_events_free(ev_buf: int): void {
    if (ev_buf != 0) { __ak_free(ev_buf); }
}


func net_epoll_event_flags(ev_buf: int, idx: int): int {
    if (ev_buf == 0 || idx < 0) { return 0; }
    return _net_read_u32(ev_buf, idx * 12);
}

func net_epoll_event_tag(ev_buf: int, idx: int): int {
    if (ev_buf == 0 || idx < 0) { return 0; }
    return _net_read_u64_unaligned(ev_buf, idx * 12 + 4);
}


func _net_format_sockaddr_ip(family: int, sa: int): str {
    if (sa == 0) { return ""; }
    if (family == 2) {
        return __ak_i_to_str(__ak_mem_read8(sa, 4)) + "." +
               __ak_i_to_str(__ak_mem_read8(sa, 5)) + "." +
               __ak_i_to_str(__ak_mem_read8(sa, 6)) + "." +
               __ak_i_to_str(__ak_mem_read8(sa, 7));
    }
    if (family == 10) {
        var sb = sb_new();
        var i = 0;
        while (i < 8) {
            if (i > 0) { sb_append(sb, ":"); }
            var hi = __ak_mem_read8(sa, 8 + i * 2);
            var lo = __ak_mem_read8(sa, 8 + i * 2 + 1);
            sb_append(sb, _net_hex_u16((hi << 8) + lo));
            i += 1;
        }
        return sb_finish(sb);
    }
    return "";
}

/// Resolve a hostname or literal IP via libc `getaddrinfo` (honors `/etc/hosts` and DNS).
/// Returns formatted IPv4/IPv6 address or "" on failure.
func net_resolve_ip(host: str, prefer_v6: bool): str {
    if (__ak_str_byte_len(host) <= 0) { return ""; }
    var hints = __ak_alloc(48);
    var i = 0;
    while (i < 48) {
        __ak_mem_write8(hints, i, 0);
        i += 1;
    }
    var fam = 2;
    if (prefer_v6) { fam = 10; }
    _net_write_u32(hints, 4, fam);
    _net_write_u32(hints, 8, 1);

    var res_box = __ak_alloc(8);
    __ak_mem_write64(res_box, 0, 0);
    var rc = 0;
    unsafe {
        rc = getaddrinfo(__ak_str_ptr(host) as *u8, 0 as *u8, hints, res_box) as i64;
    }
    if (rc != 0) {
        _net_write_u32(hints, 4, 0);
        __ak_mem_write64(res_box, 0, 0);
        unsafe {
            rc = getaddrinfo(__ak_str_ptr(host) as *u8, 0 as *u8, hints, res_box) as i64;
        }
    }
    __ak_free(hints);
    if (rc != 0) {
        __ak_free(res_box);
        return "";
    }
    var head = __ak_mem_read64(res_box, 0);
    __ak_free(res_box);
    if (head == 0) { return ""; }

    var out = "";
    var cur = head;
    while (cur != 0) {
        var rfam = _net_read_i32(cur, 4);
        var rsa = __ak_mem_read64(cur, 24);
        if (rfam == fam || out == "") {
            var s = _net_format_sockaddr_ip(rfam, rsa);
            if (__ak_str_byte_len(s) > 0) {
                out = s;
                if (rfam == fam) { break; }
            }
        }
        cur = __ak_mem_read64(cur, 40);
    }
    unsafe {
        freeaddrinfo(head);
    }
    return out;
}

/// Connect TCP socket to a hostname or IPv4/IPv6 literal using `getaddrinfo` (supports IPv4+IPv6).
func net_tcp_connect_host(host: str, port: int): int {
    if (__ak_str_byte_len(host) <= 0 || port <= 0 || port > 65535) { return -1; }
    var svc = __ak_i_to_str(port);
    var hints = __ak_alloc(48);
    var i = 0;
    while (i < 48) {
        __ak_mem_write8(hints, i, 0);
        i += 1;
    }
    _net_write_u32(hints, 4, 0); /* AF_UNSPEC */
    _net_write_u32(hints, 8, 1); /* SOCK_STREAM */

    var res_box = __ak_alloc(8);
    __ak_mem_write64(res_box, 0, 0);
    var rc = 0;
    unsafe {
        rc = getaddrinfo(__ak_str_ptr(host) as *u8, __ak_str_ptr(svc) as *u8, hints, res_box) as i64;
    }
    __ak_free(hints);
    if (rc != 0) {
        __ak_free(res_box);
        return -1;
    }
    var head = __ak_mem_read64(res_box, 0);
    __ak_free(res_box);
    if (head == 0) { return -1; }

    var connected_fd = -1;
    var cur = head;
    while (cur != 0) {
        var rfam = _net_read_i32(cur, 4);
        var rtype = _net_read_i32(cur, 8);
        var rproto = _net_read_i32(cur, 12);
        var rlen = _net_read_u32(cur, 16);
        var rsa = __ak_mem_read64(cur, 24);
        var fd = __ak_syscall6(41, rfam, rtype, rproto, 0, 0, 0);
        if (fd >= 0) {
            var cr = __ak_syscall6(42, fd, rsa, rlen, 0, 0, 0);
            if (cr == 0) {
                connected_fd = fd;
                break;
            }
            __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
        }
        cur = __ak_mem_read64(cur, 40);
    }
    unsafe {
        freeaddrinfo(head);
    }
    return connected_fd;
}

/// ---------------- OpenSSL 3 TLS 1.2 / 1.3 via dlopen + __ak_ccall ----------------
/// Handles loaded dynamically from `libcrypto.so.3` and `libssl.so.3`.
/// TlsCtx layout (24 bytes):  [0]=SSL_CTX*, [8]=libssl_h, [16]=libcrypto_h
/// TlsConn layout (48 bytes): [0]=SSL*, [8]=SSL_CTX*, [16]=fd, [24]=owns_ctx, [32]=libssl_h, [40]=libcrypto_h

func _net_dlopen(name: str, flags: int): int {
    var h = 0;
    unsafe {
        h = dlopen(__ak_str_ptr(name) as *u8, flags as i32);
    }
    return h;
}

func _net_dlsym(h: int, sym: str): int {
    if (h == 0) { return 0; }
    var fn_p = 0;
    unsafe {
        fn_p = dlsym(h, __ak_str_ptr(sym) as *u8);
    }
    return fn_p;
}

func _net_dlclose(h: int): void {
    if (h == 0) { return; }
    unsafe {
        dlclose(h);
    }
}

func _net_open_ssl_libs(out_crypto_ptr: int): int {
    var h_crypto = _net_dlopen("libcrypto.so.3", 257); /* RTLD_LAZY | RTLD_GLOBAL */
    if (h_crypto == 0) {
        h_crypto = _net_dlopen("libcrypto.so", 257);
    }
    var h_ssl = _net_dlopen("libssl.so.3", 1); /* RTLD_LAZY */
    if (h_ssl == 0) {
        h_ssl = _net_dlopen("libssl.so", 1);
    }
    if (h_ssl == 0) {
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        __ak_mem_write64(out_crypto_ptr, 0, 0);
        return 0;
    }
    __ak_mem_write64(out_crypto_ptr, 0, h_crypto);
    return h_ssl;
}

func net_tls_available(): bool {
    var box = __ak_alloc(8);
    var h_ssl = _net_open_ssl_libs(box);
    var h_crypto = __ak_mem_read64(box, 0);
    __ak_free(box);
    if (h_ssl == 0) { return false; }
    var ok = _net_dlsym(h_ssl, "TLS_client_method") != 0 &&
             _net_dlsym(h_ssl, "SSL_CTX_new") != 0 &&
             _net_dlsym(h_ssl, "SSL_set1_host") != 0;
    _net_dlclose(h_ssl);
    if (h_crypto != 0) { _net_dlclose(h_crypto); }
    return ok;
}

/// Create a TLS server context loaded with PEM certificate and private key files.
/// Returns opaque ctx pointer or 0 on error.
func net_tls_server_ctx(cert_pem: str, key_pem: str): int {
    var box = __ak_alloc(8);
    var h_ssl = _net_open_ssl_libs(box);
    var h_crypto = __ak_mem_read64(box, 0);
    __ak_free(box);
    if (h_ssl == 0) { return 0; }

    var fn_method = _net_dlsym(h_ssl, "TLS_server_method");
    var fn_ctx_new = _net_dlsym(h_ssl, "SSL_CTX_new");
    var fn_ctx_ctrl = _net_dlsym(h_ssl, "SSL_CTX_ctrl");
    var fn_ctx_free = _net_dlsym(h_ssl, "SSL_CTX_free");
    var fn_use_cert = _net_dlsym(h_ssl, "SSL_CTX_use_certificate_file");
    var fn_use_key = _net_dlsym(h_ssl, "SSL_CTX_use_PrivateKey_file");
    if (fn_method == 0 || fn_ctx_new == 0 || fn_use_cert == 0 || fn_use_key == 0) {
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }

    var method = __ak_ccall(fn_method, 0, 0, 0, 0, 0, 0);
    var ctx = __ak_ccall(fn_ctx_new, method, 0, 0, 0, 0, 0);
    if (ctx == 0) {
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }
    if (fn_ctx_ctrl != 0) {
        /* SSL_CTRL_SET_MIN_PROTO_VERSION = 123, TLS1_2_VERSION = 0x0303 */
        __ak_ccall(fn_ctx_ctrl, ctx, 123, 0x0303, 0, 0, 0);
    }
    var r_cert = _net_sext32(__ak_ccall(fn_use_cert, ctx, __ak_str_ptr(cert_pem), 1, 0, 0, 0));
    var r_key = _net_sext32(__ak_ccall(fn_use_key, ctx, __ak_str_ptr(key_pem), 1, 0, 0, 0));
    if (r_cert != 1 || r_key != 1) {
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }

    var wrap = __ak_alloc(24);
    __ak_mem_write64(wrap, 0, ctx);
    __ak_mem_write64(wrap, 8, h_ssl);
    __ak_mem_write64(wrap, 16, h_crypto);
    return wrap;
}

func net_tls_ctx_free(wrap: int): void {
    if (wrap == 0) { return; }
    var ctx = __ak_mem_read64(wrap, 0);
    var h_ssl = __ak_mem_read64(wrap, 8);
    var h_crypto = __ak_mem_read64(wrap, 16);
    if (ctx != 0 && h_ssl != 0) {
        var fn_ctx_free = _net_dlsym(h_ssl, "SSL_CTX_free");
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
    }
    _net_dlclose(h_ssl);
    if (h_crypto != 0) { _net_dlclose(h_crypto); }
    __ak_free(wrap);
}

/// Accept a TLS handshake over an already-accepted TCP client fd.
/// Returns opaque TlsConn handle or 0 on handshake failure.
func net_tls_accept(server_ctx_wrap: int, client_fd: int): int {
    if (server_ctx_wrap == 0 || client_fd < 0) { return 0; }
    var ctx = __ak_mem_read64(server_ctx_wrap, 0);
    var h_ssl = __ak_mem_read64(server_ctx_wrap, 8);
    var fn_ssl_new = _net_dlsym(h_ssl, "SSL_new");
    var fn_ssl_free = _net_dlsym(h_ssl, "SSL_free");
    var fn_set_fd = _net_dlsym(h_ssl, "SSL_set_fd");
    var fn_accept = _net_dlsym(h_ssl, "SSL_accept");
    if (fn_ssl_new == 0 || fn_set_fd == 0 || fn_accept == 0) { return 0; }

    var ssl = __ak_ccall(fn_ssl_new, ctx, 0, 0, 0, 0, 0);
    if (ssl == 0) { return 0; }
    if (_net_sext32(__ak_ccall(fn_set_fd, ssl, client_fd, 0, 0, 0, 0)) != 1) {
        __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
        return 0;
    }
    var r = _net_sext32(__ak_ccall(fn_accept, ssl, 0, 0, 0, 0, 0));
    if (r != 1) {
        __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
        return 0;
    }
    var conn = __ak_alloc(48);
    __ak_mem_write64(conn, 0, ssl);
    __ak_mem_write64(conn, 8, ctx);
    __ak_mem_write64(conn, 16, client_fd);
    __ak_mem_write64(conn, 24, 0);
    __ak_mem_write64(conn, 32, h_ssl);
    __ak_mem_write64(conn, 40, 0);
    return conn;
}

/// Upgrade a connected TCP fd to TLS client with SNI, CA verification, and X.509 hostname check.
/// Returns opaque TlsConn handle or 0 on handshake or certificate/hostname verification failure.
func net_tls_connect_fd(fd: int, hostname: str, ca_file: str, verify_peer: bool): int {
    if (fd < 0) { return 0; }
    var box = __ak_alloc(8);
    var h_ssl = _net_open_ssl_libs(box);
    var h_crypto = __ak_mem_read64(box, 0);
    __ak_free(box);
    if (h_ssl == 0) { return 0; }

    var fn_method = _net_dlsym(h_ssl, "TLS_client_method");
    var fn_ctx_new = _net_dlsym(h_ssl, "SSL_CTX_new");
    var fn_ctx_ctrl = _net_dlsym(h_ssl, "SSL_CTX_ctrl");
    var fn_ctx_free = _net_dlsym(h_ssl, "SSL_CTX_free");
    var fn_load_ca = _net_dlsym(h_ssl, "SSL_CTX_load_verify_locations");
    var fn_def_ca = _net_dlsym(h_ssl, "SSL_CTX_set_default_verify_paths");
    var fn_set_verify = _net_dlsym(h_ssl, "SSL_CTX_set_verify");
    var fn_ssl_new = _net_dlsym(h_ssl, "SSL_new");
    var fn_ssl_free = _net_dlsym(h_ssl, "SSL_free");
    var fn_set_fd = _net_dlsym(h_ssl, "SSL_set_fd");
    var fn_ctrl = _net_dlsym(h_ssl, "SSL_ctrl");
    var fn_set1_host = _net_dlsym(h_ssl, "SSL_set1_host");
    var fn_connect = _net_dlsym(h_ssl, "SSL_connect");
    if (fn_method == 0 || fn_ctx_new == 0 || fn_ssl_new == 0 || fn_set_fd == 0 || fn_connect == 0) {
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }

    var ctx = __ak_ccall(fn_ctx_new, __ak_ccall(fn_method, 0, 0, 0, 0, 0, 0), 0, 0, 0, 0, 0);
    if (ctx == 0) {
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }
    if (fn_ctx_ctrl != 0) {
        /* Enforce TLS 1.2+ minimum protocol version */
        __ak_ccall(fn_ctx_ctrl, ctx, 123, 0x0303, 0, 0, 0);
    }

    if (verify_peer) {
        if (__ak_str_byte_len(ca_file) > 0) {
            if (_net_sext32(__ak_ccall(fn_load_ca, ctx, __ak_str_ptr(ca_file), 0, 0, 0, 0)) != 1) {
                __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
                _net_dlclose(h_ssl);
                if (h_crypto != 0) { _net_dlclose(h_crypto); }
                return 0;
            }
        } else {
            __ak_ccall(fn_def_ca, ctx, 0, 0, 0, 0, 0);
        }
        __ak_ccall(fn_set_verify, ctx, 1, 0, 0, 0, 0);
    } else {
        __ak_ccall(fn_set_verify, ctx, 0, 0, 0, 0, 0);
    }

    var ssl = __ak_ccall(fn_ssl_new, ctx, 0, 0, 0, 0, 0);
    if (ssl == 0) {
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }
    __ak_ccall(fn_set_fd, ssl, fd, 0, 0, 0, 0);
    if (__ak_str_byte_len(hostname) > 0) {
        if (fn_ctrl != 0) {
            __ak_ccall(fn_ctrl, ssl, 55, 0, __ak_str_ptr(hostname), 0, 0);
        }
        if (verify_peer && fn_set1_host != 0) {
            if (_net_sext32(__ak_ccall(fn_set1_host, ssl, __ak_str_ptr(hostname), 0, 0, 0, 0)) != 1) {
                __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
                __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
                _net_dlclose(h_ssl);
                if (h_crypto != 0) { _net_dlclose(h_crypto); }
                return 0;
            }
        }
    }

    var cr = _net_sext32(__ak_ccall(fn_connect, ssl, 0, 0, 0, 0, 0));
    if (cr != 1) {
        __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }

    var conn = __ak_alloc(48);
    __ak_mem_write64(conn, 0, ssl);
    __ak_mem_write64(conn, 8, ctx);
    __ak_mem_write64(conn, 16, fd);
    __ak_mem_write64(conn, 24, 1);
    __ak_mem_write64(conn, 32, h_ssl);
    __ak_mem_write64(conn, 40, h_crypto);
    return conn;
}

/// Resolve host, connect TCP, and perform TLS 1.2/1.3 handshake with SNI + cert verification.
func net_tls_connect(host: str, port: int, ca_file: str, verify_peer: bool): int {
    var fd = net_tcp_connect_host(host, port);
    if (fd < 0) { return 0; }
    var tls = net_tls_connect_fd(fd, host, ca_file, verify_peer);
    if (tls == 0) {
        net_close(fd);
        return 0;
    }
    return tls;
}

func net_tls_verify_result(tls: int): int {
    if (tls == 0) { return -1; }
    var ssl = __ak_mem_read64(tls, 0);
    var h_ssl = __ak_mem_read64(tls, 32);
    var fn_ver = _net_dlsym(h_ssl, "SSL_get_verify_result");
    if (fn_ver == 0) { return -1; }
    return __ak_ccall(fn_ver, ssl, 0, 0, 0, 0, 0);
}

func net_tls_send(tls: int, data: str): int {
    if (tls == 0) { return -1; }
    var n = __ak_str_byte_len(data);
    if (n <= 0) { return 0; }
    var ssl = __ak_mem_read64(tls, 0);
    var h_ssl = __ak_mem_read64(tls, 32);
    var fn_write = _net_dlsym(h_ssl, "SSL_write");
    if (fn_write == 0) { return -1; }
    var p = __ak_str_ptr(data);
    var sent = 0;
    while (sent < n) {
        var w = _net_sext32(__ak_ccall(fn_write, ssl, p + sent, n - sent, 0, 0, 0));
        if (w <= 0) {
            if (sent == 0) { return w; }
            break;
        }
        sent += w;
    }
    return sent;
}

func net_tls_recv(tls: int, max_bytes: int): str {
    if (tls == 0 || max_bytes <= 0) { return ""; }
    var cap = max_bytes;
    if (cap > 67108864) { cap = 67108864; }
    var ssl = __ak_mem_read64(tls, 0);
    var h_ssl = __ak_mem_read64(tls, 32);
    var fn_read = _net_dlsym(h_ssl, "SSL_read");
    if (fn_read == 0) { return ""; }
    var buf = __ak_alloc(cap + 1);
    var r = _net_sext32(__ak_ccall(fn_read, ssl, buf, cap, 0, 0, 0));
    if (r <= 0) {
        __ak_free(buf);
        return "";
    }
    __ak_mem_write8(buf, r, 0);
    return __ak_ptr_to_str(buf);
}

func _net_tls_wait_step(h_ssl: int, ssl: int, fd: int, rc: int, timeout_ms: int): int {
    var fn_err = _net_dlsym(h_ssl, "SSL_get_error");
    if (fn_err == 0) { return -1; }
    var serr = _net_sext32(__ak_ccall(fn_err, ssl, rc, 0, 0, 0, 0));
    /* SSL_ERROR_WANT_READ = 2 -> EPOLLIN (1); SSL_ERROR_WANT_WRITE = 3 -> EPOLLOUT (4) */
    var want_ev = 0;
    if (serr == 2) { want_ev = 1; }
    else if (serr == 3) { want_ev = 4; }
    else { return -1; }
    var rev = net_epoll_wait_fd(fd, want_ev | 8 | 16, timeout_ms);
    if (rev <= 0) { return -1; }
    return 1;
}

/// Non-blocking TLS handshake accept driven by epoll + WANT_READ/WANT_WRITE.
func net_tls_accept_nonblock(server_ctx_wrap: int, client_fd: int, timeout_ms: int): int {
    if (server_ctx_wrap == 0 || client_fd < 0) { return 0; }
    net_set_nonblock(client_fd, true);
    var ctx = __ak_mem_read64(server_ctx_wrap, 0);
    var h_ssl = __ak_mem_read64(server_ctx_wrap, 8);
    var fn_ssl_new = _net_dlsym(h_ssl, "SSL_new");
    var fn_ssl_free = _net_dlsym(h_ssl, "SSL_free");
    var fn_set_fd = _net_dlsym(h_ssl, "SSL_set_fd");
    var fn_accept = _net_dlsym(h_ssl, "SSL_accept");
    if (fn_ssl_new == 0 || fn_set_fd == 0 || fn_accept == 0) { return 0; }

    var ssl = __ak_ccall(fn_ssl_new, ctx, 0, 0, 0, 0, 0);
    if (ssl == 0) { return 0; }
    if (_net_sext32(__ak_ccall(fn_set_fd, ssl, client_fd, 0, 0, 0, 0)) != 1) {
        __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
        return 0;
    }

    var iters = 0;
    while (iters < 256) {
        var r = _net_sext32(__ak_ccall(fn_accept, ssl, 0, 0, 0, 0, 0));
        if (r == 1) {
            var conn = __ak_alloc(48);
            __ak_mem_write64(conn, 0, ssl);
            __ak_mem_write64(conn, 8, ctx);
            __ak_mem_write64(conn, 16, client_fd);
            __ak_mem_write64(conn, 24, 0);
            __ak_mem_write64(conn, 32, h_ssl);
            __ak_mem_write64(conn, 40, 0);
            return conn;
        }
        if (_net_tls_wait_step(h_ssl, ssl, client_fd, r, timeout_ms) <= 0) {
            break;
        }
        iters += 1;
    }
    __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
    return 0;
}

/// Non-blocking TLS client connect over connected non-blocking fd with SNI + CA + SAN host verification.
func net_tls_connect_nonblock(fd: int, hostname: str, ca_file: str, verify_peer: bool, timeout_ms: int): int {
    if (fd < 0) { return 0; }
    net_set_nonblock(fd, true);
    var box = __ak_alloc(8);
    var h_ssl = _net_open_ssl_libs(box);
    var h_crypto = __ak_mem_read64(box, 0);
    __ak_free(box);
    if (h_ssl == 0) { return 0; }

    var fn_method = _net_dlsym(h_ssl, "TLS_client_method");
    var fn_ctx_new = _net_dlsym(h_ssl, "SSL_CTX_new");
    var fn_ctx_ctrl = _net_dlsym(h_ssl, "SSL_CTX_ctrl");
    var fn_ctx_free = _net_dlsym(h_ssl, "SSL_CTX_free");
    var fn_load_ca = _net_dlsym(h_ssl, "SSL_CTX_load_verify_locations");
    var fn_def_ca = _net_dlsym(h_ssl, "SSL_CTX_set_default_verify_paths");
    var fn_set_verify = _net_dlsym(h_ssl, "SSL_CTX_set_verify");
    var fn_ssl_new = _net_dlsym(h_ssl, "SSL_new");
    var fn_ssl_free = _net_dlsym(h_ssl, "SSL_free");
    var fn_set_fd = _net_dlsym(h_ssl, "SSL_set_fd");
    var fn_ctrl = _net_dlsym(h_ssl, "SSL_ctrl");
    var fn_set1_host = _net_dlsym(h_ssl, "SSL_set1_host");
    var fn_connect = _net_dlsym(h_ssl, "SSL_connect");
    if (fn_method == 0 || fn_ctx_new == 0 || fn_ssl_new == 0 || fn_set_fd == 0 || fn_connect == 0) {
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }

    var ctx = __ak_ccall(fn_ctx_new, __ak_ccall(fn_method, 0, 0, 0, 0, 0, 0), 0, 0, 0, 0, 0);
    if (ctx == 0) {
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }
    if (fn_ctx_ctrl != 0) {
        __ak_ccall(fn_ctx_ctrl, ctx, 123, 0x0303, 0, 0, 0);
    }

    if (verify_peer) {
        if (__ak_str_byte_len(ca_file) > 0) {
            if (_net_sext32(__ak_ccall(fn_load_ca, ctx, __ak_str_ptr(ca_file), 0, 0, 0, 0)) != 1) {
                __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
                _net_dlclose(h_ssl);
                if (h_crypto != 0) { _net_dlclose(h_crypto); }
                return 0;
            }
        } else {
            __ak_ccall(fn_def_ca, ctx, 0, 0, 0, 0, 0);
        }
        __ak_ccall(fn_set_verify, ctx, 1, 0, 0, 0, 0);
    } else {
        __ak_ccall(fn_set_verify, ctx, 0, 0, 0, 0, 0);
    }

    var ssl = __ak_ccall(fn_ssl_new, ctx, 0, 0, 0, 0, 0);
    if (ssl == 0) {
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }
    __ak_ccall(fn_set_fd, ssl, fd, 0, 0, 0, 0);
    if (__ak_str_byte_len(hostname) > 0) {
        if (fn_ctrl != 0) {
            __ak_ccall(fn_ctrl, ssl, 55, 0, __ak_str_ptr(hostname), 0, 0);
        }
        if (verify_peer && fn_set1_host != 0) {
            if (_net_sext32(__ak_ccall(fn_set1_host, ssl, __ak_str_ptr(hostname), 0, 0, 0, 0)) != 1) {
                __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
                __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
                _net_dlclose(h_ssl);
                if (h_crypto != 0) { _net_dlclose(h_crypto); }
                return 0;
            }
        }
    }

    var ok_hs = false;
    var iters = 0;
    while (iters < 256) {
        var cr = _net_sext32(__ak_ccall(fn_connect, ssl, 0, 0, 0, 0, 0));
        if (cr == 1) {
            ok_hs = true;
            break;
        }
        if (_net_tls_wait_step(h_ssl, ssl, fd, cr, timeout_ms) <= 0) {
            break;
        }
        iters += 1;
    }
    if (!ok_hs) {
        __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
        return 0;
    }

    var conn = __ak_alloc(48);
    __ak_mem_write64(conn, 0, ssl);
    __ak_mem_write64(conn, 8, ctx);
    __ak_mem_write64(conn, 16, fd);
    __ak_mem_write64(conn, 24, 1);
    __ak_mem_write64(conn, 32, h_ssl);
    __ak_mem_write64(conn, 40, h_crypto);
    return conn;
}

func net_tls_send_nonblock(tls: int, data: str, timeout_ms: int): int {
    if (tls == 0) { return -1; }
    var n = __ak_str_byte_len(data);
    if (n <= 0) { return 0; }
    var ssl = __ak_mem_read64(tls, 0);
    var fd = __ak_mem_read64(tls, 16);
    var h_ssl = __ak_mem_read64(tls, 32);
    var fn_write = _net_dlsym(h_ssl, "SSL_write");
    if (fn_write == 0) { return -1; }
    var p = __ak_str_ptr(data);
    var sent = 0;
    var iters = 0;
    while (sent < n && iters < 512) {
        var w = _net_sext32(__ak_ccall(fn_write, ssl, p + sent, n - sent, 0, 0, 0));
        if (w > 0) {
            sent += w;
        } else {
            if (_net_tls_wait_step(h_ssl, ssl, fd, w, timeout_ms) <= 0) {
                if (sent == 0) { return -1; }
                break;
            }
        }
        iters += 1;
    }
    return sent;
}

func net_tls_recv_nonblock(tls: int, max_bytes: int, timeout_ms: int): str {
    if (tls == 0 || max_bytes <= 0) { return ""; }
    var ssl = __ak_mem_read64(tls, 0);
    var fd = __ak_mem_read64(tls, 16);
    var h_ssl = __ak_mem_read64(tls, 32);
    var fn_read = _net_dlsym(h_ssl, "SSL_read");
    if (fn_read == 0) { return ""; }
    var buf = __ak_alloc(max_bytes + 1);
    var iters = 0;
    while (iters < 256) {
        var r = _net_sext32(__ak_ccall(fn_read, ssl, buf, max_bytes, 0, 0, 0));
        if (r > 0) {
            __ak_mem_write8(buf, r, 0);
            return __ak_ptr_to_str(buf);
        }
        if (_net_tls_wait_step(h_ssl, ssl, fd, r, timeout_ms) <= 0) {
            break;
        }
        iters += 1;
    }
    __ak_free(buf);
    return "";
}

func net_tls_close(tls: int): void {
    if (tls == 0) { return; }
    var ssl = __ak_mem_read64(tls, 0);
    var ctx = __ak_mem_read64(tls, 8);
    var fd = __ak_mem_read64(tls, 16);
    var owns_ctx = __ak_mem_read64(tls, 24);
    var h_ssl = __ak_mem_read64(tls, 32);
    var h_crypto = __ak_mem_read64(tls, 40);
    if (ssl != 0 && h_ssl != 0) {
        var fn_shut = _net_dlsym(h_ssl, "SSL_shutdown");
        var fn_ssl_free = _net_dlsym(h_ssl, "SSL_free");
        __ak_ccall(fn_shut, ssl, 0, 0, 0, 0, 0);
        __ak_ccall(fn_ssl_free, ssl, 0, 0, 0, 0, 0);
    }
    if (owns_ctx != 0 && ctx != 0 && h_ssl != 0) {
        var fn_ctx_free = _net_dlsym(h_ssl, "SSL_CTX_free");
        __ak_ccall(fn_ctx_free, ctx, 0, 0, 0, 0, 0);
        _net_dlclose(h_ssl);
        if (h_crypto != 0) { _net_dlclose(h_crypto); }
    }
    if (fd >= 0) {
        __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    }
    __ak_free(tls);
}

func _http_sanitize_header_val(s: str): str {
    var n = __ak_str_byte_len(s);
    if (n <= 0) { return ""; }
    var sb = sb_new();
    var p = __ak_str_ptr(s);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b >= 32 && b != 127) {
            sb_append_byte(sb, b);
        }
        i += 1;
    }
    return sb_finish(sb);
}

func _http_has_ctl(s: str): bool {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b < 32 || b == 127) { return true; }
        i += 1;
    }
    return false;
}

/// Parses an HTTP/1.1 request into an smap with keys: "method", "target", "path", "query", "body"
func http_parse_request(raw: str): int {
    var m = smap_new();
    var rlen = __ak_str_byte_len(raw);
    var hdr_end = str_find(raw, "\r\n\r\n");
    var head = raw;
    var body = "";
    if (hdr_end >= 0) {
        head = str_slice_bytes(raw, 0, hdr_end);
        body = str_slice_bytes(raw, hdr_end + 4, rlen);
    }
    var lines = str_split(head, "\r\n");
    if (len(lines) == 0) {
        smap_free(m);
        return 0;
    }
    var req_line = str_split_get(lines, 0);
    if (_http_has_ctl(req_line)) {
        smap_free(m);
        return 0;
    }
    var parts = str_split(req_line, " ");
    if (len(parts) >= 2) {
        var method = str_split_get(parts, 0);
        var target = str_split_get(parts, 1);
        if (__ak_str_byte_len(method) == 0 || __ak_str_byte_len(target) == 0 || _http_has_ctl(target)) {
            smap_free(m);
            return 0;
        }
        smap_set_str(m, "method", method);
        smap_set_str(m, "target", target);
        var qidx = str_find(target, "?");
        if (qidx >= 0) {
            smap_set_str(m, "path", str_slice_bytes(target, 0, qidx));
            smap_set_str(m, "query", str_slice_bytes(target, qidx + 1, __ak_str_byte_len(target)));
        } else {
            smap_set_str(m, "path", target);
            smap_set_str(m, "query", "");
        }
    } else {
        smap_set_str(m, "method", "");
        smap_set_str(m, "target", "");
        smap_set_str(m, "path", "");
        smap_set_str(m, "query", "");
    }
    smap_set_str(m, "body", body);
    return m;
}

func http_response(status: int, status_text: str, content_type: str, body: str): str {
    var code = status;
    if (code < 100 || code > 599) { code = 500; }
    var safe_text = _http_sanitize_header_val(status_text);
    if (__ak_str_byte_len(safe_text) == 0) { safe_text = "OK"; }
    var safe_ctype = _http_sanitize_header_val(content_type);
    if (__ak_str_byte_len(safe_ctype) == 0) { safe_ctype = "application/octet-stream"; }
    var sb = sb_new();
    sb_append(sb, "HTTP/1.1 ");
    sb_append(sb, __ak_i_to_str(code));
    sb_append(sb, " ");
    sb_append(sb, safe_text);
    sb_append(sb, "\r\nContent-Type: ");
    sb_append(sb, safe_ctype);
    sb_append(sb, "\r\nContent-Length: ");
    sb_append(sb, __ak_i_to_str(__ak_str_byte_len(body)));
    sb_append(sb, "\r\nConnection: close\r\n\r\n");
    sb_append(sb, body);
    return sb_finish(sb);
}

/// Wait for a single ready event on `epfd` up to `timeout_ms` (-1 blocks indefinitely, 0 polls).
/// If `out_data_ptr != 0`, stores the 64-bit event `data`; if `out_events_ptr != 0`, stores `events`.
/// Returns 1 if an event fired, 0 on timeout, or <0 (-errno) on error.
func net_epoll_wait_one(epfd: int, timeout_ms: int, out_data_ptr: int, out_events_ptr: int): int {
    if (epfd < 0) { return -9; }
    var ev = __ak_alloc(16);
    var n = __ak_syscall6(232, epfd, ev, 1, timeout_ms, 0, 0);
    if (n > 0) {
        if (out_events_ptr != 0) {
            __ak_mem_write64(out_events_ptr, 0, _net_read_u32(ev, 0));
        }
        if (out_data_ptr != 0) {
            __ak_mem_write64(out_data_ptr, 0, _net_read_u64_unaligned(ev, 4));
        }
    }
    __ak_free(ev);
    return n;
}

/// Wait for up to `max_events` (clamped 1..64) into `out_data_vec` and `out_events_vec` (vec_new()).
/// Returns number of ready events (>= 0) or <0 (-errno).
func net_epoll_wait_batch(epfd: int, timeout_ms: int, max_events: int, out_data_vec: int, out_events_vec: int): int {
    if (epfd < 0) { return -9; }
    var cap = max_events;
    if (cap < 1) { cap = 1; }
    if (cap > 64) { cap = 64; }
    var evs = __ak_alloc(cap * 12);
    var n = __ak_syscall6(232, epfd, evs, cap, timeout_ms, 0, 0);
    if (n > 0) {
        var i = 0;
        while (i < n) {
            var base = i * 12;
            if (out_events_vec != 0) {
                vec_push(out_events_vec, _net_read_u32(evs, base));
            }
            if (out_data_vec != 0) {
                vec_push(out_data_vec, _net_read_u64_unaligned(evs, base + 4));
            }
            i += 1;
        }
    }
    __ak_free(evs);
    return n;
}

