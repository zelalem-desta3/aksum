#ifndef AKSUM_DIAG_H
#define AKSUM_DIAG_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    DIAG_ERROR = 0,
    DIAG_WARNING = 1
} DiagSeverity;

typedef enum {
    STAGE_SOURCE = 0,
    STAGE_UTF8,
    STAGE_LEXER,
    STAGE_PARSER,
    STAGE_SEMANTIC,
    STAGE_IR,
    STAGE_CODEGEN,
    STAGE_TOOLCHAIN
} DiagStage;

typedef struct {
    DiagSeverity severity;
    DiagStage stage;
    size_t line;
    size_t column;
    char *file;
    char *message;
} Diagnostic;

typedef struct {
    Diagnostic *items;
    size_t count;
    size_t capacity;
    size_t error_count;
    size_t warning_count;
    const char *default_file;
} DiagList;

void diag_list_init(DiagList *list);
void diag_list_free(DiagList *list);
void diag_add(DiagList *list, DiagSeverity severity, DiagStage stage,
              size_t line, size_t column, const char *fmt, ...);
void diag_print_all(const DiagList *list, const char *filename);
bool diag_has_errors(const DiagList *list);

#endif
