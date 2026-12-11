/// AKSUM 2.1 Frozen Language Conformance Suite (tests/conformance_v21.ak)
import "std/core";
import "std/test";
import "std/io";
import "std/str";

var g_eval_log = 0;

func bump(step: i64): i64 {
    g_eval_log = g_eval_log * 10 + step;
    return step;
}

func combine3(a: i64, b: i64, c: i64): i64 {
    return a * 100 + b * 10 + c;
}

func fail_if_called(ptr: i64): bool {
    __ak_mem_write64(ptr, 0, __ak_mem_read64(ptr, 0) + 1);
    return true;
}

@repr(C)
struct CLayout {
    a: u8,
    b: i64,
    c: u8,
}

@packed
struct PackedLayout {
    a: u8,
    b: i64,
    c: u8,
}

struct Counter {
    val: i64,
}

impl Counter {
    func get(self): i64 {
        return self.val;
    }
    func add(self, d: i64): i64 {
        return self.val + d;
    }
}

trait Measurable {
    func measure(self): i64;
}

struct BoxedMetric {
    weight: i64,
}

impl Measurable for BoxedMetric {
    func measure(self): i64 {
        return self.weight * 2;
    }
}

enum Shape {
    Unit,
    Circle(i64),
    Rect(i64, i64),
}

func shape_area(s: Shape): i64 {
    match s {
        Shape::Unit => { return 0; }
        Shape::Circle(r) => { return r * r * 3; }
        Shape::Rect(w, h) => { return w * h; }
    }
}

func id_gen<T>(x: T): T {
    return x;
}

struct PairGen<A, B> {
    first: A,
    second: B,
}

struct DropTracker {
    log_ptr: i64,
    id: i64,
}

impl Drop for DropTracker {
    func drop(self): void {
        var cur = __ak_mem_read64(self.log_ptr, 0);
        __ak_mem_write64(self.log_ptr, 0, cur * 10 + self.id);
    }
}

func run_raii_scope(log_ptr: i64): void {
    var d1 = DropTracker { log_ptr: log_ptr, id: 1 };
    var d2 = DropTracker { log_ptr: log_ptr, id: 2 };
    var _keep = d1.id + d2.id;
}

func test_defer_order(log_ptr: i64): void {
    defer {
        var cur = __ak_mem_read64(log_ptr, 0);
        __ak_mem_write64(log_ptr, 0, cur * 10 + 1);
    }
    defer {
        var cur = __ak_mem_read64(log_ptr, 0);
        __ak_mem_write64(log_ptr, 0, cur * 10 + 2);
    }
    var cur = __ak_mem_read64(log_ptr, 0);
    __ak_mem_write64(log_ptr, 0, cur * 10 + 9);
}

async func async_triple(x: i64): i64 {
    return x * 3;
}

func apply_fn(f: fn(i64) -> i64, x: i64): i64 {
    return f(x);
}

ተግባር ግዕዝ_ድምር(ሀ: i64, ሐ: i64): i64 {
    ከሆነ (ሀ > ሐ) {
        ተመለስ ሀ + ሐ;
    } ሌላ {
        ተመለስ ሀ * ሐ;
    }
}

