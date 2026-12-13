import "std/core";
import "std/io";
import "std/db";
import "std/cli";
import "std/compress";
import "std/str";

func main(): int {
    var cli = cli_app_new("kvdb", "2.2.0", "AKSUM KV Database CLI");
    cli_add_option(cli, "db", "/tmp/aksum_kv.akdb", "Database file path");
    cli_parse(cli);
    var db_path = cli_get_opt(cli, "db", "/tmp/aksum_kv.akdb");
    var npos = cli_pos_count(cli);
    if (npos < 1) {
        io_println("Usage: kvdb [--db <path>] <set <k> <v> | get <k> | del <k> | stats>");
        cli_app_free(cli);
        return 0;
    }

    var cmd = cli_pos_get(cli, 0);
    var db = db_open(db_path);
    db_create_table(db, "items");
    var rc = 0;

    if (cmd == "set" && npos >= 3) {
        var k = cli_pos_get(cli, 1);
        var v = cli_pos_get(cli, 2);
        db_begin(db);
        db_put(db, k, v);
        db_insert_row(db, "items", "{\"key\":\"" + k + "\"}");
        db_commit(db);
        io_println("OK " + k + " (adler32=" + int_to_str(adler32_str(v)) + ")");
    } else if (cmd == "get" && npos >= 2) {
        var k = cli_pos_get(cli, 1);
        if (!db_has(db, k)) {
            io_eprintln("NOT_FOUND " + k);
            rc = 1;
        } else {
            io_println(db_get(db, k, ""));
        }
    } else if (cmd == "del" && npos >= 2) {
        var k = cli_pos_get(cli, 1);
        var removed = db_delete_where(db, "items", "key", k);
        if (removed > 0) {
            io_println("DELETED " + k);
        } else {
            io_eprintln("NOT_FOUND " + k);
            rc = 1;
        }
    } else if (cmd == "stats") {
        io_println("rows=" + int_to_str(db_count(db, "items")) + " path=" + db_path);
    } else {
        io_eprintln("Unknown command: " + cmd);
        rc = 1;
    }

    db_close(db);
    cli_app_free(cli);
    return rc;
}
