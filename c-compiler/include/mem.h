#ifndef AKSUM_MEM_H
#define AKSUM_MEM_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline void *ak_malloc(size_t sz) {
    void *p = malloc(sz == 0 ? 1 : sz);
    if (!p) {
        fprintf(stderr, "aksum: fatal out of memory (%zu bytes)\n", sz);
        abort();
    }
    return p;
}

static inline void *ak_calloc(size_t count, size_t sz) {
    void *p = calloc(count == 0 ? 1 : count, sz == 0 ? 1 : sz);
    if (!p) {
        fprintf(stderr, "aksum: fatal out of memory (%zu x %zu bytes)\n", count, sz);
        abort();
    }
    return p;
}

static inline void *ak_realloc(void *ptr, size_t sz) {
    void *p = realloc(ptr, sz == 0 ? 1 : sz);
    if (!p) {
        fprintf(stderr, "aksum: fatal out of memory on realloc (%zu bytes)\n", sz);
        abort();
    }
    return p;
}

static inline char *ak_strndup(const char *s, size_t n) {
    char *out = (char *)ak_malloc(n + 1);
    if (n > 0 && s) memcpy(out, s, n);
    out[n] = '\0';
    return out;
}

static inline char *ak_strdup(const char *s) {
    if (!s) return ak_strndup("", 0);
    return ak_strndup(s, strlen(s));
}

#endif
