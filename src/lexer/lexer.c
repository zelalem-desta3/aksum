#include "lexer.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>

Lexer* lexer_create(const char* source, size_t length) {
    Lexer* lexer = malloc(sizeof(Lexer));
    if (!lexer) return NULL;
    
    lexer->source = source;
    lexer->source_length = length;
    lexer->position = 0;
    lexer->line = 1;
    lexer->column = 0;
    lexer->token_start = 0;
    lexer->token_start_line = 1;
    lexer->token_start_column = 0;
    lexer->had_error = false;
    lexer->panic_mode = false;
    
    lexer->current.type = TOKEN_EOF;
    lexer->current.start = NULL;
    lexer->current.length = 0;
    lexer->current.line = 0;
    lexer->current.column = 0;
    lexer->current.position = 0;
    
    lexer->previous = lexer->current;
    
    return lexer;
}

void lexer_destroy(Lexer* lexer) {
    free(lexer);
}

void lexer_reset(Lexer* lexer) {
    if (!lexer) return;
    lexer->position = 0;
    lexer->line = 1;
    lexer->column = 0;
    lexer->had_error = false;
    lexer->panic_mode = false;
}

void lexer_skip_whitespace(Lexer* lexer) {
    while (lexer->position < lexer->source_length) {
        uint32_t ch;
        size_t bytes = utf8_decode(lexer->source + lexer->position,
                                   lexer->source_length - lexer->position, &ch);
        
        if (utf8_is_whitespace(ch)) {
            if (ch == '\n') {
                lexer->line++;
                lexer->column = 0;
            } else {
                lexer->column++;
            }
            lexer->position += bytes;
            continue;
        }
        
        if (ch == '/') {
            size_t pos = lexer->position + bytes;
            if (pos < lexer->source_length) {
                uint32_t next;
                size_t nb = utf8_decode(lexer->source + pos,
                                       lexer->source_length - pos, &next);
                if (next == '/') {
                    while (lexer->position < lexer->source_length) {
                        uint32_t c;
                        size_t b = utf8_decode(lexer->source + lexer->position,
                                              lexer->source_length - lexer->position, &c);
                        if (c == '\n') {
                            lexer->line++;
                            lexer->column = 0;
                            lexer->position += b;
                            break;
                        }
                        lexer->position += b;
                        lexer->column++;
                    }
                    continue;
                }
                if (next == '*') {
                    lexer->position = pos + nb;
                    while (lexer->position < lexer->source_length) {
                        uint32_t c1;
                        size_t b1 = utf8_decode(lexer->source + lexer->position,
                                              lexer->source_length - lexer->position, &c1);
                        if (c1 == '*') {
                            size_t p2 = lexer->position + b1;
                            if (p2 < lexer->source_length) {
                                uint32_t c2;
                                size_t b2 = utf8_decode(lexer->source + p2,
                                                      lexer->source_length - p2, &c2);
                                if (c2 == '/') {
                                    lexer->position = p2 + b2;
                                    break;
                                }
                            }
                        }
                        if (c1 == '\n') {
                            lexer->line++;
                            lexer->column = 0;
                        } else {
                            lexer->column++;
                        }
                        lexer->position += b1;
                    }
                    continue;
                }
            }
        }
        
        break;
    }
}

