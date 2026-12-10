/// AKSUM Standard Library: math
/// Integer and floating-point mathematical functions.

func math_pi(): float { return 3.141592653589793; }
func math_e(): float { return 2.718281828459045; }

func math_abs_i(x: int): int {
    if (x < 0) { return -x; }
    return x;
}

func math_min_i(a: int, b: int): int {
    if (a < b) { return a; }
    return b;
}

func math_max_i(a: int, b: int): int {
    if (a > b) { return a; }
    return b;
}

func math_clamp_i(v: int, lo: int, hi: int): int {
    if (v < lo) { return lo; }
    if (v > hi) { return hi; }
    return v;
}

func math_gcd(a: int, b: int): int {
    var x = math_abs_i(a);
    var y = math_abs_i(b);
    while (y != 0) {
        var t = x % y;
        x = y;
        y = t;
    }
    return x;
}

func math_pow_i(base: int, exp: int): int {
    if (exp < 0) { return 0; }
    var res = 1;
    var b = base;
    var e = exp;
    while (e > 0) {
        if ((e & 1) != 0) {
            res *= b;
        }
        b *= b;
        e = e >> 1;
    }
    return res;
}

func math_abs_f(x: float): float {
    if (x < 0.0) { return -x; }
    return x;
}

func math_sqrt(x: float): float {
    return __ak_sqrt(x);
}

func math_f_to_i(x: float): int {
    return __ak_f_to_i(x);
}

func math_i_to_f(x: int): float {
    return __ak_i_to_f(x);
}

func math_floor(x: float): float {
    var t = __ak_f_to_i(x);
    var f = __ak_i_to_f(t);
    if (x < 0.0 && f > x) {
        return f - 1.0;
    }
    return f;
}

func math_ceil(x: float): float {
    var t = __ak_f_to_i(x);
    var f = __ak_i_to_f(t);
    if (x > 0.0 && f < x) {
        return f + 1.0;
    }
    return f;
}

func math_round(x: float): float {
    if (x >= 0.0) {
        return math_floor(x + 0.5);
    }
    return math_ceil(x - 0.5);
}

func math_pow_f(base: float, exp: int): float {
    if (exp == 0) { return 1.0; }
    var neg = exp < 0;
    var e = exp;
    if (neg) { e = -e; }
    var res = 1.0;
    var b = base;
    while (e > 0) {
        if ((e & 1) != 0) {
            res = res * b;
        }
        b = b * b;
        e = e >> 1;
    }
    if (neg) { return 1.0 / res; }
    return res;
}

func math_sin(x: float): float {
    var two_pi = 6.283185307179586;
    var pi = 3.141592653589793;
    var v = x;
    while (v > pi) { v = v - two_pi; }
    while (v < -pi) { v = v + two_pi; }
    var term = v;
    var sum = v;
    var x2 = v * v;
    var n = 1;
    while (n <= 9) {
        var denom = __ak_i_to_f((2 * n) * (2 * n + 1));
        term = -term * x2 / denom;
        sum = sum + term;
        n += 1;
    }
    return sum;
}

func math_cos(x: float): float {
    return math_sin(x + 1.5707963267948966);
}
