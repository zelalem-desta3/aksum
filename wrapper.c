#include <stdio.h>

// Forward declarations
int aksum_main(void);

int main() {
    return aksum_main();
}

// AKSUM runtime functions (stubs)
int aksum_print(const char* s) { return printf("%s", s); }
int aksum_println(const char* s) { return printf("%s\n", s); }
int aksum_print_int(long long v) { return printf("%lld", v); }
