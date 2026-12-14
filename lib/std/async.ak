/// AKSUM Standard Library: async
/// Non-blocking Linux epoll reactor event loop, listeners, and buffered async TCP connections.

import "std/str";
import "std/collections";
import "std/net";

/// AsyncLoop layout (32 bytes):
///   [0]  epfd (int)
///   [8]  ev_buf (int)
///   [16] listeners (vec)
///   [24] conns (vec)
///
/// AsyncListener layout (40 bytes):
///   [0]  kind = 1
///   [8]  fd (int)
///   [16] lp (int)
///   [24] port (int)
///   [32] accept_queue (vec of AsyncConn)
///
/// AsyncConn layout (56 bytes):
///   [0]  kind = 2
///   [8]  fd (int)
///   [16] lp (int)
///   [24] rx_buf (ptr)
///   [32] rx_cap (int)
///   [40] rx_len (int)
///   [48] closed (int)

func _async_conn_wrap(lp: int, fd: int): int {
    if (lp == 0 || fd < 0) { return 0; }
    net_set_nonblock(fd, true);
    var c = __ak_alloc(56);
    var init_cap = 4096;
    __ak_mem_write64(c, 0, 2);
    __ak_mem_write64(c, 8, fd);
    __ak_mem_write64(c, 16, lp);
    __ak_mem_write64(c, 24, __ak_alloc(init_cap));
    __ak_mem_write64(c, 32, init_cap);
    __ak_mem_write64(c, 40, 0);
    __ak_mem_write64(c, 48, 0);

    var epfd = __ak_mem_read64(lp, 0);
    net_epoll_add(epfd, fd, 1, c);
    vec_push(__ak_mem_read64(lp, 24), c);
    return c;
}

func _async_conn_drain_fd(c: int): int {
    if (c == 0) { return 0; }
    var fd = __ak_mem_read64(c, 8);
    if (fd < 0 || __ak_mem_read64(c, 48) != 0) { return 0; }
    var tmp = __ak_alloc(4096);
    var total_read = 0;
    var iter = 0;
    while (iter < 64) {
        var r = __ak_syscall6(45, fd, tmp, 4096, 0, 0, 0);
        if (r > 0) {
            var buf = __ak_mem_read64(c, 24);
            var cap = __ak_mem_read64(c, 32);
            var cur_len = __ak_mem_read64(c, 40);
            if (cur_len + r + 1 > cap) {
                var new_cap = cap * 2;
                while (new_cap < cur_len + r + 1) { new_cap = new_cap * 2; }
                var nbuf = __ak_alloc(new_cap);
                var ci = 0;
                while (ci < cur_len) {
                    __ak_mem_write8(nbuf, ci, __ak_mem_read8(buf, ci));
                    ci += 1;
                }
                __ak_free(buf);
                buf = nbuf;
                __ak_mem_write64(c, 24, buf);
                __ak_mem_write64(c, 32, new_cap);
            }
            var wi = 0;
            while (wi < r) {
                __ak_mem_write8(buf, cur_len + wi, __ak_mem_read8(tmp, wi));
                wi += 1;
            }
            __ak_mem_write64(c, 40, cur_len + r);
            total_read += r;
            if (r < 4096) { break; }
        } else if (r == 0) {
            __ak_mem_write64(c, 48, 1);
            var lp = __ak_mem_read64(c, 16);
            if (lp != 0) {
                net_epoll_del(__ak_mem_read64(lp, 0), fd);
            }
            break;
        } else {
            /* EAGAIN (-11) or EINTR (-4) */
            if (r == -4) {
                iter += 1;
                continue;
            }
            break;
        }
        iter += 1;
    }
    __ak_free(tmp);
    return total_read;
}

func _async_listener_drain_accepts(lst: int): void {
    if (lst == 0) { return; }
    var fd = __ak_mem_read64(lst, 8);
    var lp = __ak_mem_read64(lst, 16);
    var q = __ak_mem_read64(lst, 32);
    var iter = 0;
    while (iter < 64) {
        var cfd = net_tcp_accept(fd);
        if (cfd < 0) { break; }
        var conn = _async_conn_wrap(lp, cfd);
        if (conn != 0) {
            vec_push(q, conn);
        }
        iter += 1;
    }
}

