#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

static int64_t count_primes(int64_t limit) {
    uint8_t *flags = (uint8_t *)malloc((size_t)(limit + 1));
    for (int64_t i = 0; i <= limit; i++) flags[i] = 1;
    flags[0] = 0;
    flags[1] = 0;
    for (int64_t p = 2; p * p <= limit; p++) {
        if (flags[p]) {
            for (int64_t m = p * p; m <= limit; m += p) flags[m] = 0;
        }
    }
    int64_t cnt = 0;
    for (int64_t i = 2; i <= limit; i++) {
        if (flags[i]) cnt++;
    }
    free(flags);
    return cnt;
}

int main(void) {
    int64_t total = 0;
    for (int iter = 0; iter < 10; iter++) {
        total += count_primes(200000);
    }
    printf("primes_x10=%lld\n", (long long)total);
    return 0;
}
