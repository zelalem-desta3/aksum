import "std/io";

func main(): int {
    var sum: f64 = 0.0;
    var i: i64 = 1;
    while i <= 5000000 {
        var x: f64 = (i as f64) * 0.000001;
        sum = sum + (x * x + 0.5) / (1.0 + x);
        i += 1;
    }
    println((sum * 1000.0) as i64);
    return 0;
}