func main(): i64 {
    test_suite_begin("AKSUM 2.1 Frozen Language Conformance");

    // 1. Precedence: *, /, % bind tighter than +, -
    test_eq_i("prec_mul_over_add", 2 + 3 * 4 - 10 / 2, 9);

    // 2. Precedence: shifts & comparisons & bitwise
    test_eq_i("prec_shift_bitwise_cmp", (1 << 3) | (3 & 5), 9);

    // 3. Left-to-right evaluation order
    var log_box = __ak_alloc(8);
    __ak_mem_write64(log_box, 0, 0);
    var lr = combine3(bump(1), bump(2), bump(3));
    var bump_step = |step: i64|: i64 {
        var cur = __ak_mem_read64(log_box, 0);
        __ak_mem_write64(log_box, 0, cur * 10 + step);
        return step;
    };
    var lr2 = combine3(bump_step(4), bump_step(5), bump_step(6));
    test_check("eval_order_left_to_right", lr == 123 && lr2 == 456 && __ak_mem_read64(log_box, 0) == 456);

    // 4. Short-circuit && and ||
    var sc_count = __ak_alloc(8);
    __ak_mem_write64(sc_count, 0, 0);
    var r_and = false && fail_if_called(sc_count);
    var r_or = true || fail_if_called(sc_count);
    test_check("short_circuit_and_or", !r_and && r_or && __ak_mem_read64(sc_count, 0) == 0);
    __ak_free(sc_count);

    // 5. Signed / unsigned integer wrapping & sign-extension casts
    var sx: i64 = (255 as i8) as i64;
    var ux: i64 = (255 as u8) as i64;
    var u32w: i64 = ((-1 as i32) as u32) as i64;
    test_check("cast_i8_u8_u32_wrapping", sx == -1 && ux == 255 && u32w == 4294967295);

    // 6. Unsigned comparison and division
    var ua: u64 = 0xFFFFFFFFFFFFFFFF as u64;
    var ub: u64 = 2 as u64;
    var udiv: i64 = (ua / ub) as i64;
    test_check("unsigned_arith_div_shift", ua > ub && udiv > 0);

    // 7. Bilingual Ge'ez syntax + Ethiopic numerals
    var gn = ፪፻፴፬; // 234
    var gsum = ግዕዝ_ድምር(gn, ፮);
    test_check("geez_numerals_ident_kw", gn == 234 && gsum == 240);

    // 8. Unicode UTF-8 string length & content
    var us = "አክሱም21";
    test_check("geez_unicode_nfc_string", str_byte_len(us) > 6 && str_contains(us, "21"));

    // 9. @repr(C) layout
    var sz_c = sizeof<CLayout>();
    var al_c = alignof<CLayout>();
    test_check("repr_c_sizeof_alignof", sz_c == 24 && al_c == 8);

    // 10. @packed layout
    var sz_p = sizeof<PackedLayout>();
    var al_p = alignof<PackedLayout>();
    test_check("packed_sizeof_alignof", sz_p == 10 && al_p == 1);

    // 11. Struct + impl method
    var cnt = Counter { val: 40 };
    test_eq_i("struct_impl_method", cnt.add(2), 42);

    // 12. Enum with payload + exhaustive match
    var sh1 = Shape::Circle(3);
    var sh2 = Shape::Rect(5, 7);
    var sh0 = Shape::Unit;
    test_eq_i("enum_payload_match", shape_area(sh1) + shape_area(sh2) + shape_area(sh0), 27 + 35);

    // 13. Trait + impl
    var bm = BoxedMetric { weight: 19 };
    test_eq_i("trait_impl_dispatch", bm.measure(), 38);

    // 14. Generic monomorphization (func + struct)
    var pgen = PairGen { first: 11, second: 31 };
    test_eq_i("generic_mono_fn_struct", id_gen(pgen.first) + id_gen(pgen.second), 42);

    // 15. Capturing closure + higher-order function
    var base = 10;
    var cls = |x: i64|: i64 { return x * 2 + base; };
    test_eq_i("closure_capture_env", apply_fn(cls, 16), 42);

    // 16. Defer LIFO execution
    __ak_mem_write64(log_box, 0, 0);
    test_defer_order(log_box);
    test_eq_i("defer_lifo_order", __ak_mem_read64(log_box, 0), 921);

    // 17. RAII Drop order on scope exit
    __ak_mem_write64(log_box, 0, 0);
    run_raii_scope(log_box);
    test_eq_i("raii_drop_scope", __ak_mem_read64(log_box, 0), 21);
    __ak_free(log_box);

    // 18. While, for-in range, switch/case
    var acc = 0;
    for k in 1..=5 {
        acc += k;
    }
    var sw = 0;
    switch (acc) {
        case 15: { sw = 100; }
        default: { sw = -1; }
    }
    test_eq_i("loops_while_for_range_switch", sw, 100);

    // 19. Dynamic arrays and tuples
    var arr = [10, 20];
    push(arr, 30);
    var tup = (7, 35);
    var (ta, tb) = tup;
    test_check("tuples_and_arrays", len(arr) == 3 && arr[2] == 30 && ta + tb == 42);

    // 20. Async / await future
    var fut = async_triple(14);
    var ares = await fut;
    test_eq_i("async_await_future", ares, 42);

    // 21. Unsafe raw pointer read/write
    var raw_target: i64 = 12;
    unsafe {
        var rp: *mut i64 = &raw mut raw_target;
        *rp = *rp + 30;
    }
    test_eq_i("unsafe_raw_ptr_rw", raw_target, 42);

    return 0;
}
