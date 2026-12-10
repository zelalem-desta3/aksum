import "std/test";
import "../src/lib";

func main(): int {
    test_suite_begin("mathlib_unit");
    test_eq_i("5!", ml_factorial(5), 120);
    test_eq_i("gcd(48,18)", ml_gcd(48, 18), 6);
    test_eq_i("C(10,3)", ml_nCr(10, 3), 120);
    return 0;
}
