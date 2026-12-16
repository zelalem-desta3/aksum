import "std/core";
import "std/fs";
import "std/str";

pub func compute_weighted_sum(count: int, step: int): int {
    var total = 0;
    var i = 1;
    while (i <= count) {
        total += i * step;
        i += 1;
    }
    return total;
}

pub func format_geez_greeting(name: str): str {
    var trimmed = str_trim(name);
    if (__ak_str_byte_len(trimmed) == 0) {
        return "ሰላም ለዓለም (AKSUM 3.0.1)";
    }
    return "ሰላም " + trimmed + " (AKSUM 3.0.1)";
}

pub func eval_rpn_pair(lhs: int, rhs: int, op: str): int {
    if (op == "+") { return lhs + rhs; }
    if (op == "-") { return lhs - rhs; }
    if (op == "*") { return lhs * rhs; }
    if (op == "/" && rhs != 0) { return lhs / rhs; }
    return 0;
}

pub func write_summary_report(path: str, label: str, value: int): bool {
    var content = format_geez_greeting(label) + "\nresult=" + int_to_str(value) + "\n";
    return fs_write_text(path, content);
}

pub func read_summary_report(path: str): str {
    if (!fs_is_file(path)) {
        return "";
    }
    return fs_read_text(path);
}
