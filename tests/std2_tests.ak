import "std/core";
import "std/str";
import "std/collections";
import "std/io";
import "std/fs";
import "std/time";
import "std/sync";
import "std/arena";
import "std/bytes";
import "std/rand";
import "std/log";
import "std/compress";
import "std/process";
import "std/cli";
import "std/http";
import "std/db";
import "std/gui";
import "std/net";
import "std/json";
import "std/test";

func chan_producer(arg: int): int {
    var ch = __ak_mem_read64(arg, 0);
    var wg = __ak_mem_read64(arg, 8);
    var i = 1;
    while (i <= 10) {
        chan_send(ch, i * 10);
        i += 1;
    }
    wg_done(wg);
    return 0;
}

func rw_reader_worker(arg: int): int {
    var rw = __ak_mem_read64(arg, 0);
    var val_ptr = __ak_mem_read64(arg, 8);
    var sum_atom = __ak_mem_read64(arg, 16);
    var i = 0;
    while (i < 50) {
        rwlock_rlock(rw);
        var v = __ak_mem_read64(val_ptr, 0);
        atomic_add(sum_atom, v);
        rwlock_runlock(rw);
        i += 1;
    }
    return 0;
}

func pool_square_job(x: i64): i64 {
    return x * x;
}

func pool_add_job(arg_box: i64): i64 {
    var sum_atom = __ak_mem_read64(arg_box, 0);
    var add_val = __ak_mem_read64(arg_box, 8);
    atomic_add(sum_atom, add_val);
    return 0;
}

func http_ping_handler(ctx: i64): i64 {
    var m = http_ctx_method(ctx);
    var q = http_ctx_query(ctx);
    http_ctx_json(ctx, 200, "{\"pong\":true,\"method\":\"" + m + "\",\"query\":\"" + q + "\"}");
    return ctx;
}

func http_echo_handler(ctx: i64): i64 {
    var b = http_ctx_body(ctx);
    http_ctx_json(ctx, 201, "{\"echo\":" + json_stringify(json_str(b)) + "}");
    return ctx;
}

func http_mw_guard(ctx: i64): i64 {
    if (http_ctx_path(ctx) == "/blocked") {
        http_ctx_error(ctx, 400, "blocked by middleware");
    }
    return ctx;
}

func http_server_bg(router: int): int {
    return http_serve(router, "127.0.0.1", 19432, 1);
}

