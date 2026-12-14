// Example 03: Pure-AKSUM JSON Tokenizer / Recursive-Descent Array+Object Parser
// Runs identically under wasm32-wasi and native x86-64.

struct JsonStats {
    keys: i64,
    sum: i64,
    bool_count: i64
}

func is_digit_byte(b: i64) -> bool {
    return b >= 48 && b <= 57
}

func parse_json_summary(src: str) -> Result<JsonStats, str> {
    var p: i64 = __ak_str_ptr(src);
    var n: i64 = __ak_str_byte_len(src);
    var i: i64 = 0;
    var depth: i64 = 0;
    var keys: i64 = 0;
    var sum: i64 = 0;
    var bools: i64 = 0;

    while i < n {
        var b: i64 = __ak_mem_read8(p, i);
        if b == 123 || b == 91 {
            // '{' or '['
            depth = depth + 1;
            i = i + 1;
        } else if b == 125 || b == 93 {
            // '}' or ']'
            depth = depth - 1;
            if depth < 0 { return Err("unbalanced closing bracket") }
            i = i + 1;
        } else if b == 34 {
            // '"'
            i = i + 1;
            while i < n && __ak_mem_read8(p, i) != 34 {
                i = i + 1;
            }
            if i >= n { return Err("unterminated string") }
            i = i + 1;
            // Skip spaces/tabs to check for ':' indicating an object key
            var j: i64 = i;
            while j < n && (__ak_mem_read8(p, j) == 32 || __ak_mem_read8(p, j) == 9) {
                j = j + 1;
            }
            if j < n && __ak_mem_read8(p, j) == 58 {
                keys = keys + 1;
            }
        } else if is_digit_byte(b) || b == 45 {
            // digit or '-'
            var neg: i64 = 1;
            if b == 45 {
                neg = -1;
                i = i + 1;
                if i >= n || !is_digit_byte(__ak_mem_read8(p, i)) {
                    return Err("invalid negative number")
                }
            }
            var val: i64 = 0;
            while i < n && is_digit_byte(__ak_mem_read8(p, i)) {
                val = val * 10 + (__ak_mem_read8(p, i) - 48);
                i = i + 1;
            }
            sum = sum + val * neg;
        } else if b == 116 && i + 3 < n &&
                  __ak_mem_read8(p, i + 1) == 114 &&
                  __ak_mem_read8(p, i + 2) == 117 &&
                  __ak_mem_read8(p, i + 3) == 101 {
            // "true"
            bools = bools + 1;
            i = i + 4;
        } else if b == 102 && i + 4 < n &&
                  __ak_mem_read8(p, i + 1) == 97 &&
                  __ak_mem_read8(p, i + 2) == 108 &&
                  __ak_mem_read8(p, i + 3) == 115 &&
                  __ak_mem_read8(p, i + 4) == 101 {
            // "false"
            bools = bools + 1;
            i = i + 5;
        } else {
            i = i + 1;
        }
    }
    if depth != 0 { return Err("unclosed JSON container") }
    return Ok(JsonStats { keys: keys, sum: sum, bool_count: bools })
}

func summarize(src: str) -> Result<i64, str> {
    var st = parse_json_summary(src)?;
    println("json keys=", st.keys, "sum=", st.sum, "bools=", st.bool_count);
    return Ok(st.sum + st.keys + st.bool_count)
}

func main() -> i32 {
    var payload: str = "{\"ok\": true, \"count\": 3, \"vals\": [10, 20, 30, -5]}";
    var r = summarize(payload);
    var total: i64 = match r {
        Ok(v) => v,
        Err(msg) => {
            println("parse error:", msg);
            -1
        }
    };
    var bad = parse_json_summary("{\"broken\": [1, 2}");
    var bad_code: i64 = match bad {
        Ok(_) => 0,
        Err(_e) => 1
    };
    println("bad_rejected=", bad_code);
    // expected: keys=3, sum=58, bools=1 => total=62; bad_code=1
    return (total - 62 + bad_code - 1) as i32
}
