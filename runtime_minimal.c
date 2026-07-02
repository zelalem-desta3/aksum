#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int aksum_print(const char* str) { return printf("%s", str); }
int aksum_println(const char* str) { return puts(str); }
void* aksum_alloc(size_t size) { return malloc(size); }
void aksum_free(void* ptr) { free(ptr); }
