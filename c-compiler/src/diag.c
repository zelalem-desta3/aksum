#include "diag.h"
#include "mem.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static const char *stage_name(DiagStage stage) {
    switch (stage) {
        case STAGE_SOURCE: return "source";
        case STAGE_UTF8: return "utf8";
        case STAGE_LEXER: return "lexer";
        case STAGE_PARSER: return "parser";
        case STAGE_SEMANTIC: return "semantic";
        case STAGE_IR: return "ir";
        case STAGE_CODEGEN: return "codegen";
        case STAGE_TOOLCHAIN: return "toolchain";
        default: return "compiler";
    }
}

void diag_list_init(DiagList *list) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
    list->error_count = 0;
    list->warning_count = 0;
    list->default_file = NULL;
}

void diag_list_free(DiagList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].file);
        free(list->items[i].message);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
    list->error_count = 0;
    list->warning_count = 0;
    list->default_file = NULL;
}

void diag_add(DiagList *list, DiagSeverity severity, DiagStage stage,
              size_t line, size_t column, const char *fmt, ...) {
    if (!list) return;
    if (list->count == list->capacity) {
        size_t new_cap = list->capacity == 0 ? 16 : list->capacity * 2;
        list->items = (Diagnostic *)ak_realloc(list->items, new_cap * sizeof(Diagnostic));
        list->capacity = new_cap;
    }

    va_list args;
    va_start(args, fmt);
    va_list args_copy;
    va_copy(args_copy, args);
    int needed = vsnprintf(NULL, 0, fmt, args_copy);
    va_end(args_copy);

    char *msg = (char *)ak_malloc((size_t)(needed < 0 ? 0 : needed) + 1);
    if (needed >= 0) {
        vsnprintf(msg, (size_t)needed + 1, fmt, args);
    } else {
        msg[0] = '\0';
    }
    va_end(args);

    Diagnostic *d = &list->items[list->count++];
    d->severity = severity;
    d->stage = stage;
    d->line = line;
    d->column = column;
    d->file = (list->default_file && list->default_file[0]) ? ak_strdup(list->default_file) : NULL;
    d->message = msg;

    if (severity == DIAG_ERROR) list->error_count++;
    else list->warning_count++;
}

void diag_print_all(const DiagList *list, const char *filename) {
    if (!list) return;
    const char *fallback = filename ? filename : "<input>";
    for (size_t i = 0; i < list->count; i++) {
        const Diagnostic *d = &list->items[i];
        const char *file = (d->file && d->file[0]) ? d->file : fallback;
        fprintf(stderr, "%s:%zu:%zu: %s [%s]: %s\n",
                file, d->line, d->column,
                d->severity == DIAG_ERROR ? "error" : "warning",
                stage_name(d->stage), d->message);
    }
}

bool diag_has_errors(const DiagList *list) {
    return list && list->error_count > 0;
}
