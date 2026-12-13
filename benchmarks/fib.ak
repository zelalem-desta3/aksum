import "std/io";
import "std/str";

func fib(n: int): int {
    if (n <= 1) { return n; }
    return fib(n - 1) + fib(n - 2);
}

func main(): int {
    var r = fib(34);
    io_println("fib(34)=" + int_to_str(r));
    return 0;
}
