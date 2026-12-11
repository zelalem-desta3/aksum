import "std/io";

func main(): int {
    var acc: i64 = 0;
    var i: i64 = 0;
    while i < 20000000 {
        acc = (acc + (i * 3 + 7)) ^ (i >> 2);
        i += 1;
    }
    println(acc & 0xFFFFFFFF);
    return 0;
}
