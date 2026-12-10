import "std/test";
import "mathlib";

func main(): int {
    test_suite_begin("pkg_consumer_unit");
    test_eq_i("factorial 6", ml_factorial(6), 720);
    test_eq_i("gcd", ml_gcd(84, 36), 12);
    test_eq_i("nCr", ml_nCr(8, 3), 56);
    return 0;
}
