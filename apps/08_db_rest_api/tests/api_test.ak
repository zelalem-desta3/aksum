import "std/test";
import "std/db";
import "std/fs";
import "std/http";
import "std/str";

func t_health(ctx: i64): i64 {
    var db = http_ctx_data(ctx);
    http_ctx_json(ctx, 200, "{\"count\":" + int_to_str(db_count(db, "notes")) + "}");
    return ctx;
}

func t_create(ctx: i64): i64 {
    var db = http_ctx_data(ctx);
    var id = db_insert_row(db, "notes", http_ctx_body(ctx));
    http_ctx_json(ctx, 201, "{\"id\":" + int_to_str(id) + "}");
    return ctx;
}

func main(): int {
    test_suite_begin("db_rest_api_unit");
    var path = "/tmp/aksum_08_unit.json";
    fs_remove(path);
    var db = db_open(path);
    db_create_table(db, "notes");

    var r = http_router_new();
    http_router_set_data(r, db);
    http_route(r, "GET", "/health", t_health);
    http_route(r, "POST", "/notes", t_create);

    var res1 = http_dispatch_raw(r, "POST /notes HTTP/1.1\r\nContent-Length: 16\r\n\r\n{\"title\":\"Task\"}");
    test_check("post_201", str_contains(res1, "201 Created") && str_contains(res1, "\"id\":1"));
    var res2 = http_dispatch_raw(r, "GET /health HTTP/1.1\r\n\r\n");
    test_check("get_health", str_contains(res2, "\"count\":1"));

    http_router_free(r);
    db_close(db);

    var reopened = db_open(path);
    test_eq_i("persisted_after_reopen", db_count(reopened, "notes"), 1);
    db_close(reopened);
    fs_remove(path);
    return 0;
}
