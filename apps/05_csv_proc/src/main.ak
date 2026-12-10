import "std/core";
import "std/io";
import "std/fs";
import "std/csv";
import "std/json";
import "std/str";
import "std/collections";

func find_col_index(doc: int, col_name: str): int {
    if (csv_rows(doc) == 0) { return -1; }
    var ncols = csv_cols(doc, 0);
    var c = 0;
    while (c < ncols) {
        if (csv_cell(doc, 0, c) == col_name) { return c; }
        c += 1;
    }
    return -1;
}

func main(): int {
    var n = argc();
    if (n < 3) {
        io_println("Usage: csvproc <summary <file.csv> <num_col> [--json out.json] | filter <file.csv> <col> <val> [--out out.csv]>");
        return 0;
    }
    var cmd = argv(1);
    var in_path = argv(2);
    if (!fs_is_file(in_path)) {
        io_eprintln("error: input file not found: " + in_path);
        return 1;
    }
    var doc = csv_parse(fs_read_text(in_path));
    var nrows = csv_rows(doc);
    if (nrows < 2) {
        io_eprintln("error: CSV needs header + data rows");
        csv_free(doc);
        return 1;
    }

    if (cmd == "summary" && n >= 4) {
        var col_name = argv(3);
        var json_out = "";
        if (n >= 6 && argv(4) == "--json") { json_out = argv(5); }
        var ci = find_col_index(doc, col_name);
        if (ci < 0) {
            io_eprintln("error: column not found: " + col_name);
            csv_free(doc);
            return 1;
        }
        var count = 0;
        var sum = 0;
        var min_v = 0;
        var max_v = 0;
        var r = 1;
        while (r < nrows) {
            var cell = str_trim(csv_cell(doc, r, ci));
            if (str_parse_int_ok(cell)) {
                var v = str_parse_int(cell);
                if (count == 0) {
                    min_v = v;
                    max_v = v;
                } else {
                    if (v < min_v) { min_v = v; }
                    if (v > max_v) { max_v = v; }
                }
                sum += v;
                count += 1;
            }
            r += 1;
        }
        var avg_i = 0;
        if (count > 0) { avg_i = sum / count; }

        var obj = json_object();
        json_obj_set(obj, "column", json_str(col_name));
        json_obj_set(obj, "rows", json_int(count));
        json_obj_set(obj, "sum", json_int(sum));
        json_obj_set(obj, "min", json_int(min_v));
        json_obj_set(obj, "max", json_int(max_v));
        json_obj_set(obj, "avg", json_int(avg_i));
        var js = json_stringify(obj);
        io_println(js);
        if (json_out != "") { fs_write_text(json_out, js + "\n"); }
        json_free(obj);
        csv_free(doc);
        return 0;
    }

    if (cmd == "filter" && n >= 5) {
        var col_name = argv(3);
        var match_val = argv(4);
        var out_csv = "";
        if (n >= 7 && argv(5) == "--out") { out_csv = argv(6); }
        var ci = find_col_index(doc, col_name);
        if (ci < 0) {
            io_eprintln("error: column not found: " + col_name);
            csv_free(doc);
            return 1;
        }
        var filtered = vec_new();
        vec_push(filtered, vec_get(doc, 0));
        var r = 1;
        while (r < nrows) {
            if (csv_cell(doc, r, ci) == match_val) {
                vec_push(filtered, vec_get(doc, r));
            }
            r += 1;
        }
        var rendered = csv_stringify(filtered);
        io_print(rendered);
        if (out_csv != "") { fs_write_text(out_csv, rendered); }
        vec_free(filtered);
        csv_free(doc);
        return 0;
    }

    csv_free(doc);
    io_eprintln("error: invalid subcommand or missing args");
    return 1;
}
