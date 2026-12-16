import "std/core";
import "std/io";
import "std/net";
import "std/str";
import "std/time";
import "./lib.ak";

func run_udp_loopback(port: int): bool {
    var srv_udp = __ak_syscall6(41, 2, 2, 0, 0, 0, 0);
    var cli_udp = __ak_syscall6(41, 2, 2, 0, 0, 0, 0);
    if (srv_udp < 0 || cli_udp < 0) {
        if (srv_udp >= 0) { net_close(srv_udp); }
        if (cli_udp >= 0) { net_close(cli_udp); }
        return false;
    }
    var sa = net_make_sockaddr_in("127.0.0.1", port);
    if (sa == 0) {
        net_close(srv_udp);
        net_close(cli_udp);
        return false;
    }
    var br = __ak_syscall6(49, srv_udp, sa, 16, 0, 0, 0);
    var cr = __ak_syscall6(42, cli_udp, sa, 16, 0, 0, 0);
    __ak_free(sa);
    if (br != 0 || cr != 0) {
        net_close(srv_udp);
        net_close(cli_udp);
        return false;
    }
    var msg = frame_encode("UDP", "dgram-3.0.1");
    net_send(cli_udp, msg);
    var ready = net_poll_read(srv_udp, 500);
    var payload = "";
    if (ready > 0) {
        var got = net_recv(srv_udp, 256);
        payload = frame_extract_payload(got);
    }
    net_close(srv_udp);
    net_close(cli_udp);
    return payload == "dgram-3.0.1";
}

func main(): int {
    var base_port = 19100 + ((time_monotonic_us() / 10) % 500);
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
        io_eprintln("error: failed to listen");
        return 1;
    }

    var cli = net_tcp_connect("127.0.0.1", port);
    if (cli < 0) {
        net_close(sfd);
        return 1;
    }
    var srv = net_tcp_accept(sfd);
    if (srv < 0) {
        net_close(cli);
        net_close(sfd);
        return 1;
    }

    var ep = net_epoll_create();
    if (ep < 0) {
        net_close(srv);
        net_close(cli);
        net_close(sfd);
        return 1;
    }
    net_epoll_add(ep, srv, 1, 101);
    var frame = frame_encode("PING", "aksum-3.0.1-epoll");
    net_send(cli, frame);

    var evs = net_epoll_events_alloc(4);
    var ready = net_epoll_wait(ep, evs, 4, 1000);
    var tag_hit = 0;
    if (ready > 0) {
        tag_hit = net_epoll_event_tag(evs, 0);
    }
    net_epoll_events_free(evs);

    var got = net_recv(srv, 1024);
    var decoded = frame_extract_payload(got);
    var reply = frame_encode("PONG", decoded);
    net_send(srv, reply);
    var cli_got = net_recv(cli, 1024);
    var cli_payload = frame_extract_payload(cli_got);

    net_epoll_close(ep);
    net_close(srv);
    net_close(cli);
    net_close(sfd);

    var udp_ok = run_udp_loopback(port + 17);
    if (ready <= 0 || tag_hit != 101 || cli_payload != "aksum-3.0.1-epoll" || !udp_ok) {
        io_eprintln("error: epoll TCP/UDP framing check failed");
        return 1;
    }
    io_println("demo_c_net epoll+TCP+UDP OK port=" + int_to_str(port) + " tag=" + int_to_str(tag_hit) + " payload=" + cli_payload);
    return 0;
}
