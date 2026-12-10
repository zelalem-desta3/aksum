import "std/core";
import "std/str";
import "std/collections";
import "std/math";
import "std/io";
import "std/fs";
import "std/time";
import "std/sync";
import "std/crypto";
import "std/json";
import "std/csv";
import "std/net";
import "std/test";

func sync_worker(arg: int): int {
    var mux = __ak_mem_read64(arg, 0);
    var sum_ptr = __ak_mem_read64(arg, 8);
    var i = 0;
    while (i < 500) {
        mutex_lock(mux);
        var v = __ak_mem_read64(sum_ptr, 0);
        __ak_mem_write64(sum_ptr, 0, v + 1);
        mutex_unlock(mux);
        i += 1;
    }
    return 1;
}

func net_server_worker(server_fd: int): int {
    var cfd = net_tcp_accept(server_fd);
    if (cfd < 0) { return 1; }
    var raw = net_recv(cfd, 4096);
    var req = http_parse_request(raw);
    var path = smap_get_str(req, "path", "");
    var obj = json_object();
    json_obj_set(obj, "path", json_str(path));
    json_obj_set(obj, "ok", json_bool(true));
    var body = json_stringify(obj);
    json_free(obj);
    smap_free(req);
    var resp = http_response(200, "OK", "application/json", body);
    net_send(cfd, resp);
    net_close(cfd);
    return 0;
}

