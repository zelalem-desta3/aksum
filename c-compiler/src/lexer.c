#include "lexer.h"
#include "mem.h"
#include "utf8.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *src;
    size_t len;
    size_t pos;
    size_t line;
    size_t column;
} LexerCursor;

static uint32_t peek_cp(const LexerCursor *c, size_t *out_adv) {
    if (c->pos >= c->len) {
        if (out_adv) *out_adv = 0;
        return 0;
    }
    uint32_t cp = 0;
    bool valid = false;
    size_t adv = utf8_decode_strict(c->src + c->pos, c->len - c->pos, &cp, &valid);
    if (out_adv) *out_adv = adv;
    return cp;
}

static uint32_t advance_cp(LexerCursor *c) {
    size_t adv = 0;
    uint32_t cp = peek_cp(c, &adv);
    if (adv == 0) return 0;
    c->pos += adv;
    if (cp == '\n') {
        c->line++;
        c->column = 1;
    } else if (!utf8_is_combining_mark(cp)) {
        c->column++;
    }
    return cp;
}

static bool match_ascii(LexerCursor *c, const char *lit) {
    size_t l = strlen(lit);
    if (c->pos + l <= c->len && memcmp(c->src + c->pos, lit, l) == 0) {
        c->pos += l;
        c->column += l;
        return true;
    }
    return false;
}

static TokenNumSuffix scan_num_suffix(LexerCursor *c, bool allow_int, bool allow_float) {
    static const struct { const char *lit; TokenNumSuffix sfx; bool is_flt; } SFXS[] = {
        {"i16", TOK_SUFFIX_I16, false},
        {"u16", TOK_SUFFIX_U16, false},
        {"i32", TOK_SUFFIX_I32, false},
        {"u32", TOK_SUFFIX_U32, false},
        {"i64", TOK_SUFFIX_I64, false},
        {"u64", TOK_SUFFIX_U64, false},
        {"f32", TOK_SUFFIX_F32, true},
        {"f64", TOK_SUFFIX_F64, true},
        {"i8",  TOK_SUFFIX_I8,  false},
        {"u8",  TOK_SUFFIX_U8,  false},
    };
    for (size_t i = 0; i < sizeof(SFXS) / sizeof(SFXS[0]); i++) {
        if ((SFXS[i].is_flt && !allow_float) || (!SFXS[i].is_flt && !allow_int)) continue;
        size_t sl = strlen(SFXS[i].lit);
        if (c->pos + sl <= c->len && memcmp(c->src + c->pos, SFXS[i].lit, sl) == 0) {
            if (c->pos + sl == c->len ||
                !utf8_is_ident_continue((uint32_t)(unsigned char)c->src[c->pos + sl])) {
                c->pos += sl;
                c->column += sl;
                return SFXS[i].sfx;
            }
        }
    }
    return TOK_SUFFIX_NONE;
}

static void push_simple(TokenList *out, TokenType type, const char *src,
                        size_t start, size_t len, size_t line, size_t col) {
    Token t = {0};
    t.type = type;
    t.lexeme = ak_strndup(src + start, len);
    t.length = len;
    t.line = line;
    t.column = col;
    t.position = start;
    token_list_push(out, &t);
}

