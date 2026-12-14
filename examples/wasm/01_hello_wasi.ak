// Example 01: Hello WASI & Ethiopic UTF-8 Support
// Demonstrates Ge'ez identifiers, UTF-8 string length/indexing, arrays, structs, and loops.

struct Greeting {
    label: str,
    repeat: i64
}

func make_banner(word: str) -> str {
    var out: str = word;
    var n: i64 = len(word);
    return out + " (chars=" + __ak_i_to_str(n) + ")"
}

func main() -> i32 {
    var msg: str = "ሰላም ለዓለም! AKSUM 3.0 WASM";
    var g = Greeting { label: msg, repeat: 2 };
    var scores = [10, 20, 30, 40];
    var total: i64 = 0;
    for i in 0..4 {
        total = total + scores[i];
    }
    println(make_banner(g.label));
    println("first=", msg[0], "second=", msg[1], "sum=", total, "scores=", scores);
    return (total - 100) as i32
}
