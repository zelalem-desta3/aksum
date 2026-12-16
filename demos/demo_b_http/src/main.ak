import "std/core";
import "std/io";
import "std/net";
import "std/str";
import "std/time";
import "./lib.ak";

func run_loopback_demo(): int {
    var base_port = 18600 + ((time_monotonic_us() / 10) % 500);
    var sfd = -1;
    var port = base_port;
    var attempt = 0;
    while (attempt < 10) {
        sfd = net_tcp_listen("127.0.0.1", port, 8);
        if (sfd >= 0) { break; }
        port += 1;
        attempt += 1;
    }
    if (sfd < 0) {
        io_eprintln("error: failed to bind loopback port");
        return 1;
    }

    var cli = net_tcp_connect("127.0.0.1", port);
    if (cli < 0) {
        net_close(sfd);
        io_eprintln("error: loopback connect failed");
        return 1;
    }
    var srv = net_tcp_accept(sfd);
    if (srv < 0) {
        net_close(cli);
        net_close(sfd);
        io_eprintln("error: loopback accept failed");
        return 1;
    }

    net_send(cli, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    var raw = net_recv(srv, 4096);
    var resp = http_dispatch_raw(raw);
    net_send(srv, resp);
    var reply = net_recv(cli, 4096);

    net_close(srv);
    net_close(cli);
    net_close(sfd);

    if (!str_contains(reply, "\"status\":\"ok\"") || !str_contains(reply, "\"version\":\"3.0.1\"")) {
        io_eprintln("error: unexpected HTTP reply");
        return 1;
    }
    io_println("demo_b_http loopback OK port=" + int_to_str(port));
    io_println(reply);
    return 0;
}

func main(): int {
    var n = argc();
    if (n >= 3 && argv(1) == "--serve") {
        var port = str_parse_int(argv(2));
        var max_reqs = 1;
        if (n >= 5 && argv(3) == "--max-requests") {
            max_reqs = str_parse_int(argv(4));
        }
        var sfd = net_tcp_listen("127.0.0.1", port, 16);
        if (sfd < 0) { return 1; }
        io_println("LISTENING 127.0.0.1:" + int_to_str(port));
        var handled = 0;
        while (handled < max_reqs) {
            var cfd = net_tcp_accept(sfd);
            if (cfd < 0) { break; }
            handled += 1;
            var raw = net_recv(cfd, 8192);
            net_send(cfd, http_dispatch_raw(raw));
            net_close(cfd);
        }
        net_close(sfd);
        return 0;
    }
    return run_loopback_demo();
}
