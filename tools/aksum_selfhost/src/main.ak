/// AKSUM Stage 2 Self-Hosting Frontend Prototype (written in AKSUM 2.0)
/// Implements Lexer (English + Ge'ez UTF-8 identifiers/keywords), Parser, and Evaluator.

import "std/core";
import "std/str";
import "std/collections";
import "std/io";

const SH_TOK_INT = 1;
const SH_TOK_IDENT = 2;
const SH_TOK_KW_FUNC = 3;
const SH_TOK_KW_VAR = 4;
const SH_TOK_KW_RETURN = 5;
const SH_TOK_OP = 6;
const SH_TOK_STR = 7;

func sh_is_digit(b: int): bool {
    return b >= 48 && b <= 57;
}

func sh_is_ident_start(b: int): bool {
    return (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || b == 95 || b >= 128;
}

func sh_is_ident_cont(b: int): bool {
    return sh_is_ident_start(b) || sh_is_digit(b);
}

/// Lexer returns a svec of "KIND:LEXEME" tokens.
func sh_lex(src: str): int {
    var out = vec_new();
    var n = __ak_str_byte_len(src);
    var p = __ak_str_ptr(src);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b == 32 || b == 9 || b == 10 || b == 13) {
            i += 1;
            continue;
        }
        if (b == 47 && i + 1 < n && __ak_mem_read8(p, i + 1) == 47) {
            while (i < n && __ak_mem_read8(p, i) != 10) { i += 1; }
            continue;
        }
        if (b == 34) {
            i += 1;
            var start = i;
            while (i < n && __ak_mem_read8(p, i) != 34) {
                if (__ak_mem_read8(p, i) == 92 && i + 1 < n) { i += 2; }
                else { i += 1; }
            }
            svec_push(out, int_to_str(SH_TOK_STR) + ":" + str_slice_bytes(src, start, i));
            if (i < n) { i += 1; }
            continue;
        }
        if (sh_is_digit(b)) {
            var start = i;
            while (i < n && sh_is_digit(__ak_mem_read8(p, i))) { i += 1; }
            svec_push(out, int_to_str(SH_TOK_INT) + ":" + str_slice_bytes(src, start, i));
            continue;
        }
        if (sh_is_ident_start(b)) {
            var start = i;
            while (i < n && sh_is_ident_cont(__ak_mem_read8(p, i))) { i += 1; }
            var word = str_slice_bytes(src, start, i);
            var kind = SH_TOK_IDENT;
            if (word == "func" || word == "ተግባር") { kind = SH_TOK_KW_FUNC; }
            else if (word == "var" || word == "ለውጥ") { kind = SH_TOK_KW_VAR; }
            else if (word == "return" || word == "ተመለስ") { kind = SH_TOK_KW_RETURN; }
            svec_push(out, int_to_str(kind) + ":" + word);
            continue;
        }
        svec_push(out, int_to_str(SH_TOK_OP) + ":" + str_slice_bytes(src, i, i + 1));
        i += 1;
    }
    return out;
}

func sh_tok_kind(tok: str): int {
    var c = str_find(tok, ":");
    if (c <= 0) { return 0; }
    return str_parse_int(str_slice_bytes(tok, 0, c));
}

func sh_tok_lexeme(tok: str): str {
    var c = str_find(tok, ":");
    if (c < 0) { return tok; }
    return str_slice_bytes(tok, c + 1, str_byte_len(tok));
}

/// Self-hosted recursive-descent arithmetic + var + return interpreter over token stream.
/// State box (16 bytes): [0]=tokens_svec, [8]=pos
func sh_peek_lex(st: int): str {
    var v = __ak_mem_read64(st, 0);
    var pos = __ak_mem_read64(st, 8);
    if (pos >= vec_len(v)) { return ""; }
    return sh_tok_lexeme(svec_get(v, pos));
}

