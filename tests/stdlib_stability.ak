/// AKSUM 2.1 Phase 7: Comprehensive Standard Library Stability Suite
/// Imports and tests all 23 stdlib modules with positive & edge/error cases.

import "std/core";
import "std/io";
import "std/str";
import "std/math";
import "std/collections";
import "std/arena";
import "std/bytes";
import "std/fs";
import "std/time";
import "std/rand";
import "std/crypto";
import "std/compress";
import "std/json";
import "std/csv";
import "std/db";
import "std/cli";
import "std/log";
import "std/gui";
import "std/http";
import "std/net";
import "std/process";
import "std/sync";
import "std/test";

func http_ping_handler(ctx: i64): i64 {
    http_ctx_json(ctx, 200, "{\"pong\":true}");
    return 1;
}

func main(): int {
    test_suite_begin("aksum_21_stdlib_stability_23_modules");

    // 1. std/core + std/io
    test_check("core_pid", getpid() > 0 && proc_pid() == getpid());
    test_check("core_env_path", env_has("PATH") && str_byte_len(env_get("PATH")) > 0);
    test_check("core_mem_counters", mem_alloc_count() >= 0 && mem_peak_bytes() >= mem_live_bytes());
    io_print("");

    // 2. std/str
    test_eq_i("str_utf8_len", str_char_len("ሰላም"), 3);
    test_eq_i("str_utf8_bytes", str_byte_len("ሰላም"), 9);
    test_eq_s("str_trim", str_trim("  aksum \t\n"), "aksum");
    test_eq_s("str_upper", str_to_upper("akSum21"), "AKSUM21");
    test_eq_s("str_lower", str_to_lower("AKSUM21"), "aksum21");
    test_eq_s("str_replace", str_replace("foo-bar-foo", "foo", "baz"), "baz-bar-baz");
    var parts = str_split("a,b,c", ",");
    test_eq_i("str_split_len", len(parts), 3);
    test_eq_s("str_join", str_join(parts, ":"), "a:b:c");
    test_eq_i("str_parse_int", str_parse_int("-425"), -425);
    test_eq_s("int_to_str", int_to_str(-425), "-425");
    var sb = sb_new();
    sb_append(sb, "v");
    sb_append_int(sb, 21);
    test_eq_s("sb_finish", sb_finish(sb), "v21");

    // 3. std/math
    test_eq_i("math_abs_gcd_pow", math_abs_i(-9) + math_gcd(84, 30) + math_pow_i(2, 10), 9 + 6 + 1024);
    test_check("math_sqrt", math_f_to_i(math_sqrt(81.0)) == 9);
    test_check("math_floor_ceil", math_f_to_i(math_floor(3.9)) == 3 && math_f_to_i(math_ceil(3.1)) == 4);
    test_check("math_trig", math_abs_f(math_cos(0.0) - 1.0) < 0.001 && math_abs_f(math_sin(0.0)) < 0.001);

    // 4. std/collections
    var v = vec_new();
    vec_push(v, 10);
    vec_push(v, 20);
    vec_push(v, 30);
    test_eq_i("vec_get_pop", vec_get(v, 1) + vec_pop(v) + vec_len(v), 20 + 30 + 2);
    vec_free(v);

    var sm = smap_new();
    smap_set_str(sm, "lang", "aksum");
    smap_set_str(sm, "ver", "2.1");
    test_check("smap_has", smap_has(sm, "lang") && !smap_has(sm, "missing"));
    test_eq_s("smap_get", smap_get_str(sm, "lang", ""), "aksum");
    test_check("smap_remove", smap_remove(sm, "ver") && !smap_has(sm, "ver"));
    smap_free(sm);

    var is = iset_new();
    iset_add(is, 100);
    iset_add(is, 200);
    iset_add(is, 100);
    test_check("iset_ops", iset_len(is) == 2 && iset_has(is, 200) && iset_remove(is, 100) && iset_len(is) == 1);
    iset_free(is);

    // 5. std/arena
    var ar = arena_new(128);
    var blk = arena_alloc(ar, 32);
    var dup = arena_strdup(ar, "arena-ok");
    test_check("arena_used_dup", blk != 0 && arena_used(ar) >= 32 && dup == "arena-ok");
    arena_reset(ar);
    test_eq_i("arena_reset", arena_used(ar), 0);
    arena_free(ar);

    var pool = pool_alloc_new(64, 4);
    var b1 = pool_alloc_get(pool);
    var b2 = pool_alloc_get(pool);
    test_check("pool_alloc", b1 != 0 && b2 != 0 && b1 != b2);
    pool_alloc_put(pool, b1);
    pool_alloc_put(pool, b2);
    pool_alloc_free(pool);

    // 6. std/bytes
    var bb = bytes_new(16);
    bytes_push_u8(bb, 0x41);
    bytes_push_u32_le(bb, 0x12345678);
    bytes_push_u32_be(bb, 0x89ABCDEF);
    test_eq_i("bytes_read_le", bytes_read_u32_le(bb, 1), 0x12345678);
    test_eq_i("bytes_read_be", bytes_read_u32_be(bb, 5), 0x89ABCDEF);
    test_eq_s("bytes_hex", bytes_to_hex(bb), "417856341289abcdef");
    bytes_free(bb);

    // 7. std/fs
    var pid_s = int_to_str(getpid());
    var fs_dir = "/tmp/aksum_std_fs_" + pid_s;
    fs_mkdir(fs_dir);
    var f1 = path_join(fs_dir, "hello.txt");
    var f2 = path_join(fs_dir, "copy.txt");
    var f3 = path_join(fs_dir, "moved.txt");
    test_check("fs_write_read", fs_write_text(f1, "Aksum") && fs_append_text(f1, "21"));
    test_check("fs_stat", fs_exists(f1) && fs_is_file(f1) && fs_is_dir(fs_dir) && fs_file_size(f1) == 7);
    test_eq_s("fs_content", fs_read_text(f1), "Aksum21");
    test_check("fs_copy_rename", fs_copy(f1, f2) && fs_rename(f2, f3) && fs_read_text(f3) == "Aksum21");
    test_eq_s("path_helpers", path_basename(f3) + "|" + path_ext(f3), "moved.txt|.txt");
    var entries = fs_list_dir(fs_dir);
    test_check("fs_list_dir", vec_len(entries) == 2);
    vec_free(entries);
    fs_remove(f1);
    fs_remove(f3);
    fs_rmdir(fs_dir);

    // 8. std/time & std/rand
    var t0 = time_monotonic_ms();
    time_sleep_ms(5);
    var t1 = time_monotonic_ms();
    test_check("time_monotonic", t1 >= t0 && time_now_ms() > 0 && time_monotonic_us() > 0);
    var rng = rand_new(1337);
    var rv = rand_range(rng, 10, 20);
    var rhex = rand_hex(rng, 8);
    test_check("rand_range_hex", rv >= 10 && rv < 20 && str_byte_len(rhex) == 16);
    rand_free(rng);

    // 9. std/crypto & std/compress
    test_eq_s("crypto_sha256_empty", sha256_hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    test_eq_s("crypto_sha256_abc", sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    test_eq_s("crypto_hex", hex_encode_str("AZ"), "415a");
    var sample_s = "AAAAAAAAAABBBBBBBBBBCCCCCCCCCCaksum21";
    var cmp_s = lz_compress_str(sample_s);
    test_eq_s("compress_roundtrip", lz_decompress_str(cmp_s), sample_s);
    test_check("compress_hashes", crc32_str("123456789") == 3421780262 && adler32_str("Wikipedia") == 300286872);

    // 10. std/json
    var j_in = "{\"name\":\"aksum\",\"nums\":[1,2,3],\"ok\":true}";
    var jv = json_parse(j_in);
    test_check("json_parse_obj", jv != 0 && json_kind(jv) == 6);
    test_eq_s("json_field_str", json_as_str(json_obj_get(jv, "name")), "aksum");
    test_eq_i("json_arr_len", json_arr_len(json_obj_get(jv, "nums")), 3);
    test_check("json_bool", json_as_bool(json_obj_get(jv, "ok")));
    var j_round = json_stringify(jv);
    test_check("json_roundtrip", str_contains(j_round, "\"aksum\""));
    json_free(jv);

    // 11. std/csv
    var csv_doc = csv_parse("id,name,note\n1,Abebe,\"hi, world\"\n2,Kebede,ok\n");
    test_eq_i("csv_rows", csv_rows(csv_doc), 3);
    test_eq_s("csv_cell_quoted", csv_cell(csv_doc, 1, 2), "hi, world");
    test_check("csv_stringify", str_contains(csv_stringify(csv_doc), "\"hi, world\""));
    csv_free(csv_doc);

    // 12. std/db (KV transactions + relational tables)
    var db_path = "/tmp/aksum_std_db_" + pid_s + ".json";
    fs_remove(db_path);
    var db = db_open(db_path);
    test_check("db_open", db != 0);
    db_begin(db);
    db_put(db, "k1", "v1");
    db_rollback(db);
    test_check("db_rollback", !db_has(db, "k1"));
    db_begin(db);
    db_put(db, "k1", "v_ok");
    db_commit(db);
    test_eq_s("db_commit_get", db_get(db, "k1", "none"), "v_ok");
    db_create_table(db, "users");
    var r1 = db_insert_row(db, "users", "{\"name\":\"Sara\",\"role\":\"eng\"}");
    var r2 = db_insert_row(db, "users", "{\"name\":\"Dawit\",\"role\":\"ops\"}");
    test_check("db_table_ops", r1 == 1 && r2 == 2 && db_count(db, "users") == 2);
    test_check("db_select_where", str_contains(db_select_where(db, "users", "role", "eng"), "Sara"));
    test_eq_i("db_delete_where", db_delete_where(db, "users", "role", "ops"), 1);
    test_eq_i("db_count_after_del", db_count(db, "users"), 1);
    db_close(db);
    fs_remove(db_path);

    // 13. std/cli
    var cli = cli_app_new("aktool", "2.1.0", "CLI test");
    cli_add_flag(cli, "verbose", "verbose output");
    cli_add_option(cli, "out", "a.out", "output path");
    cli_add_cmd(cli, "build", "build target");
    var argv_list = vec_new();
    svec_push(argv_list, "build");
    svec_push(argv_list, "--verbose");
    svec_push(argv_list, "--out");
    svec_push(argv_list, "custom.bin");
    svec_push(argv_list, "main.ak");
    cli_parse_args(cli, argv_list);
    test_eq_s("cli_subcommand", cli_subcommand(cli), "build");
    test_check("cli_flag_opt", cli_has_flag(cli, "verbose") && cli_get_opt(cli, "out", "") == "custom.bin");
    test_check("cli_pos", cli_pos_count(cli) == 1 && cli_pos_get(cli, 0) == "main.ak");
    test_check("cli_help", str_contains(cli_help_text(cli), "aktool v2.1.0"));
    vec_free(argv_list);
    cli_app_free(cli);

    // 14. std/log
    var lg = logger_new(2, true);
    logger_set_level(lg, 1);
    test_check("log_level", logger_get_level(lg) == 1 && log_level_name(2) == "WARN");
    logger_emit(lg, 0, "skip", "filtered");
    logger_free(lg);

    // 15. std/gui
    var cv = gui_canvas_new(24, 6);
    gui_draw_box(cv, 0, 0, 24, 6, "AK21");
    gui_draw_text(cv, 2, 2, "Ready");
    gui_draw_progress(cv, 2, 3, 12, 50);
    var ui_txt = gui_render_str(cv);
    test_check("gui_render", str_contains(ui_txt, "AK21") && str_contains(ui_txt, "Ready") && str_contains(ui_txt, "[#####"));
    gui_canvas_free(cv);

    // 16. std/http & std/net
    var rt = http_router_new();
    http_route(rt, "GET", "/ping", http_ping_handler);
    var res_ok = http_dispatch_raw(rt, "GET /ping HTTP/1.1\r\nHost: localhost\r\n\r\n");
    var res_404 = http_dispatch_raw(rt, "GET /missing HTTP/1.1\r\n\r\n");
    test_check("http_dispatch_ok", str_contains(res_ok, "200 OK") && str_contains(res_ok, "{\"pong\":true}"));
    test_check("http_dispatch_404", str_contains(res_404, "404 Not Found"));
    http_router_free(rt);
    var req_map = http_parse_request("POST /items?x=1 HTTP/1.1\r\n\r\npayload");
    test_eq_s("net_http_parse_method", smap_get_str(req_map, "method", ""), "POST");
    test_eq_s("net_http_parse_path", smap_get_str(req_map, "path", ""), "/items");
    test_eq_s("net_http_parse_body", smap_get_str(req_map, "body", ""), "payload");
    smap_free(req_map);
    test_check("net_http_response", str_contains(http_response(201, "Created", "text/plain", "ok"), "201 Created"));

    // Negative / edge cases across stdlib
    test_check("edge_bad_json", json_parse("{broken") == 0);
    test_check("edge_missing_file", !fs_exists("/tmp/definitely_missing_aksum_file_999"));
    test_check("edge_bad_int", !str_parse_int_ok("12abc"));
    test_eq_s("edge_empty_compress", lz_decompress_str(""), "");

    // 17. std/process
    var cap = str_trim(proc_shell_capture("echo ak_proc_ok"));
    test_eq_s("proc_shell_capture", cap, "ak_proc_ok");

    // 18. std/sync
    var at = atomic_new(10);
    var old_v = atomic_add(at, 5);
    var cas_ok = atomic_cas(at, 15, 21);
    test_check("sync_atomic", old_v == 10 && cas_ok && atomic_get(at) == 21);
    atomic_free(at);
    var mtx = mutex_new();
    mutex_lock(mtx);
    mutex_unlock(mtx);
    mutex_free(mtx);
    var ch = chan_new(2);
    test_check("sync_chan", chan_send(ch, 77) && chan_recv(ch) == 77);
    chan_free(ch);

    test_pass("all_23_stdlib_modules_verified");
    return 0;
}
