import "std/io";
import "std/str";

func fib(n: int): int {
    if (n <= 1) { return n; }
    return fib(n - 1) + fib(n - 2);
}

func main(): int {
    var i = 0;
    while (i <= 10) {
        io_println("fib(" + int_to_str(i) + ") = " + int_to_str(fib(i)));
        i += 1;
    }
    return 0;
}
