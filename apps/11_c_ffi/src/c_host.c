#include <math.h>
#include <stdio.h>
#include "akffi.h"

int main(void) {
    Vec2C a = {3.0, 4.0};
    Vec2C b = {2.0, 5.0};
    double d = ak_vec2_dot(&a, &b);
    long long c1 = ak_clamp_i64(150, 0, 100);
    long long c2 = ak_clamp_i64(-5, 0, 100);
    if (fabs(d - 26.0) > 1e-9 || c1 != 100 || c2 != 0) {
        fprintf(stderr, "C host FFI check failed: d=%.2f c1=%lld c2=%lld\n", d, c1, c2);
        return 1;
    }
    printf("C host -> AKSUM libakffi.so OK (dot=%.1f, clamp=%lld,%lld)\n", d, c1, c2);
    return 0;
}
