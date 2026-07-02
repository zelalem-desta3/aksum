#ifndef AKSUM_LEXER_H
#define AKSUM_LEXER_H

#include "token.h"
#include "unicode.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char* source;
    size_t source_length;
    size_t position;
    size_t line;
    size_t column;
    size_t token_start;
    size_t token_start_line;
    size_t token_start_column;
    bool had_error;
    bool panic_mode;
    Token current;
    Token previous;
} Lexer;

Lexer* lexer_create(const char* source, size_t length);
void lexer_destroy(Lexer* lexer);
bool lexer_next_token(Lexer* lexer, Token* token);
void lexer_reset(Lexer* lexer);
void lexer_skip_whitespace(Lexer* lexer);
void lexer_error(Lexer* lexer, const char* message, ...);
void lexer_sync(Lexer* lexer);

#endif
