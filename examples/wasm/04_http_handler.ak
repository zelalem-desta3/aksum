// Example 04: Pure-AKSUM HTTP/1.1 Request Parser & Router
// Runs identically on wasm32-wasi and native x86-64.

struct HttpRequest {
    method: str,
    target: str,
    body: str
}

struct HttpResponse {
    status: i64,
    status_text: str,
    body: str
}

func slice_bytes(s: str, start: i64, end: i64) -> str {
    var len_s: i64 = __ak_str_byte_len(s);
    var lo: i64 = start;
    var hi: i64 = end;
    if lo < 0 { lo = 0; }
    if hi > len_s { hi = len_s; }
    if hi <= lo { return "" }
    var n: i64 = hi - lo;
    var out: i64 = __ak_alloc(n + 1);
    var src_p: i64 = __ak_str_ptr(s);
    var i: i64 = 0;
    while i < n {
        __ak_mem_write8(out, i, __ak_mem_read8(src_p, lo + i));
        i = i + 1;
    }
    __ak_mem_write8(out, n, 0);
    return __ak_ptr_to_str(out)
}

func str_eq(a: str, b: str) -> bool {
    var la: i64 = __ak_str_byte_len(a);
    var lb: i64 = __ak_str_byte_len(b);
    if la != lb { return false }
    var pa: i64 = __ak_str_ptr(a);
    var pb: i64 = __ak_str_ptr(b);
    var i: i64 = 0;
    while i < la {
        if __ak_mem_read8(pa, i) != __ak_mem_read8(pb, i) { return false }
        i = i + 1;
    }
    return true
}

func find_byte(s: str, target: i64, start: i64) -> i64 {
    var n: i64 = __ak_str_byte_len(s);
    var p: i64 = __ak_str_ptr(s);
    var i: i64 = start;
    while i < n {
        if __ak_mem_read8(p, i) == target { return i }
        i = i + 1;
    }
    return -1
}

func starts_with(s: str, prefix: str) -> bool {
    var ls: i64 = __ak_str_byte_len(s);
    var lp: i64 = __ak_str_byte_len(prefix);
    if ls < lp { return false }
    var ps: i64 = __ak_str_ptr(s);
    var pp: i64 = __ak_str_ptr(prefix);
    var i: i64 = 0;
    while i < lp {
        if __ak_mem_read8(ps, i) != __ak_mem_read8(pp, i) { return false }
        i = i + 1;
    }
    return true
}

func find_body_offset(raw: str) -> i64 {
    var n: i64 = __ak_str_byte_len(raw);
    var p: i64 = __ak_str_ptr(raw);
    var i: i64 = 0;
    while i + 3 < n {
        if __ak_mem_read8(p, i) == 13 && __ak_mem_read8(p, i + 1) == 10 &&
           __ak_mem_read8(p, i + 2) == 13 && __ak_mem_read8(p, i + 3) == 10 {
            return i + 4
        }
        i = i + 1;
    }
    return n
}

func parse_int_from(s: str, start: i64) -> i64 {
    var n: i64 = __ak_str_byte_len(s);
    var p: i64 = __ak_str_ptr(s);
    var i: i64 = start;
    var sign: i64 = 1;
    if i < n && __ak_mem_read8(p, i) == 45 {
        sign = -1;
        i = i + 1;
    }
    var val: i64 = 0;
    while i < n {
        var b: i64 = __ak_mem_read8(p, i);
        if b < 48 || b > 57 { return val * sign }
        val = val * 10 + (b - 48);
        i = i + 1;
    }
    return val * sign
}

func parse_query_int(query: str, key: str) -> Option<i64> {
    var qlen: i64 = __ak_str_byte_len(query);
    var klen: i64 = __ak_str_byte_len(key);
    var qp: i64 = __ak_str_ptr(query);
    var kp: i64 = __ak_str_ptr(key);
    var i: i64 = 0;
    while i < qlen {
        var matched: bool = (i + klen < qlen) && (__ak_mem_read8(qp, i + klen) == 61);
        if matched {
            var j: i64 = 0;
            while j < klen {
                if __ak_mem_read8(qp, i + j) != __ak_mem_read8(kp, j) {
                    matched = false;
                }
                j = j + 1;
            }
        }
        if matched {
            return Some(parse_int_from(query, i + klen + 1))
        }
        // Advance past '&' (38)
        while i < qlen && __ak_mem_read8(qp, i) != 38 {
            i = i + 1;
        }
        i = i + 1;
    }
    return None
}

func parse_http_request(raw: str) -> Result<HttpRequest, str> {
    var sp1: i64 = find_byte(raw, 32, 0);
    if sp1 <= 0 { return Err("missing method") }
    var sp2: i64 = find_byte(raw, 32, sp1 + 1);
    if sp2 <= sp1 { return Err("missing target") }
    var method: str = slice_bytes(raw, 0, sp1);
    var target: str = slice_bytes(raw, sp1 + 1, sp2);
    var body_off: i64 = find_body_offset(raw);
    var body: str = slice_bytes(raw, body_off, __ak_str_byte_len(raw));
    return Ok(HttpRequest { method: method, target: target, body: body })
}

func route_request(req: HttpRequest) -> HttpResponse {
    var qmark: i64 = find_byte(req.target, 63, 0);
    var path: str = req.target;
    var query: str = "";
    if qmark >= 0 {
        path = slice_bytes(req.target, 0, qmark);
        query = slice_bytes(req.target, qmark + 1, __ak_str_byte_len(req.target));
    }
    if str_eq(req.method, "GET") && str_eq(path, "/health") {
        return HttpResponse { status: 200, status_text: "OK", body: "{\"status\":\"ok\"}" }
    }
    if str_eq(req.method, "GET") && str_eq(path, "/api/sum") {
        var a: i64 = match parse_query_int(query, "a") {
            Some(v) => v,
            None => 0
        };
        var b: i64 = match parse_query_int(query, "b") {
            Some(v) => v,
            None => 0
        };
        var total: i64 = a + b;
        return HttpResponse { status: 200, status_text: "OK", body: "{\"sum\":" + __ak_i_to_str(total) + "}" }
    }
    if str_eq(req.method, "POST") && str_eq(path, "/api/echo") {
        return HttpResponse { status: 200, status_text: "OK", body: req.body }
    }
    return HttpResponse { status: 404, status_text: "Not Found", body: "{\"error\":\"not_found\"}" }
}

func handle_raw(raw: str) -> i64 {
    var parsed = parse_http_request(raw);
    return match parsed {
        Ok(req) => {
            var res = route_request(req);
            println("HTTP/1.1", res.status, res.status_text, "body=", res.body);
            res.status
        },
        Err(err) => {
            println("HTTP/1.1 400 Bad Request err=", err);
            400
        }
    }
}

func main() -> i32 {
    var s1: i64 = handle_raw("GET /health HTTP/1.1\r\nHost: localhost\r\n\r\n");
    var s2: i64 = handle_raw("GET /api/sum?a=15&b=27 HTTP/1.1\r\nHost: localhost\r\n\r\n");
    var s3: i64 = handle_raw("POST /api/echo HTTP/1.1\r\nContent-Length: 10\r\n\r\nhello-ak30");
    var s4: i64 = handle_raw("GET /missing HTTP/1.1\r\nHost: localhost\r\n\r\n");
    return (s1 - 200 + s2 - 200 + s3 - 200 + s4 - 404) as i32
}
