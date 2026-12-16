#include "token.h"
#include "mem.h"
#include <string.h>

typedef struct {
    const char *text;
    TokenType type;
    bool is_geez;
} KeywordEntry;

/* Uses strcmp against exact string literals (fixes original C token.c hardcoded-byte-length bug). */
static const KeywordEntry KEYWORD_TABLE[] = {
    /* English */
    {"func", TOKEN_KW_FUNC, false},
    {"fn", TOKEN_KW_FUNC, false},
    {"if", TOKEN_KW_IF, false},
    {"else", TOKEN_KW_ELSE, false},
    {"for", TOKEN_KW_FOR, false},
    {"while", TOKEN_KW_WHILE, false},
    {"return", TOKEN_KW_RETURN, false},
    {"struct", TOKEN_KW_STRUCT, false},
    {"var", TOKEN_KW_VAR, false},
    {"let", TOKEN_KW_VAR, false},
    {"const", TOKEN_KW_CONST, false},
    {"type", TOKEN_KW_TYPE, false},
    {"enum", TOKEN_KW_ENUM, false},
    {"union", TOKEN_KW_UNION, false},
    {"break", TOKEN_KW_BREAK, false},
    {"continue", TOKEN_KW_CONTINUE, false},
    {"switch", TOKEN_KW_SWITCH, false},
    {"case", TOKEN_KW_CASE, false},
    {"default", TOKEN_KW_DEFAULT, false},
    {"true", TOKEN_KW_TRUE, false},
    {"false", TOKEN_KW_FALSE, false},
    {"void", TOKEN_KW_VOID, false},
    {"defer", TOKEN_KW_DEFER, false},
    {"import", TOKEN_KW_IMPORT, false},
    {"in", TOKEN_KW_IN, false},

    /* Ge'ez */
    {"ከሆነ", TOKEN_KW_IF, true},
    {"ሌላ", TOKEN_KW_ELSE, true},
    {"ለ", TOKEN_KW_FOR, true},
    {"እስከ", TOKEN_KW_WHILE, true},
    {"ተመለስ", TOKEN_KW_RETURN, true},
    {"ተግባር", TOKEN_KW_FUNC, true},
    {"መዋቅር", TOKEN_KW_STRUCT, true},
    {"ለውጥ", TOKEN_KW_VAR, true},
    {"ቋሚ", TOKEN_KW_CONST, true},
    {"አይነት", TOKEN_KW_TYPE, true},
    {"መረጃ", TOKEN_KW_ENUM, true},
    {"ጥምረት", TOKEN_KW_UNION, true},
    {"ሰብስብ", TOKEN_KW_BREAK, true},
    {"ቀጥል", TOKEN_KW_CONTINUE, true},
    {"ወደ", TOKEN_KW_SWITCH, true},
    {"ጉዳይ", TOKEN_KW_CASE, true},
    {"ነባሪ", TOKEN_KW_DEFAULT, true},
    {"እውነት", TOKEN_KW_TRUE, true},
    {"ሐሰት", TOKEN_KW_FALSE, true},
    {"ባዶ", TOKEN_KW_VOID, true},
    {"አስተናግድ", TOKEN_KW_DEFER, true},
    {"ጨምር", TOKEN_KW_IMPORT, true},
    {"ውስጥ", TOKEN_KW_IN, true}
};

void token_list_init(TokenList *list) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void token_list_push(TokenList *list, const Token *tok) {
    if (list->count == list->capacity) {
        size_t new_cap = list->capacity == 0 ? 64 : list->capacity * 2;
        list->items = (Token *)ak_realloc(list->items, new_cap * sizeof(Token));
        list->capacity = new_cap;
    }
    list->items[list->count++] = *tok;
}

void token_list_free(TokenList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].lexeme);
        free(list->items[i].string_value);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

TokenType token_lookup_keyword(const char *str, size_t len, bool *is_geez) {
    size_t count = sizeof(KEYWORD_TABLE) / sizeof(KEYWORD_TABLE[0]);
    for (size_t i = 0; i < count; i++) {
        size_t kw_len = strlen(KEYWORD_TABLE[i].text);
        if (kw_len == len && memcmp(KEYWORD_TABLE[i].text, str, len) == 0) {
            if (is_geez) *is_geez = KEYWORD_TABLE[i].is_geez;
            return KEYWORD_TABLE[i].type;
        }
    }
    if (is_geez) *is_geez = false;
    return TOKEN_IDENTIFIER;
}