bool lexer_tokenize(const char *raw_utf8, size_t raw_len, TokenList *out_tokens,
                    DiagList *diags, char **out_normalized_buf) {
    token_list_init(out_tokens);
    if (!utf8_validate_buffer(raw_utf8, raw_len, diags)) {
        return false;
    }

    size_t norm_len = 0;
    char *src = utf8_normalize_nfc(raw_utf8, raw_len, &norm_len);
    if (out_normalized_buf) *out_normalized_buf = src;

    LexerCursor cur = {src, norm_len, 0, 1, 1};

    while (cur.pos < cur.len) {
        size_t adv = 0;
        uint32_t cp = peek_cp(&cur, &adv);

        /* Whitespace & Ethiopic wordspace ፡ (U+1361) */
        if (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' || cp == 0x1361) {
            advance_cp(&cur);
            continue;
        }

        /* Line comment */
        if (cur.pos + 1 < cur.len && cur.src[cur.pos] == '/' && cur.src[cur.pos + 1] == '/') {
            while (cur.pos < cur.len && peek_cp(&cur, NULL) != '\n') {
                advance_cp(&cur);
            }
            continue;
        }

        /* Block comment */
        if (cur.pos + 1 < cur.len && cur.src[cur.pos] == '/' && cur.src[cur.pos + 1] == '*') {
            size_t sl = cur.line, sc = cur.column;
            cur.pos += 2;
            cur.column += 2;
            bool closed = false;
            while (cur.pos < cur.len) {
                if (cur.pos + 1 < cur.len && cur.src[cur.pos] == '*' && cur.src[cur.pos + 1] == '/') {
                    cur.pos += 2;
                    cur.column += 2;
                    closed = true;
                    break;
                }
                advance_cp(&cur);
            }
            if (!closed) {
                diag_add(diags, DIAG_ERROR, STAGE_LEXER, sl, sc,
                         "ያልተዘጋ አስተያየት (Unterminated block comment)");
            }
            continue;
        }

        size_t start_pos = cur.pos;
        size_t start_line = cur.line;
        size_t start_col = cur.column;

        /* Identifiers & Keywords */
        if (utf8_is_ident_start(cp)) {
            while (cur.pos < cur.len) {
                uint32_t ncp = peek_cp(&cur, NULL);
                if (utf8_is_ident_continue(ncp)) advance_cp(&cur);
                else break;
            }
            size_t len = cur.pos - start_pos;
            bool is_geez = false;
            TokenType kw = token_lookup_keyword(cur.src + start_pos, len, &is_geez);

            Token t = {0};
            t.type = kw;
            t.lexeme = ak_strndup(cur.src + start_pos, len);
            t.length = len;
            t.line = start_line;
            t.column = start_col;
            t.position = start_pos;
            t.is_geez_keyword = is_geez;
            if (kw == TOKEN_KW_TRUE) t.bool_value = true;
            if (kw == TOKEN_KW_FALSE) t.bool_value = false;
            token_list_push(out_tokens, &t);
            continue;
        }

        /* Ethiopic numerals */
        if (utf8_is_ethiopic_numeral(cp)) {
            while (cur.pos < cur.len && utf8_is_ethiopic_numeral(peek_cp(&cur, NULL))) {
                advance_cp(&cur);
            }
            size_t num_len = cur.pos - start_pos;
            TokenNumSuffix sfx = scan_num_suffix(&cur, true, false);
            size_t len = cur.pos - start_pos;
            int64_t eth_val = 0;
            bool invalid_seq = false;
            bool overflow = false;
            if (!utf8_parse_ethiopic_numeral_checked(cur.src + start_pos, num_len,
                                                     &eth_val, &invalid_seq, &overflow)) {
                if (overflow) {
                    diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                             "የግዕዝ ቁጥር ወሰን አልፏል (Ethiopic numeral literal overflow for 64-bit int)");
                } else {
                    diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                             "የተሳሳተ የግዕዝ ቁጥር ቅደም ተከተል (Invalid Ethiopic numeral sequence '%.*s')",
                             (int)num_len, cur.src + start_pos);
                }
            }
            Token t = {0};
            t.type = TOKEN_INTEGER;
            t.lexeme = ak_strndup(cur.src + start_pos, len);
            t.length = len;
            t.line = start_line;
            t.column = start_col;
            t.position = start_pos;
            t.int_value = eth_val;
            t.num_suffix = sfx;
            token_list_push(out_tokens, &t);
            continue;
        }

        /* Numeric literals: hex, bin, int, float */
        if (utf8_is_digit(cp)) {
            if (cp == '0' && cur.pos + 1 < cur.len &&
                (cur.src[cur.pos + 1] == 'x' || cur.src[cur.pos + 1] == 'X')) {
                advance_cp(&cur);
                advance_cp(&cur);
                while (cur.pos < cur.len && utf8_is_hex_digit(peek_cp(&cur, NULL))) {
                    advance_cp(&cur);
                }
                size_t num_len = cur.pos - start_pos;
                TokenNumSuffix sfx = scan_num_suffix(&cur, true, false);
                size_t len = cur.pos - start_pos;
                char *clean = (char *)ak_malloc(num_len + 1);
                size_t ci = 0;
                for (size_t k = 2; k < num_len; k++) {
                    if (cur.src[start_pos + k] != '_') clean[ci++] = cur.src[start_pos + k];
                }
                clean[ci] = '\0';
                errno = 0;
                uint64_t uval = ci > 0 ? strtoull(clean, NULL, 16) : 0ULL;
                if (errno == ERANGE) {
                    diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                             "የቁጥር ወሰን አልፏል (Hex integer literal overflow)");
                }
                free(clean);
                Token t = {0};
                t.type = TOKEN_INTEGER;
                t.lexeme = ak_strndup(cur.src + start_pos, len);
                t.length = len;
                t.line = start_line;
                t.column = start_col;
                t.position = start_pos;
                t.int_value = (int64_t)uval;
                t.num_suffix = sfx;
                token_list_push(out_tokens, &t);
                continue;
            }

            if (cp == '0' && cur.pos + 1 < cur.len &&
                (cur.src[cur.pos + 1] == 'b' || cur.src[cur.pos + 1] == 'B')) {
                advance_cp(&cur);
                advance_cp(&cur);
                while (cur.pos < cur.len) {
                    uint32_t ncp = peek_cp(&cur, NULL);
                    if (ncp == '0' || ncp == '1' || ncp == '_') advance_cp(&cur);
                    else break;
                }
                size_t num_len = cur.pos - start_pos;
                TokenNumSuffix sfx = scan_num_suffix(&cur, true, false);
                size_t len = cur.pos - start_pos;
                char *clean = (char *)ak_malloc(num_len + 1);
                size_t ci = 0;
                for (size_t k = 2; k < num_len; k++) {
                    if (cur.src[start_pos + k] != '_') clean[ci++] = cur.src[start_pos + k];
                }
                clean[ci] = '\0';
                errno = 0;
                uint64_t uval = ci > 0 ? strtoull(clean, NULL, 2) : 0ULL;
                if (errno == ERANGE) {
                    diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                             "የቁጥር ወሰን አልፏል (Binary integer literal overflow)");
                }
                free(clean);
                Token t = {0};
                t.type = TOKEN_INTEGER;
                t.lexeme = ak_strndup(cur.src + start_pos, len);
                t.length = len;
                t.line = start_line;
                t.column = start_col;
                t.position = start_pos;
                t.int_value = (int64_t)uval;
                t.num_suffix = sfx;
                token_list_push(out_tokens, &t);
                continue;
            }

            bool is_float = false;
            while (cur.pos < cur.len) {
                uint32_t ncp = peek_cp(&cur, NULL);
                if (utf8_is_digit(ncp) || ncp == '_') advance_cp(&cur);
                else break;
            }
            if (cur.pos + 1 < cur.len && cur.src[cur.pos] == '.' &&
                cur.src[cur.pos + 1] != '.' &&
                utf8_is_digit((unsigned char)cur.src[cur.pos + 1])) {
                is_float = true;
                advance_cp(&cur);
                while (cur.pos < cur.len) {
                    uint32_t ncp = peek_cp(&cur, NULL);
                    if (utf8_is_digit(ncp) || ncp == '_') advance_cp(&cur);
                    else break;
                }
            }
            size_t num_len = cur.pos - start_pos;
            TokenNumSuffix sfx = scan_num_suffix(&cur, !is_float, true);
            if (sfx == TOK_SUFFIX_F32 || sfx == TOK_SUFFIX_F64) {
                is_float = true;
            }
            size_t len = cur.pos - start_pos;
            char *clean = (char *)ak_malloc(num_len + 1);
            size_t ci = 0;
            for (size_t k = 0; k < num_len; k++) {
                if (cur.src[start_pos + k] != '_') clean[ci++] = cur.src[start_pos + k];
            }
            clean[ci] = '\0';

            Token t = {0};
            t.type = is_float ? TOKEN_FLOAT : TOKEN_INTEGER;
            t.lexeme = ak_strndup(cur.src + start_pos, len);
            t.length = len;
            t.line = start_line;
            t.column = start_col;
            t.position = start_pos;
            t.num_suffix = sfx;
            if (is_float) {
                t.float_value = strtod(clean, NULL);
            } else {
                errno = 0;
                uint64_t uval = strtoull(clean, NULL, 10);
                if (errno == ERANGE) {
                    diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                             "የቁጥር ወሰን አልፏል (Integer literal overflow for 64-bit int)");
                }
                t.int_value = (int64_t)uval;
            }
            free(clean);
            token_list_push(out_tokens, &t);
            continue;
        }

        /* String literal */
        if (cp == '"') {
            advance_cp(&cur);
            size_t cap = 64, slen = 0;
            char *buf = (char *)ak_malloc(cap);
            bool terminated = false;
            while (cur.pos < cur.len) {
                uint32_t ch = peek_cp(&cur, NULL);
                if (ch == '"') {
                    advance_cp(&cur);
                    terminated = true;
                    break;
                }
                if (ch == '\\') {
                    advance_cp(&cur);
                    uint32_t esc = advance_cp(&cur);
                    char out_ch = (char)esc;
                    if (esc == 'n') out_ch = '\n';
                    else if (esc == 't') out_ch = '\t';
                    else if (esc == 'r') out_ch = '\r';
                    else if (esc == '0') out_ch = '\0';
                    else if (esc == '"') out_ch = '"';
                    else if (esc == '\\') out_ch = '\\';
                    else if (esc == 'x' && cur.pos + 2 <= cur.len &&
                             utf8_is_hex_digit((uint32_t)(unsigned char)cur.src[cur.pos]) &&
                             utf8_is_hex_digit((uint32_t)(unsigned char)cur.src[cur.pos + 1])) {
                        char hb[3] = {cur.src[cur.pos], cur.src[cur.pos + 1], '\0'};
                        out_ch = (char)strtol(hb, NULL, 16);
                        advance_cp(&cur);
                        advance_cp(&cur);
                    }
                    if (slen + 2 >= cap) { cap *= 2; buf = (char *)ak_realloc(buf, cap); }
                    buf[slen++] = out_ch;
                } else {
                    size_t cadv = 0;
                    uint32_t raw_cp = peek_cp(&cur, &cadv);
                    (void)raw_cp;
                    if (slen + cadv + 1 >= cap) {
                        cap = (cap + cadv) * 2;
                        buf = (char *)ak_realloc(buf, cap);
                    }
                    memcpy(buf + slen, cur.src + cur.pos, cadv);
                    slen += cadv;
                    advance_cp(&cur);
                }
            }
            buf[slen] = '\0';
            if (!terminated) {
                diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                         "ያልተዘጋ ጽሑፍ (Unterminated string literal)");
            }
            Token t = {0};
            t.type = TOKEN_STRING;
            t.lexeme = ak_strndup(cur.src + start_pos, cur.pos - start_pos);
            t.length = cur.pos - start_pos;
            t.line = start_line;
            t.column = start_col;
            t.position = start_pos;
            t.string_value = buf;
            token_list_push(out_tokens, &t);
            continue;
        }

        /* Lifetime `'ident` or Char literal `'c'` */
        if (cp == '\'') {
            size_t look_pos = cur.pos + 1;
            if (look_pos < cur.len) {
                unsigned char c1 = (unsigned char)cur.src[look_pos];
                if ((c1 >= 'a' && c1 <= 'z') || (c1 >= 'A' && c1 <= 'Z') || c1 == '_') {
                    size_t ident_end = look_pos + 1;
                    while (ident_end < cur.len) {
                        unsigned char cn = (unsigned char)cur.src[ident_end];
                        if ((cn >= 'a' && cn <= 'z') || (cn >= 'A' && cn <= 'Z') ||
                            (cn >= '0' && cn <= '9') || cn == '_') {
                            ident_end++;
                        } else {
                            break;
                        }
                    }
                    bool is_char_lit = (ident_end == look_pos + 1 && ident_end < cur.len && cur.src[ident_end] == '\'');
                    if (!is_char_lit) {
                        while (cur.pos < ident_end) advance_cp(&cur);
                        size_t len = cur.pos - start_pos;
                        Token t = {0};
                        t.type = TOKEN_LIFETIME;
                        t.lexeme = ak_strndup(cur.src + start_pos, len);
                        t.length = len;
                        t.line = start_line;
                        t.column = start_col;
                        t.position = start_pos;
                        t.string_value = ak_strdup(t.lexeme + 1);
                        token_list_push(out_tokens, &t);
                        continue;
                    }
                }
            }
            advance_cp(&cur);
            char cbuf[8] = {0};
            size_t clen = 0;
            if (cur.pos < cur.len && peek_cp(&cur, NULL) != '\'') {
                uint32_t ch = peek_cp(&cur, NULL);
                if (ch == '\\') {
                    advance_cp(&cur);
                    uint32_t esc = advance_cp(&cur);
                    if (esc == 'n') cbuf[0] = '\n';
                    else if (esc == 't') cbuf[0] = '\t';
                    else if (esc == 'r') cbuf[0] = '\r';
                    else if (esc == '\'') cbuf[0] = '\'';
                    else if (esc == '\\') cbuf[0] = '\\';
                    else cbuf[0] = (char)esc;
                    clen = 1;
                } else {
                    size_t cadv = 0;
                    peek_cp(&cur, &cadv);
                    if (cadv < sizeof(cbuf)) {
                        memcpy(cbuf, cur.src + cur.pos, cadv);
                        clen = cadv;
                    }
                    advance_cp(&cur);
                }
            }
            cbuf[clen] = '\0';
            if (peek_cp(&cur, NULL) == '\'') {
                advance_cp(&cur);
            } else {
                diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                         "ያልተዘጋ ቁምፊ (Unterminated char literal)");
            }
            Token t = {0};
            t.type = TOKEN_CHAR;
            t.lexeme = ak_strndup(cur.src + start_pos, cur.pos - start_pos);
            t.length = cur.pos - start_pos;
            t.line = start_line;
            t.column = start_col;
            t.position = start_pos;
            t.string_value = ak_strdup(cbuf);
            token_list_push(out_tokens, &t);
            continue;
        }

        /* Multi-char operators */
        static const struct { const char *lit; TokenType type; } MULTI[] = {
            {"...", TOKEN_ELLIPSIS},
            {"..=", TOKEN_DOT_DOT_EQUAL},
            {"..", TOKEN_DOT_DOT},
            {"->", TOKEN_ARROW},
            {"=>", TOKEN_FAT_ARROW},
            {"::", TOKEN_COLON_COLON},
            {"+=", TOKEN_PLUS_EQUAL},
            {"-=", TOKEN_MINUS_EQUAL},
            {"*=", TOKEN_STAR_EQUAL},
            {"/=", TOKEN_SLASH_EQUAL},
            {"%=", TOKEN_PERCENT_EQUAL},
            {"<<", TOKEN_LESS_LESS},
            {">>", TOKEN_GREATER_GREATER},
            {"<=", TOKEN_LESS_EQUAL},
            {">=", TOKEN_GREATER_EQUAL},
            {"==", TOKEN_EQUAL_EQUAL},
            {"!=", TOKEN_BANG_EQUAL},
            {"&&", TOKEN_LOGICAL_AND},
            {"||", TOKEN_LOGICAL_OR}
        };
        bool matched_multi = false;
        for (size_t m = 0; m < sizeof(MULTI) / sizeof(MULTI[0]); m++) {
            if (match_ascii(&cur, MULTI[m].lit)) {
                push_simple(out_tokens, MULTI[m].type, cur.src, start_pos,
                            strlen(MULTI[m].lit), start_line, start_col);
                matched_multi = true;
                break;
            }
        }
        if (matched_multi) continue;

        /* Single-char operators & Ge'ez punctuation */
        advance_cp(&cur);
        size_t len = cur.pos - start_pos;
        TokenType st = TOKEN_ERROR;
        switch (cp) {
            case '+': st = TOKEN_PLUS; break;
            case '-': st = TOKEN_MINUS; break;
            case '*': st = TOKEN_STAR; break;
            case '/': st = TOKEN_SLASH; break;
            case '%': st = TOKEN_PERCENT; break;
            case '&': st = TOKEN_AMPERSAND; break;
            case '|': st = TOKEN_PIPE; break;
            case '^': st = TOKEN_CARET; break;
            case '~': st = TOKEN_TILDE; break;
            case '<': st = TOKEN_LESS; break;
            case '>': st = TOKEN_GREATER; break;
            case '=': st = TOKEN_EQUAL; break;
            case '!': st = TOKEN_BANG; break;
            case '.': st = TOKEN_DOT; break;
            case '@': st = TOKEN_AT; break;
            case '?': st = TOKEN_QUESTION; break;
            case ':': case 0x1365: st = TOKEN_COLON; break;      /* ፥ */
            case ';': case 0x1362: case 0x1364: st = TOKEN_SEMICOLON; break; /* ። ፤ */
            case ',': case 0x1363: st = TOKEN_COMMA; break;      /* ፣ */
            case '(': st = TOKEN_LPAREN; break;
            case ')': st = TOKEN_RPAREN; break;
            case '{': st = TOKEN_LBRACE; break;
            case '}': st = TOKEN_RBRACE; break;
            case '[': st = TOKEN_LBRACKET; break;
            case ']': st = TOKEN_RBRACKET; break;
            default:
                diag_add(diags, DIAG_ERROR, STAGE_LEXER, start_line, start_col,
                         "ያልታወቀ ምልክት '%.*s' (Unknown token)", (int)len, cur.src + start_pos);
                st = TOKEN_ERROR;
                break;
        }
        push_simple(out_tokens, st, cur.src, start_pos, len, start_line, start_col);
    }

    Token eof = {0};
    eof.type = TOKEN_EOF;
    eof.lexeme = ak_strdup("");
    eof.line = cur.line;
    eof.column = cur.column;
    eof.position = cur.pos;
    token_list_push(out_tokens, &eof);

    if (!out_normalized_buf) free(src);
    return !diag_has_errors(diags);
}
