#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    size_t cap = 64, len = 0;
    int64_t *v = (int64_t *)malloc(cap * sizeof(int64_t));
    for (int64_t i = 0; i < 200000; i++) {
        if (len == cap) {
            cap *= 2;
            v = (int64_t *)realloc(v, cap * sizeof(int64_t));
        }
        v[len++] = (i * 13 + 5) & 0xFFFF;
    }
    int64_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += v[i];
    free(v);
    printf("%lld\n", (long long)sum);
    return 0;
}
