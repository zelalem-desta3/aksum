import "std/core";
import "std/io";
import "std/net";
import "std/time";
import "std/str";

func main(): int {
    var n = argc();
    if (n < 4) {
        io_println("Usage: netdiag <probe <ip> <port> | http <ip> <port> [path]>");
        return 0;
    }
    var cmd = argv(1);
    var ip = argv(2);
    var port = str_parse_int(argv(3));

    if (cmd == "probe") {
        var t0 = time_monotonic_us();
        var fd = net_tcp_connect(ip, port);
        var dt = time_monotonic_us() - t0;
        if (fd < 0) {
            io_println("CLOSED " + ip + ":" + int_to_str(port) + " err=" + int_to_str(fd));
            return 1;
        }
        net_close(fd);
        io_println("OPEN " + ip + ":" + int_to_str(port) + " rtt_us=" + int_to_str(dt));
        return 0;
    }

    if (cmd == "http") {
        var path = "/";
        if (n >= 5) { path = argv(4); }
        var t0 = time_monotonic_us();
        var fd = net_tcp_connect(ip, port);
        if (fd < 0) {
            io_eprintln("error: connect failed err=" + int_to_str(fd));
            return 1;
        }
        var req = "GET " + path + " HTTP/1.1\r\nHost: " + ip + "\r\nConnection: close\r\n\r\n";
        net_send(fd, req);
        var ready = net_poll_read(fd, 2000);
        if (ready <= 0) {
            net_close(fd);
            io_eprintln("error: timeout waiting for HTTP response");
            return 1;
        }
        var resp = net_recv_all(fd, 16384);
        var dt = time_monotonic_us() - t0;
        net_close(fd);
        var hdr_end = str_find(resp, "\r\n\r\n");
        var status_line = resp;
        var nl = str_find(resp, "\r\n");
        if (nl > 0) { status_line = str_slice_bytes(resp, 0, nl); }
        var body = "";
        if (hdr_end >= 0) {
            body = str_slice_bytes(resp, hdr_end + 4, str_byte_len(resp));
        }
        io_println("STATUS " + status_line + " rtt_us=" + int_to_str(dt));
        io_println(body);
        return 0;
    }

    io_eprintln("error: unknown command '" + cmd + "'");
    return 1;
}
