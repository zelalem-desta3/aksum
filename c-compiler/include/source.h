#ifndef AKSUM_SOURCE_H
#define AKSUM_SOURCE_H

#include "diag.h"
#include <stdbool.h>
#include <stddef.h>

#define AKSUM_MAX_SOURCE_BYTES (16u * 1024u * 1024u)

typedef struct {
    char *path;
    char *data;
    size_t length;
} AksumSource;

bool source_load_file(const char *path, AksumSource *out, DiagList *diags);
bool source_from_memory(const char *path, const char *text, size_t len, AksumSource *out);
void source_free(AksumSource *src);

#endif
