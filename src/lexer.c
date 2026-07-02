#include "lexer.h"
#include <string.h>

// Safe UTF-8 Decoder (RFC 3629 compliant)
static size_t utf8_decode(const char* str, size_t len, uint32_t* codepoint) {
    if (len == 0) {
        *codepoint = 0;
        return 0;
    }

    unsigned char byte = (unsigned char)str[0];
    if (byte < 0x80) {
        *codepoint = byte;
        return 1;
    } else if ((byte & 0xE0) == 0xC0) {
        if (len < 2) goto error;
        *codepoint = ((byte & 0x1F) << 6) | ((unsigned char)str[1] & 0x3F);
        return 2;
    } else if ((byte & 0xF0) == 0xE0) {
        if (len < 3) goto error;
        *codepoint = ((byte & 0x0F) << 12) | (((unsigned char)str[1] & 0x3F) << 6) | ((unsigned char)str[2] & 0x3F);
        return 3;
    } else if ((byte & 0xF8) == 0xF0) {
        if (len < 4) goto error;
        *codepoint = ((byte & 0x07) << 18) | (((unsigned char)str[1] & 0x3F) << 12) | (((unsigned char)str[2] & 0x3F) << 6) | ((unsigned char)str[3] & 0x3F);
        return 4;
    }

error:
    *codepoint = 0xFFFD; // Replacement character
    return 1;
}

static bool utf8_is_letter(uint32_t cp) {
    // Ge'ez script blocks: 0x1200 - 0x137F, 0x2D80 - 0x2DDF, 0xAB00 - 0xAB2F
    if ((cp >= 0x1200 && cp <= 0x137F) || 
        (cp >= 0x2D80 && cp <= 0x2DDF) || 
        (cp >= 0xAB00 && cp <= 0xAB2F)) {
        return true;
    }
    // English Standard Latin Range
    return ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || cp == '_');
}

static bool utf8_is_digit(uint32_t cp) {
    return (cp >= '0' && cp <= '9');
}

Lexer lexer_init(const char* source, size_t length) {
    return (Lexer){.source = source, .source_length = length, .position = 0, .line = 1, .column = 1};
}

void lexer_skip_whitespace(Lexer* lexer) {
    while (lexer->position < lexer->source_length) {
        uint32_t cp;
        size_t bytes = utf8_decode(lexer->source + lexer->position, lexer->source_length - lexer->position, &cp);
        
        if (cp == ' ' || cp == '\t' || cp == '\r') {
            lexer->position += bytes;
            lexer->column += bytes;
        } else if (cp == '\n') {
            lexer->position += bytes;
            lexer->line++;
            lexer->column = 1;
        } else if (cp == '/' && (lexer->position + 1 < lexer->source_length) && lexer->source[lexer->position + 1] == '/') {
            // Inline comment skipping
            while (lexer->position < lexer->source_length && lexer->source[lexer->position] != '\n') {
                lexer->position++;
            }
        } else {
            break;
        }
    }
}

bool lexer_next_token(Lexer* lexer, Token* token) {
    lexer_skip_whitespace(lexer);

    token->start = lexer->source + lexer->position;
    token->line = lexer->line;
    token->column = lexer->column;
    token->length = 0;

    if (lexer->position >= lexer->source_length) {
        token->type = TOKEN_EOF;
        return true;
    }

    uint32_t cp;
    size_t bytes = utf8_decode(lexer->source + lexer->position, lexer->source_length - lexer->position, &cp);

    // Identify Identifiers & Keywords
    if (utf8_is_letter(cp)) {
        size_t start_pos = lexer->position;
        while (lexer->position < lexer->source_length) {
            uint32_t next_cp;
            size_t next_bytes = utf8_decode(lexer->source + lexer->position, lexer->source_length - lexer->position, &next_cp);
            if (utf8_is_letter(next_cp) || utf8_is_digit(next_cp)) {
                lexer->position += next_bytes;
                lexer->column += next_bytes;
            } else {
                break;
            }
        }
        token->length = lexer->position - start_pos;
        
        // Match Keywords precisely
        if (strncmp(token->start, "ከሆነ", token->length) == 0) token->type = TOKEN_KW_IF;
        else if (strncmp(token->start, "ሌላ", token->length) == 0) token->type = TOKEN_KW_ELSE;
        else if (strncmp(token->start, "ለ", token->length) == 0) token->type = TOKEN_KW_FOR;
        else if (strncmp(token->start, "እስከ", token->length) == 0) token->type = TOKEN_KW_WHILE;
        else if (strncmp(token->start, "ተመለስ", token->length) == 0) token->type = TOKEN_KW_RETURN;
        else if (strncmp(token->start, "ተግባር", token->length) == 0) token->type = TOKEN_KW_FUNC;
        else if (strncmp(token->start, "መዋቅር", token->length) == 0) token->type = TOKEN_KW_STRUCT;
        else if (strncmp(token->start, "ለውጥ", token->length) == 0) token->type = TOKEN_KW_VAR;
        else if (strncmp(token->start, "ቋሚ", token->length) == 0) token->type = TOKEN_KW_CONST;
        else token->type = TOKEN_IDENTIFIER;
        return true;
    }

    // Number Handling
    if (utf8_is_digit(cp)) {
        while (lexer->position < lexer->source_length && utf8_is_digit((unsigned char)lexer->source[lexer->position])) {
            lexer->position++;
            lexer->column++;
        }
        token->length = (lexer->source + lexer->position) - token->start;
        token->type = TOKEN_INTEGER;
        return true;
    }

    // Punctuation & Operators
    lexer->position += bytes;
    lexer->column += bytes;
    token->length = bytes;

    switch (cp) {
        case '+': token->type = TOKEN_PLUS; return true;
        case '-': token->type = TOKEN_MINUS; return true;
        case '*': token->type = TOKEN_STAR; return true;
        case '/': token->type = TOKEN_SLASH; return true;
        case '=': token->type = TOKEN_EQUAL; return true;
        case ':': token->type = TOKEN_COLON; return true;
        case '(': token->type = TOKEN_LPAREN; return true;
        case ')': token->type = TOKEN_RPAREN; return true;
        case '{': token->type = TOKEN_LBRACE; return true;
        case '}': token->type = TOKEN_RBRACE; return true;
        default:  token->type = TOKEN_ERROR; return true;
    }
}
