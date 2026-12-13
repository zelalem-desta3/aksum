import "std/core";
import "std/io";
import "std/db";
import "std/cli";
import "std/compress";
import "std/str";

func main(): int {
    var cli = cli_parse();
    var db_path = cli_get_opt(cli, "db", "/tmp/aksum_kv.akdb");
    var npos = cli_pos_count(cli);
    if (npos < 1) {
        io_println("Usage: kvdb [--db <path>] <set <k> <v> | get <k> | del <k> | stats>");
        cli_free(cli);
        return 0;
    }

    var cmd = cli_pos_get(cli, 0);
    var db = db_open(db_path);
    var rc = 0;

    if (cmd == "set" && npos >= 3) {
        var k = cli_pos_get(cli, 1);
        var v = cli_pos_get(cli, 2);
        db_set(db, k, v);
        db_commit(db);
        io_println("OK " + k + " (adler32=" + int_to_str(adler32(v)) + ")");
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
        if (db_del(db, k)) {
            db_commit(db);
            io_println("DELETED " + k);
        } else {
            io_eprintln("NOT_FOUND " + k);
            rc = 1;
        }
    } else if (cmd == "stats") {
        io_println("keys=" + int_to_str(db_count(db)) + " path=" + db_path);
    } else {
        io_eprintln("Unknown command: " + cmd);
        rc = 1;
    }

    db_close(db);
    cli_free(cli);
    return rc;
}
