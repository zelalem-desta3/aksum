import "std/io";
import "std/str";

func count_primes(limit: int): int {
    var flags = __ak_alloc(limit + 1);
    var i = 0;
    while (i <= limit) {
        __ak_mem_write8(flags, i, 1);
        i += 1;
    }
    __ak_mem_write8(flags, 0, 0);
    __ak_mem_write8(flags, 1, 0);

    var p = 2;
    while (p * p <= limit) {
        if (__ak_mem_read8(flags, p) != 0) {
            var m = p * p;
            while (m <= limit) {
                __ak_mem_write8(flags, m, 0);
                m += p;
            }
        }
        p += 1;
    }

    var cnt = 0;
    i = 2;
    while (i <= limit) {
        if (__ak_mem_read8(flags, i) != 0) { cnt += 1; }
        i += 1;
    }
    __ak_free(flags);
    return cnt;
}

func main(): int {
    var total = 0;
    var iter = 0;
    while (iter < 10) {
        total += count_primes(200000);
        iter += 1;
    }
    io_println("primes_x10=" + int_to_str(total));
    return 0;
}
