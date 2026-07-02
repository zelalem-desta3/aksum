#ifndef AKSUM_TOKEN_H
#define AKSUM_TOKEN_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    TOKEN_EOF = 0,
    TOKEN_ERROR = 1,
    
    TOKEN_KW_IF = 100,
    TOKEN_KW_ELSE,
    TOKEN_KW_FOR,
    TOKEN_KW_WHILE,
    TOKEN_KW_RETURN,
    TOKEN_KW_FUNC,
    TOKEN_KW_STRUCT,
    TOKEN_KW_VAR,
    TOKEN_KW_CONST,
    TOKEN_KW_TYPE,
    TOKEN_KW_ENUM,
    TOKEN_KW_UNION,
    TOKEN_KW_BREAK,
    TOKEN_KW_CONTINUE,
    TOKEN_KW_SWITCH,
    TOKEN_KW_CASE,
    TOKEN_KW_DEFAULT,
    TOKEN_KW_TRUE,
    TOKEN_KW_FALSE,
    TOKEN_KW_VOID,
    TOKEN_KW_DEFER,
    TOKEN_KW_IMPORT,
    TOKEN_KW_DATA,
    TOKEN_KW_MUT,
    TOKEN_KW_AS,
    TOKEN_KW_WITH,
    TOKEN_KW_IN,
    TOKEN_KW_OUT,
    
    TOKEN_IDENTIFIER,
    TOKEN_INTEGER,
    TOKEN_FLOAT,
    TOKEN_STRING,
    TOKEN_CHAR,
    TOKEN_RAW_STRING,
    
    TOKEN_PLUS,
    TOKEN_MINUS,
    TOKEN_STAR,
    TOKEN_SLASH,
    TOKEN_PERCENT,
    TOKEN_AMPERSAND,
    TOKEN_PIPE,
    TOKEN_CARET,
    TOKEN_TILDE,
    TOKEN_LESS,
    TOKEN_GREATER,
    TOKEN_EQUAL,
    TOKEN_BANG,
    TOKEN_PLUS_EQUAL,
    TOKEN_MINUS_EQUAL,
    TOKEN_STAR_EQUAL,
    TOKEN_SLASH_EQUAL,
    TOKEN_PERCENT_EQUAL,
    TOKEN_AMPERSAND_EQUAL,
    TOKEN_PIPE_EQUAL,
    TOKEN_CARET_EQUAL,
    TOKEN_LESS_LESS,
    TOKEN_GREATER_GREATER,
    TOKEN_LESS_EQUAL,
    TOKEN_GREATER_EQUAL,
    TOKEN_EQUAL_EQUAL,
    TOKEN_BANG_EQUAL,
    TOKEN_LOGICAL_AND,
    TOKEN_LOGICAL_OR,
    
    TOKEN_ARROW,
    TOKEN_DOT,
    TOKEN_DOT_DOT,
    TOKEN_DOT_DOT_EQUAL,
    TOKEN_COLON,
    TOKEN_SEMICOLON,
    TOKEN_COMMA,
    
    TOKEN_LPAREN,
    TOKEN_RPAREN,
    TOKEN_LBRACE,
    TOKEN_RBRACE,
    TOKEN_LBRACKET,
    TOKEN_RBRACKET,
    TOKEN_HASH,
    TOKEN_AT,
    TOKEN_DOLLAR,
    TOKEN_QUESTION
} TokenType;

typedef struct {
    TokenType type;
    const char* start;
    size_t length;
    size_t line;
    size_t column;
    size_t position;
    
    union {
        int64_t int_value;
        double float_value;
        const char* string_value;
        uint32_t char_value;
        bool bool_value;
    };
} Token;

bool token_is_keyword(TokenType type);
const char* token_type_name(TokenType type);
const char* token_keyword_geez(TokenType type);
TokenType token_keyword_from_geez(const char* str, size_t len);

#endif
