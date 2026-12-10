import "std/core";
import "std/io";
import "std/fs";
import "std/str";
import "std/collections";
import "std/crypto";

func util_ls(dir: str): int {
    if (!fs_is_dir(dir)) {
        io_eprintln("error: not a directory: " + dir);
        return 1;
    }
    var entries = fs_list_dir(dir);
    var n = vec_len(entries);
    var i = 0;
    while (i < n) {
        var name = svec_get(entries, i);
        var full = path_join(dir, name);
        if (fs_is_dir(full)) {
            io_println("[DIR]  " + name + "/");
        } else {
            io_println("[FILE] " + name + " (" + int_to_str(fs_file_size(full)) + " bytes)");
        }
        i += 1;
    }
    return 0;
}

func util_stat(path: str): int {
    if (!fs_exists(path)) {
        io_eprintln("error: path does not exist: " + path);
        return 1;
    }
    var kind = "other";
    if (fs_is_dir(path)) { kind = "dir"; }
    else if (fs_is_file(path)) { kind = "file"; }
    io_println("path=" + path);
    io_println("kind=" + kind);
    io_println("size=" + int_to_str(fs_file_size(path)));
    io_println("base=" + path_basename(path));
    io_println("ext=" + path_ext(path));
    return 0;
}

func util_grep(pattern: str, path: str): int {
    if (!fs_is_file(path)) {
        io_eprintln("error: file not found: " + path);
        return 1;
    }
    var txt = fs_read_text(path);
    var lines = str_split(txt, "\n");
    var n = len(lines);
    var matches = 0;
    var i = 0;
    while (i < n) {
        var ln = str_split_get(lines, i);
        if (str_contains(ln, pattern)) {
            io_println(int_to_str(i + 1) + ":" + ln);
            matches += 1;
        }
        i += 1;
    }
    io_println("matches=" + int_to_str(matches));
    return 0;
}

func util_hash(path: str): int {
    if (!fs_is_file(path)) {
        io_eprintln("error: file not found: " + path);
        return 1;
    }
    var txt = fs_read_text(path);
    io_println(sha256_hex(txt) + "  " + path);
    return 0;
}

func main(): int {
    var n = argc();
    if (n < 2) {
        io_println("Usage: fileutil <ls <dir> | stat <path> | grep <pattern> <file> | copy <src> <dst> | hash <file>>");
        return 0;
    }
    var cmd = argv(1);
    if (cmd == "ls" && n >= 3) { return util_ls(argv(2)); }
    if (cmd == "stat" && n >= 3) { return util_stat(argv(2)); }
    if (cmd == "grep" && n >= 4) { return util_grep(argv(2), argv(3)); }
    if (cmd == "copy" && n >= 4) {
        if (!fs_copy(argv(2), argv(3))) {
            io_eprintln("error: copy failed");
            return 1;
        }
        io_println("copied " + argv(2) + " -> " + argv(3));
        return 0;
    }
    if (cmd == "hash" && n >= 3) { return util_hash(argv(2)); }
    io_eprintln("error: invalid arguments");
    return 1;
}
