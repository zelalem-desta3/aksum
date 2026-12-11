/// AKSUM Standard Library: log
/// Structured and leveled logging utilities.

import "std/io";
import "std/time";
import "std/str";

const LOG_LEVEL_DEBUG = 0;
const LOG_LEVEL_INFO = 1;
const LOG_LEVEL_WARN = 2;
const LOG_LEVEL_ERROR = 3;

/// Global logger state stored in a lazy 16-byte slot:
/// For thread-safe explicit logger instances, use logger_new().
func logger_new(min_level: int, json_mode: bool): int {
    var lg = __ak_alloc(16);
    __ak_mem_write64(lg, 0, min_level);
    if (json_mode) { __ak_mem_write64(lg, 8, 1); }
    else { __ak_mem_write64(lg, 8, 0); }
    return lg;
}

func logger_set_level(lg: int, level: int): void {
    if (lg != 0) { __ak_mem_write64(lg, 0, level); }
}

func logger_get_level(lg: int): int {
    if (lg == 0) { return LOG_LEVEL_INFO; }
    return __ak_mem_read64(lg, 0);
}

func logger_free(lg: int): void {
    if (lg != 0) { __ak_free(lg); }
}

func log_level_name(level: int): str {
    if (level <= 0) { return "DEBUG"; }
    if (level == 1) { return "INFO"; }
    if (level == 2) { return "WARN"; }
    return "ERROR";
}

func logger_emit(lg: int, level: int, tag: str, msg: str): void {
    var min_lvl = LOG_LEVEL_INFO;
    var is_json = false;
    if (lg != 0) {
        min_lvl = __ak_mem_read64(lg, 0);
        is_json = __ak_mem_read64(lg, 8) != 0;
    }
    if (level < min_lvl) { return; }
    var ts = time_now_ms();
    var lname = log_level_name(level);
    if (is_json) {
        var line = "{\"ts\":" + int_to_str(ts) + ",\"level\":\"" + lname +
                   "\",\"tag\":\"" + tag + "\",\"msg\":\"" + msg + "\"}";
        io_eprintln(line);
    } else {
        var line = "[" + int_to_str(ts) + "] [" + lname + "] [" + tag + "] " + msg;
        io_eprintln(line);
    }
}

func log_msg(level: int, tag: str, msg: str): void {
    logger_emit(0, level, tag, msg);
}

func log_info(tag: str, msg: str): void {
    logger_emit(0, LOG_LEVEL_INFO, tag, msg);
}

func log_warn(tag: str, msg: str): void {
    logger_emit(0, LOG_LEVEL_WARN, tag, msg);
}

func log_error(tag: str, msg: str): void {
    logger_emit(0, LOG_LEVEL_ERROR, tag, msg);
}
