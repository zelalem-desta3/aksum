// Example 02: Exportable Pure Math Library Module (wasm32 & wasm32-wasi)
// Exports typed functions callable from JS or other WASM hosts without WASI imports.

@export("fib")
func fib(n: i32) -> i32 {
    if n <= 1 { return n }
    var a: i32 = 0;
    var b: i32 = 1;
    var i: i32 = 2;
    while i <= n {
        var next: i32 = a + b;
        a = b;
        b = next;
        i = i + 1;
    }
    return b
}

@export("gcd")
func gcd(a: i32, b: i32) -> i32 {
    var x: i32 = a;
    var y: i32 = b;
    if x < 0 { x = -x; }
    if y < 0 { y = -y; }
    while y != 0 {
        var t: i32 = x % y;
        x = y;
        y = t;
    }
    return x
}

@export("clamp_i32")
func clamp_i32(v: i32, lo: i32, hi: i32) -> i32 {
    if v < lo { return lo }
    if v > hi { return hi }
    return v
}

@export("hypot2")
func hypot2(dx: f64, dy: f64) -> f64 {
    return __ak_sqrt(dx * dx + dy * dy)
}

@export("sum_i64")
func sum_i64(a: i64, b: i64) -> i64 {
    return a + b
}

func main() -> i32 {
    var f10: i32 = fib(10);
    var g: i32 = gcd(84, 36);
    var c: i32 = clamp_i32(150, 0, 100);
    var h: f64 = hypot2(3.0, 4.0);
    var s: i64 = sum_i64(10000000000, 23456);
    println("fib(10)=", f10, "gcd=", g, "clamp=", c, "hypot=", h, "sum64=", s);
    return (f10 - 55 + g - 12 + c - 100) as i32
}