const char *token_type_name(TokenType type) {
    switch (type) {
        case TOKEN_EOF: return "EOF";
        case TOKEN_ERROR: return "ERROR";
        case TOKEN_KW_IF: return "KW_IF";
        case TOKEN_KW_ELSE: return "KW_ELSE";
        case TOKEN_KW_FOR: return "KW_FOR";
        case TOKEN_KW_WHILE: return "KW_WHILE";
        case TOKEN_KW_RETURN: return "KW_RETURN";
        case TOKEN_KW_FUNC: return "KW_FUNC";
        case TOKEN_KW_STRUCT: return "KW_STRUCT";
        case TOKEN_KW_VAR: return "KW_VAR";
        case TOKEN_KW_CONST: return "KW_CONST";
        case TOKEN_KW_TYPE: return "KW_TYPE";
        case TOKEN_KW_ENUM: return "KW_ENUM";
        case TOKEN_KW_UNION: return "KW_UNION";
        case TOKEN_KW_BREAK: return "KW_BREAK";
        case TOKEN_KW_CONTINUE: return "KW_CONTINUE";
        case TOKEN_KW_SWITCH: return "KW_SWITCH";
        case TOKEN_KW_CASE: return "KW_CASE";
        case TOKEN_KW_DEFAULT: return "KW_DEFAULT";
        case TOKEN_KW_TRUE: return "KW_TRUE";
        case TOKEN_KW_FALSE: return "KW_FALSE";
        case TOKEN_KW_VOID: return "KW_VOID";
        case TOKEN_KW_DEFER: return "KW_DEFER";
        case TOKEN_KW_IMPORT: return "KW_IMPORT";
        case TOKEN_KW_IN: return "KW_IN";
        case TOKEN_IDENTIFIER: return "IDENTIFIER";
        case TOKEN_INTEGER: return "INTEGER";
        case TOKEN_FLOAT: return "FLOAT";
        case TOKEN_STRING: return "STRING";
        case TOKEN_CHAR: return "CHAR";
        case TOKEN_LIFETIME: return "LIFETIME";
        case TOKEN_PLUS: return "+";
        case TOKEN_MINUS: return "-";
        case TOKEN_STAR: return "*";
        case TOKEN_SLASH: return "/";
        case TOKEN_PERCENT: return "%";
        case TOKEN_AMPERSAND: return "&";
        case TOKEN_PIPE: return "|";
        case TOKEN_CARET: return "^";
        case TOKEN_TILDE: return "~";
        case TOKEN_LESS: return "<";
        case TOKEN_GREATER: return ">";
        case TOKEN_EQUAL: return "=";
        case TOKEN_BANG: return "!";
        case TOKEN_PLUS_EQUAL: return "+=";
        case TOKEN_MINUS_EQUAL: return "-=";
        case TOKEN_STAR_EQUAL: return "*=";
        case TOKEN_SLASH_EQUAL: return "/=";
        case TOKEN_PERCENT_EQUAL: return "%=";
        case TOKEN_LESS_LESS: return "<<";
        case TOKEN_GREATER_GREATER: return ">>";
        case TOKEN_LESS_EQUAL: return "<=";
        case TOKEN_GREATER_EQUAL: return ">=";
        case TOKEN_EQUAL_EQUAL: return "==";
        case TOKEN_BANG_EQUAL: return "!=";
        case TOKEN_LOGICAL_AND: return "&&";
        case TOKEN_LOGICAL_OR: return "||";
        case TOKEN_ARROW: return "->";
        case TOKEN_FAT_ARROW: return "=>";
        case TOKEN_DOT: return ".";
        case TOKEN_DOT_DOT: return "..";
        case TOKEN_DOT_DOT_EQUAL: return "..=";
        case TOKEN_ELLIPSIS: return "...";
        case TOKEN_COLON: return ":";
        case TOKEN_COLON_COLON: return "::";
        case TOKEN_SEMICOLON: return ";";
        case TOKEN_COMMA: return ",";
        case TOKEN_AT: return "@";
        case TOKEN_QUESTION: return "?";
        case TOKEN_LPAREN: return "(";
        case TOKEN_RPAREN: return ")";
        case TOKEN_LBRACE: return "{";
        case TOKEN_RBRACE: return "}";
        case TOKEN_LBRACKET: return "[";
        case TOKEN_RBRACKET: return "]";
        default: return "UNKNOWN";
    }
}
