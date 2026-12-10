import "std/core";
import "std/io";
import "std/fs";
import "std/str";
import "std/json";
import "std/collections";

func load_tasks_doc(store_path: str): int {
    if (!fs_exists(store_path)) {
        var root = json_object();
        json_obj_set(root, "next_id", json_int(1));
        json_obj_set(root, "tasks", json_array());
        return root;
    }
    var raw = fs_read_text(store_path);
    if (str_byte_len(str_trim(raw)) == 0) {
        var root = json_object();
        json_obj_set(root, "next_id", json_int(1));
        json_obj_set(root, "tasks", json_array());
        return root;
    }
    var parsed = json_parse(raw);
    if (parsed == 0 || json_kind(parsed) != 6) {
        var root = json_object();
        json_obj_set(root, "next_id", json_int(1));
        json_obj_set(root, "tasks", json_array());
        return root;
    }
    return parsed;
}

func save_tasks_doc(store_path: str, doc: int): bool {
    var txt = json_stringify(doc) + "\n";
    return fs_write_text(store_path, txt);
}

func cmd_add(store_path: str, title: str): int {
    var doc = load_tasks_doc(store_path);
    var next_id = json_as_int(json_obj_get(doc, "next_id"));
    if (next_id <= 0) { next_id = 1; }
    var tasks = json_obj_get(doc, "tasks");

    var item = json_object();
    json_obj_set(item, "id", json_int(next_id));
    json_obj_set(item, "title", json_str(title));
    json_obj_set(item, "done", json_bool(false));
    json_arr_push(tasks, item);
    json_obj_set(doc, "next_id", json_int(next_id + 1));

    if (!save_tasks_doc(store_path, doc)) {
        io_eprintln("error: failed to write store");
        return 1;
    }
    io_println("Added #" + int_to_str(next_id) + ": " + title);
    return 0;
}

func cmd_list(store_path: str): int {
    var doc = load_tasks_doc(store_path);
    var tasks = json_obj_get(doc, "tasks");
    var n = json_arr_len(tasks);
    if (n == 0) {
        io_println("(no tasks)");
        return 0;
    }
    var i = 0;
    while (i < n) {
        var t = json_arr_get(tasks, i);
        var id = json_as_int(json_obj_get(t, "id"));
        var title = json_as_str(json_obj_get(t, "title"));
        var done = json_as_bool(json_obj_get(t, "done"));
        var mark = "[ ]";
        if (done) { mark = "[x]"; }
        io_println(mark + " #" + int_to_str(id) + " " + title);
        i += 1;
    }
    return 0;
}

func cmd_done(store_path: str, target_id: int): int {
    var doc = load_tasks_doc(store_path);
    var tasks = json_obj_get(doc, "tasks");
    var n = json_arr_len(tasks);
    var found = false;
    var i = 0;
    while (i < n) {
        var t = json_arr_get(tasks, i);
        if (json_as_int(json_obj_get(t, "id")) == target_id) {
            json_obj_set(t, "done", json_bool(true));
            found = true;
        }
        i += 1;
    }
    if (!found) {
        io_eprintln("error: task #" + int_to_str(target_id) + " not found");
        return 1;
    }
    save_tasks_doc(store_path, doc);
    io_println("Completed #" + int_to_str(target_id));
    return 0;
}

func cmd_remove(store_path: str, target_id: int): int {
    var doc = load_tasks_doc(store_path);
    var tasks = json_obj_get(doc, "tasks");
    var n = json_arr_len(tasks);
    var kept = json_array();
    var removed = false;
    var i = 0;
    while (i < n) {
        var t = json_arr_get(tasks, i);
        if (json_as_int(json_obj_get(t, "id")) == target_id) {
            removed = true;
        } else {
            json_arr_push(kept, t);
        }
        i += 1;
    }
    if (!removed) {
        io_eprintln("error: task #" + int_to_str(target_id) + " not found");
        return 1;
    }
    json_obj_set(doc, "tasks", kept);
    save_tasks_doc(store_path, doc);
    io_println("Removed #" + int_to_str(target_id));
    return 0;
}

func main(): int {
    var n = argc();
    var store = "tasks.json";
    var cmd = "";
    var arg1 = "";

    var i = 1;
    while (i < n) {
        var a = argv(i);
        if (a == "--store" && i + 1 < n) {
            i += 1;
            store = argv(i);
        } else if (cmd == "") {
            cmd = a;
        } else if (arg1 == "") {
            arg1 = a;
        }
        i += 1;
    }

    if (cmd == "" || cmd == "help") {
        io_println("Usage: taskcli [--store path.json] <add <title> | list | done <id> | remove <id>>");
        return 0;
    }
    if (cmd == "add") {
        if (arg1 == "") {
            io_eprintln("error: add requires a task title");
            return 1;
        }
        return cmd_add(store, arg1);
    }
    if (cmd == "list") {
        return cmd_list(store);
    }
    if (cmd == "done") {
        return cmd_done(store, str_parse_int(arg1));
    }
    if (cmd == "remove") {
        return cmd_remove(store, str_parse_int(arg1));
    }
    io_eprintln("error: unknown command '" + cmd + "'");
    return 1;
}