func sh_peek_kind(st: int): int {
    var v = __ak_mem_read64(st, 0);
    var pos = __ak_mem_read64(st, 8);
    if (pos >= vec_len(v)) { return 0; }
    return sh_tok_kind(svec_get(v, pos));
}

func sh_advance(st: int): str {
    var lex = sh_peek_lex(st);
    __ak_mem_write64(st, 8, __ak_mem_read64(st, 8) + 1);
    return lex;
}

func sh_eval_primary(st: int, env: int): int {
    var k = sh_peek_kind(st);
    var lex = sh_peek_lex(st);
    if (lex == "(") {
        sh_advance(st);
        var v = sh_eval_expr(st, env);
        if (sh_peek_lex(st) == ")") { sh_advance(st); }
        return v;
    }
    if (lex == "-") {
        sh_advance(st);
        return -sh_eval_primary(st, env);
    }
    sh_advance(st);
    if (k == SH_TOK_INT) { return str_parse_int(lex); }
    if (k == SH_TOK_IDENT) { return smap_get(env, lex, 0); }
    return 0;
}

func sh_eval_mul(st: int, env: int): int {
    var lhs = sh_eval_primary(st, env);
    while (true) {
        var op = sh_peek_lex(st);
        if (op == "*" || op == "/" || op == "%") {
            sh_advance(st);
            var rhs = sh_eval_primary(st, env);
            if (op == "*") { lhs = lhs * rhs; }
            else if (op == "/" && rhs != 0) { lhs = lhs / rhs; }
            else if (op == "%" && rhs != 0) { lhs = lhs % rhs; }
        } else {
            break;
        }
    }
    return lhs;
}

func sh_eval_expr(st: int, env: int): int {
    var lhs = sh_eval_mul(st, env);
    while (true) {
        var op = sh_peek_lex(st);
        if (op == "+" || op == "-") {
            sh_advance(st);
            var rhs = sh_eval_mul(st, env);
            if (op == "+") { lhs = lhs + rhs; }
            else { lhs = lhs - rhs; }
        } else {
            break;
        }
    }
    return lhs;
}

/// Parse and execute a mini AKSUM block (`var x = ...; return ...;`) in Stage 2 frontend.
func sh_run_mini_program(src: str): int {
    var toks = sh_lex(src);
    var st = __ak_alloc(16);
    __ak_mem_write64(st, 0, toks);
    __ak_mem_write64(st, 8, 0);
    var env = smap_new();
    var result = 0;

    while (sh_peek_kind(st) != 0) {
        var k = sh_peek_kind(st);
        var lx = sh_peek_lex(st);
        if (k == SH_TOK_KW_VAR) {
            sh_advance(st);
            var vname = sh_advance(st);
            if (sh_peek_lex(st) == "=") { sh_advance(st); }
            var val = sh_eval_expr(st, env);
            smap_set(env, vname, val);
            if (sh_peek_lex(st) == ";") { sh_advance(st); }
        } else if (k == SH_TOK_KW_RETURN) {
            sh_advance(st);
            result = sh_eval_expr(st, env);
            break;
        } else if (k == SH_TOK_KW_FUNC) {
            /* Skip header `func name(...) {` to evaluate body directly */
            while (sh_peek_kind(st) != 0 && sh_peek_lex(st) != "{") { sh_advance(st); }
            if (sh_peek_lex(st) == "{") { sh_advance(st); }
        } else {
            if (lx == "}" || lx == ";") { sh_advance(st); }
            else { result = sh_eval_expr(st, env); }
        }
    }

    smap_free(env);
    __ak_free(st);
    vec_free(toks);
    return result;
}

func main(): int {
    var sample = "ተግባር ዋና(): int {\n  ለውጥ ሀ = 6 * (4 + 3);\n  var b = ሀ - 5;\n  ተመለስ b + 5;\n}";
    var r = sh_run_mini_program(sample);
    io_println("AKSUM Stage 2 Self-Host Frontend eval = " + int_to_str(r));
    return 0;
}
