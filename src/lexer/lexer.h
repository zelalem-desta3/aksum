#ifndef LEXER_H
#define LEXER_H

#include <stddef.h>
#include "token.h"

typedef struct {
    const char* source;
    size_t size;
    size_t cursor;
} Lexer;

Lexer* lexer_create(const char* source, size_t size);
void lexer_destroy(Lexer* lexer);
Token lexer_next_token(Lexer* lexer);

#endif
