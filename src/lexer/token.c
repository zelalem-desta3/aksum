#include "token.h"
#include <string.h>

// Combined keyword map: Ge'ez and English
static const struct {
    const char* text;
    size_t len;
    TokenType type;
} keyword_map[] = {
    // English keywords
    {"func", 4, TOKEN_KW_FUNC},
    {"if", 2, TOKEN_KW_IF},
    {"else", 4, TOKEN_KW_ELSE},
    {"for", 3, TOKEN_KW_FOR},
    {"while", 5, TOKEN_KW_WHILE},
    {"return", 6, TOKEN_KW_RETURN},
    {"struct", 6, TOKEN_KW_STRUCT},
    {"var", 3, TOKEN_KW_VAR},
    {"const", 5, TOKEN_KW_CONST},
    {"type", 4, TOKEN_KW_TYPE},
    {"enum", 4, TOKEN_KW_ENUM},
    {"union", 5, TOKEN_KW_UNION},
    {"break", 5, TOKEN_KW_BREAK},
    {"continue", 8, TOKEN_KW_CONTINUE},
    {"switch", 6, TOKEN_KW_SWITCH},
    {"case", 4, TOKEN_KW_CASE},
    {"default", 7, TOKEN_KW_DEFAULT},
    {"true", 4, TOKEN_KW_TRUE},
    {"false", 5, TOKEN_KW_FALSE},
    {"void", 4, TOKEN_KW_VOID},
    {"defer", 5, TOKEN_KW_DEFER},
    {"import", 6, TOKEN_KW_IMPORT},
    {"data", 4, TOKEN_KW_DATA},
    {"mut", 3, TOKEN_KW_MUT},
    {"as", 2, TOKEN_KW_AS},
    {"with", 4, TOKEN_KW_WITH},
    {"in", 2, TOKEN_KW_IN},
    {"out", 3, TOKEN_KW_OUT},
    // Ge'ez keywords
    {"ከሆነ", 6, TOKEN_KW_IF},
    {"ሌላ", 4, TOKEN_KW_ELSE},
    {"ለ", 2, TOKEN_KW_FOR},
    {"እስከ", 6, TOKEN_KW_WHILE},
    {"ተመለስ", 8, TOKEN_KW_RETURN},
    {"ተግባር", 8, TOKEN_KW_FUNC},
    {"መዋቅር", 8, TOKEN_KW_STRUCT},
    {"ለውጥ", 6, TOKEN_KW_VAR},
    {"ቋሚ", 4, TOKEN_KW_CONST},
    {"አይነት", 6, TOKEN_KW_TYPE},
    {"መረጃ", 6, TOKEN_KW_ENUM},
    {"ጥምረት", 8, TOKEN_KW_UNION},
    {"ሰብስብ", 8, TOKEN_KW_BREAK},
    {"ቀጥል", 6, TOKEN_KW_CONTINUE},
    {"ወደ", 4, TOKEN_KW_SWITCH},
    {"ጉዳይ", 6, TOKEN_KW_CASE},
    {"ነባሪ", 6, TOKEN_KW_DEFAULT},
    {"እውነት", 7, TOKEN_KW_TRUE},
    {"ሐሰት", 5, TOKEN_KW_FALSE},
    {"ባዶ", 4, TOKEN_KW_VOID},
    {"አስተናግድ", 12, TOKEN_KW_DEFER},
    {"ጨምር", 6, TOKEN_KW_IMPORT},
    {"ውሂብ", 6, TOKEN_KW_DATA},
    {"ተለዋዋጭ", 10, TOKEN_KW_MUT},
    {"እንደ", 6, TOKEN_KW_AS},
    {"ጋር", 4, TOKEN_KW_WITH},
    {"ውስጥ", 6, TOKEN_KW_IN},
    {"ውጭ", 4, TOKEN_KW_OUT}
};

bool token_is_keyword(TokenType type) {
    return type >= TOKEN_KW_IF && type <= TOKEN_KW_OUT;
}

const char* token_type_name(TokenType type) {
    switch (type) {
        case TOKEN_EOF: return "EOF";
        case TOKEN_ERROR: return "ERROR";
        case TOKEN_IDENTIFIER: return "IDENTIFIER";
        case TOKEN_INTEGER: return "INTEGER";
        case TOKEN_FLOAT: return "FLOAT";
        case TOKEN_STRING: return "STRING";
        case TOKEN_CHAR: return "CHAR";
        case TOKEN_RAW_STRING: return "RAW_STRING";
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
        case TOKEN_AMPERSAND_EQUAL: return "&=";
        case TOKEN_PIPE_EQUAL: return "|=";
        case TOKEN_CARET_EQUAL: return "^=";
        case TOKEN_LESS_LESS: return "<<";
        case TOKEN_GREATER_GREATER: return ">>";
        case TOKEN_LESS_EQUAL: return "<=";
        case TOKEN_GREATER_EQUAL: return ">=";
        case TOKEN_EQUAL_EQUAL: return "==";
        case TOKEN_BANG_EQUAL: return "!=";
        case TOKEN_LOGICAL_AND: return "&&";
        case TOKEN_LOGICAL_OR: return "||";
        case TOKEN_ARROW: return "->";
        case TOKEN_DOT: return ".";
        case TOKEN_DOT_DOT: return "..";
        case TOKEN_DOT_DOT_EQUAL: return "..=";
        case TOKEN_COLON: return ":";
        case TOKEN_SEMICOLON: return ";";
        case TOKEN_COMMA: return ",";
        case TOKEN_LPAREN: return "(";
        case TOKEN_RPAREN: return ")";
        case TOKEN_LBRACE: return "{";
        case TOKEN_RBRACE: return "}";
        case TOKEN_LBRACKET: return "[";
        case TOKEN_RBRACKET: return "]";
        case TOKEN_HASH: return "#";
        case TOKEN_AT: return "@";
        case TOKEN_DOLLAR: return "$";
        case TOKEN_QUESTION: return "?";
        default:
            if (token_is_keyword(type)) {
                return token_keyword_geez(type);
            }
            return "UNKNOWN";
    }
}

const char* token_keyword_geez(TokenType type) {
    for (size_t i = 0; i < sizeof(keyword_map) / sizeof(keyword_map[0]); i++) {
        if (keyword_map[i].type == type) {
            return keyword_map[i].text;
        }
    }
    return NULL;
}

TokenType token_keyword_from_geez(const char* str, size_t len) {
    for (size_t i = 0; i < sizeof(keyword_map) / sizeof(keyword_map[0]); i++) {
        if (keyword_map[i].len == len &&
            strncmp(keyword_map[i].text, str, len) == 0) {
            return keyword_map[i].type;
        }
    }
    return TOKEN_IDENTIFIER;
}