/// Create a new epoll-backed async event loop. Returns opaque handle or 0 on error.
func async_loop_new(): int {
    var epfd = net_epoll_create();
    if (epfd < 0) { return 0; }
    var lp = __ak_alloc(32);
    __ak_mem_write64(lp, 0, epfd);
    __ak_mem_write64(lp, 8, net_epoll_events_alloc(64));
    __ak_mem_write64(lp, 16, vec_new());
    __ak_mem_write64(lp, 24, vec_new());
    return lp;
}

/// Listen on `host:port` (pass port 0 for ephemeral port) and register with `lp`.
func async_listen(lp: int, host: str, port: int, backlog: int): int {
    if (lp == 0) { return 0; }
    var fd = -1;
    if (str_contains(host, ":")) {
        fd = net_tcp6_listen(host, port, backlog);
    } else {
        var ip = host;
        if (host == "localhost") { ip = "127.0.0.1"; }
        fd = net_tcp_listen(ip, port, backlog);
    }
    if (fd < 0) { return 0; }
    net_set_nonblock(fd, true);
    var bound_port = net_local_port(fd);

    var lst = __ak_alloc(40);
    __ak_mem_write64(lst, 0, 1);
    __ak_mem_write64(lst, 8, fd);
    __ak_mem_write64(lst, 16, lp);
    __ak_mem_write64(lst, 24, bound_port);
    __ak_mem_write64(lst, 32, vec_new());

    var epfd = __ak_mem_read64(lp, 0);
    net_epoll_add(epfd, fd, 1, lst);
    vec_push(__ak_mem_read64(lp, 16), lst);
    return lst;
}

func async_listener_port(lst: int): int {
    if (lst == 0) { return -1; }
    return __ak_mem_read64(lst, 24);
}

/// Accept a pending connection on `lst`, or 0 if none ready.
func async_accept(lst: int): int {
    if (lst == 0) { return 0; }
    var q = __ak_mem_read64(lst, 32);
    if (vec_len(q) == 0) {
        _async_listener_drain_accepts(lst);
    }
    if (vec_len(q) == 0) { return 0; }
    var first = vec_get(q, 0);
    var n = vec_len(q);
    var i = 1;
    while (i < n) {
        vec_set(q, i - 1, vec_get(q, i));
        i += 1;
    }
    vec_pop(q);
    return first;
}

/// Connect to `host:port` and register the non-blocking socket with `lp`.
func async_connect(lp: int, host: str, port: int): int {
    if (lp == 0) { return 0; }
    var fd = -1;
    if (str_contains(host, ":")) {
        fd = net_tcp6_connect(host, port);
    } else {
        var ip = host;
        if (host == "localhost") { ip = "127.0.0.1"; }
        fd = net_tcp_connect(ip, port);
    }
    if (fd < 0) { return 0; }
    return _async_conn_wrap(lp, fd);
}

/// Poll epoll loop up to `timeout_ms` ms, draining ready accepts and incoming socket bytes.
/// Returns number of epoll events processed (>= 0) or <0 on error.
func async_loop_poll(lp: int, timeout_ms: int): int {
    if (lp == 0) { return -1; }
    var epfd = __ak_mem_read64(lp, 0);
    var ev_buf = __ak_mem_read64(lp, 8);
    var n = net_epoll_wait(epfd, ev_buf, 64, timeout_ms);
    if (n <= 0) { return n; }
    var i = 0;
    while (i < n) {
        var obj = net_epoll_event_tag(ev_buf, i);
        if (obj != 0) {
            var kind = __ak_mem_read64(obj, 0);
            if (kind == 1) {
                _async_listener_drain_accepts(obj);
            } else if (kind == 2) {
                _async_conn_drain_fd(obj);
            }
        }
        i += 1;
    }
    return n;
}