bool lexer_next_token(Lexer* lexer, Token* token) {
    if (!lexer || !token) return false;
    
    lexer->previous = lexer->current;
    lexer->token_start = lexer->position;
    lexer->token_start_line = lexer->line;
    lexer->token_start_column = lexer->column;
    
    lexer_skip_whitespace(lexer);
    
    if (lexer->position >= lexer->source_length) {
        token->type = TOKEN_EOF;
        token->start = lexer->source + lexer->source_length;
        token->length = 0;
        token->line = lexer->line;
        token->column = lexer->column;
        token->position = lexer->position;
        lexer->current = *token;
        return true;
    }
    
    token->start = lexer->source + lexer->position;
    token->line = lexer->line;
    token->column = lexer->column;
    token->position = lexer->position;
    
    uint32_t ch;
    size_t bytes = utf8_decode(lexer->source + lexer->position,
                               lexer->source_length - lexer->position, &ch);
    
    if (bytes == 0) {
        lexer_error(lexer, "Invalid UTF-8 character");
        token->type = TOKEN_ERROR;
        token->length = 1;
        lexer->position++;
        lexer->column++;
        lexer->current = *token;
        return true;
    }
    
    if (utf8_is_identifier_start(ch)) {
        size_t start_pos = lexer->position;
        token->type = TOKEN_IDENTIFIER;
        
        while (lexer->position < lexer->source_length) {
            bytes = utf8_decode(lexer->source + lexer->position,
                               lexer->source_length - lexer->position, &ch);
            if (!utf8_is_identifier_continue(ch)) break;
            lexer->position += bytes;
            lexer->column++;
        }
        
        token->length = lexer->position - start_pos;
        
        TokenType kw_type = token_keyword_from_geez(token->start, token->length);
        if (kw_type != TOKEN_IDENTIFIER) {
            token->type = kw_type;
        }
        
        lexer->current = *token;
        return true;
    }
    
    if (ch >= '0' && ch <= '9') {
        size_t start_pos = lexer->position;
        bool is_float = false;
        
        while (lexer->position < lexer->source_length) {
            bytes = utf8_decode(lexer->source + lexer->position,
                               lexer->source_length - lexer->position, &ch);
            if (ch == '.') {
                if (is_float) break;
                is_float = true;
                lexer->position += bytes;
                lexer->column++;
                continue;
            }
            if (ch < '0' || ch > '9') break;
            lexer->position += bytes;
            lexer->column++;
        }
        
        token->length = lexer->position - start_pos;
        
        if (is_float) {
            token->type = TOKEN_FLOAT;
            token->float_value = atof(token->start);
        } else {
            token->type = TOKEN_INTEGER;
            token->int_value = atoll(token->start);
        }
        
        lexer->current = *token;
        return true;
    }
    
    if (ch == '"') {
        size_t start_pos = lexer->position;
        lexer->position += bytes;
        lexer->column++;
        
        while (lexer->position < lexer->source_length) {
            bytes = utf8_decode(lexer->source + lexer->position,
                               lexer->source_length - lexer->position, &ch);
            if (ch == '"') {
                lexer->position += bytes;
                lexer->column++;
                break;
            }
            if (ch == '\\') {
                lexer->position += bytes;
                lexer->column++;
                if (lexer->position < lexer->source_length) {
                    bytes = utf8_decode(lexer->source + lexer->position,
                                       lexer->source_length - lexer->position, &ch);
                    lexer->position += bytes;
                    lexer->column++;
                }
            } else {
                lexer->position += bytes;
                lexer->column++;
            }
        }
        
        token->type = TOKEN_STRING;
        token->length = lexer->position - start_pos;
        lexer->current = *token;
        return true;
    }
    
    if (ch == '\'') {
        size_t start_pos = lexer->position;
        lexer->position += bytes;
        lexer->column++;
        
        uint32_t char_value = 0;
        bytes = utf8_decode(lexer->source + lexer->position,
                           lexer->source_length - lexer->position, &ch);
        if (ch == '\\') {
            lexer->position += bytes;
            lexer->column++;
            bytes = utf8_decode(lexer->source + lexer->position,
                               lexer->source_length - lexer->position, &ch);
            switch (ch) {
                case 'n': char_value = '\n'; break;
                case 't': char_value = '\t'; break;
                case 'r': char_value = '\r'; break;
                case '\\': char_value = '\\'; break;
                case '\'': char_value = '\''; break;
                default: char_value = ch; break;
            }
            lexer->position += bytes;
            lexer->column++;
        } else {
            char_value = ch;
            lexer->position += bytes;
            lexer->column++;
        }
        
        bytes = utf8_decode(lexer->source + lexer->position,
                           lexer->source_length - lexer->position, &ch);
        if (ch == '\'') {
            lexer->position += bytes;
            lexer->column++;
        } else {
            lexer_error(lexer, "Expected closing quote");
        }
        
        token->type = TOKEN_CHAR;
        token->length = lexer->position - start_pos;
        token->char_value = char_value;
        lexer->current = *token;
        return true;
    }
    
    token->length = bytes;
    lexer->position += bytes;
    lexer->column++;
    
    switch (ch) {
        case '+': token->type = TOKEN_PLUS; break;
        case '-': token->type = TOKEN_MINUS; break;
        case '*': token->type = TOKEN_STAR; break;
        case '/': token->type = TOKEN_SLASH; break;
        case '%': token->type = TOKEN_PERCENT; break;
        case '&': token->type = TOKEN_AMPERSAND; break;
        case '|': token->type = TOKEN_PIPE; break;
        case '^': token->type = TOKEN_CARET; break;
        case '~': token->type = TOKEN_TILDE; break;
        case '<': token->type = TOKEN_LESS; break;
        case '>': token->type = TOKEN_GREATER; break;
        case '=': token->type = TOKEN_EQUAL; break;
        case '!': token->type = TOKEN_BANG; break;
        case '.': token->type = TOKEN_DOT; break;
        case ':': token->type = TOKEN_COLON; break;
        case ';': token->type = TOKEN_SEMICOLON; break;
        case ',': token->type = TOKEN_COMMA; break;
        case '(': token->type = TOKEN_LPAREN; break;
        case ')': token->type = TOKEN_RPAREN; break;
        case '{': token->type = TOKEN_LBRACE; break;
        case '}': token->type = TOKEN_RBRACE; break;
        case '[': token->type = TOKEN_LBRACKET; break;
        case ']': token->type = TOKEN_RBRACKET; break;
        case '#': token->type = TOKEN_HASH; break;
        case '@': token->type = TOKEN_AT; break;
        case '$': token->type = TOKEN_DOLLAR; break;
        case '?': token->type = TOKEN_QUESTION; break;
        default: token->type = TOKEN_ERROR; break;
    }
    
    lexer->current = *token;
    return true;
}

