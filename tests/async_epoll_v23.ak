/// AKSUM 2.3 Async Reactor (Linux epoll + timerfd), Non-Blocking Networking,
/// Concurrent Echo, Partial Reads/Writes, Cancellation, Backpressure, IPv6 UDP,
/// and Non-Blocking TLS 1.2+ (including expired X.509 certificate rejection).

import "std/core";
import "std/io";
import "std/str";
import "std/fs";
import "std/net";
import "std/sync";
import "std/async";
import "std/process";
import "std/test";

/// Server state (48 bytes):
/// [0]=listen_fd, [8]=accepted_cnt, [16]=bytes_echoed, [24]=hup_cnt, [32]=target_clients, [40]=reactor
func on_client_event(w: int): i64 {
    var fd = async_watch_fd_num(w);
    var rev = async_watch_revents(w);
    var st = async_watch_ctx(w);
    var r = async_watch_reactor(w);

    // Handle readable data (including partial chunks)
    if ((rev & 1) != 0) {
        var chunk = net_recv(fd, 5);
        if (__ak_str_byte_len(chunk) > 0) {
            net_send(fd, chunk);
            __ak_mem_write64(st, 16, __ak_mem_read64(st, 16) + __ak_str_byte_len(chunk));
        } else {
            // EOF / disconnect
            __ak_mem_write64(st, 24, __ak_mem_read64(st, 24) + 1);
            async_unwatch(w);
            net_close(fd);
            if (__ak_mem_read64(st, 24) >= __ak_mem_read64(st, 32)) {
                async_reactor_stop(r);
            }
            return 0;
        }
    }
    if ((rev & (8 | 16 | 0x2000)) != 0) {
        __ak_mem_write64(st, 24, __ak_mem_read64(st, 24) + 1);
        async_unwatch(w);
        net_close(fd);
        if (__ak_mem_read64(st, 24) >= __ak_mem_read64(st, 32)) {
            async_reactor_stop(r);
        }
    }
    return 0;
}

func on_accept_event(w: int): i64 {
    var lfd = async_watch_fd_num(w);
    var st = async_watch_ctx(w);
    var r = async_watch_reactor(w);
    while (true) {
        var cfd = net_tcp_accept(lfd);
        if (cfd < 0) { break; }
        net_set_nonblock(cfd, true);
        __ak_mem_write64(st, 8, __ak_mem_read64(st, 8) + 1);
        /* EPOLLIN (1) | EPOLLERR (8) | EPOLLHUP (16) | EPOLLRDHUP (0x2000) */
        async_watch_fd(r, cfd, 1 | 8 | 16 | 0x2000, on_client_event, st);
    }
    return 0;
}

func on_timer_hit(w: int): i64 {
    var box = async_watch_ctx(w);
    __ak_mem_write64(box, 0, __ak_mem_read64(box, 0) + 1);
    return 0;
}

/// Cooperative multi-step Future poll: increments ctx[0] until == 3, then stores 4242.
func poll_three_steps(t: int): i64 {
    var ctx = async_task_ctx(t);
    var n = __ak_mem_read64(ctx, 0) + 1;
    __ak_mem_write64(ctx, 0, n);
    if (n >= 3) {
        async_task_set_result(t, 4242);
        return ASYNC_READY();
    }
    return ASYNC_PENDING();
}

func poll_never_done(t: int): i64 {
    return ASYNC_PENDING();
}

