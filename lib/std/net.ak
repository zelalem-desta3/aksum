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
    var buf = __ak_alloc(max_bytes + 1);
    var r = __ak_syscall6(45, fd, buf, max_bytes, 0, 0, 0);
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
    var parts = str_split(req_line, " ");
    if (len(parts) >= 2) {
        smap_set_str(m, "method", str_split_get(parts, 0));
        var target = str_split_get(parts, 1);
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
    var sb = sb_new();
    sb_append(sb, "HTTP/1.1 ");
    sb_append(sb, __ak_i_to_str(status));
    sb_append(sb, " ");
    sb_append(sb, status_text);
    sb_append(sb, "\r\nContent-Type: ");
    sb_append(sb, content_type);
    sb_append(sb, "\r\nContent-Length: ");
    sb_append(sb, __ak_i_to_str(__ak_str_byte_len(body)));
    sb_append(sb, "\r\nConnection: close\r\n\r\n");
    sb_append(sb, body);
    return sb_finish(sb);
}