/// Write UTF-8 string bytes to `conn`, waiting briefly for EPOLLOUT if non-blocking socket buffer is full.
func async_conn_write(conn: int, data: str): int {
    if (conn == 0) { return -1; }
    var fd = __ak_mem_read64(conn, 8);
    if (fd < 0) { return -1; }
    var n = __ak_str_byte_len(data);
    if (n <= 0) { return 0; }
    var p = __ak_str_ptr(data);
    var sent = 0;
    var tries = 0;
    while (sent < n && tries < 64) {
        var w = __ak_syscall6(44, fd, p + sent, n - sent, 0, 0, 0);
        if (w > 0) {
            sent += w;
        } else if (w == -11 || w == -4) {
            net_poll_event(fd, 4, 25);
            tries += 1;
        } else {
            if (sent == 0) { return w; }
            break;
        }
    }
    return sent;
}

/// Return number of buffered bytes currently ready to read from `conn`.
func async_conn_available(conn: int): int {
    if (conn == 0) { return 0; }
    var cur = __ak_mem_read64(conn, 40);
    if (cur == 0 && __ak_mem_read64(conn, 48) == 0) {
        _async_conn_drain_fd(conn);
        cur = __ak_mem_read64(conn, 40);
    }
    return cur;
}

/// Read up to `max_bytes` buffered bytes without blocking; returns "" if none available.
func async_conn_try_read(conn: int, max_bytes: int): str {
    if (conn == 0 || max_bytes <= 0) { return ""; }
    if (__ak_mem_read64(conn, 40) == 0 && __ak_mem_read64(conn, 48) == 0) {
        _async_conn_drain_fd(conn);
    }
    var cur_len = __ak_mem_read64(conn, 40);
    if (cur_len <= 0) { return ""; }
    var take = cur_len;
    if (max_bytes < take) { take = max_bytes; }

    var buf = __ak_mem_read64(conn, 24);
    var out = __ak_alloc(take + 1);
    var i = 0;
    while (i < take) {
        __ak_mem_write8(out, i, __ak_mem_read8(buf, i));
        i += 1;
    }
    __ak_mem_write8(out, take, 0);

    var rem = cur_len - take;
    var si = 0;
    while (si < rem) {
        __ak_mem_write8(buf, si, __ak_mem_read8(buf, take + si));
        si += 1;
    }
    __ak_mem_write64(conn, 40, rem);
    return __ak_ptr_to_str(out);
}

func async_conn_close(conn: int): void {
    if (conn == 0) { return; }
    var fd = __ak_mem_read64(conn, 8);
    if (fd >= 0) {
        var lp = __ak_mem_read64(conn, 16);
        if (lp != 0) { net_epoll_del(__ak_mem_read64(lp, 0), fd); }
        net_close(fd);
        __ak_mem_write64(conn, 8, -1);
    }
    __ak_mem_write64(conn, 48, 1);
}

func async_listener_close(lst: int): void {
    if (lst == 0) { return; }
    var fd = __ak_mem_read64(lst, 8);
    if (fd >= 0) {
        var lp = __ak_mem_read64(lst, 16);
        if (lp != 0) { net_epoll_del(__ak_mem_read64(lp, 0), fd); }
        net_close(fd);
        __ak_mem_write64(lst, 8, -1);
    }
}

func async_loop_free(lp: int): void {
    if (lp == 0) { return; }
    var epfd = __ak_mem_read64(lp, 0);
    var lsts = __ak_mem_read64(lp, 16);
    var ln = vec_len(lsts);
    var li = 0;
    while (li < ln) {
        var lst = vec_get(lsts, li);
        if (lst != 0) {
            var lfd = __ak_mem_read64(lst, 8);
            if (lfd >= 0) { net_close(lfd); }
            var q = __ak_mem_read64(lst, 32);
            if (q != 0) { vec_free(q); }
            __ak_free(lst);
        }
        li += 1;
    }
    vec_free(lsts);

    var conns = __ak_mem_read64(lp, 24);
    var cn = vec_len(conns);
    var ci = 0;
    while (ci < cn) {
        var c = vec_get(conns, ci);
        if (c != 0) {
            var cfd = __ak_mem_read64(c, 8);
            if (cfd >= 0) { net_close(cfd); }
            var rx = __ak_mem_read64(c, 24);
            if (rx != 0) { __ak_free(rx); }
            __ak_free(c);
        }
        ci += 1;
    }
    vec_free(conns);

    net_epoll_events_free(__ak_mem_read64(lp, 8));
    net_epoll_close(epfd);
    __ak_free(lp);
}
