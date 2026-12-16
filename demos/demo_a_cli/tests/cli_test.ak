import "std/test";
import "std/fs";
import "std/str";
import "../src/lib.ak";

func main(): int {
    test_suite_begin("demo_a_cli");
    test_eq_i("weighted_sum_5_3", compute_weighted_sum(5, 3), 45);
    test_eq_i("eval_add", eval_rpn_pair(19, 23, "+"), 42);
    test_eq_i("eval_mul", eval_rpn_pair(7, 6, "*"), 42);
    test_eq_s("geez_greeting", format_geez_greeting("ኢትዮጵያ"), "ሰላም ኢትዮጵያ (AKSUM 3.0.1)");

    var rpt = "/tmp/ak_demo_a_cli_test_report.txt";
    test_check("write_report_ok", write_summary_report(rpt, "አክሱም", 45));
    var read_back = read_summary_report(rpt);
    test_check("read_report_contains_geez", str_contains(read_back, "ሰላም አክሱም (AKSUM 3.0.1)"));
    test_check("read_report_contains_result", str_contains(read_back, "result=45"));
    test_eq_s("missing_file_returns_empty", read_summary_report("/tmp/ak_nonexistent_demo_a_12345.txt"), "");
    __ak_syscall6(87, __ak_str_ptr(rpt), 0, 0, 0, 0, 0);
    return 0;
}
