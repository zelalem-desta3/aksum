#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// These are the functions the compiler calls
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

int aksum_print_int(long long val) {
    return printf("%lld", val);
}

int aksum_print_float(double val) {
    return printf("%f", val);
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

void aksum_panic(const char* msg, const char* file, int line) {
    fprintf(stderr, "ስህተት: %s በ %s:%d\n", msg, file, line);
    abort();
}

// The entry point - the assembly calls this
int aksum_main(void);
// The real main - calls aksum_main
int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    return aksum_main();
}
