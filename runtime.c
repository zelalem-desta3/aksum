#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

int aksum_print(const char* str) {
    if (!str) return 0;
    return fwrite(str, 1, strlen(str), stdout);
}

int aksum_println(const char* str) {
    if (!str) return 0;
    int result = aksum_print(str);
    result += putchar('\n');
    fflush(stdout);
    return result;
}

int aksum_print_int(int64_t val) {
    return printf("%lld", (long long)val);
}

void* aksum_alloc(size_t size) {
    void* ptr = malloc(size);
    if (!ptr) {
        fprintf(stderr, "Memory allocation failed\n");
        exit(1);
    }
    return ptr;
}

void aksum_free(void* ptr) {
    if (ptr) free(ptr);
}
