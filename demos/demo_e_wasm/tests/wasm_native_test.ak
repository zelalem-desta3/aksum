import "std/test";

func fib_check(n: i32) -> i32 {
    if n <= 1 { return n }
    var a: i32 = 0;
    var b: i32 = 1;
    var i: i32 = 2;
    while i <= n {
        var nxt: i32 = a + b;
        a = b;
        b = nxt;
        i = i + 1;
    }
    return b
}

func main(): int {
    test_suite_begin("demo_e_wasm_native");
    test_eq_i("fib_12", fib_check(12) as i64, 144);
    return 0;
}
