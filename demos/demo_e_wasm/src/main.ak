// Demo E: Dual-target WebAssembly (zero-import wasm32 + wasm32-wasi) & native x86_64 parity

@export("ak_fib")
func ak_fib(n: i32) -> i32 {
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

@export("ak_gcd")
func ak_gcd(a: i32, b: i32) -> i32 {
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

@export("ak_checksum")
func ak_checksum(seed: i64, count: i32) -> i64 {
    var h: i64 = seed;
    var i: i32 = 1;
    while i <= count {
        h = (h * 31 + (i as i64)) % 1000000007;
        i = i + 1;
    }
    return h
}

func main() -> i32 {
    var f12: i32 = ak_fib(12);
    var g: i32 = ak_gcd(144, 60);
    var cs: i64 = ak_checksum(7, 10);
    println("demo_e_wasm fib(12)=", f12, "gcd=", g, "checksum=", cs);
    return (f12 - 144 + g - 12) as i32
}
