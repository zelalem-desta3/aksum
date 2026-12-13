import "std/test";
import "std/db";
import "std/fs";
import "std/compress";

func main(): int {
    test_suite_begin("kvdb_unit");
    var p = "/tmp/aksum_app08_test.akdb";
    fs_remove(p);

    var d1 = db_open(p);
    db_begin(d1);
    db_put(d1, "city", "Aksum");
    db_put(d1, "payload", lz_compress_str("aaaaaaabbbbbbb"));
    db_insert_row(d1, "items", "{\"key\":\"city\"}");
    db_insert_row(d1, "items", "{\"key\":\"payload\"}");
    db_commit(d1);
    db_close(d1);

    var d2 = db_open(p);
    test_eq_s("db_get_city", db_get(d2, "city", ""), "Aksum");
    test_eq_s("db_get_comp", lz_decompress_str(db_get(d2, "payload", "")), "aaaaaaabbbbbbb");
    test_eq_i("db_count", db_count(d2, "items"), 2);
    db_close(d2);
    fs_remove(p);
    return 0;
}
