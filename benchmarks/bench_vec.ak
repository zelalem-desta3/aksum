import "std/io";
import "std/collections";

func main(): int {
    var v = vec_new();
    var i: i64 = 0;
    while i < 200000 {
        vec_push(v, (i * 13 + 5) & 0xFFFF);
        i += 1;
    }
    var sum: i64 = 0;
    i = 0;
    while i < vec_len(v) {
        sum += vec_get(v, i);
        i += 1;
    }
    vec_free(v);
    println(sum);
    return 0;
}
