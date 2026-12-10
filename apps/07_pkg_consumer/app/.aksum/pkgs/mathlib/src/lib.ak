/// Reusable mathlib package for AKSUM

func ml_factorial(n: int): int {
    var acc = 1;
    var i = 2;
    while (i <= n) {
        acc *= i;
        i += 1;
    }
    return acc;
}

func ml_gcd(a: int, b: int): int {
    var x = a;
    var y = b;
    if (x < 0) { x = -x; }
    if (y < 0) { y = -y; }
    while (y != 0) {
        var t = x % y;
        x = y;
        y = t;
    }
    return x;
}

func ml_nCr(n: int, r: int): int {
    if (r < 0 || r > n) { return 0; }
    if (r == 0 || r == n) { return 1; }
    var k = r;
    if (k > n - k) { k = n - k; }
    var res = 1;
    var i = 0;
    while (i < k) {
        res = (res * (n - i)) / (i + 1);
        i += 1;
    }
    return res;
}
