#include <stdint.h>
#include <stdio.h>

int main(void) {
    int64_t acc = 0;
    for (int64_t i = 0; i < 20000000; i++) {
        acc = (acc + (i * 3 + 7)) ^ (i >> 2);
    }
    printf("%lld\n", (long long)(acc & 0xFFFFFFFFLL));
    return 0;
}
