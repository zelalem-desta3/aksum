/// AKSUM 2.1 Self-Hosting Compiler — UTF-8 Lexer (English + Ge'ez + Ethiopic Numerals)

import "std/core";
import "std/str";
import "std/collections";
import "common";

const SH_TOK_EOF         = 0;
const SH_TOK_INT         = 1;
const SH_TOK_FLOAT       = 2;
const SH_TOK_STR         = 3;
const SH_TOK_CHAR        = 4;
const SH_TOK_IDENT       = 5;
const SH_TOK_BOOL        = 6;

const SH_TOK_KW_FUNC     = 10;
const SH_TOK_KW_VAR      = 11;
const SH_TOK_KW_CONST    = 12;
const SH_TOK_KW_IMPORT   = 13;
const SH_TOK_KW_RETURN   = 14;
const SH_TOK_KW_IF       = 15;
const SH_TOK_KW_ELSE     = 16;
const SH_TOK_KW_WHILE    = 17;
const SH_TOK_KW_FOR      = 18;
const SH_TOK_KW_IN       = 19;
const SH_TOK_KW_BREAK    = 20;
const SH_TOK_KW_CONTINUE = 21;
const SH_TOK_KW_STRUCT   = 22;
const SH_TOK_KW_ENUM     = 23;
const SH_TOK_KW_TRAIT    = 24;
const SH_TOK_KW_IMPL     = 25;
const SH_TOK_KW_SWITCH   = 26;
const SH_TOK_KW_CASE     = 27;
const SH_TOK_KW_DEFAULT  = 28;
const SH_TOK_KW_MATCH    = 29;
const SH_TOK_KW_DEFER    = 30;
const SH_TOK_KW_AS       = 31;
const SH_TOK_KW_TYPE     = 32;
const SH_TOK_KW_UNSAFE   = 33;
const SH_TOK_KW_EXTERN   = 34;
const SH_TOK_KW_INLINE   = 35;
const SH_TOK_KW_ASYNC    = 36;
const SH_TOK_KW_AWAIT    = 37;
const SH_TOK_KW_SIZEOF   = 38;
const SH_TOK_KW_ALIGNOF  = 39;

const SH_TOK_LPAREN      = 50;
const SH_TOK_RPAREN      = 51;
const SH_TOK_LBRACE      = 52;
const SH_TOK_RBRACE      = 53;
const SH_TOK_LBRACK      = 54;
const SH_TOK_RBRACK      = 55;
const SH_TOK_COMMA       = 56;
const SH_TOK_SEMI        = 57;
const SH_TOK_COLON       = 58;
const SH_TOK_COLON2      = 59;
const SH_TOK_DOT         = 60;
const SH_TOK_DOTDOT      = 61;
const SH_TOK_DOTDOTEQ    = 62;
const SH_TOK_ARROW       = 63;
const SH_TOK_FAT_ARROW   = 64;
const SH_TOK_AT          = 65;
const SH_TOK_QMARK       = 66;
const SH_TOK_ELLIPSIS    = 67;

const SH_TOK_PLUS        = 70;
const SH_TOK_MINUS       = 71;
const SH_TOK_STAR        = 72;
const SH_TOK_SLASH       = 73;
const SH_TOK_PERCENT     = 74;
const SH_TOK_EQ          = 75;
const SH_TOK_PLUS_EQ     = 76;
const SH_TOK_MINUS_EQ    = 77;
const SH_TOK_STAR_EQ     = 78;
const SH_TOK_SLASH_EQ    = 79;
const SH_TOK_MOD_EQ      = 80;
const SH_TOK_EQEQ        = 81;
const SH_TOK_NEQ         = 82;
const SH_TOK_LT          = 83;
const SH_TOK_LE          = 84;
const SH_TOK_GT          = 85;
const SH_TOK_GE          = 86;
const SH_TOK_ANDAND      = 87;
const SH_TOK_OROR        = 88;
const SH_TOK_BANG        = 89;
const SH_TOK_AMP         = 90;
const SH_TOK_PIPE        = 91;
const SH_TOK_CARET       = 92;
const SH_TOK_TILDE       = 93;
const SH_TOK_SHL         = 94;
const SH_TOK_SHR         = 95;

