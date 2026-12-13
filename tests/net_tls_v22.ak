/// AKSUM 2.2 Networking & Security Verification Suite
/// Verifies IPv6 sockets, non-blocking poll, pipe cancel-pair, DNS resolution,
/// and OpenSSL 3 TLS 1.2/1.3 client/server handshake with CA + SAN hostname checks.

import "std/core";
import "std/io";
import "std/str";
import "std/fs";
import "std/net";
import "std/process";
import "std/test";

func main(): int {
    test_suite_begin("aksum_22_net_ipv6_poll_dns_tls");

    // 1. IPv6 address parser checks
    var sa_loop = net_make_sockaddr_in6("::1", 443);
    test_check("ipv6_parse_loopback", sa_loop != 0 && __ak_mem_read8(sa_loop, 0) == 10 && __ak_mem_read8(sa_loop, 23) == 1);
    if (sa_loop != 0) { __ak_free(sa_loop); }

    var sa_br = net_make_sockaddr_in6("[fe80::1%eth0]", 8443);
    test_check("ipv6_parse_bracket_scope", sa_br != 0 && __ak_mem_read8(sa_br, 8) == 0xfe && __ak_mem_read8(sa_br, 9) == 0x80 && __ak_mem_read8(sa_br, 23) == 1);
    if (sa_br != 0) { __ak_free(sa_br); }

    test_check("ipv6_parse_reject_double_dc", net_make_sockaddr_in6("2001::db8::1", 80) == 0);
    test_check("ipv6_parse_reject_bad_port", net_make_sockaddr_in6("::1", 70000) == 0);

    // 2. DNS resolution via libc getaddrinfo
    var res_v4 = net_resolve_ip("localhost", false);
    test_eq_s("dns_resolve_localhost_v4", res_v4, "127.0.0.1");

    // 3. IPv6 loopback TCP + nonblocking + cancelable poll
    var sfd6 = net_tcp6_listen("::1", 0, 8);
    test_check("ipv6_tcp_listen", sfd6 >= 0);
    var p6 = net_local_port(sfd6);
    test_check("ipv6_local_port", p6 > 0);

    var cfd6 = net_tcp6_connect("::1", p6);
    test_check("ipv6_tcp_connect", cfd6 >= 0);
    var afd6 = net_tcp_accept(sfd6);
    test_check("ipv6_tcp_accept", afd6 >= 0);

    test_check("nonblock_enable", net_set_nonblock(cfd6, true) == 0);
    var cpair = net_cancel_pair_new();
    test_check("cancel_pair_new", cpair != 0);
    test_eq_i("poll_cancelable_timeout", net_poll_cancelable(cfd6, cpair, 1, 10), 0);
    net_cancel_pair_signal(cpair);
    test_eq_i("poll_cancelable_canceled", net_poll_cancelable(cfd6, cpair, 1, 500), -125);
    net_cancel_pair_reset(cpair);
    test_eq_i("poll_cancelable_after_reset", net_poll_cancelable(cfd6, cpair, 1, 5), 0);

    net_send(afd6, "PING_V6");
    test_check("poll_cancelable_readable", (net_poll_cancelable(cfd6, cpair, 1, 500) & 1) != 0);
    test_eq_s("ipv6_echo_recv", net_recv(cfd6, 64), "PING_V6");

    // 3b. Linux epoll multiplexing over IPv6 loopback socket
    var epfd = net_epoll_create();
    test_check("epoll_create", epfd >= 0);
    test_eq_i("epoll_add", net_epoll_add(epfd, cfd6, 1, 0xCAFE1234), 0);
    var ep_data = __ak_alloc(8);
    var ep_ev = __ak_alloc(8);
    test_eq_i("epoll_wait_timeout", net_epoll_wait_one(epfd, 5, ep_data, ep_ev), 0);
    net_send(afd6, "EPOLL_PING");
    test_eq_i("epoll_wait_ready", net_epoll_wait_one(epfd, 500, ep_data, ep_ev), 1);
    test_eq_i("epoll_ready_data", __ak_mem_read64(ep_data, 0), 0xCAFE1234);
    test_check("epoll_ready_pollin", (__ak_mem_read64(ep_ev, 0) & 1) != 0);
    test_eq_s("epoll_recv", net_recv(cfd6, 64), "EPOLL_PING");
    test_eq_i("epoll_mod_out", net_epoll_mod(epfd, cfd6, 4, 0xBEEF), 0);
    test_eq_i("epoll_wait_out", net_epoll_wait_one(epfd, 100, ep_data, ep_ev), 1);
    test_eq_i("epoll_out_data", __ak_mem_read64(ep_data, 0), 0xBEEF);
    test_eq_i("epoll_del", net_epoll_del(epfd, cfd6), 0);
    __ak_free(ep_data);
    __ak_free(ep_ev);
    net_epoll_close(epfd);

    net_set_nonblock(cfd6, false);

    net_cancel_pair_free(cpair);
    net_close(afd6);
    net_close(cfd6);
    net_close(sfd6);

    // 4. OpenSSL 3 TLS 1.2/1.3 client<->server handshake + SAN & CA rejection tests
    test_check("tls_lib_available", net_tls_available());

    var pid_s = int_to_str(getpid());
    var crt = "/tmp/aksum_tls_" + pid_s + ".crt";
    var key = "/tmp/aksum_tls_" + pid_s + ".key";
    var cmd = "openssl req -x509 -newkey rsa:2048 -nodes -keyout " + key +
              " -out " + crt + " -days 2 -subj '/CN=localhost' " +
              "-addext 'subjectAltName=DNS:localhost,IP:127.0.0.1,IP:::1' 2>/dev/null";
    var gen_rc = proc_shell(cmd);
    test_eq_i("openssl_gen_san_cert", gen_rc, 0);

    var srv_ctx = net_tls_server_ctx(crt, key);
    test_check("tls_server_ctx_new", srv_ctx != 0);

    var tls_lfd = net_tcp6_listen("::1", 0, 8);
    test_check("tls_ipv6_listen", tls_lfd >= 0);
    var tls_port = net_local_port(tls_lfd);
    test_check("tls_local_port", tls_port > 0);

    var cpid = __ak_syscall6(57, 0, 0, 0, 0, 0, 0); /* SYS_fork */
    if (cpid == 0) {
        /* Server child handles 3 sequential handshakes: 1 valid + 2 rejected by client */
        var k = 0;
        while (k < 3) {
            var cli_fd = net_tcp_accept(tls_lfd);
            if (cli_fd < 0) { break; }
            var srv_tls = net_tls_accept(srv_ctx, cli_fd);
            if (srv_tls != 0) {
                if (k == 0) {
                    var req = net_tls_recv(srv_tls, 1024);
                    if (str_contains(req, "GET /tls HTTP/1.1")) {
                        net_tls_send(srv_tls, http_response(200, "OK", "text/plain", "AKSUM_TLS_OK"));
                    }
                }
                net_tls_close(srv_tls);
            } else {
                net_close(cli_fd);
            }
            k += 1;
        }
        net_close(tls_lfd);
        net_tls_ctx_free(srv_ctx);
        exit_proc(0);
    }

    net_tls_ctx_free(srv_ctx);
    test_check("tls_fork_ok", cpid > 0);

    // 4a. Valid TLS handshake over IPv6 [::1] with SAN=DNS:localhost + CA trust + HTTP roundtrip
    var raw_fd1 = net_tcp6_connect("::1", tls_port);
    test_check("tls_conn1_tcp", raw_fd1 >= 0);
    var tls1 = net_tls_connect_fd(raw_fd1, "localhost", crt, true);
    test_check("tls_conn1_handshake", tls1 != 0);
    test_eq_i("tls_conn1_verify_ok", net_tls_verify_result(tls1), 0);
    test_check("tls_conn1_send", net_tls_send(tls1, "GET /tls HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n") > 0);
    var resp1 = net_tls_recv(tls1, 4096);
    test_check("tls_conn1_body", str_contains(resp1, "200 OK") && str_contains(resp1, "AKSUM_TLS_OK"));
    net_tls_close(tls1);

    // 4b. Hostname mismatch must FAIL verification
    var raw_fd2 = net_tcp6_connect("::1", tls_port);
    test_check("tls_conn2_tcp", raw_fd2 >= 0);
    var tls2 = net_tls_connect_fd(raw_fd2, "wrong.example", crt, true);
    test_check("tls_conn2_reject_wrong_host", tls2 == 0);
    net_close(raw_fd2);

    // 4c. Untrusted CA (system CA bundle only) must FAIL verification
    var raw_fd3 = net_tcp6_connect("::1", tls_port);
    test_check("tls_conn3_tcp", raw_fd3 >= 0);
    var tls3 = net_tls_connect_fd(raw_fd3, "localhost", "", true);
    test_check("tls_conn3_reject_untrusted_ca", tls3 == 0);
    net_close(raw_fd3);

    var st_buf = __ak_alloc(8);
    __ak_mem_write64(st_buf, 0, 0);
    __ak_syscall6(61, cpid, st_buf, 0, 0, 0, 0); /* wait4 */
    var wst = __ak_mem_read64(st_buf, 0) & 0xFFFFFFFF;
    __ak_free(st_buf);
    test_eq_i("tls_server_child_exit", proc_decode_status(wst), 0);

    net_close(tls_lfd);
    fs_remove(crt);
    fs_remove(key);

    test_pass("net_ipv6_poll_dns_tls_verified");
    return 0;
}
