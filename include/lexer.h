#ifndef AKSUM_LEXER_H
#define AKSUM_LEXER_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum {
    TOKEN_EOF = 0,
    TOKEN_ERROR,
    
    // Keywords (ግዕዝ)
    TOKEN_KW_IF,       // ከሆነ
    TOKEN_KW_ELSE,     // ሌላ
    TOKEN_KW_FOR,      // ለ
    TOKEN_KW_WHILE,    // እስከ
    TOKEN_KW_RETURN,   // ተመለስ
    TOKEN_KW_FUNC,     // ተግባር
    TOKEN_KW_STRUCT,   // መዋቅር
    TOKEN_KW_VAR,      // ለውጥ
    TOKEN_KW_CONST,    // ቋሚ
    
    // Literals & Identifiers
    TOKEN_IDENTIFIER,
    TOKEN_INTEGER,
    TOKEN_STRING,
    
    // Operators & Punctuation
    TOKEN_PLUS,        // +
    TOKEN_MINUS,       // -
    TOKEN_STAR,        // *
    TOKEN_SLASH,       // /
    TOKEN_EQUAL,       // =
    TOKEN_COLON,       // :
    TOKEN_LPAREN,      // (
    TOKEN_RPAREN,      // )
    TOKEN_LBRACE,      // {
    TOKEN_RBRACE       // }
} TokenType;

typedef struct {
    TokenType type;
    const char* start;
    size_t length;
    size_t line;
    size_t column;
} Token;

typedef struct {
    const char* source;
    size_t source_length;
    size_t position;
    size_t line;
    size_t column;
} Lexer;

Lexer lexer_init(const char* source, size_t length);
bool lexer_next_token(Lexer* lexer, Token* token);

#endif