func main(): int {
    test_suite_begin("aksum_23_async_epoll_tls");

    // 1. Reactor lifecycle, timerfd, cooperative task, cancellation, timeout, backpressure, zero leaks
    var live_start = __ak_mem_live_bytes();
    var r = async_reactor_new(3);
    test_check("reactor_new", r != 0);

    var tbox = __ak_alloc(8);
    __ak_mem_write64(tbox, 0, 0);
    var w_tmr = async_timer_after(r, 8, 0, on_timer_hit, tbox);
    test_check("timerfd_register", w_tmr != 0);

    var step_cnt = __ak_alloc(8);
    __ak_mem_write64(step_cnt, 0, 0);
    var tok1 = cancel_token_new();
    var task1 = async_spawn_task(r, poll_three_steps, step_cnt, tok1, 500);
    test_check("task1_spawn", task1 != 0);

    var tok_cancel = cancel_token_new();
    var task_c = async_spawn_task(r, poll_never_done, 0, tok_cancel, 500);
    test_check("task_cancel_spawn", task_c != 0);

    // Backpressure: max_pending = 3, currently 1 timer + 2 tasks = 3 active -> 4th must be rejected!
    test_check("reactor_backpressure_reject", async_spawn_task(r, poll_never_done, 0, 0, 500) == 0);

    cancel_token_cancel(tok_cancel);
    var iters = async_reactor_run(r, 40, 20);
    test_check("reactor_ran", iters >= 3);
    test_eq_i("timerfd_fired_once", __ak_mem_read64(tbox, 0), 1);
    test_eq_i("task1_ready", async_task_status(task1), ASYNC_READY());
    test_eq_i("task1_result", async_task_result(task1), 4242);
    test_eq_i("task_c_canceled", async_task_status(task_c), ASYNC_ERR_CANCELED());

    // Deadline timeout check
    var r_to = async_reactor_new(4);
    var task_to = async_spawn_task(r_to, poll_never_done, 0, 0, 15);
    async_reactor_run(r_to, 20, 10);
    test_eq_i("task_timeout", async_task_status(task_to), ASYNC_ERR_TIMEDOUT());

    async_reactor_free(r_to);
    async_reactor_free(r);
    cancel_token_free(tok_cancel);
    cancel_token_free(tok1);
    __ak_free(step_cnt);
    __ak_free(tbox);
    var live_end = __ak_mem_live_bytes();
    test_eq_i("reactor_zero_heap_leaks", live_end, live_start);

    // 2. IPv6 UDP roundtrip + Non-blocking connect refused negative check
    var ufd = net_udp6_bind("::1", 0);
    test_check("udp6_bind", ufd >= 0);
    var uport = net_local_port(ufd);
    test_check("udp6_port", uport > 0);
    test_check("udp6_sendto", net_udp6_sendto(ufd, "::1", uport, "DGRAM_V6_OK") == 11);
    test_eq_s("udp6_recvfrom", net_udp6_recvfrom(ufd, 64), "DGRAM_V6_OK");
    net_close(ufd);

    test_check("nonblock_connect_refused_neg", net_tcp6_connect_nonblock("::1", 1, 100) < 0);

    // 3. Multi-client epoll concurrent TCP echo (forked client swarm + epoll server loop)
    var srv_fd = net_tcp6_listen("::1", 0, 16);
    test_check("epoll_srv_listen", srv_fd >= 0);
    net_set_nonblock(srv_fd, true);
    var srv_port = net_local_port(srv_fd);
    test_check("epoll_srv_port", srv_port > 0);

    var cpid = __ak_syscall6(57, 0, 0, 0, 0, 0, 0); /* fork */
    if (cpid == 0) {
        net_close(srv_fd);
        var c1 = net_tcp6_connect_nonblock("::1", srv_port, 1000);
        var c2 = net_tcp6_connect_nonblock("::1", srv_port, 1000);
        var c3 = net_tcp6_connect_nonblock("::1", srv_port, 1000);
        if (c1 < 0 || c2 < 0 || c3 < 0) { exit_proc(2); }

        // Partial small sends across all 3 active clients
        net_send(c1, "ALPHA_");
        net_send(c2, "BETA_");
        net_send(c3, "GAMMA_");
        net_send(c1, "1111");
        net_send(c2, "2222");
        net_send(c3, "3333");

        net_set_nonblock(c1, false);
        net_set_nonblock(c2, false);
        net_set_nonblock(c3, false);

        var r1 = "";
        var r2 = "";
        var r3 = "";
        while (__ak_str_byte_len(r1) < 10) {
            var p = net_recv(c1, 32);
            if (__ak_str_byte_len(p) == 0) { break; }
            r1 = r1 + p;
        }
        while (__ak_str_byte_len(r2) < 9) {
            var p = net_recv(c2, 32);
            if (__ak_str_byte_len(p) == 0) { break; }
            r2 = r2 + p;
        }
        while (__ak_str_byte_len(r3) < 10) {
            var p = net_recv(c3, 32);
            if (__ak_str_byte_len(p) == 0) { break; }
            r3 = r3 + p;
        }
        net_close(c1);
        net_close(c2);
        net_close(c3);
        if (r1 != "ALPHA_1111" || r2 != "BETA_2222" || r3 != "GAMMA_3333") {
            exit_proc(3);
        }
        exit_proc(0);
    }

    var er = async_reactor_new(32);
    var srv_st = __ak_alloc(48);
    __ak_mem_write64(srv_st, 0, srv_fd);
    __ak_mem_write64(srv_st, 8, 0);
    __ak_mem_write64(srv_st, 16, 0);
    __ak_mem_write64(srv_st, 24, 0);
    __ak_mem_write64(srv_st, 32, 3);
    __ak_mem_write64(srv_st, 40, er);
    async_watch_fd(er, srv_fd, 1, on_accept_event, srv_st);
    async_reactor_run(er, 300, 15);
    test_eq_i("epoll_accepted_3_clients", __ak_mem_read64(srv_st, 8), 3);
    test_eq_i("epoll_echoed_total_bytes", __ak_mem_read64(srv_st, 16), 29);
    test_eq_i("epoll_hup_3_clients", __ak_mem_read64(srv_st, 24), 3);
    async_reactor_free(er);
    __ak_free(srv_st);
    net_close(srv_fd);

    var wbuf = __ak_alloc(8);
    __ak_mem_write64(wbuf, 0, 0);
    __ak_syscall6(61, cpid, wbuf, 0, 0, 0, 0);
    test_eq_i("epoll_client_child_exit", proc_decode_status(__ak_mem_read64(wbuf, 0) & 0xFFFFFFFF), 0);
    __ak_free(wbuf);

    // 4. Non-blocking TLS 1.2+ over epoll + Expired X.509 certificate rejection
    var pid_s = int_to_str(getpid());
    var dir = "/tmp/ak_tls23_" + pid_s;
    fs_mkdir(dir);
    var crt = dir + "/ok.crt";
    var key = dir + "/ok.key";
    var exp_crt = dir + "/exp.crt";
    var exp_key = dir + "/exp.key";
    fs_write_text(dir + "/index.txt", "");
    fs_write_text(dir + "/serial", "01\n");
    fs_write_text(dir + "/ca.cnf",
        "[ca]\ndefault_ca = ca_def\n[ca_def]\ndatabase = " + dir + "/index.txt\nserial = " + dir + "/serial\n" +
        "new_certs_dir = " + dir + "\ndefault_md = sha256\npolicy = pol\nx509_extensions = v3\n" +
        "[pol]\ncommonName = supplied\n[v3]\nsubjectAltName = DNS:localhost,IP:127.0.0.1,IP:::1\n");

    var cmd_ok = "openssl req -x509 -newkey rsa:2048 -nodes -keyout " + key + " -out " + crt +
                 " -days 2 -subj '/CN=localhost' -addext 'subjectAltName=DNS:localhost,IP:127.0.0.1,IP:::1' 2>/dev/null";
    var cmd_exp = "openssl req -new -newkey rsa:2048 -nodes -keyout " + exp_key + " -out " + dir + "/exp.csr -subj '/CN=localhost' 2>/dev/null && " +
                  "openssl ca -batch -selfsign -config " + dir + "/ca.cnf -keyfile " + exp_key + " -in " + dir + "/exp.csr -out " + exp_crt +
                  " -startdate 20200101000000Z -enddate 20200102000000Z -notext 2>/dev/null";
    test_eq_i("gen_valid_cert", proc_shell(cmd_ok), 0);
    test_eq_i("gen_expired_cert", proc_shell(cmd_exp), 0);

    var ok_ctx = net_tls_server_ctx(crt, key);
    var exp_ctx = net_tls_server_ctx(exp_crt, exp_key);
    test_check("tls_contexts_ok", ok_ctx != 0 && exp_ctx != 0);

    var lfd_ok = net_tcp6_listen("::1", 0, 4);
    var lfd_exp = net_tcp6_listen("::1", 0, 4);
    var port_ok = net_local_port(lfd_ok);
    var port_exp = net_local_port(lfd_exp);

    var tpid = __ak_syscall6(57, 0, 0, 0, 0, 0, 0);
    if (tpid == 0) {
        var ac1 = net_tcp_accept(lfd_ok);
        if (ac1 >= 0) {
            var st1 = net_tls_accept_nonblock(ok_ctx, ac1, 2000);
            if (st1 != 0) {
                var req = net_tls_recv_nonblock(st1, 1024, 2000);
                if (str_contains(req, "PING_NB_TLS")) {
                    net_tls_send_nonblock(st1, "PONG_NB_TLS", 2000);
                }
                net_tls_close(st1);
            } else { net_close(ac1); }
        }
        var ac2 = net_tcp_accept(lfd_exp);
        if (ac2 >= 0) {
            var st2 = net_tls_accept_nonblock(exp_ctx, ac2, 2000);
            if (st2 != 0) { net_tls_close(st2); }
            else { net_close(ac2); }
        }
        net_close(lfd_ok);
        net_close(lfd_exp);
        net_tls_ctx_free(ok_ctx);
        net_tls_ctx_free(exp_ctx);
        exit_proc(0);
    }

    net_tls_ctx_free(ok_ctx);
    net_tls_ctx_free(exp_ctx);

    var nfd1 = net_tcp6_connect_nonblock("::1", port_ok, 2000);
    test_check("nb_tls_tcp_ok", nfd1 >= 0);
    var ntls1 = net_tls_connect_nonblock(nfd1, "localhost", crt, true, 2000);
    test_check("nb_tls_hs_ok", ntls1 != 0);
    test_eq_i("nb_tls_verify_ok", net_tls_verify_result(ntls1), 0);
    test_check("nb_tls_send_ok", net_tls_send_nonblock(ntls1, "PING_NB_TLS", 2000) == 11);
    test_eq_s("nb_tls_recv_ok", net_tls_recv_nonblock(ntls1, 64, 2000), "PONG_NB_TLS");
    net_tls_close(ntls1);

    // Negative: expired certificate MUST be rejected even with matching CA & SAN=localhost!
    var nfd2 = net_tcp6_connect_nonblock("::1", port_exp, 2000);
    test_check("nb_tls_exp_tcp_ok", nfd2 >= 0);
    var ntls2 = net_tls_connect_nonblock(nfd2, "localhost", exp_crt, true, 2000);
    test_check("nb_tls_reject_expired_cert", ntls2 == 0);
    net_close(nfd2);

    var tbuf = __ak_alloc(8);
    __ak_mem_write64(tbuf, 0, 0);
    __ak_syscall6(61, tpid, tbuf, 0, 0, 0, 0);
    test_eq_i("nb_tls_child_exit", proc_decode_status(__ak_mem_read64(tbuf, 0) & 0xFFFFFFFF), 0);
    __ak_free(tbuf);

    net_close(lfd_ok);
    net_close(lfd_exp);
    proc_shell("rm -rf " + dir);

    test_pass("async_epoll_tls_v23_verified");
    return 0;
}
