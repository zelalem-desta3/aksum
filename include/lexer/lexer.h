#ifndef AKSUM_LEXER_H
#define AKSUM_LEXER_H

#include <stddef.h>

typedef struct Lexer {
    const char* source;
    size_t size;
    size_t cursor;
} Lexer;

Lexer* lexer_create(const char* source, size_t size);
void lexer_destroy(Lexer* lexer);

#endif
