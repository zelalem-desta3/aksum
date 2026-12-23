#include "source.h"
#include "ak_platform.h"
#include "mem.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool source_load_file(const char *path, AksumSource *out, DiagList *diags) {
    if (!path || !out) return false;
    out->path = NULL;
    out->data = NULL;
    out->length = 0;

    FILE *f = fopen(path, "rb");
    if (!f) {
        diag_add(diags, DIAG_ERROR, STAGE_SOURCE, 0, 0,
                 "Cannot open file '%s': %s", path, strerror(errno));
        return false;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        diag_add(diags, DIAG_ERROR, STAGE_SOURCE, 0, 0,
                 "Failed to seek file '%s'", path);
        fclose(f);
        return false;
    }

    long sz = ftell(f);
    if (sz < 0) {
        diag_add(diags, DIAG_ERROR, STAGE_SOURCE, 0, 0,
                 "Failed to determine size of '%s'", path);
        fclose(f);
        return false;
    }

    if ((size_t)sz > AKSUM_MAX_SOURCE_BYTES) {
        diag_add(diags, DIAG_ERROR, STAGE_SOURCE, 0, 0,
                 "Source file '%s' exceeds maximum supported size (%u bytes)",
                 path, AKSUM_MAX_SOURCE_BYTES);
        fclose(f);
        return false;
    }

    if (fseek(f, 0, SEEK_SET) != 0) {
        diag_add(diags, DIAG_ERROR, STAGE_SOURCE, 0, 0,
                 "Failed to rewind file '%s'", path);
        fclose(f);
        return false;
    }

    size_t len = (size_t)sz;
    char *buf = (char *)ak_malloc(len + 1);
    size_t nread = len > 0 ? fread(buf, 1, len, f) : 0;
    if (nread != len && ferror(f)) {
        free(buf);
        fclose(f);
        diag_add(diags, DIAG_ERROR, STAGE_SOURCE, 0, 0,
                 "I/O error reading '%s'", path);
        return false;
    }
    buf[nread] = '\0';
    fclose(f);

    out->path = ak_strdup(path);
    out->data = buf;
    out->length = nread;
    return true;
}

bool source_from_memory(const char *path, const char *text, size_t len, AksumSource *out) {
    if (!out) return false;
    out->path = ak_strdup(path ? path : "<memory>");
    out->data = ak_strndup(text ? text : "", len);
    out->length = len;
    return true;
}

void source_free(AksumSource *src) {
    if (!src) return;
    free(src->path);
    free(src->data);
    src->path = NULL;
    src->data = NULL;
    src->length = 0;
}
