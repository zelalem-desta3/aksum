import "std/test";
import "std/csv";
import "std/str";

func main(): int {
    test_suite_begin("csvproc_unit");
    var raw = "city,pop,notes\nAxum,75000,\"ancient, city\"\nGondar,360000,highland\n";
    var doc = csv_parse(raw);
    test_eq_i("rows", csv_rows(doc), 3);
    test_eq_s("cell", csv_cell(doc, 1, 2), "ancient, city");
    test_eq_i("pop", str_parse_int(csv_cell(doc, 2, 1)), 360000);
    csv_free(doc);
    return 0;
}
