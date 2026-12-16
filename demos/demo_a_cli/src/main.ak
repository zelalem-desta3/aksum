import "std/core";
import "std/fs";
import "std/io";
import "std/str";
import "./lib.ak";

func main(): int {
    var n = argc();
    if (n >= 2 && argv(1) == "--greet") {
        var target = "";
        if (n >= 3) { target = argv(2); }
        io_println(format_geez_greeting(target));
        return 0;
    }
    if (n >= 4 && argv(1) == "--eval") {
        var a = str_parse_int(argv(2));
        var op = argv(3);
        var b = 0;
        if (n >= 5) { b = str_parse_int(argv(4)); }
        println("eval =", eval_rpn_pair(a, b, op));
        return 0;
    }
    if (n >= 3 && argv(1) == "--write-report") {
        var out_p = argv(2);
        var sum_v = compute_weighted_sum(5, 3);
        if (!write_summary_report(out_p, "አክሱም", sum_v)) {
            io_eprintln("error: failed to write report to " + out_p);
            return 2;
        }
        io_println("wrote report: " + out_p);
        return 0;
    }
    if (n >= 3 && argv(1) == "--read-report") {
        var in_p = argv(2);
        if (!fs_is_file(in_p)) {
            io_eprintln("error: file not found or not regular: " + in_p);
            return 3;
        }
        io_print(read_summary_report(in_p));
        return 0;
    }
    var sum = compute_weighted_sum(5, 3);
    io_println(format_geez_greeting("አክሱም"));
    println("weighted_sum(5,3) =", sum, "| 7 * 6 =", eval_rpn_pair(7, 6, "*"));
    return 0;
}
