#include "lexer/lexer.h"
#include "lexer/token.h"
#include "unicode.h"
#include <stdlib.h>
#include <string.h>

// --- Helper Functions ---
static bool is_at_end(Lexer* lexer) {
    return lexer->cursor >= lexer->size;
}

static uint32_t advance(Lexer* lexer) {
    uint32_t codepoint;
    size_t len = utf8_decode(lexer->source + lexer->cursor, lexer->size - lexer->cursor, &codepoint);
    lexer->cursor += len;
    return codepoint;
}

static uint32_t peek(Lexer* lexer) {
    uint32_t codepoint;
    utf8_decode(lexer->source + lexer->cursor, lexer->size - lexer->cursor, &codepoint);
    return codepoint;
}

// --- Lifecycle Functions (RESTORED) ---
Lexer* lexer_create(const char* source, size_t size) {
    if (!source) return NULL;
    Lexer* lexer = (Lexer*)malloc(sizeof(Lexer));
    if (!lexer) return NULL;
    lexer->source = strdup(source);
    lexer->size = size;
    lexer->cursor = 0;
    return lexer;
}

void lexer_destroy(Lexer* lexer) {
    if (!lexer) return;
    if (lexer->source) free((void*)lexer->source);
    free(lexer);
}

// --- Logic Functions ---
Token lexer_next_token(Lexer* lexer) {
    // 1. Skip Whitespace
    while (!is_at_end(lexer) && utf8_is_whitespace(peek(lexer))) {
        advance(lexer);
    }

    if (is_at_end(lexer)) {
        return (Token){TOKEN_EOF, NULL, 0, 0, 0, 0};
    }

    // 2. Capture Start Position
    size_t start_pos = lexer->cursor;
    uint32_t c = advance(lexer);

    // 3. Match Identifiers (Ge'ez and Latin)
    if (utf8_is_identifier_start(c)) {
        while (!is_at_end(lexer) && utf8_is_identifier_continue(peek(lexer))) {
            advance(lexer);
        }
        
        size_t len = lexer->cursor - start_pos;
        // Check for keywords
        TokenType type = token_keyword_from_geez(lexer->source + start_pos, len);
        if (type == TOKEN_EOF) type = TOKEN_IDENTIFIER; 

        return (Token){type, lexer->source + start_pos, len, 0, 0, start_pos};
    }

    // 4. Fallback/Error
    return (Token){TOKEN_ERROR, NULL, 0, 0, 0, 0};
}