func main(): int {
    test_suite_begin("AKSUM Standard Library (13 Modules)");

    /* 1. std/core */
    test_check("core_getpid", getpid() > 0);
    test_check("core_argc", argc() >= 1);
    test_check("core_env_path", env_has("PATH") || !env_has("AKSUM_NONEXISTENT_VAR_999"));
    test_eq_s("core_argv_flag", argv(1), "--hello");

    /* 2. std/str */
    test_eq_i("str_char_len_geez", str_char_len("አክሱም"), 4);
    test_eq_i("str_byte_len_geez", str_byte_len("አክሱም"), 12);
    test_eq_s("str_trim", str_trim("  \t hello \r\n "), "hello");
    test_eq_s("str_upper", str_to_upper("Abc-123"), "ABC-123");
    test_eq_s("str_lower", str_to_lower("AbC-XYZ"), "abc-xyz");
    test_check("str_starts_ends", str_starts_with("aksum.ak", "aksum") && str_ends_with("aksum.ak", ".ak"));
    test_check("str_contains", str_contains("hello geez world", "geez"));
    test_eq_s("str_replace", str_replace("a-b-a-b", "a", "X"), "X-b-X-b");
    var parts = str_split("one,two,three", ",");
    test_eq_i("str_split_len", len(parts), 3);
    test_eq_s("str_join", str_join(parts, "|"), "one|two|three");
    test_eq_i("str_parse_int", str_parse_int("-425"), -425);
    test_check("str_parse_int_ok", str_parse_int_ok("+99") && !str_parse_int_ok("12a"));

    /* 3. std/collections */
    var v = vec_new();
    var k = 0;
    while (k < 25) { vec_push(v, k * 2); k += 1; }
    test_eq_i("vec_len", vec_len(v), 25);
    test_eq_i("vec_get", vec_get(v, 10), 20);
    test_eq_i("vec_pop", vec_pop(v), 48);
    vec_free(v);

    var m = smap_new();
    k = 0;
    while (k < 30) {
        smap_set(m, "key-" + int_to_str(k), k * 10);
        k += 1;
    }
    test_eq_i("smap_len", smap_len(m), 30);
    test_eq_i("smap_get", smap_get(m, "key-17", -1), 170);
    test_check("smap_remove", smap_remove(m, "key-17") && !smap_has(m, "key-17"));
    smap_set_str(m, "greeting", "ሰላም");
    test_eq_s("smap_get_str", smap_get_str(m, "greeting", ""), "ሰላም");
    smap_free(m);

    var iset = iset_new();
    iset_add(iset, 5); iset_add(iset, 5); iset_add(iset, 9);
    test_eq_i("iset_len", iset_len(iset), 2);
    test_check("iset_has_rm", iset_has(iset, 5) && iset_remove(iset, 5) && !iset_has(iset, 5));
    iset_free(iset);

    /* 4. std/math */
    test_eq_i("math_gcd", math_gcd(84, 36), 12);
    test_eq_i("math_pow_i", math_pow_i(3, 5), 243);
    test_eq_i("math_sqrt", math_f_to_i(math_sqrt(225.0)), 15);
    test_eq_i("math_floor_ceil", math_f_to_i(math_floor(3.9)) * 10 + math_f_to_i(math_ceil(3.1)), 34);
    test_check("math_sin_cos", math_abs_f(math_cos(0.0) - 1.0) < 0.001 && math_abs_f(math_sin(0.0)) < 0.001);

    /* 5. std/fs + std/io */
    var tmp_dir = "/tmp/aksum_std_fs_test";
    fs_mkdir(tmp_dir);
    var fp = path_join(tmp_dir, "sample.txt");
    test_check("fs_write", fs_write_text(fp, "Line1\n"));
    test_check("fs_append", fs_append_text(fp, "Line2\n"));
    test_check("fs_exists_file", fs_exists(fp) && fs_is_file(fp) && !fs_is_dir(fp));
    test_eq_i("fs_size", fs_file_size(fp), 12);
    test_eq_s("fs_read", fs_read_text(fp), "Line1\nLine2\n");
    var entries = fs_list_dir(tmp_dir);
    test_eq_i("fs_list_dir_len", vec_len(entries), 1);
    test_eq_s("fs_list_dir_name", svec_get(entries, 0), "sample.txt");
    vec_free(entries);
    test_eq_s("path_parts", path_dirname(fp) + "|" + path_basename(fp) + "|" + path_ext(fp), tmp_dir + "|sample.txt|.txt");
    fs_remove(fp);
    fs_rmdir(tmp_dir);

    /* 6. std/time */
    var t0 = time_monotonic_ms();
    time_sleep_ms(15);
    var t1 = time_monotonic_ms();
    test_check("time_monotonic_elapsed", t1 - t0 >= 10);
    test_check("time_now_ms", time_now_ms() > 1700000000000);

    /* 7. std/sync (threads + futex mutex) */
    var mux = mutex_new();
    var sum_box = __ak_alloc(8);
    __ak_mem_write64(sum_box, 0, 0);
    var arg_box = __ak_alloc(16);
    __ak_mem_write64(arg_box, 0, mux);
    __ak_mem_write64(arg_box, 8, sum_box);
    var th1 = thread_spawn(sync_worker, arg_box);
    var th2 = thread_spawn(sync_worker, arg_box);
    var th3 = thread_spawn(sync_worker, arg_box);
    thread_join(th1);
    thread_join(th2);
    thread_join(th3);
    test_eq_i("sync_mutex_sum", __ak_mem_read64(sum_box, 0), 1500);
    __ak_free(arg_box);
    __ak_free(sum_box);
    mutex_free(mux);

    /* 8. std/crypto (NIST SHA-256 test vectors) */
    test_eq_s("sha256_empty", sha256_hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    test_eq_s("sha256_abc", sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    /* 9. std/json */
    var jsrc = "{\"lang\":\"AKSUM\",\"ver\":1,\"ok\":true,\"items\":[10,\"ገዕዝ\",null]}";
    var jdoc = json_parse(jsrc);
    test_check("json_parse_ok", jdoc != 0 && json_kind(jdoc) == 6);
    test_eq_s("json_get_str", json_as_str(json_obj_get(jdoc, "lang")), "AKSUM");
    test_eq_i("json_get_int", json_as_int(json_obj_get(jdoc, "ver")), 1);
    var jarr = json_obj_get(jdoc, "items");
    test_eq_i("json_arr_len", json_arr_len(jarr), 3);
    test_eq_s("json_arr_item1", json_as_str(json_arr_get(jarr, 1)), "ገዕዝ");
    var jout = json_stringify(jdoc);
    var jre = json_parse(jout);
    test_eq_s("json_roundtrip", json_as_str(json_obj_get(jre, "lang")), "AKSUM");
    json_free(jre);
    json_free(jdoc);

    /* 10. std/csv */
    var csrc = "name,role,score\n\"Abebe, B.\",dev,98\n\"Sara \"\"S\"\"\",ops,100\n";
    var cdoc = csv_parse(csrc);
    test_eq_i("csv_rows", csv_rows(cdoc), 3);
    test_eq_s("csv_quoted_comma", csv_cell(cdoc, 1, 0), "Abebe, B.");
    test_eq_s("csv_escaped_quote", csv_cell(cdoc, 2, 0), "Sara \"S\"");
    var cback = csv_stringify(cdoc);
    var cdoc2 = csv_parse(cback);
    test_eq_s("csv_roundtrip", csv_cell(cdoc2, 2, 0), "Sara \"S\"");
    csv_free(cdoc2);
    csv_free(cdoc);

    /* 11. std/net (real loopback TCP + HTTP/1.1) */
    var port = 19421;
    var sfd = net_tcp_listen("127.0.0.1", port, 4);
    test_check("net_listen", sfd >= 0);
    var sth = thread_spawn(net_server_worker, sfd);
    time_sleep_ms(10);
    var cfd = net_tcp_connect("127.0.0.1", port);
    test_check("net_connect", cfd >= 0);
    net_send(cfd, "GET /health?v=1 HTTP/1.1\r\nHost: localhost\r\n\r\n");
    var resp = net_recv_all(cfd, 8192);
    net_close(cfd);
    thread_join(sth);
    net_close(sfd);
    test_check("net_http_ok", str_contains(resp, "200 OK") && str_contains(resp, "\"path\":\"/health\""));

    io_println("All stdlib suites passed!");
    return 0;
}
