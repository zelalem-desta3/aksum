import "std/test";

extern "C" {
    func sqrt(x: f64) -> f64;
    func cos(x: f64) -> f64;
}

@repr(C)
struct PairC {
    a: i32,
    b: i64,
}

@packed
struct PackedPair {
    a: i8,
    b: i64,
}

func main(): int {
    test_suite_begin("c_ffi_unit");
    var p = PairC { a: 7, b: 99 };
    var pk = PackedPair { a: 3 as i8, b: 123 };
    unsafe {
        var off_b = (&raw p.b as i64) - (&raw p.a as i64);
        var pk_off_b = (&raw pk.b as i64) - (&raw pk.a as i64);
        test_eq_i("repr_c_aligned_off", off_b as int, 8);
        test_eq_i("packed_off", pk_off_b as int, 1);
        var s = sqrt(144.0);
        var c = cos(0.0);
        test_check("libm_sqrt_cos", s > 11.99 && s < 12.01 && c > 0.99 && c < 1.01);
    }
    return 0;
}
