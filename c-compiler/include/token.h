#ifndef AKSUM_TOKEN_H
#define AKSUM_TOKEN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    TOKEN_EOF = 0,
    TOKEN_ERROR = 1,

    /* Keywords */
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
    TOKEN_KW_IN,

    /* Literals & Identifiers */
    TOKEN_IDENTIFIER = 200,
    TOKEN_INTEGER,
    TOKEN_FLOAT,
    TOKEN_STRING,
    TOKEN_CHAR,
    TOKEN_LIFETIME,

    /* Operators */
    TOKEN_PLUS = 300,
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
    TOKEN_LESS_LESS,
    TOKEN_GREATER_GREATER,
    TOKEN_LESS_EQUAL,
    TOKEN_GREATER_EQUAL,
    TOKEN_EQUAL_EQUAL,
    TOKEN_BANG_EQUAL,
    TOKEN_LOGICAL_AND,
    TOKEN_LOGICAL_OR,

    /* Punctuation */
    TOKEN_ARROW = 400,
    TOKEN_FAT_ARROW,
    TOKEN_DOT,
    TOKEN_DOT_DOT,
    TOKEN_DOT_DOT_EQUAL,
    TOKEN_ELLIPSIS,
    TOKEN_COLON,
    TOKEN_COLON_COLON,
    TOKEN_SEMICOLON,
    TOKEN_COMMA,
    TOKEN_AT,
    TOKEN_QUESTION,
    TOKEN_LPAREN,
    TOKEN_RPAREN,
    TOKEN_LBRACE,
    TOKEN_RBRACE,
    TOKEN_LBRACKET,
    TOKEN_RBRACKET
} TokenType;

typedef enum {
    TOK_SUFFIX_NONE = 0,
    TOK_SUFFIX_I8,
    TOK_SUFFIX_U8,
    TOK_SUFFIX_I16,
    TOK_SUFFIX_U16,
    TOK_SUFFIX_I32,
    TOK_SUFFIX_U32,
    TOK_SUFFIX_I64,
    TOK_SUFFIX_U64,
    TOK_SUFFIX_F32,
    TOK_SUFFIX_F64
} TokenNumSuffix;

typedef struct {
    TokenType type;
    char *lexeme;
    size_t length;
    size_t line;
    size_t column;
    size_t position;
    int64_t int_value;
    double float_value;
    char *string_value;
    bool bool_value;
    bool is_geez_keyword;
    TokenNumSuffix num_suffix;
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t capacity;
} TokenList;

void token_list_init(TokenList *list);
void token_list_push(TokenList *list, const Token *tok);
void token_list_free(TokenList *list);

const char *token_type_name(TokenType type);
TokenType token_lookup_keyword(const char *str, size_t len, bool *is_geez);

#endif
