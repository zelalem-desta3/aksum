import "std/io";
import "std/str";
import "mathlib";

func main(): int {
    var f6 = ml_factorial(6);
    var g = ml_gcd(84, 36);
    var c = ml_nCr(8, 3);
    io_println("mathlib: 6!=" + int_to_str(f6) + " gcd(84,36)=" + int_to_str(g) + " C(8,3)=" + int_to_str(c));
    if (f6 != 720 || g != 12 || c != 56) {
        return 1;
    }
    return 0;
}
