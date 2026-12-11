import "std/core";
import "std/io";
import "std/str";
import "std/json";
import "std/http";
import "std/db";
import "std/net";
import "std/sync";
import "std/time";
import "std/cli";
import "std/fs";

func handle_health(ctx: i64): i64 {
    var db = http_ctx_data(ctx);
    var cnt = db_count(db, "notes");
    http_ctx_json(ctx, 200, "{\"status\":\"ok\",\"notes_count\":" + int_to_str(cnt) + "}");
    return ctx;
}

func handle_list_notes(ctx: i64): i64 {
    var db = http_ctx_data(ctx);
    var rows = db_select_where(db, "notes", "", "");
    http_ctx_json(ctx, 200, "{\"items\":" + rows + "}");
    return ctx;
}

func handle_create_note(ctx: i64): i64 {
    var db = http_ctx_data(ctx);
    var body = http_ctx_body(ctx);
    var parsed = json_parse(body);
    if (parsed == 0 || json_kind(parsed) != 6) {
        if (parsed != 0) { json_free(parsed); }
        http_ctx_error(ctx, 400, "invalid json object");
        return ctx;
    }
    json_free(parsed);
    var id = db_insert_row(db, "notes", body);
    if (id < 0) {
        http_ctx_error(ctx, 400, "failed to insert note");
        return ctx;
    }
    http_ctx_json(ctx, 201, "{\"created_id\":" + int_to_str(id) + "}");
    return ctx;
}

func handle_delete_note(ctx: i64): i64 {
    var db = http_ctx_data(ctx);
    var q = http_ctx_query(ctx);
    var id_val = q;
    var eq = str_find(q, "id=");
    if (eq >= 0) {
        id_val = str_slice_bytes(q, eq + 3, str_byte_len(q));
    }
    if (str_byte_len(id_val) == 0) {
        http_ctx_error(ctx, 400, "missing id query param");
        return ctx;
    }
    var n = db_delete_where(db, "notes", "id", id_val);
    http_ctx_json(ctx, 200, "{\"deleted\":" + int_to_str(n) + "}");
    return ctx;
}

func setup_router(db: int): int {
    var r = http_router_new();
    http_router_set_data(r, db);
    http_route(r, "GET", "/health", handle_health);
    http_route(r, "GET", "/notes", handle_list_notes);
    http_route(r, "POST", "/notes", handle_create_note);
    http_route(r, "DELETE", "/notes", handle_delete_note);
    return r;
}

func server_thread_entry(arg: int): int {
    var router = __ak_mem_read64(arg, 0);
    var port = __ak_mem_read64(arg, 8);
    var max_req = __ak_mem_read64(arg, 16);
    return http_serve(router, "127.0.0.1", port, max_req);
}

func main(): int {
    var app = cli_app_new("db_rest_api", "2.0.0", "AKSUM DB-backed REST API");
    cli_add_flag(app, "self-test", "Run local loopback API + persistence smoke test");
    cli_add_option(app, "port", "18080", "TCP listen port");
    cli_add_option(app, "db", "/tmp/aksum_notes_api.db.json", "Database file path");
    cli_add_option(app, "max-requests", "0", "Max requests before exit (0 = unlimited)");
    cli_parse(app);

    var db_path = cli_get_opt(app, "db", "/tmp/aksum_notes_api.db.json");
    var port = str_parse_int(cli_get_opt(app, "port", "18080"));
    var max_req = str_parse_int(cli_get_opt(app, "max-requests", "0"));
    var self_test = cli_has_flag(app, "self-test");

    if (self_test) {
        var test_db = "/tmp/aksum_08_selftest.json";
        fs_remove(test_db);
        var db = db_open(test_db);
        db_create_table(db, "notes");
        var router = setup_router(db);
        var arg_box = __ak_alloc(24);
        __ak_mem_write64(arg_box, 0, router);
        __ak_mem_write64(arg_box, 8, 19580);
        __ak_mem_write64(arg_box, 16, 3);
        var th = thread_spawn(server_thread_entry, arg_box);
        time_sleep_ms(30);

        var c1 = net_tcp_connect("127.0.0.1", 19580);
        net_send(c1, "POST /notes HTTP/1.1\r\nHost: localhost\r\nContent-Length: 27\r\n\r\n{\"title\":\"AKSUM 2.0 Notes\"}");
        var r1 = net_recv_all(c1, 4096);
        net_close(c1);

        var c2 = net_tcp_connect("127.0.0.1", 19580);
        net_send(c2, "GET /notes HTTP/1.1\r\nHost: localhost\r\n\r\n");
        var r2 = net_recv_all(c2, 4096);
        net_close(c2);

        var c3 = net_tcp_connect("127.0.0.1", 19580);
        net_send(c3, "GET /health HTTP/1.1\r\nHost: localhost\r\n\r\n");
        var r3 = net_recv_all(c3, 4096);
        net_close(c3);

        thread_join(th);
        __ak_free(arg_box);
        http_router_free(router);
        db_close(db);
        fs_remove(test_db);
        cli_app_free(app);

        if (str_contains(r1, "201 Created") && str_contains(r2, "AKSUM 2.0 Notes") && str_contains(r3, "\"notes_count\":1")) {
            io_println("db_rest_api self-test OK");
            return 0;
        }
        io_eprintln("db_rest_api self-test FAILED");
        return 1;
    }

    var db = db_open(db_path);
    db_create_table(db, "notes");
    var router = setup_router(db);
    io_println("db_rest_api listening on 127.0.0.1:" + int_to_str(port));
    http_serve(router, "127.0.0.1", port, max_req);
    http_router_free(router);
    db_close(db);
    cli_app_free(app);
    return 0;
}