func main(): int {
    test_suite_begin("AKSUM 2.0 Standard Library (Expanded & New Modules)");

    /* 1. std/arena (arena + fixed block pool) */
    var ar = arena_new(128);
    var p1 = arena_alloc_aligned(ar, 24, 16);
    test_check("arena_aligned_16", (p1 % 16) == 0);
    var s_dup = arena_strdup(ar, "ሰላም AKSUM 2.0");
    test_eq_s("arena_strdup", s_dup, "ሰላም AKSUM 2.0");
    var big = arena_alloc(ar, 512);
    test_check("arena_slab_growth", big != 0 && arena_used(ar) >= 512);
    arena_reset(ar);
    test_eq_i("arena_reset_used", arena_used(ar), 0);
    arena_free(ar);

    var bp = pool_alloc_new(32, 4);
    var b1 = pool_alloc_get(bp);
    var b2 = pool_alloc_get(bp);
    var b3 = pool_alloc_get(bp);
    var b4 = pool_alloc_get(bp);
    var b5 = pool_alloc_get(bp);
    test_check("pool_alloc_exhaust", b1 != 0 && b2 != 0 && b3 != 0 && b4 != 0 && b5 == 0);
    pool_alloc_put(bp, b2);
    var b6 = pool_alloc_get(bp);
    test_eq_i("pool_alloc_reuse", b6, b2);
    pool_alloc_free(bp);

    /* 2. std/bytes */
    var bb = bytes_new(8);
    bytes_push_u8(bb, 0xAB);
    bytes_push_u16_le(bb, 0x1234);
    bytes_push_u32_be(bb, 0xDEADBEEF);
    bytes_push_str(bb, "Hi");
    test_eq_i("bytes_len", bytes_len(bb), 9);
    test_eq_i("bytes_u8", bytes_get_u8(bb, 0), 0xAB);
    test_eq_i("bytes_u16_le", bytes_read_u16_le(bb, 1), 0x1234);
    test_eq_i("bytes_u32_be", bytes_read_u32_be(bb, 3), 0xDEADBEEF);
    test_eq_s("bytes_hex", bytes_to_hex(bb), "ab3412deadbeef4869");
    bytes_free(bb);

    var bs = bytes_from_str("አክሱም");
    test_eq_s("bytes_roundtrip_str", bytes_to_str(bs), "አክሱም");
    bytes_free(bs);

    /* 3. std/rand */
    var rng1 = rand_new(42);
    var rng2 = rand_new(42);
    var r1 = rand_next(rng1);
    var r2 = rand_next(rng2);
    test_eq_i("rand_deterministic", r1, r2);
    var rv = rand_range(rng1, 10, 20);
    test_check("rand_range", rv >= 10 && rv <= 20);
    var rf = rand_f64(rng1);
    test_check("rand_f64", rf >= 0.0 && rf < 1.0);
    test_eq_i("rand_hex_len", str_byte_len(rand_hex(rng1, 16)), 32);
    rand_free(rng1);
    rand_free(rng2);
    var r_os = rand_new_os();
    test_check("rand_os_nonneg", rand_next(r_os) >= 0);
    rand_free(r_os);

    /* 4. std/log */
    var lg = logger_new(LOG_LEVEL_WARN, true);
    test_eq_i("logger_level", logger_get_level(lg), LOG_LEVEL_WARN);
    logger_set_level(lg, LOG_LEVEL_ERROR);
    test_eq_i("logger_set_level", logger_get_level(lg), LOG_LEVEL_ERROR);
    logger_emit(lg, LOG_LEVEL_DEBUG, "test", "filtered-out");
    logger_free(lg);

    /* 5. std/compress */
    var src_txt = "AAAAAAAAAAAAABBBBBBBBBBBB hello world hello world hello world ~ 123456 \n";
    var cmp = lz_compress_str(src_txt);
    var dec = lz_decompress_str(cmp);
    test_eq_s("compress_roundtrip_ascii", dec, src_txt);
    test_check("compress_shorter", str_byte_len(cmp) < str_byte_len(src_txt));
    var geez_txt = "ሰላም ዓለም ሰላም ዓለም AKSUM 2.0!";
    test_eq_s("compress_roundtrip_utf8", lz_decompress_str(lz_compress_str(geez_txt)), geez_txt);
    test_eq_i("adler32_wikipedia", adler32_str("Wikipedia"), 0x11E60398);
    test_eq_i("crc32_123456789", crc32_str("123456789"), 0xCBF43926);

    /* 6. std/sync (RwLock, WaitGroup, Channel, ThreadPool) */
    var rw = rwlock_new();
    var shared_val = __ak_alloc(8);
    __ak_mem_write64(shared_val, 0, 7);
    var rsum = atomic_new(0);
    var rw_arg = __ak_alloc(24);
    __ak_mem_write64(rw_arg, 0, rw);
    __ak_mem_write64(rw_arg, 8, shared_val);
    __ak_mem_write64(rw_arg, 16, rsum);
    var rth1 = thread_spawn(rw_reader_worker, rw_arg);
    var rth2 = thread_spawn(rw_reader_worker, rw_arg);
    rwlock_wlock(rw);
    rwlock_wunlock(rw);
    thread_join(rth1);
    thread_join(rth2);
    test_eq_i("rwlock_readers_sum", atomic_get(rsum), 700);
    atomic_free(rsum);
    __ak_free(rw_arg);
    __ak_free(shared_val);
    rwlock_free(rw);

    var ch = chan_new(4);
    var wg = wg_new();
    wg_add(wg, 1);
    var carg = __ak_alloc(16);
    __ak_mem_write64(carg, 0, ch);
    __ak_mem_write64(carg, 8, wg);
    var pth = thread_spawn(chan_producer, carg);
    var csum = 0;
    var ci = 0;
    while (ci < 10) {
        csum += chan_recv(ch);
        ci += 1;
    }
    wg_wait(wg);
    thread_join(pth);
    chan_close(ch);
    test_eq_i("chan_wg_sum", csum, 550);
    __ak_free(carg);
    wg_free(wg);
    chan_free(ch);

    var pool = pool_new(3);
    var psum = atomic_new(0);
    var job_args = __ak_alloc(10 * 16);
    var ji = 0;
    while (ji < 10) {
        var slot = job_args + ji * 16;
        __ak_mem_write64(slot, 0, psum);
        __ak_mem_write64(slot, 8, ji + 1);
        pool_submit(pool, pool_add_job, slot);
        ji += 1;
    }
    pool_wait(pool);
    test_eq_i("threadpool_sum", atomic_get(psum), 55);
    pool_shutdown(pool);
    __ak_free(job_args);
    atomic_free(psum);

    /* 7. std/process */
    test_check("proc_pid", proc_pid() > 0 && proc_ppid() > 0);
    test_eq_i("proc_shell_exit0", proc_shell("true"), 0);
    test_eq_i("proc_shell_exit7", proc_shell("exit 7"), 7);
    test_eq_s("proc_shell_capture", str_trim(proc_shell_capture("echo aksum2-ok")), "aksum2-ok");

    /* 8. std/cli */
    var app = cli_app_new("aktool", "2.0.0", "Sample CLI");
    cli_add_flag(app, "verbose", "Verbose logging");
    cli_add_option(app, "out", "a.out", "Output path");
    cli_add_cmd(app, "build", "Build project");
    var argv_list = vec_new();
    svec_push(argv_list, "build");
    svec_push(argv_list, "--verbose");
    svec_push(argv_list, "--out=bin/app");
    svec_push(argv_list, "main.ak");
    cli_parse_args(app, argv_list);
    test_eq_s("cli_subcmd", cli_subcommand(app), "build");
    test_check("cli_flag", cli_has_flag(app, "verbose"));
    test_eq_s("cli_opt", cli_get_opt(app, "out", ""), "bin/app");
    test_eq_i("cli_pos_count", cli_pos_count(app), 1);
    test_eq_s("cli_pos_get", cli_pos_get(app, 0), "main.ak");
    test_check("cli_help", str_contains(cli_help_text(app), "aktool v2.0.0"));
    vec_free(argv_list);
    cli_app_free(app);

    /* 9. std/http (router + middleware + live loopback server) */
    var router = http_router_new();
    http_use(router, http_mw_guard);
    http_route(router, "GET", "/ping", http_ping_handler);
    http_route(router, "POST", "/echo", http_echo_handler);

    var r_ping = http_dispatch_raw(router, "GET /ping?x=1 HTTP/1.1\r\nHost: localhost\r\n\r\n");
    test_check("http_dispatch_get", str_contains(r_ping, "200 OK") && str_contains(r_ping, "\"pong\":true"));
    var r_blk = http_dispatch_raw(router, "GET /blocked HTTP/1.1\r\nHost: localhost\r\n\r\n");
    test_check("http_dispatch_mw_block", str_contains(r_blk, "400 Bad Request"));
    var r_404 = http_dispatch_raw(router, "GET /nope HTTP/1.1\r\nHost: localhost\r\n\r\n");
    test_check("http_dispatch_404", str_contains(r_404, "404 Not Found"));

    var sth = thread_spawn(http_server_bg, router);
    time_sleep_ms(30);
    var cfd = net_tcp_connect("127.0.0.1", 19432);
    test_check("http_live_connect", cfd >= 0);
    if (cfd >= 0) {
        net_send(cfd, "POST /echo HTTP/1.1\r\nHost: localhost\r\nContent-Length: 5\r\n\r\nhello");
        var live_resp = net_recv_all(cfd, 4096);
        net_close(cfd);
        test_check("http_live_echo", str_contains(live_resp, "201 Created") && str_contains(live_resp, "\"echo\":\"hello\""));
    }
    thread_join(sth);
    http_router_free(router);

    /* 10. std/db (KV + relational rows + transaction rollback + persistence + pool) */
    var db_path = "/tmp/aksum_std2_db_test.json";
    fs_remove(db_path);
    var db = db_open(db_path);
    test_check("db_open", db != 0);
    test_check("db_put", db_put(db, "version", "2.0"));
    test_eq_s("db_get", db_get(db, "version", ""), "2.0");
    db_create_table(db, "users");
    var uid1 = db_insert_row(db, "users", "{\"name\":\"Dawit\",\"role\":\"admin\"}");
    var uid2 = db_insert_row(db, "users", "{\"name\":\"Meron\",\"role\":\"dev\"}");
    test_check("db_insert_ids", uid1 == 1 && uid2 == 2 && db_count(db, "users") == 2);

    test_check("db_tx_begin", db_begin(db));
    db_put(db, "version", "rolled-back");
    db_insert_row(db, "users", "{\"name\":\"Ghost\",\"role\":\"tmp\"}");
    test_check("db_tx_rollback", db_rollback(db));
    test_eq_s("db_after_rollback_kv", db_get(db, "version", ""), "2.0");
    test_eq_i("db_after_rollback_count", db_count(db, "users"), 2);

    var devs = db_select_where(db, "users", "role", "dev");
    test_check("db_select_where", str_contains(devs, "Meron") && !str_contains(devs, "Dawit"));
    var del_n = db_delete_where(db, "users", "role", "dev");
    test_eq_i("db_delete_where", del_n, 1);
    db_close(db);

    var pool_db = db_pool_new(db_path);
    var d_acq = db_pool_acquire(pool_db);
    test_eq_i("db_reopen_persisted_count", db_count(d_acq, "users"), 1);
    test_eq_s("db_reopen_persisted_kv", db_get(d_acq, "version", ""), "2.0");
    db_pool_release(pool_db);
    db_pool_free(pool_db);
    fs_remove(db_path);

    /* 11. std/gui (TUI framebuffer + widgets + ANSI/ASCII rendering) */
    var cv = gui_canvas_new(24, 6);
    gui_draw_box(cv, 0, 0, 24, 6, "AKSUM");
    gui_draw_text(cv, 2, 2, "Status: OK");
    gui_draw_progress(cv, 2, 3, 12, 50);
    var frame = gui_render_str(cv);
    test_check("gui_render_box_text_prog",
               str_contains(frame, "+- AKSUM -") &&
               str_contains(frame, "| Status: OK") &&
               str_contains(frame, "[#####.....]"));
    gui_canvas_free(cv);

    io_println("All AKSUM 2.0 stdlib suites passed!");
    return 0;
}
