import "std/test";
import "std/fs";
import "std/json";
import "std/str";

func main(): int {
    test_suite_begin("taskcli_unit");
    var p = "/tmp/aksum_task_test.json";
    fs_remove(p);

    var doc = json_object();
    json_obj_set(doc, "next_id", json_int(2));
    var arr = json_array();
    var t1 = json_object();
    json_obj_set(t1, "id", json_int(1));
    json_obj_set(t1, "title", json_str("Write AKSUM code"));
    json_obj_set(t1, "done", json_bool(true));
    json_arr_push(arr, t1);
    json_obj_set(doc, "tasks", arr);

    test_check("write json", fs_write_text(p, json_stringify(doc)));
    var parsed = json_parse(fs_read_text(p));
    test_eq_i("next_id", json_as_int(json_obj_get(parsed, "next_id")), 2);
    var p_tasks = json_obj_get(parsed, "tasks");
    test_eq_i("tasks len", json_arr_len(p_tasks), 1);
    test_eq_s("title", json_as_str(json_obj_get(json_arr_get(p_tasks, 0), "title")), "Write AKSUM code");
    fs_remove(p);
    return 0;
}