void lexer_error(Lexer* lexer, const char* message, ...) {
    if (!lexer) return;
    
    va_list args;
    va_start(args, message);
    fprintf(stderr, "ስህተት በመስመር %zu አምድ %zu: ", lexer->line, lexer->column);
    vfprintf(stderr, message, args);
    fprintf(stderr, "\n");
    va_end(args);
    
    lexer->had_error = true;
}

void lexer_sync(Lexer* lexer) {
    lexer->panic_mode = false;
    
    while (lexer->position < lexer->source_length) {
        uint32_t ch;
        size_t bytes = utf8_decode(lexer->source + lexer->position,
                                   lexer->source_length - lexer->position, &ch);
        
        if (ch == ';' || ch == '}') {
            lexer->position += bytes;
            lexer->column++;
            return;
        }
        
        if (utf8_is_whitespace(ch)) {
            if (ch == '\n') {
                lexer->line++;
                lexer->column = 0;
            } else {
                lexer->column++;
            }
            lexer->position += bytes;
            continue;
        }
        
        if (utf8_is_letter(ch)) {
            size_t pos = lexer->position;
            while (pos < lexer->source_length) {
                bytes = utf8_decode(lexer->source + pos,
                                   lexer->source_length - pos, &ch);
                if (!utf8_is_letter(ch)) break;
                pos += bytes;
            }
            size_t len = pos - lexer->position;
            TokenType kw = token_keyword_from_geez(lexer->source + lexer->position, len);
            if (kw != TOKEN_IDENTIFIER) {
                return;
            }
        }
        
        lexer->position += bytes;
        lexer->column++;
    }
}
