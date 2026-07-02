#include "runtime.h"
#include <stdarg.h>

void* aksum_alloc(size_t size) {
    void* ptr = malloc(size);
    if (!ptr) {
        aksum_panic("Memory allocation failed", __FILE__, __LINE__);
    }
    return ptr;
}

void aksum_free(void* ptr) {
    free(ptr);
}

int aksum_print(const char* str) {
    if (!str) return 0;
    return printf("%s", str);
}

int aksum_println(const char* str) {
    if (!str) return 0;
    return printf("%s\n", str);
}

int aksum_print_int(int64_t val) {
    return printf("%lld", (long long)val);
}

int aksum_print_float(double val) {
    return printf("%f", val);
}

void aksum_panic(const char* message, const char* file, int line) {
    fprintf(stderr, "ስህተት: %s በ %s:%d\n", message, file, line);
    abort();
}
