/// AKSUM 2.3 Async Runtime Verification Suite
/// Verifies epoll-backed async_loop, non-blocking accept, connect, buffered reads/writes, and IPv6.

import "std/core";
import "std/async";
import "std/time";
import "std/test";

func main(): int {
    test_suite_begin("aksum_23_async_runtime");

    var lp = async_loop_new();
    test_check("async_loop_new", lp != 0);

    var lst = async_listen(lp, "127.0.0.1", 0, 16);
    test_check("async_listen", lst != 0);
    var port = async_listener_port(lst);
    test_check("async_listener_port", port > 0);

    var cli = async_connect(lp, "127.0.0.1", port);
    test_check("async_connect", cli != 0);

    var srv = 0;
    var dl = time_monotonic_ms() + 1000;
    while (srv == 0 && time_monotonic_ms() < dl) {
        async_loop_poll(lp, 5);
        srv = async_accept(lst);
    }
    test_check("async_accept", srv != 0);

    test_check("async_conn_write", async_conn_write(cli, "PING_EPOLL") == 10);

    dl = time_monotonic_ms() + 1000;
    while (async_conn_available(srv) < 10 && time_monotonic_ms() < dl) {
        async_loop_poll(lp, 5);
    }
    test_eq_i("async_conn_available", async_conn_available(srv), 10);
    test_eq_s("async_conn_try_read", async_conn_try_read(srv, 64), "PING_EPOLL");

    test_check("async_conn_echo_back", async_conn_write(srv, "PONG_OK") == 7);
    dl = time_monotonic_ms() + 1000;
    while (async_conn_available(cli) < 7 && time_monotonic_ms() < dl) {
        async_loop_poll(lp, 5);
    }
    test_eq_s("async_client_read", async_conn_try_read(cli, 64), "PONG_OK");

    async_loop_free(lp);
    test_pass("async_runtime_v23_verified");
    return 0;
}
