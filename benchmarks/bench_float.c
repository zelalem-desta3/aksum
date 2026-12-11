#include <stdint.h>
#include <stdio.h>

int main(void) {
    double sum = 0.0;
    for (int64_t i = 1; i <= 5000000; i++) {
        double x = (double)i * 0.000001;
        sum = sum + (x * x + 0.5) / (1.0 + x);
    }
    printf("%lld\n", (long long)(sum * 1000.0));
    return 0;
}
