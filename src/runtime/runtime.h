#ifndef AKSUM_RUNTIME_H
#define AKSUM_RUNTIME_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void* aksum_alloc(size_t size);
void aksum_free(void* ptr);
int aksum_print(const char* str);
int aksum_println(const char* str);
int aksum_print_int(int64_t val);
int aksum_print_float(double val);
void aksum_panic(const char* message, const char* file, int line);

#endif