/// Token layout (40 bytes): [0]=kind, [8]=lexeme_ptr, [16]=ival, [24]=line, [32]=col
func tok_new(kind: int, lex: str, ival: int, line: int, col: int): int {
    var t = __ak_alloc(40);
    __ak_mem_write64(t, 0, kind);
    __ak_mem_write64(t, 8, __ak_str_ptr(lex));
    __ak_mem_write64(t, 16, ival);
    __ak_mem_write64(t, 24, line);
    __ak_mem_write64(t, 32, col);
    return t;
}

func tok_kind(t: int): int { return __ak_mem_read64(t, 0); }
func tok_lex(t: int): str  { return __ak_ptr_to_str(__ak_mem_read64(t, 8)); }
func tok_ival(t: int): int { return __ak_mem_read64(t, 16); }
func tok_line(t: int): int { return __ak_mem_read64(t, 24); }
func tok_col(t: int): int  { return __ak_mem_read64(t, 32); }

func lex_decode_cp(p: int, n: int, pos: int, out_len: int): int {
    var b0 = __ak_mem_read8(p, pos);
    if (b0 < 128) {
        __ak_mem_write64(out_len, 0, 1);
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && pos + 1 < n) {
        var b1 = __ak_mem_read8(p, pos + 1);
        __ak_mem_write64(out_len, 0, 2);
        return ((b0 & 0x1F) << 6) | (b1 & 0x3F);
    }
    if ((b0 & 0xF0) == 0xE0 && pos + 2 < n) {
        var b1 = __ak_mem_read8(p, pos + 1);
        var b2 = __ak_mem_read8(p, pos + 2);
        __ak_mem_write64(out_len, 0, 3);
        return ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
    }
    if ((b0 & 0xF8) == 0xF0 && pos + 3 < n) {
        var b1 = __ak_mem_read8(p, pos + 1);
        var b2 = __ak_mem_read8(p, pos + 2);
        var b3 = __ak_mem_read8(p, pos + 3);
        __ak_mem_write64(out_len, 0, 4);
        return ((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
    }
    __ak_mem_write64(out_len, 0, 1);
    return b0;
}

func lex_is_ethiopic_num(cp: int): bool {
    return cp >= 0x1369 && cp <= 0x137C;
}

func lex_is_geez_punct(cp: int): bool {
    return cp >= 0x1360 && cp <= 0x1368;
}

func lex_is_ident_start(cp: int): bool {
    if ((cp >= 65 && cp <= 90) || (cp >= 97 && cp <= 122) || cp == 95) { return true; }
    if (cp >= 0x1200 && cp <= 0x135F) { return true; }
    if (cp >= 0x2D80 && cp <= 0x2DDF) { return true; }
    if (cp >= 0xAB00 && cp <= 0xAB2F) { return true; }
    if (cp >= 128 && !lex_is_ethiopic_num(cp) && !lex_is_geez_punct(cp)) { return true; }
    return false;
}

func lex_is_ident_cont(cp: int): bool {
    return lex_is_ident_start(cp) || (cp >= 48 && cp <= 57);
}

func lex_parse_ethiopic_num(p: int, n: int, start: int, end_pos: int): int {
    var clen_box = __ak_alloc(8);
    var total = 0;
    var group = 0;
    var cur = start;
    while (cur < end_pos) {
        var cp = lex_decode_cp(p, n, cur, clen_box);
        var step = __ak_mem_read64(clen_box, 0);
        if (cp >= 0x1369 && cp <= 0x1371) {
            group += (cp - 0x1368);
        } else if (cp >= 0x1372 && cp <= 0x137A) {
            group += (cp - 0x1371) * 10;
        } else if (cp == 0x137B) {
            if (group == 0) { group = 1; }
            total += group * 100;
            group = 0;
        } else if (cp == 0x137C) {
            if (group == 0 && total == 0) { group = 1; }
            total = (total + group) * 10000;
            group = 0;
        }
        cur += step;
    }
    __ak_free(clen_box);
    return total + group;
}

func lex_lookup_kw(w: str): int {
    if (w == "func" || w == "fn" || w == "ተግባር") { return SH_TOK_KW_FUNC; }
    if (w == "var" || w == "ለውጥ") { return SH_TOK_KW_VAR; }
    if (w == "const" || w == "ቋሚ") { return SH_TOK_KW_CONST; }
    if (w == "import" || w == "ጨምር" || w == "አስገባ") { return SH_TOK_KW_IMPORT; }
    if (w == "return" || w == "ተመለስ") { return SH_TOK_KW_RETURN; }
    if (w == "if" || w == "ከሆነ") { return SH_TOK_KW_IF; }
    if (w == "else" || w == "ሌላ") { return SH_TOK_KW_ELSE; }
    if (w == "while" || w == "እስከ") { return SH_TOK_KW_WHILE; }
    if (w == "for" || w == "ለ") { return SH_TOK_KW_FOR; }
    if (w == "in" || w == "ውስጥ") { return SH_TOK_KW_IN; }
    if (w == "break" || w == "ሰብስብ") { return SH_TOK_KW_BREAK; }
    if (w == "continue" || w == "ቀጥል") { return SH_TOK_KW_CONTINUE; }
    if (w == "struct" || w == "መዋቅር") { return SH_TOK_KW_STRUCT; }
    if (w == "enum" || w == "መረጃ") { return SH_TOK_KW_ENUM; }
    if (w == "trait" || w == "ባህሪ") { return SH_TOK_KW_TRAIT; }
    if (w == "impl" || w == "ትግበራ") { return SH_TOK_KW_IMPL; }
    if (w == "switch" || w == "ወደ") { return SH_TOK_KW_SWITCH; }
    if (w == "case" || w == "ጉዳይ") { return SH_TOK_KW_CASE; }
    if (w == "default" || w == "ነባሪ") { return SH_TOK_KW_DEFAULT; }
    if (w == "match" || w == "አዛምድ") { return SH_TOK_KW_MATCH; }
    if (w == "defer" || w == "አስተናግድ") { return SH_TOK_KW_DEFER; }
    if (w == "as" || w == "እንደ") { return SH_TOK_KW_AS; }
    if (w == "type" || w == "አይነት") { return SH_TOK_KW_TYPE; }
    if (w == "unsafe" || w == "ያልተጠበቀ") { return SH_TOK_KW_UNSAFE; }
    if (w == "extern" || w == "ውጭ") { return SH_TOK_KW_EXTERN; }
    if (w == "inline" || w == "ውስጠ_መስመር") { return SH_TOK_KW_INLINE; }
    if (w == "async" || w == "ያልተመሳሰለ") { return SH_TOK_KW_ASYNC; }
    if (w == "await" || w == "ጠብቅ") { return SH_TOK_KW_AWAIT; }
    if (w == "sizeof") { return SH_TOK_KW_SIZEOF; }
    if (w == "alignof") { return SH_TOK_KW_ALIGNOF; }
    if (w == "true" || w == "እውነት" || w == "false" || w == "ሐሰት") { return SH_TOK_BOOL; }
    return SH_TOK_IDENT;
}

func lex_hex_val(b: int): int {
    if (b >= 48 && b <= 57) { return b - 48; }
    if (b >= 65 && b <= 70) { return b - 55; }
    if (b >= 97 && b <= 102) { return b - 87; }
    return -1;
}

func lex_tokenize(eb: int, filename: str, src: str): int {
    var toks = vec_new();
    var n = __ak_str_byte_len(src);
    var p = __ak_str_ptr(src);
    var i = 0;
    var line = 1;
    var col = 1;
    var clen_box = __ak_alloc(8);

    /* Strip UTF-8 BOM if present */
    if (n >= 3 && __ak_mem_read8(p, 0) == 0xEF && __ak_mem_read8(p, 1) == 0xBB && __ak_mem_read8(p, 2) == 0xBF) {
        i = 3;
    }

    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b == 32 || b == 9 || b == 13) {
            i += 1;
            col += 1;
            continue;
        }
        if (b == 10) {
            i += 1;
            line += 1;
            col = 1;
            continue;
        }
        /* Line comment */
        if (b == 47 && i + 1 < n && __ak_mem_read8(p, i + 1) == 47) {
            i += 2;
            col += 2;
            while (i < n && __ak_mem_read8(p, i) != 10) {
                i += 1;
                col += 1;
            }
            continue;
        }
        /* Block comment */
        if (b == 47 && i + 1 < n && __ak_mem_read8(p, i + 1) == 42) {
            var sl = line;
            var sc = col;
            i += 2;
            col += 2;
            var closed = false;
            while (i < n) {
                if (__ak_mem_read8(p, i) == 42 && i + 1 < n && __ak_mem_read8(p, i + 1) == 47) {
                    i += 2;
                    col += 2;
                    closed = true;
                    break;
                }
                if (__ak_mem_read8(p, i) == 10) {
                    line += 1;
                    col = 1;
                    i += 1;
                } else {
                    var _cp = lex_decode_cp(p, n, i, clen_box);
                    var step = __ak_mem_read64(clen_box, 0);
                    i += step;
                    col += 1;
                }
            }
            if (!closed) {
                sh_diag_error(eb, filename, sl, sc, "unterminated block comment");
            }
            continue;
        }

        var sl = line;
        var sc = col;

        /* String literal */
        if (b == 34) {
            i += 1;
            col += 1;
            var sb = sb_new();
            var terminated = false;
            while (i < n) {
                var c = __ak_mem_read8(p, i);
                if (c == 34) {
                    i += 1;
                    col += 1;
                    terminated = true;
                    break;
                }
                if (c == 10) { break; }
                if (c == 92 && i + 1 < n) {
                    var esc = __ak_mem_read8(p, i + 1);
                    if (esc == 110) { sb_append_byte(sb, 10); i += 2; col += 2; }
                    else if (esc == 114) { sb_append_byte(sb, 13); i += 2; col += 2; }
                    else if (esc == 116) { sb_append_byte(sb, 9); i += 2; col += 2; }
                    else if (esc == 92) { sb_append_byte(sb, 92); i += 2; col += 2; }
                    else if (esc == 34) { sb_append_byte(sb, 34); i += 2; col += 2; }
                    else if (esc == 48) { sb_append_byte(sb, 0); i += 2; col += 2; }
                    else if (esc == 120 && i + 3 < n) {
                        var h1 = lex_hex_val(__ak_mem_read8(p, i + 2));
                        var h2 = lex_hex_val(__ak_mem_read8(p, i + 3));
                        if (h1 >= 0 && h2 >= 0) {
                            sb_append_byte(sb, (h1 << 4) | h2);
                            i += 4;
                            col += 4;
                        } else {
                            sb_append_byte(sb, esc);
                            i += 2;
                            col += 2;
                        }
                    } else {
                        sb_append_byte(sb, esc);
                        i += 2;
                        col += 2;
                    }
                } else {
                    var _cp = lex_decode_cp(p, n, i, clen_box);
                    var step = __ak_mem_read64(clen_box, 0);
                    sb_append_bytes(sb, p + i, step);
                    i += step;
                    col += 1;
                }
            }
            if (!terminated) {
                sh_diag_error(eb, filename, sl, sc, "unterminated string literal");
            }
            var sval = sb_finish(sb);
            vec_push(toks, tok_new(SH_TOK_STR, sval, 0, sl, sc));
            continue;
        }

        /* Char literal */
        if (b == 39) {
            i += 1;
            col += 1;
            var ch_val = 0;
            var cs = i;
            if (i < n && __ak_mem_read8(p, i) == 92 && i + 1 < n) {
                var esc = __ak_mem_read8(p, i + 1);
                if (esc == 110) { ch_val = 10; }
                else if (esc == 114) { ch_val = 13; }
                else if (esc == 116) { ch_val = 9; }
                else if (esc == 48) { ch_val = 0; }
                else { ch_val = esc; }
                i += 2;
                col += 2;
            } else if (i < n) {
                ch_val = lex_decode_cp(p, n, i, clen_box);
                var step = __ak_mem_read64(clen_box, 0);
                i += step;
                col += 1;
            }
            var ce = i;
            if (i < n && __ak_mem_read8(p, i) == 39) {
                i += 1;
                col += 1;
            } else {
                sh_diag_error(eb, filename, sl, sc, "unterminated char literal");
            }
            vec_push(toks, tok_new(SH_TOK_CHAR, str_slice_bytes(src, cs, ce), ch_val, sl, sc));
            continue;
        }

        var cp = lex_decode_cp(p, n, i, clen_box);
        var cp_len = __ak_mem_read64(clen_box, 0);

        /* Ge'ez punctuation */
        if (cp == 0x1361) {
            /* ፡ word separator */
            i += cp_len;
            col += 1;
            continue;
        }
        if (cp == 0x1362 || cp == 0x1366) {
            /* ። / ፤ */
            vec_push(toks, tok_new(SH_TOK_SEMI, ";", 0, sl, sc));
            i += cp_len;
            col += 1;
            continue;
        }
        if (cp == 0x1363) {
            /* ፣ */
            vec_push(toks, tok_new(SH_TOK_COMMA, ",", 0, sl, sc));
            i += cp_len;
            col += 1;
            continue;
        }
        if (cp == 0x1365) {
            /* ፥ */
            vec_push(toks, tok_new(SH_TOK_COLON, ":", 0, sl, sc));
            i += cp_len;
            col += 1;
            continue;
        }

        /* Ethiopic numeral literal */
        if (lex_is_ethiopic_num(cp)) {
            var start = i;
            while (i < n) {
                var ncp = lex_decode_cp(p, n, i, clen_box);
                var step = __ak_mem_read64(clen_box, 0);
                if (!lex_is_ethiopic_num(ncp)) { break; }
                i += step;
                col += 1;
            }
            var ival = lex_parse_ethiopic_num(p, n, start, i);
            vec_push(toks, tok_new(SH_TOK_INT, str_slice_bytes(src, start, i), ival, sl, sc));
            continue;
        }

        /* Numeric literals: hex, bin, dec, float */
        if (b >= 48 && b <= 57) {
            var start = i;
            if (b == 48 && i + 1 < n && (__ak_mem_read8(p, i + 1) == 120 || __ak_mem_read8(p, i + 1) == 88)) {
                i += 2;
                col += 2;
                var val = 0;
                while (i < n) {
                    var c = __ak_mem_read8(p, i);
                    if (c == 95) { i += 1; col += 1; continue; }
                    var hv = lex_hex_val(c);
                    if (hv < 0) { break; }
                    val = (val << 4) | hv;
                    i += 1;
                    col += 1;
                }
                vec_push(toks, tok_new(SH_TOK_INT, str_slice_bytes(src, start, i), val, sl, sc));
                continue;
            }
            if (b == 48 && i + 1 < n && (__ak_mem_read8(p, i + 1) == 98 || __ak_mem_read8(p, i + 1) == 66)) {
                i += 2;
                col += 2;
                var val = 0;
                while (i < n) {
                    var c = __ak_mem_read8(p, i);
                    if (c == 95) { i += 1; col += 1; continue; }
                    if (c == 48 || c == 49) {
                        val = (val << 1) | (c - 48);
                        i += 1;
                        col += 1;
                    } else {
                        break;
                    }
                }
                vec_push(toks, tok_new(SH_TOK_INT, str_slice_bytes(src, start, i), val, sl, sc));
                continue;
            }
            var is_float = false;
            var ival = 0;
            while (i < n) {
                var c = __ak_mem_read8(p, i);
                if (c == 95) { i += 1; col += 1; continue; }
                if (c >= 48 && c <= 57) {
                    ival = ival * 10 + (c - 48);
                    i += 1;
                    col += 1;
                } else {
                    break;
                }
            }
            if (i + 1 < n && __ak_mem_read8(p, i) == 46 && __ak_mem_read8(p, i + 1) != 46) {
                var d1 = __ak_mem_read8(p, i + 1);
                if (d1 >= 48 && d1 <= 57) {
                    is_float = true;
                    i += 1;
                    col += 1;
                    while (i < n) {
                        var c = __ak_mem_read8(p, i);
                        if ((c >= 48 && c <= 57) || c == 95) { i += 1; col += 1; }
                        else { break; }
                    }
                }
            }
            if (i < n && (__ak_mem_read8(p, i) == 101 || __ak_mem_read8(p, i) == 69)) {
                is_float = true;
                i += 1;
                col += 1;
                if (i < n && (__ak_mem_read8(p, i) == 43 || __ak_mem_read8(p, i) == 45)) {
                    i += 1;
                    col += 1;
                }
                while (i < n && __ak_mem_read8(p, i) >= 48 && __ak_mem_read8(p, i) <= 57) {
                    i += 1;
                    col += 1;
                }
            }
            if (is_float) {
                vec_push(toks, tok_new(SH_TOK_FLOAT, str_slice_bytes(src, start, i), 0, sl, sc));
            } else {
                vec_push(toks, tok_new(SH_TOK_INT, str_slice_bytes(src, start, i), ival, sl, sc));
            }
            continue;
        }

        /* Identifiers & Keywords */
        if (lex_is_ident_start(cp)) {
            var start = i;
            i += cp_len;
            col += 1;
            while (i < n) {
                var ncp = lex_decode_cp(p, n, i, clen_box);
                var step = __ak_mem_read64(clen_box, 0);
                if (!lex_is_ident_cont(ncp)) { break; }
                i += step;
                col += 1;
            }
            var word = str_slice_bytes(src, start, i);
            var kind = lex_lookup_kw(word);
            var bval = 0;
            if (word == "true" || word == "እውነት") { bval = 1; }
            vec_push(toks, tok_new(kind, word, bval, sl, sc));
            continue;
        }

        /* Multi-char and single-char punctuation / operators */
        var b1 = 0;
        if (i + 1 < n) { b1 = __ak_mem_read8(p, i + 1); }
        var b2 = 0;
        if (i + 2 < n) { b2 = __ak_mem_read8(p, i + 2); }

        if (b == 46 && b1 == 46 && b2 == 46) {
            vec_push(toks, tok_new(SH_TOK_ELLIPSIS, "...", 0, sl, sc)); i += 3; col += 3; continue;
        }
        if (b == 46 && b1 == 46 && b2 == 61) {
            vec_push(toks, tok_new(SH_TOK_DOTDOTEQ, "..=", 0, sl, sc)); i += 3; col += 3; continue;
        }
        if (b == 46 && b1 == 46) {
            vec_push(toks, tok_new(SH_TOK_DOTDOT, "..", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 58 && b1 == 58) {
            vec_push(toks, tok_new(SH_TOK_COLON2, "::", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 45 && b1 == 62) {
            vec_push(toks, tok_new(SH_TOK_ARROW, "->", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 61 && b1 == 62) {
            vec_push(toks, tok_new(SH_TOK_FAT_ARROW, "=>", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 61 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_EQEQ, "==", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 33 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_NEQ, "!=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 60 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_LE, "<=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 62 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_GE, ">=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 60 && b1 == 60) {
            vec_push(toks, tok_new(SH_TOK_SHL, "<<", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 62 && b1 == 62) {
            vec_push(toks, tok_new(SH_TOK_SHR, ">>", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 38 && b1 == 38) {
            vec_push(toks, tok_new(SH_TOK_ANDAND, "&&", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 124 && b1 == 124) {
            vec_push(toks, tok_new(SH_TOK_OROR, "||", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 43 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_PLUS_EQ, "+=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 45 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_MINUS_EQ, "-=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 42 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_STAR_EQ, "*=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 47 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_SLASH_EQ, "/=", 0, sl, sc)); i += 2; col += 2; continue;
        }
        if (b == 37 && b1 == 61) {
            vec_push(toks, tok_new(SH_TOK_MOD_EQ, "%=", 0, sl, sc)); i += 2; col += 2; continue;
        }

        var skind = 0;
        var slex = str_slice_bytes(src, i, i + 1);
        if (b == 40) { skind = SH_TOK_LPAREN; }
        else if (b == 41) { skind = SH_TOK_RPAREN; }
        else if (b == 123) { skind = SH_TOK_LBRACE; }
        else if (b == 125) { skind = SH_TOK_RBRACE; }
        else if (b == 91) { skind = SH_TOK_LBRACK; }
        else if (b == 93) { skind = SH_TOK_RBRACK; }
        else if (b == 44) { skind = SH_TOK_COMMA; }
        else if (b == 59) { skind = SH_TOK_SEMI; }
        else if (b == 58) { skind = SH_TOK_COLON; }
        else if (b == 46) { skind = SH_TOK_DOT; }
        else if (b == 64) { skind = SH_TOK_AT; }
        else if (b == 63) { skind = SH_TOK_QMARK; }
        else if (b == 43) { skind = SH_TOK_PLUS; }
        else if (b == 45) { skind = SH_TOK_MINUS; }
        else if (b == 42) { skind = SH_TOK_STAR; }
        else if (b == 47) { skind = SH_TOK_SLASH; }
        else if (b == 37) { skind = SH_TOK_PERCENT; }
        else if (b == 61) { skind = SH_TOK_EQ; }
        else if (b == 33) { skind = SH_TOK_BANG; }
        else if (b == 60) { skind = SH_TOK_LT; }
        else if (b == 62) { skind = SH_TOK_GT; }
        else if (b == 38) { skind = SH_TOK_AMP; }
        else if (b == 124) { skind = SH_TOK_PIPE; }
        else if (b == 94) { skind = SH_TOK_CARET; }
        else if (b == 126) { skind = SH_TOK_TILDE; }
        else {
            sh_diag_error(eb, filename, sl, sc, "unexpected character in source");
            i += cp_len;
            col += 1;
            continue;
        }
        vec_push(toks, tok_new(skind, slex, 0, sl, sc));
        i += 1;
        col += 1;
    }

    __ak_free(clen_box);
    vec_push(toks, tok_new(SH_TOK_EOF, "", 0, line, col));
    return toks;
}
