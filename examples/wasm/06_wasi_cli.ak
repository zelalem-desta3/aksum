// Example 06: WASI CLI Tool with __ak_argc / __ak_argv
// Produces identical stdout and exit code on Linux x86-64 and wasm32-wasi.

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

func parse_i64(s: str) -> i64 {
    var n: i64 = __ak_str_byte_len(s);
    var p: i64 = __ak_str_ptr(s);
    var i: i64 = 0;
    var sign: i64 = 1;
    if i < n && __ak_mem_read8(p, i) == 45 {
        sign = -1;
        i = i + 1;
    }
    var acc: i64 = 0;
    while i < n {
        var b: i64 = __ak_mem_read8(p, i);
        if b >= 48 && b <= 57 {
            acc = acc * 10 + (b - 48);
        }
        i = i + 1;
    }
    return acc * sign
}

func main() -> i32 {
    var argc: i64 = __ak_argc();
    if argc <= 1 {
        println("mode=default count=3 sum=42");
        return 0
    }
    var cmd: str = __ak_argv(1);
    if str_eq(cmd, "--sum") {
        var total: i64 = 0;
        var i: i64 = 2;
        while i < argc {
            total = total + parse_i64(__ak_argv(i));
            i = i + 1;
        }
        println("mode=sum total=", total);
        return 0
    }
    if str_eq(cmd, "--greet") && argc >= 3 {
        println("ሰላም", __ak_argv(2));
        return 0
    }
    println("unknown command:", cmd);
    return 2
}
