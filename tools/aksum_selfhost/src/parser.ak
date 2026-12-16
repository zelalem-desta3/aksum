/// AKSUM 2.1 Self-Hosting Compiler — Recursive-Descent Parser & Module Loader

import "std/core";
import "std/str";
import "std/fs";
import "std/collections";
import "common";
import "lexer";
import "ast";

/// Parser state (40 bytes):
/// [0]=toks_vec, [8]=pos, [16]=eb, [24]=filename_ptr, [32]=no_struct_lit (0/1)
func ps_new(toks: int, eb: int, filename: str): int {
    var ps = __ak_alloc(40);
    __ak_mem_write64(ps, 0, toks);
    __ak_mem_write64(ps, 8, 0);
    __ak_mem_write64(ps, 16, eb);
    __ak_mem_write64(ps, 24, __ak_str_ptr(filename));
    __ak_mem_write64(ps, 32, 0);
    return ps;
}

func ps_free(ps: int): void { __ak_free(ps); }
func ps_toks(ps: int): int { return __ak_mem_read64(ps, 0); }
func ps_pos(ps: int): int { return __ak_mem_read64(ps, 8); }
func ps_set_pos(ps: int, p: int): void { __ak_mem_write64(ps, 8, p); }
func ps_eb(ps: int): int { return __ak_mem_read64(ps, 16); }
func ps_file(ps: int): str { return __ak_ptr_to_str(__ak_mem_read64(ps, 24)); }
func ps_no_struct(ps: int): int { return __ak_mem_read64(ps, 32); }
func ps_set_no_struct(ps: int, v: int): void { __ak_mem_write64(ps, 32, v); }

func ps_peek_at(ps: int, off: int): int {
    var v = ps_toks(ps);
    var idx = ps_pos(ps) + off;
    var n = vec_len(v);
    if (idx < 0) { idx = 0; }
    if (idx >= n) { return vec_get(v, n - 1); }
    return vec_get(v, idx);
}

func ps_peek(ps: int): int { return ps_peek_at(ps, 0); }
func ps_kind(ps: int): int { return tok_kind(ps_peek(ps)); }
func ps_lex(ps: int): str { return tok_lex(ps_peek(ps)); }
func ps_line(ps: int): int { return tok_line(ps_peek(ps)); }
func ps_col(ps: int): int { return tok_col(ps_peek(ps)); }

func ps_adv(ps: int): int {
    var t = ps_peek(ps);
    var n = vec_len(ps_toks(ps));
    if (ps_pos(ps) + 1 < n) {
        ps_set_pos(ps, ps_pos(ps) + 1);
    }
    return t;
}

func ps_match(ps: int, kind: int): bool {
    if (ps_kind(ps) == kind) {
        ps_adv(ps);
        return true;
    }
    return false;
}

func ps_expect(ps: int, kind: int, msg: str): int {
    var t = ps_peek(ps);
    if (tok_kind(t) == kind) {
        return ps_adv(ps);
    }
    sh_diag_error(ps_eb(ps), ps_file(ps), tok_line(t), tok_col(t), msg + " (got '" + tok_lex(t) + "')");
    return t;
}

func ps_is_ctx_ident(k: int): bool {
    return k == SH_TOK_IDENT || k == SH_TOK_KW_MATCH || k == SH_TOK_KW_DEFAULT ||
           k == SH_TOK_KW_CASE || k == SH_TOK_KW_TYPE || k == SH_TOK_KW_INLINE ||
           k == SH_TOK_KW_ASYNC || k == SH_TOK_KW_IN ||
           k == SH_TOK_KW_UNSAFE;
}

func ps_expect_ident(ps: int, msg: str): int {
    var t = ps_peek(ps);
    if (ps_is_ctx_ident(tok_kind(t))) {
        return ps_adv(ps);
    }
    sh_diag_error(ps_eb(ps), ps_file(ps), tok_line(t), tok_col(t), msg + " (got '" + tok_lex(t) + "')");
    return t;
}

func ps_skip_semi(ps: int): void {
    while (ps_kind(ps) == SH_TOK_SEMI) {
        ps_adv(ps);
    }
}

func ps_skip_angle_args(ps: int): str {
    if (ps_kind(ps) != SH_TOK_LT) { return ""; }
    ps_adv(ps);
    var first = "";
    var depth = 1;
    while (depth > 0 && ps_kind(ps) != SH_TOK_EOF) {
        var k = ps_kind(ps);
        if (k == SH_TOK_LT) { depth += 1; ps_adv(ps); }
        else if (k == SH_TOK_GT) { depth -= 1; ps_adv(ps); }
        else if (k == SH_TOK_SHR) {
            if (depth >= 2) { depth -= 2; ps_adv(ps); }
            else { depth = 0; ps_adv(ps); }
        } else {
            if (first == "") { first = tok_lex(ps_peek(ps)); }
            ps_adv(ps);
        }
    }
    return first;
}

/// Parses a type annotation into a pair [ty_tag, ty_name] via a 16-byte out box
func ps_parse_type(ps: int, out_box: int): void {
    /* Reference or pointer prefixes: *mut T, *T, &mut T, &T */
    if (ps_kind(ps) == SH_TOK_STAR || ps_kind(ps) == SH_TOK_AMP) {
        ps_adv(ps);
        if (ps_kind(ps) == SH_TOK_IDENT && ps_lex(ps) == "mut") { ps_adv(ps); }
        var tmp = __ak_alloc(16);
        ps_parse_type(ps, tmp);
        var in_name = __ak_ptr_to_str(__ak_mem_read64(tmp, 8));
        __ak_free(tmp);
        __ak_mem_write64(out_box, 0, TY_PTR);
        __ak_mem_write64(out_box, 8, __ak_str_ptr("*" + in_name));
        return;
    }

    /* Array types: [] or [T] or [T; N] */
    if (ps_match(ps, SH_TOK_LBRACK)) {
        if (!ps_match(ps, SH_TOK_RBRACK)) {
            var tmp = __ak_alloc(16);
            ps_parse_type(ps, tmp);
            __ak_free(tmp);
            if (ps_match(ps, SH_TOK_SEMI)) {
                ps_parse_expr(ps);
            }
            ps_expect(ps, SH_TOK_RBRACK, "expected ']' in array type");
        }
        __ak_mem_write64(out_box, 0, TY_ARRAY);
        __ak_mem_write64(out_box, 8, __ak_str_ptr("[]"));
        return;
    }

    /* Tuple types: (T1, T2, ...) */
    if (ps_match(ps, SH_TOK_LPAREN)) {
        var tmp = __ak_alloc(16);
        if (ps_kind(ps) != SH_TOK_RPAREN) {
            ps_parse_type(ps, tmp);
            while (ps_match(ps, SH_TOK_COMMA)) {
                if (ps_kind(ps) == SH_TOK_RPAREN) { break; }
                ps_parse_type(ps, tmp);
            }
        }
        __ak_free(tmp);
        ps_expect(ps, SH_TOK_RPAREN, "expected ')' in tuple type");
        __ak_mem_write64(out_box, 0, TY_TUPLE);
        __ak_mem_write64(out_box, 8, __ak_str_ptr("tuple"));
        return;
    }

    /* Function types: fn(A, B) -> R or fn(A): R */
    if (ps_kind(ps) == SH_TOK_KW_FUNC) {
        ps_adv(ps);
        ps_expect(ps, SH_TOK_LPAREN, "expected '(' in fn type");
        var tmp = __ak_alloc(16);
        if (ps_kind(ps) != SH_TOK_RPAREN) {
            ps_parse_type(ps, tmp);
            while (ps_match(ps, SH_TOK_COMMA)) {
                if (ps_kind(ps) == SH_TOK_RPAREN) { break; }
                ps_parse_type(ps, tmp);
            }
        }
        ps_expect(ps, SH_TOK_RPAREN, "expected ')' in fn type");
        if (ps_match(ps, SH_TOK_ARROW) || ps_match(ps, SH_TOK_COLON)) {
            ps_parse_type(ps, tmp);
        }
        __ak_free(tmp);
        __ak_mem_write64(out_box, 0, TY_FN);
        __ak_mem_write64(out_box, 8, __ak_str_ptr("fn"));
        return;
    }

    if (ps_match(ps, SH_TOK_BANG)) {
        __ak_mem_write64(out_box, 0, TY_VOID);
        __ak_mem_write64(out_box, 8, __ak_str_ptr("never"));
        return;
    }

    var t = ps_expect_ident(ps, "expected type name");
    var tname = tok_lex(t);
    if (ps_kind(ps) == SH_TOK_LT) {
        ps_skip_angle_args(ps);
    }
    var ty = ty_from_name(tname);
    if (tname == "Future") { ty = TY_FUTURE; }
    __ak_mem_write64(out_box, 0, ty);
    __ak_mem_write64(out_box, 8, __ak_str_ptr(tname));
}

func ps_looks_like_closure_pipe(ps: int): bool {
    if (ps_kind(ps) == SH_TOK_OROR) { return true; }
    if (ps_kind(ps) != SH_TOK_PIPE) { return false; }
    return true;
}

func ps_parse_closure(ps: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);
    var params = vec_new();
    if (ps_match(ps, SH_TOK_OROR)) {
        /* Zero params */
    } else {
        ps_expect(ps, SH_TOK_PIPE, "expected '|'");
        if (ps_kind(ps) != SH_TOK_PIPE) {
            while (true) {
                var pn = ps_expect_ident(ps, "expected closure parameter name");
                var pty = TY_I64;
                var pname_ty = "i64";
                if (ps_match(ps, SH_TOK_COLON)) {
                    var tb = __ak_alloc(16);
                    ps_parse_type(ps, tb);
                    pty = __ak_mem_read64(tb, 0);
                    pname_ty = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
                    __ak_free(tb);
                }
                vec_push(params, param_new(tok_lex(pn), pty, pname_ty, 0));
                if (!ps_match(ps, SH_TOK_COMMA)) { break; }
            }
        }
        ps_expect(ps, SH_TOK_PIPE, "expected closing '|'");
    }

    var ret_ty = TY_I64;
    var ret_name = "i64";
    if (ps_match(ps, SH_TOK_COLON) || ps_match(ps, SH_TOK_ARROW)) {
        var rb = __ak_alloc(16);
        ps_parse_type(ps, rb);
        ret_ty = __ak_mem_read64(rb, 0);
        ret_name = __ak_ptr_to_str(__ak_mem_read64(rb, 8));
        __ak_free(rb);
    }

    var body = 0;
    if (ps_kind(ps) == SH_TOK_LBRACE) {
        body = ps_parse_block(ps);
    } else {
        var bl = ps_line(ps);
        var bc = ps_col(ps);
        var expr = ps_parse_expr(ps);
        var ret = ast_new(NK_RETURN, bl, bc);
        ast_set_n1(ret, expr);
        var blk = ast_new(NK_BLOCK, bl, bc);
        var stmts = vec_new();
        vec_push(stmts, ret);
        ast_set_vec1(blk, stmts);
        body = blk;
    }

    var node = ast_new(NK_CLOSURE, line, col);
    ast_set_vec1(node, params);
    ast_set_n1(node, body);
    ast_set_v1(node, ret_ty);
    ast_set_s1(node, ret_name);
    return node;
}

func ps_parse_primary(ps: int): int {
    var t = ps_peek(ps);
    var k = tok_kind(t);
    var line = tok_line(t);
    var col = tok_col(t);

    if (k == SH_TOK_INT) {
        ps_adv(ps);
        var n = ast_new(NK_INT, line, col);
        ast_set_v1(n, tok_ival(t));
        ast_set_s1(n, tok_lex(t));
        return n;
    }
    if (k == SH_TOK_FLOAT) {
        ps_adv(ps);
        var n = ast_new(NK_FLOAT, line, col);
        ast_set_s1(n, tok_lex(t));
        return n;
    }
    if (k == SH_TOK_STR) {
        ps_adv(ps);
        var n = ast_new(NK_STR, line, col);
        ast_set_s1(n, tok_lex(t));
        return n;
    }
    if (k == SH_TOK_CHAR) {
        ps_adv(ps);
        var n = ast_new(NK_CHAR, line, col);
        ast_set_v1(n, tok_ival(t));
        return n;
    }
    if (k == SH_TOK_BOOL) {
        ps_adv(ps);
        var n = ast_new(NK_BOOL, line, col);
        ast_set_v1(n, tok_ival(t));
        return n;
    }
    if (k == SH_TOK_PIPE || k == SH_TOK_OROR) {
        return ps_parse_closure(ps);
    }
    if (k == SH_TOK_KW_SIZEOF || k == SH_TOK_KW_ALIGNOF) {
        ps_adv(ps);
        var tname = "";
        var ttag = TY_I64;
        if (ps_match(ps, SH_TOK_LT)) {
            var tb = __ak_alloc(16);
            ps_parse_type(ps, tb);
            ttag = __ak_mem_read64(tb, 0);
            tname = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
            __ak_free(tb);
            ps_expect(ps, SH_TOK_GT, "expected '>' after sizeof/alignof type");
            ps_expect(ps, SH_TOK_LPAREN, "expected '('");
            ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
        } else {
            ps_expect(ps, SH_TOK_LPAREN, "expected '('");
            var tb = __ak_alloc(16);
            ps_parse_type(ps, tb);
            ttag = __ak_mem_read64(tb, 0);
            tname = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
            __ak_free(tb);
            ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
        }
        var kind_out = NK_SIZEOF;
        if (k == SH_TOK_KW_ALIGNOF) { kind_out = NK_ALIGNOF; }
        var n = ast_new(kind_out, line, col);
        ast_set_v1(n, ttag);
        ast_set_s1(n, tname);
        return n;
    }

    /* Array literal [a, b, c] or repeat literal [val; N] */
    if (ps_match(ps, SH_TOK_LBRACK)) {
        if (ps_match(ps, SH_TOK_RBRACK)) {
            var empty_arr = ast_new(NK_ARRAY_LIT, line, col);
            ast_set_vec1(empty_arr, vec_new());
            return empty_arr;
        }
        var saved_ns = ps_no_struct(ps);
        ps_set_no_struct(ps, 0);
        var first = ps_parse_expr(ps);
        if (ps_match(ps, SH_TOK_SEMI)) {
            var count_expr = ps_parse_expr(ps);
            ps_set_no_struct(ps, saved_ns);
            ps_expect(ps, SH_TOK_RBRACK, "expected ']'");
            var rep = ast_new(NK_ARRAY_REP, line, col);
            ast_set_n1(rep, first);
            ast_set_n2(rep, count_expr);
            return rep;
        }
        var elems = vec_new();
        vec_push(elems, first);
        while (ps_match(ps, SH_TOK_COMMA)) {
            if (ps_kind(ps) == SH_TOK_RBRACK) { break; }
            vec_push(elems, ps_parse_expr(ps));
        }
        ps_set_no_struct(ps, saved_ns);
        ps_expect(ps, SH_TOK_RBRACK, "expected ']'");
        var arr = ast_new(NK_ARRAY_LIT, line, col);
        ast_set_vec1(arr, elems);
        return arr;
    }

    /* Grouping or Tuple literal: (expr) or (a, b, ...) */
    if (ps_match(ps, SH_TOK_LPAREN)) {
        var saved_ns = ps_no_struct(ps);
        ps_set_no_struct(ps, 0);
        if (ps_match(ps, SH_TOK_RPAREN)) {
            ps_set_no_struct(ps, saved_ns);
            var tup0 = ast_new(NK_TUPLE_LIT, line, col);
            ast_set_vec1(tup0, vec_new());
            return tup0;
        }
        var first = ps_parse_expr(ps);
        if (ps_match(ps, SH_TOK_COMMA)) {
            var items = vec_new();
            vec_push(items, first);
            if (ps_kind(ps) != SH_TOK_RPAREN) {
                while (true) {
                    vec_push(items, ps_parse_expr(ps));
                    if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                    if (ps_kind(ps) == SH_TOK_RPAREN) { break; }
                }
            }
            ps_set_no_struct(ps, saved_ns);
            ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
            var tup = ast_new(NK_TUPLE_LIT, line, col);
            ast_set_vec1(tup, items);
            return tup;
        }
        ps_set_no_struct(ps, saved_ns);
        ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
        return first;
    }

    if (ps_is_ctx_ident(k)) {
        ps_adv(ps);
        var name = tok_lex(t);

        /* Enum variant: Name::Variant or Name::Variant(args...) */
        if (ps_match(ps, SH_TOK_COLON2)) {
            var vtok = ps_expect_ident(ps, "expected enum variant name");
            var vname = tok_lex(vtok);
            var vargs = vec_new();
            if (ps_match(ps, SH_TOK_LPAREN)) {
                var saved_ns = ps_no_struct(ps);
                ps_set_no_struct(ps, 0);
                if (ps_kind(ps) != SH_TOK_RPAREN) {
                    while (true) {
                        vec_push(vargs, ps_parse_expr(ps));
                        if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                    }
                }
                ps_set_no_struct(ps, saved_ns);
                ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
            }
            var en = ast_new(NK_ENUM_INIT, line, col);
            ast_set_s1(en, name);
            ast_set_s2(en, vname);
            ast_set_vec1(en, vargs);
            return en;
        }

        /* Struct literal: Name { field: val, ... } (if allowed & looks like field: val or }) */
        if (ps_no_struct(ps) == 0 && ps_kind(ps) == SH_TOK_LBRACE) {
            var t1 = tok_kind(ps_peek_at(ps, 1));
            var t2 = tok_kind(ps_peek_at(ps, 2));
            if (t1 == SH_TOK_RBRACE || (ps_is_ctx_ident(t1) && t2 == SH_TOK_COLON)) {
                ps_adv(ps);
                var fnames = vec_new();
                var fvals = vec_new();
                while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
                    var ft = ps_expect_ident(ps, "expected struct field name");
                    ps_expect(ps, SH_TOK_COLON, "expected ':'");
                    var fv = ps_parse_expr(ps);
                    svec_push(fnames, tok_lex(ft));
                    vec_push(fvals, fv);
                    if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                }
                ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
                var sl = ast_new(NK_STRUCT_LIT, line, col);
                ast_set_s1(sl, name);
                ast_set_vec1(sl, fnames);
                ast_set_vec2(sl, fvals);
                return sl;
            }
        }

        /* Explicit generic call: name<T>(args) */
        if (ps_kind(ps) == SH_TOK_LT && tok_kind(ps_peek_at(ps, 1)) != SH_TOK_EOF) {
            /* Heuristic: check if matching '>' followed by '(' */
            var saved_p = ps_pos(ps);
            var gen_hint = ps_skip_angle_args(ps);
            if (ps_kind(ps) == SH_TOK_LPAREN) {
                ps_adv(ps);
                var args = vec_new();
                var saved_ns = ps_no_struct(ps);
                ps_set_no_struct(ps, 0);
                if (ps_kind(ps) != SH_TOK_RPAREN) {
                    while (true) {
                        vec_push(args, ps_parse_expr(ps));
                        if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                    }
                }
                ps_set_no_struct(ps, saved_ns);
                ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
                var c = ast_new(NK_CALL, line, col);
                ast_set_s1(c, name);
                ast_set_s2(c, gen_hint);
                ast_set_vec1(c, args);
                return c;
            }
            ps_set_pos(ps, saved_p);
        }

        var id = ast_new(NK_IDENT, line, col);
        ast_set_s1(id, name);
        return id;
    }

    sh_diag_error(ps_eb(ps), ps_file(ps), line, col, "unexpected token '" + tok_lex(t) + "' in expression");
    ps_adv(ps);
    return ast_new(NK_INT, line, col);
}

func ps_parse_postfix(ps: int): int {
    var expr = ps_parse_primary(ps);
    while (true) {
        var line = ps_line(ps);
        var col = ps_col(ps);
        if (ps_match(ps, SH_TOK_LPAREN)) {
            var args = vec_new();
            var saved_ns = ps_no_struct(ps);
            ps_set_no_struct(ps, 0);
            if (ps_kind(ps) != SH_TOK_RPAREN) {
                while (true) {
                    vec_push(args, ps_parse_expr(ps));
                    if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                    if (ps_kind(ps) == SH_TOK_RPAREN) { break; }
                }
            }
            ps_set_no_struct(ps, saved_ns);
            ps_expect(ps, SH_TOK_RPAREN, "expected ')' after arguments");
            var call = ast_new(NK_CALL, line, col);
            if (ast_kind(expr) == NK_IDENT) {
                ast_set_s1(call, ast_s1(expr));
            } else {
                ast_set_n1(call, expr);
            }
            ast_set_vec1(call, args);
            expr = call;
            continue;
        }
        if (ps_match(ps, SH_TOK_LBRACK)) {
            var saved_ns = ps_no_struct(ps);
            ps_set_no_struct(ps, 0);
            var idx = ps_parse_expr(ps);
            ps_set_no_struct(ps, saved_ns);
            ps_expect(ps, SH_TOK_RBRACK, "expected ']'");
            var ix = ast_new(NK_INDEX, line, col);
            ast_set_n1(ix, expr);
            ast_set_n2(ix, idx);
            expr = ix;
            continue;
        }
        if (ps_match(ps, SH_TOK_DOT)) {
            if (ps_match(ps, SH_TOK_KW_AWAIT)) {
                var aw = ast_new(NK_AWAIT, line, col);
                ast_set_n1(aw, expr);
                expr = aw;
                continue;
            }
            if (ps_kind(ps) == SH_TOK_INT) {
                var itok = ps_adv(ps);
                var fld = ast_new(NK_FIELD, line, col);
                ast_set_n1(fld, expr);
                ast_set_s1(fld, tok_lex(itok));
                ast_set_v1(fld, tok_ival(itok));
                ast_set_v2(fld, 1); /* tuple index flag */
                expr = fld;
                continue;
            }
            var mt = ps_expect_ident(ps, "expected member name after '.'");
            var mname = tok_lex(mt);
            if (ps_match(ps, SH_TOK_LPAREN)) {
                var args = vec_new();
                var saved_ns = ps_no_struct(ps);
                ps_set_no_struct(ps, 0);
                if (ps_kind(ps) != SH_TOK_RPAREN) {
                    while (true) {
                        vec_push(args, ps_parse_expr(ps));
                        if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                        if (ps_kind(ps) == SH_TOK_RPAREN) { break; }
                    }
                }
                ps_set_no_struct(ps, saved_ns);
                ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
                var mc = ast_new(NK_METHOD_CALL, line, col);
                ast_set_n1(mc, expr);
                ast_set_s1(mc, mname);
                ast_set_vec1(mc, args);
                expr = mc;
            } else {
                var fld = ast_new(NK_FIELD, line, col);
                ast_set_n1(fld, expr);
                ast_set_s1(fld, mname);
                expr = fld;
            }
            continue;
        }
        break;
    }
    return expr;
}

func ps_parse_unary(ps: int): int {
    var k = ps_kind(ps);
    var line = ps_line(ps);
    var col = ps_col(ps);
    if (k == SH_TOK_MINUS || k == SH_TOK_BANG || k == SH_TOK_TILDE ||
        k == SH_TOK_STAR || k == SH_TOK_KW_AWAIT) {
        var op = tok_lex(ps_adv(ps));
        var inner = ps_parse_unary(ps);
        if (k == SH_TOK_KW_AWAIT) {
            var aw = ast_new(NK_AWAIT, line, col);
            ast_set_n1(aw, inner);
            return aw;
        }
        var u = ast_new(NK_UNOP, line, col);
        ast_set_s1(u, op);
        ast_set_n1(u, inner);
        return u;
    }
    if (ps_match(ps, SH_TOK_AMP)) {
        if (ps_kind(ps) == SH_TOK_IDENT && (ps_lex(ps) == "raw" || ps_lex(ps) == "mut")) {
            ps_adv(ps);
            if (ps_kind(ps) == SH_TOK_IDENT && ps_lex(ps) == "mut") { ps_adv(ps); }
        }
        var inner = ps_parse_unary(ps);
        var u = ast_new(NK_UNOP, line, col);
        ast_set_s1(u, "&");
        ast_set_n1(u, inner);
        return u;
    }
    return ps_parse_postfix(ps);
}

func ps_parse_cast(ps: int): int {
    var expr = ps_parse_unary(ps);
    while (ps_match(ps, SH_TOK_KW_AS)) {
        var line = ps_line(ps);
        var col = ps_col(ps);
        var tb = __ak_alloc(16);
        ps_parse_type(ps, tb);
        var ty = __ak_mem_read64(tb, 0);
        var tname = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
        __ak_free(tb);
        var c = ast_new(NK_CAST, line, col);
        ast_set_n1(c, expr);
        ast_set_v1(c, ty);
        ast_set_s1(c, tname);
        expr = c;
    }
    return expr;
}

func ps_parse_mul(ps: int): int {
    var lhs = ps_parse_cast(ps);
    while (ps_kind(ps) == SH_TOK_STAR || ps_kind(ps) == SH_TOK_SLASH || ps_kind(ps) == SH_TOK_PERCENT) {
        var t = ps_adv(ps);
        var rhs = ps_parse_cast(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, tok_lex(t));
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_add(ps: int): int {
    var lhs = ps_parse_mul(ps);
    while (ps_kind(ps) == SH_TOK_PLUS || ps_kind(ps) == SH_TOK_MINUS) {
        var t = ps_adv(ps);
        var rhs = ps_parse_mul(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, tok_lex(t));
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_shift(ps: int): int {
    var lhs = ps_parse_add(ps);
    while (ps_kind(ps) == SH_TOK_SHL || ps_kind(ps) == SH_TOK_SHR) {
        var t = ps_adv(ps);
        var rhs = ps_parse_add(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, tok_lex(t));
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_rel(ps: int): int {
    var lhs = ps_parse_shift(ps);
    while (ps_kind(ps) == SH_TOK_LT || ps_kind(ps) == SH_TOK_LE ||
           ps_kind(ps) == SH_TOK_GT || ps_kind(ps) == SH_TOK_GE) {
        var t = ps_adv(ps);
        var rhs = ps_parse_shift(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, tok_lex(t));
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_eq(ps: int): int {
    var lhs = ps_parse_rel(ps);
    while (ps_kind(ps) == SH_TOK_EQEQ || ps_kind(ps) == SH_TOK_NEQ) {
        var t = ps_adv(ps);
        var rhs = ps_parse_rel(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, tok_lex(t));
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_bitand(ps: int): int {
    var lhs = ps_parse_eq(ps);
    while (ps_kind(ps) == SH_TOK_AMP) {
        var t = ps_adv(ps);
        var rhs = ps_parse_eq(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, "&");
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_bitxor(ps: int): int {
    var lhs = ps_parse_bitand(ps);
    while (ps_kind(ps) == SH_TOK_CARET) {
        var t = ps_adv(ps);
        var rhs = ps_parse_bitand(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, "^");
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_bitor(ps: int): int {
    var lhs = ps_parse_bitxor(ps);
    while (ps_kind(ps) == SH_TOK_PIPE) {
        var t = ps_adv(ps);
        var rhs = ps_parse_bitxor(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, "|");
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_logand(ps: int): int {
    var lhs = ps_parse_bitor(ps);
    while (ps_kind(ps) == SH_TOK_ANDAND) {
        var t = ps_adv(ps);
        var rhs = ps_parse_bitor(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, "&&");
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_expr(ps: int): int {
    var lhs = ps_parse_logand(ps);
    while (ps_kind(ps) == SH_TOK_OROR) {
        var t = ps_adv(ps);
        var rhs = ps_parse_logand(ps);
        var b = ast_new(NK_BINOP, tok_line(t), tok_col(t));
        ast_set_s1(b, "||");
        ast_set_n1(b, lhs);
        ast_set_n2(b, rhs);
        lhs = b;
    }
    return lhs;
}

func ps_parse_assign_or_expr(ps: int): int {
    var lhs = ps_parse_expr(ps);
    var k = ps_kind(ps);
    if (k == SH_TOK_EQ || k == SH_TOK_PLUS_EQ || k == SH_TOK_MINUS_EQ ||
        k == SH_TOK_STAR_EQ || k == SH_TOK_SLASH_EQ || k == SH_TOK_MOD_EQ) {
        var t = ps_adv(ps);
        var rhs = ps_parse_expr(ps);
        var asg = ast_new(NK_ASSIGN, tok_line(t), tok_col(t));
        ast_set_s1(asg, tok_lex(t));
        ast_set_n1(asg, lhs);
        ast_set_n2(asg, rhs);
        return asg;
    }
    var es = ast_new(NK_EXPR_STMT, ast_line(lhs), ast_col(lhs));
    ast_set_n1(es, lhs);
    return es;
}

func ps_parse_var_decl(ps: int, is_const: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);

    /* Tuple destructuring: var (a, b) = expr */
    if (is_const == 0 && ps_match(ps, SH_TOK_LPAREN)) {
        var names = vec_new();
        while (ps_kind(ps) != SH_TOK_RPAREN && ps_kind(ps) != SH_TOK_EOF) {
            var nt = ps_expect_ident(ps, "expected tuple binding name");
            svec_push(names, tok_lex(nt));
            if (!ps_match(ps, SH_TOK_COMMA)) { break; }
        }
        ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
        ps_expect(ps, SH_TOK_EQ, "expected '=' in tuple destructuring");
        var init = ps_parse_expr(ps);
        var td = ast_new(NK_TUPLE_DEST, line, col);
        ast_set_vec1(td, names);
        ast_set_n1(td, init);
        return td;
    }

    var nt = ps_expect_ident(ps, "expected variable name");
    var ty = TY_UNKNOWN;
    var ty_name = "";
    if (ps_match(ps, SH_TOK_COLON)) {
        var tb = __ak_alloc(16);
        ps_parse_type(ps, tb);
        ty = __ak_mem_read64(tb, 0);
        ty_name = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
        __ak_free(tb);
    }
    var init = 0;
    if (ps_match(ps, SH_TOK_EQ)) {
        init = ps_parse_expr(ps);
    }
    var v = ast_new(NK_VAR, line, col);
    ast_set_s1(v, tok_lex(nt));
    ast_set_s2(v, ty_name);
    ast_set_v1(v, ty);
    ast_set_v2(v, is_const);
    ast_set_n1(v, init);
    return v;
}

func ps_parse_block(ps: int): int {
    var t = ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
    var stmts = vec_new();
    while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
        var s = ps_parse_stmt(ps);
        if (s != 0) { vec_push(stmts, s); }
        ps_skip_semi(ps);
    }
    ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
    var blk = ast_new(NK_BLOCK, tok_line(t), tok_col(t));
    ast_set_vec1(blk, stmts);
    return blk;
}

func ps_parse_if(ps: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);
    var has_p = ps_match(ps, SH_TOK_LPAREN);
    var saved_ns = ps_no_struct(ps);
    if (has_p) { ps_set_no_struct(ps, 0); } else { ps_set_no_struct(ps, 1); }
    var cond = ps_parse_expr(ps);
    ps_set_no_struct(ps, saved_ns);
    if (has_p) { ps_expect(ps, SH_TOK_RPAREN, "expected ')'"); }
    var then_b = ps_parse_block(ps);
    var else_b = 0;
    if (ps_match(ps, SH_TOK_KW_ELSE)) {
        if (ps_match(ps, SH_TOK_KW_IF)) {
            else_b = ps_parse_if(ps);
        } else {
            else_b = ps_parse_block(ps);
        }
    }
    var n = ast_new(NK_IF, line, col);
    ast_set_n1(n, cond);
    ast_set_n2(n, then_b);
    ast_set_n3(n, else_b);
    return n;
}

func ps_parse_for(ps: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);
    var has_p = ps_match(ps, SH_TOK_LPAREN);
    if (ps_is_ctx_ident(ps_kind(ps)) && tok_kind(ps_peek_at(ps, 1)) == SH_TOK_KW_IN) {
        var vtok = ps_adv(ps);
        ps_adv(ps);
        var saved_ns = ps_no_struct(ps);
        ps_set_no_struct(ps, 1);
        var start_e = ps_parse_expr(ps);
        var end_e = 0;
        var incl = 0;
        if (ps_match(ps, SH_TOK_DOTDOT) || ps_match(ps, SH_TOK_DOTDOTEQ)) {
            if (tok_kind(ps_peek_at(ps, -1)) == SH_TOK_DOTDOTEQ) { incl = 1; }
            end_e = ps_parse_expr(ps);
        }
        ps_set_no_struct(ps, saved_ns);
        if (has_p) { ps_expect(ps, SH_TOK_RPAREN, "expected ')'"); }
        var body = ps_parse_block(ps);
        var fi = ast_new(NK_FOR_IN, line, col);
        ast_set_s1(fi, tok_lex(vtok));
        ast_set_n1(fi, start_e);
        ast_set_n2(fi, end_e);
        ast_set_n3(fi, body);
        ast_set_v1(fi, incl);
        return fi;
    }

    var init = 0;
    if (ps_kind(ps) != SH_TOK_SEMI) {
        if (ps_match(ps, SH_TOK_KW_VAR)) { init = ps_parse_var_decl(ps, 0); }
        else { init = ps_parse_assign_or_expr(ps); }
    }
    ps_expect(ps, SH_TOK_SEMI, "expected ';' in for");
    var cond = 0;
    if (ps_kind(ps) != SH_TOK_SEMI) { cond = ps_parse_expr(ps); }
    ps_expect(ps, SH_TOK_SEMI, "expected ';' in for");
    var upd = 0;
    if (ps_kind(ps) != SH_TOK_LBRACE && !(has_p && ps_kind(ps) == SH_TOK_RPAREN)) {
        upd = ps_parse_assign_or_expr(ps);
    }
    if (has_p) { ps_expect(ps, SH_TOK_RPAREN, "expected ')'"); }
    var body = ps_parse_block(ps);
    var fn_node = ast_new(NK_FOR, line, col);
    ast_set_n1(fn_node, init);
    ast_set_n2(fn_node, cond);
    ast_set_n3(fn_node, upd);
    var bv = vec_new();
    vec_push(bv, body);
    ast_set_vec1(fn_node, bv);
    return fn_node;
}

func ps_parse_switch(ps: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);
    var saved_ns = ps_no_struct(ps);
    ps_set_no_struct(ps, 1);
    var disc = ps_parse_expr(ps);
    ps_set_no_struct(ps, saved_ns);
    ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
    var arms = vec_new();
    while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
        if (ps_match(ps, SH_TOK_KW_CASE)) {
            var val_expr = ps_parse_expr(ps);
            ps_expect(ps, SH_TOK_COLON, "expected ':'");
            var body = 0;
            if (ps_kind(ps) == SH_TOK_LBRACE) {
                body = ps_parse_block(ps);
            } else {
                var stmts = vec_new();
                while (ps_kind(ps) != SH_TOK_KW_CASE && ps_kind(ps) != SH_TOK_KW_DEFAULT &&
                       ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
                    vec_push(stmts, ps_parse_stmt(ps));
                    ps_skip_semi(ps);
                }
                body = ast_new(NK_BLOCK, line, col);
                ast_set_vec1(body, stmts);
            }
            vec_push(arms, arm_new("case", val_expr, 0, body));
        } else if (ps_match(ps, SH_TOK_KW_DEFAULT)) {
            ps_expect(ps, SH_TOK_COLON, "expected ':'");
            var body = 0;
            if (ps_kind(ps) == SH_TOK_LBRACE) {
                body = ps_parse_block(ps);
            } else {
                var stmts = vec_new();
                while (ps_kind(ps) != SH_TOK_KW_CASE && ps_kind(ps) != SH_TOK_KW_DEFAULT &&
                       ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
                    vec_push(stmts, ps_parse_stmt(ps));
                    ps_skip_semi(ps);
                }
                body = ast_new(NK_BLOCK, line, col);
                ast_set_vec1(body, stmts);
            }
            vec_push(arms, arm_new("default", 0, 0, body));
        } else {
            sh_diag_error(ps_eb(ps), ps_file(ps), ps_line(ps), ps_col(ps), "expected case or default");
            ps_adv(ps);
        }
    }
    ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
    var sw = ast_new(NK_SWITCH, line, col);
    ast_set_n1(sw, disc);
    ast_set_vec1(sw, arms);
    return sw;
}

func ps_parse_match(ps: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);
    var saved_ns = ps_no_struct(ps);
    ps_set_no_struct(ps, 1);
    var disc = ps_parse_expr(ps);
    ps_set_no_struct(ps, saved_ns);
    ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
    var arms = vec_new();
    while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
        var pat_name = "_";
        var pat_enum = "";
        var binds = vec_new();
        var is_wildcard = 0;
        var has_int = 0;
        var int_val = 0;

        if (ps_kind(ps) == SH_TOK_INT) {
            has_int = 1;
            int_val = tok_ival(ps_adv(ps));
        } else if (ps_kind(ps) == SH_TOK_BOOL) {
            has_int = 1;
            int_val = tok_ival(ps_adv(ps));
        } else {
            var pt = ps_expect_ident(ps, "expected match pattern");
            pat_name = tok_lex(pt);
            if (pat_name == "_") { is_wildcard = 1; }
            if (ps_match(ps, SH_TOK_COLON2)) {
                var vt = ps_expect_ident(ps, "expected variant name");
                pat_enum = pat_name;
                pat_name = tok_lex(vt);
            }
            if (ps_match(ps, SH_TOK_LPAREN)) {
                if (ps_kind(ps) != SH_TOK_RPAREN) {
                    while (true) {
                        var bt = ps_expect_ident(ps, "expected pattern binding");
                        svec_push(binds, tok_lex(bt));
                        if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                    }
                }
                ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
            }
        }
        ps_expect(ps, SH_TOK_FAT_ARROW, "expected '=>'");
        var body = 0;
        if (ps_kind(ps) == SH_TOK_LBRACE) {
            body = ps_parse_block(ps);
        } else {
            var e = ps_parse_assign_or_expr(ps);
            var stmts = vec_new();
            vec_push(stmts, e);
            body = ast_new(NK_BLOCK, line, col);
            ast_set_vec1(body, stmts);
            ps_match(ps, SH_TOK_COMMA);
        }
        var pat_key = pat_name;
        if (pat_enum != "") { pat_key = pat_enum + "::" + pat_name; }
        var flag = 0;
        if (is_wildcard != 0) { flag = -1; }
        else if (has_int != 0) { flag = 1 + int_val * 2; }
        vec_push(arms, arm_new(pat_key, flag, binds, body));
        ps_skip_semi(ps);
    }
    ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
    var m = ast_new(NK_MATCH, line, col);
    ast_set_n1(m, disc);
    ast_set_vec1(m, arms);
    return m;
}

func ps_parse_stmt(ps: int): int {
    var k = ps_kind(ps);
    var line = ps_line(ps);
    var col = ps_col(ps);

    if (k == SH_TOK_KW_VAR && tok_kind(ps_peek_at(ps, 1)) != SH_TOK_EQ) {
        ps_adv(ps);
        return ps_parse_var_decl(ps, 0);
    }
    if (k == SH_TOK_KW_CONST) {
        ps_adv(ps);
        return ps_parse_var_decl(ps, 1);
    }
    if (ps_match(ps, SH_TOK_KW_RETURN)) {
        var r = ast_new(NK_RETURN, line, col);
        var nk = ps_kind(ps);
        if (nk != SH_TOK_SEMI && nk != SH_TOK_RBRACE && nk != SH_TOK_EOF) {
            ast_set_n1(r, ps_parse_expr(ps));
        }
        return r;
    }
    if (ps_match(ps, SH_TOK_KW_IF)) { return ps_parse_if(ps); }
    if (ps_match(ps, SH_TOK_KW_WHILE)) {
        var has_p = ps_match(ps, SH_TOK_LPAREN);
        var saved_ns = ps_no_struct(ps);
        if (has_p) { ps_set_no_struct(ps, 0); } else { ps_set_no_struct(ps, 1); }
        var cond = ps_parse_expr(ps);
        ps_set_no_struct(ps, saved_ns);
        if (has_p) { ps_expect(ps, SH_TOK_RPAREN, "expected ')'"); }
        var body = ps_parse_block(ps);
        var w = ast_new(NK_WHILE, line, col);
        ast_set_n1(w, cond);
        ast_set_n2(w, body);
        return w;
    }
    if (ps_match(ps, SH_TOK_KW_FOR)) { return ps_parse_for(ps); }
    if (ps_match(ps, SH_TOK_KW_SWITCH)) { return ps_parse_switch(ps); }
    /* Disambiguate `match expr {` vs variable `match = ...` */
    if (k == SH_TOK_KW_MATCH && tok_kind(ps_peek_at(ps, 1)) != SH_TOK_EQ &&
        tok_kind(ps_peek_at(ps, 1)) != SH_TOK_LPAREN) {
        ps_adv(ps);
        return ps_parse_match(ps);
    }
    if (ps_match(ps, SH_TOK_KW_BREAK)) { return ast_new(NK_BREAK, line, col); }
    if (ps_match(ps, SH_TOK_KW_CONTINUE)) { return ast_new(NK_CONTINUE, line, col); }
    if (ps_match(ps, SH_TOK_KW_DEFER)) {
        var d = ast_new(NK_DEFER, line, col);
        if (ps_kind(ps) == SH_TOK_LBRACE) {
            ast_set_n1(d, ps_parse_block(ps));
        } else {
            ast_set_n1(d, ps_parse_assign_or_expr(ps));
        }
        return d;
    }
    if (ps_match(ps, SH_TOK_KW_UNSAFE)) {
        var b = ps_parse_block(ps);
        var u = ast_new(NK_UNSAFE, line, col);
        ast_set_n1(u, b);
        return u;
    }
    if (k == SH_TOK_LBRACE) { return ps_parse_block(ps); }

    return ps_parse_assign_or_expr(ps);
}

func ps_parse_type_params(ps: int): int {
    var v = vec_new();
    if (!ps_match(ps, SH_TOK_LT)) { return v; }
    while (ps_kind(ps) != SH_TOK_GT && ps_kind(ps) != SH_TOK_EOF) {
        var pt = ps_expect_ident(ps, "expected type parameter");
        svec_push(v, tok_lex(pt));
        if (ps_match(ps, SH_TOK_COLON)) {
            ps_expect_ident(ps, "expected trait bound");
            while (ps_match(ps, SH_TOK_PLUS)) {
                ps_expect_ident(ps, "expected trait bound");
            }
        }
        if (!ps_match(ps, SH_TOK_COMMA)) { break; }
    }
    ps_expect(ps, SH_TOK_GT, "expected '>'");
    return v;
}

func ps_parse_func(ps: int, self_ty_name: str, is_async: int, bodyless: int): int {
    var line = ps_line(ps);
    var col = ps_col(ps);
    var nt = ps_expect_ident(ps, "expected function name");
    var fname = tok_lex(nt);
    var tparams = ps_parse_type_params(ps);
    ps_expect(ps, SH_TOK_LPAREN, "expected '('");
    var params = vec_new();
    if (ps_kind(ps) != SH_TOK_RPAREN) {
        while (true) {
            if (ps_match(ps, SH_TOK_ELLIPSIS)) { break; }
            if (ps_kind(ps) == SH_TOK_IDENT && ps_lex(ps) == "mut") { ps_adv(ps); }
            if (ps_match(ps, SH_TOK_AMP)) {
                if (ps_kind(ps) == SH_TOK_IDENT && ps_lex(ps) == "mut") { ps_adv(ps); }
            }
            var pt = ps_expect_ident(ps, "expected parameter name");
            var pname = tok_lex(pt);
            var pty = TY_I64;
            var pty_name = "i64";
            if ((pname == "self" || pname == "ራሱ") && ps_kind(ps) != SH_TOK_COLON) {
                if (self_ty_name != "") {
                    pty = TY_STRUCT;
                    pty_name = self_ty_name;
                }
            } else if (ps_match(ps, SH_TOK_COLON)) {
                var tb = __ak_alloc(16);
                ps_parse_type(ps, tb);
                pty = __ak_mem_read64(tb, 0);
                pty_name = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
                __ak_free(tb);
            }
            var def_e = 0;
            if (ps_match(ps, SH_TOK_EQ)) {
                def_e = ps_parse_expr(ps);
            }
            vec_push(params, param_new(pname, pty, pty_name, def_e));
            if (!ps_match(ps, SH_TOK_COMMA)) { break; }
        }
    }
    ps_expect(ps, SH_TOK_RPAREN, "expected ')'");

    var ret_ty = TY_VOID;
    var ret_name = "void";
    if (ps_match(ps, SH_TOK_COLON) || ps_match(ps, SH_TOK_ARROW)) {
        var rb = __ak_alloc(16);
        ps_parse_type(ps, rb);
        ret_ty = __ak_mem_read64(rb, 0);
        ret_name = __ak_ptr_to_str(__ak_mem_read64(rb, 8));
        __ak_free(rb);
    }

    var body = 0;
    if (bodyless != 0 && ps_kind(ps) != SH_TOK_LBRACE) {
        ps_skip_semi(ps);
    } else {
        body = ps_parse_block(ps);
    }

    var fn_node = ast_new(NK_FUNC, line, col);
    ast_set_s1(fn_node, fname);
    ast_set_s2(fn_node, ret_name);
    ast_set_v1(fn_node, ret_ty);
    ast_set_v2(fn_node, is_async);
    ast_set_n1(fn_node, body);
    ast_set_vec1(fn_node, params);
    ast_set_vec2(fn_node, tparams);
    return fn_node;
}

func ps_parse_top_decl(ps: int): int {
    var is_repr_c = 0;
    var is_packed = 0;
    while (ps_match(ps, SH_TOK_AT)) {
        var at = ps_expect_ident(ps, "expected attribute name");
        var aname = tok_lex(at);
        if (aname == "packed") { is_packed = 1; }
        if (ps_match(ps, SH_TOK_LPAREN)) {
            if (aname == "repr") {
                var rt = ps_expect_ident(ps, "expected repr kind");
                if (tok_lex(rt) == "C") { is_repr_c = 1; }
            } else {
                while (ps_kind(ps) != SH_TOK_RPAREN && ps_kind(ps) != SH_TOK_EOF) { ps_adv(ps); }
            }
            ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
        }
    }

    var is_async = 0;
    while (ps_kind(ps) == SH_TOK_KW_ASYNC || ps_kind(ps) == SH_TOK_KW_INLINE ||
           ps_kind(ps) == SH_TOK_KW_UNSAFE) {
        if (ps_kind(ps) == SH_TOK_KW_ASYNC) { is_async = 1; }
        ps_adv(ps);
    }

    var k = ps_kind(ps);
    var line = ps_line(ps);
    var col = ps_col(ps);

    if (ps_match(ps, SH_TOK_KW_IMPORT)) {
        var pt = ps_expect(ps, SH_TOK_STR, "expected import path string");
        var im = ast_new(NK_IMPORT, line, col);
        ast_set_s1(im, tok_lex(pt));
        return im;
    }

    if (ps_match(ps, SH_TOK_KW_TYPE)) {
        ps_expect_ident(ps, "expected type alias name");
        if (ps_match(ps, SH_TOK_EQ)) {
            var tb = __ak_alloc(16);
            ps_parse_type(ps, tb);
            __ak_free(tb);
        }
        return 0;
    }

    if (ps_match(ps, SH_TOK_KW_STRUCT)) {
        var st_tok = ps_expect_ident(ps, "expected struct name");
        var sname = tok_lex(st_tok);
        var tparams = ps_parse_type_params(ps);
        ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
        var fields = vec_new();
        while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
            var ft = ps_expect_ident(ps, "expected field name");
            ps_expect(ps, SH_TOK_COLON, "expected ':'");
            var tb = __ak_alloc(16);
            ps_parse_type(ps, tb);
            var fty = __ak_mem_read64(tb, 0);
            var fty_name = __ak_ptr_to_str(__ak_mem_read64(tb, 8));
            __ak_free(tb);
            vec_push(fields, param_new(tok_lex(ft), fty, fty_name, 0));
            ps_match(ps, SH_TOK_COMMA);
            ps_skip_semi(ps);
        }
        ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
        var st = ast_new(NK_STRUCT, line, col);
        ast_set_s1(st, sname);
        ast_set_v1(st, is_repr_c);
        ast_set_v2(st, is_packed);
        ast_set_vec1(st, fields);
        ast_set_vec2(st, tparams);
        return st;
    }

    if (ps_match(ps, SH_TOK_KW_ENUM)) {
        var et = ps_expect_ident(ps, "expected enum name");
        var ename = tok_lex(et);
        var tparams = ps_parse_type_params(ps);
        ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
        var vars_vec = vec_new();
        while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
            var vt = ps_expect_ident(ps, "expected variant name");
            var vname = tok_lex(vt);
            var p_cnt = 0;
            if (ps_match(ps, SH_TOK_LPAREN)) {
                var tb = __ak_alloc(16);
                if (ps_kind(ps) != SH_TOK_RPAREN) {
                    while (true) {
                        ps_parse_type(ps, tb);
                        p_cnt += 1;
                        if (!ps_match(ps, SH_TOK_COMMA)) { break; }
                    }
                }
                __ak_free(tb);
                ps_expect(ps, SH_TOK_RPAREN, "expected ')'");
            }
            vec_push(vars_vec, param_new(vname, p_cnt, "", 0));
            ps_match(ps, SH_TOK_COMMA);
            ps_skip_semi(ps);
        }
        ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
        var en = ast_new(NK_ENUM, line, col);
        ast_set_s1(en, ename);
        ast_set_vec1(en, vars_vec);
        ast_set_vec2(en, tparams);
        return en;
    }

    if (ps_match(ps, SH_TOK_KW_TRAIT)) {
        var tt = ps_expect_ident(ps, "expected trait name");
        ps_parse_type_params(ps);
        ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
        while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
            if (ps_match(ps, SH_TOK_KW_FUNC)) {
                ps_parse_func(ps, tok_lex(tt), 0, 1);
            } else {
                ps_adv(ps);
            }
            ps_skip_semi(ps);
        }
        ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
        var tr = ast_new(NK_TRAIT, line, col);
        ast_set_s1(tr, tok_lex(tt));
        return tr;
    }

    if (ps_match(ps, SH_TOK_KW_IMPL)) {
        ps_parse_type_params(ps);
        var tb1 = __ak_alloc(16);
        ps_parse_type(ps, tb1);
        var first_name = __ak_ptr_to_str(__ak_mem_read64(tb1, 8));
        __ak_free(tb1);
        var target_name = first_name;
        var trait_name = "";
        if (ps_kind(ps) == SH_TOK_KW_FOR) {
            ps_adv(ps);
            trait_name = first_name;
            var tb2 = __ak_alloc(16);
            ps_parse_type(ps, tb2);
            target_name = __ak_ptr_to_str(__ak_mem_read64(tb2, 8));
            __ak_free(tb2);
        }
        ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
        var methods = vec_new();
        while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
            if (ps_match(ps, SH_TOK_KW_FUNC)) {
                var mf = ps_parse_func(ps, target_name, 0, 0);
                vec_push(methods, mf);
            } else {
                sh_diag_error(ps_eb(ps), ps_file(ps), ps_line(ps), ps_col(ps), "expected func inside impl");
                ps_adv(ps);
            }
            ps_skip_semi(ps);
        }
        ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
        var im = ast_new(NK_IMPL, line, col);
        ast_set_s1(im, target_name);
        ast_set_s2(im, trait_name);
        ast_set_vec1(im, methods);
        return im;
    }

    if (ps_match(ps, SH_TOK_KW_EXTERN)) {
        if (ps_kind(ps) == SH_TOK_STR) { ps_adv(ps); }
        ps_expect(ps, SH_TOK_LBRACE, "expected '{'");
        while (ps_kind(ps) != SH_TOK_RBRACE && ps_kind(ps) != SH_TOK_EOF) {
            if (ps_match(ps, SH_TOK_KW_FUNC)) {
                ps_parse_func(ps, "", 0, 1);
            } else {
                ps_adv(ps);
            }
            ps_skip_semi(ps);
        }
        ps_expect(ps, SH_TOK_RBRACE, "expected '}'");
        return 0;
    }

    if (ps_match(ps, SH_TOK_KW_FUNC)) {
        return ps_parse_func(ps, "", is_async, 0);
    }

    if (ps_match(ps, SH_TOK_KW_CONST)) {
        var vd = ps_parse_var_decl(ps, 1);
        ast_set_v2(vd, 1);
        var cn = ast_new(NK_CONST, line, col);
        ast_set_s1(cn, ast_s1(vd));
        ast_set_v1(cn, ast_v1(vd));
        ast_set_n1(cn, ast_n1(vd));
        return cn;
    }

    return ps_parse_stmt(ps);
}

func ps_parse_file(eb: int, path: str): int {
    if (!fs_is_file(path)) {
        sh_diag_error(eb, path, 1, 1, "cannot open source file: " + path);
        return 0;
    }
    var src = fs_read_text(path);
    var toks = lex_tokenize(eb, path, src);
    var ps = ps_new(toks, eb, path);
    var decls = vec_new();
    ps_skip_semi(ps);
    while (ps_kind(ps) != SH_TOK_EOF) {
        var d = ps_parse_top_decl(ps);
        if (d != 0) { vec_push(decls, d); }
        ps_skip_semi(ps);
    }
    ps_free(ps);
    var prog = ast_new(NK_PROGRAM, 1, 1);
    ast_set_s1(prog, path);
    ast_set_vec1(prog, decls);
    return prog;
}

/// Module Loader: resolves imports relative to file, -I dirs, project src/.aksum/pkgs, and std_dir
func mod_resolve_import_candidates(base_path: str, has_ext: bool): str {
    if (has_ext) {
        if (fs_is_file(base_path)) { return base_path; }
        return "";
    }
    var c_geez = sh_path_normalize(base_path + ".ኣክ");
    if (fs_is_file(c_geez)) { return c_geez; }
    var c_ak = sh_path_normalize(base_path + ".ak");
    if (fs_is_file(c_ak)) { return c_ak; }
    var c_aks = sh_path_normalize(base_path + ".aks");
    if (fs_is_file(c_aks)) { return c_aks; }
    var c_alt = sh_path_normalize(base_path + ".አክ");
    if (fs_is_file(c_alt)) { return c_alt; }
    return "";
}

func mod_resolve_import(imp: str, cur_file: str, inc_dirs: int, std_dir: str): str {
    var cur_dir = sh_path_dir(cur_file);
    var has_ext = str_ends_with(imp, ".ኣክ") || str_ends_with(imp, ".ak") ||
                  str_ends_with(imp, ".aks") || str_ends_with(imp, ".አክ") ||
                  str_ends_with(imp, ".aksum");

    if (str_starts_with(imp, "std/")) {
        var sub = str_slice_bytes(imp, 4, str_byte_len(imp));
        var c1 = mod_resolve_import_candidates(sh_path_join(std_dir, sub), has_ext);
        if (c1 != "") { return c1; }
    }

    var c_rel = mod_resolve_import_candidates(sh_path_join(cur_dir, imp), has_ext);
    if (c_rel != "") { return c_rel; }

    if (inc_dirs != 0) {
        var i = 0;
        var n = vec_len(inc_dirs);
        while (i < n) {
            var c_inc = mod_resolve_import_candidates(sh_path_join(svec_get(inc_dirs, i), imp), has_ext);
            if (c_inc != "") { return c_inc; }
            var c_lib = mod_resolve_import_candidates(sh_path_join(sh_path_join(svec_get(inc_dirs, i), imp), "src/lib"), false);
            if (c_lib != "") { return c_lib; }
            i += 1;
        }
    }

    var c_src = mod_resolve_import_candidates(sh_path_join(sh_path_dir(cur_dir), "src/" + imp), has_ext);
    if (c_src != "") { return c_src; }
    var c_pkg = mod_resolve_import_candidates(sh_path_join(sh_path_dir(cur_dir), ".aksum/pkgs/" + imp + "/src/lib"), false);
    if (c_pkg != "") { return c_pkg; }

    return "";
}

func mod_load_dfs(eb: int, path: str, inc_dirs: int, std_dir: str,
                  visited: int, visiting: int, out_decls: int): void {
    var norm = sh_path_normalize(path);
    if (smap_has(visited, norm)) { return; }
    if (smap_has(visiting, norm)) {
        sh_diag_error(eb, path, 1, 1, "circular module import detected: " + norm);
        return;
    }
    smap_set(visiting, norm, 1);

    var mod_ast = ps_parse_file(eb, norm);
    if (mod_ast != 0) {
        var decls = ast_vec1(mod_ast);
        var i = 0;
        var n = vec_len(decls);
        while (i < n) {
            var d = vec_get(decls, i);
            if (ast_kind(d) == NK_IMPORT) {
                var target = mod_resolve_import(ast_s1(d), norm, inc_dirs, std_dir);
                if (target == "") {
                    sh_diag_error(eb, norm, ast_line(d), ast_col(d), "cannot resolve import '" + ast_s1(d) + "'");
                } else {
                    mod_load_dfs(eb, target, inc_dirs, std_dir, visited, visiting, out_decls);
                }
            }
            i += 1;
        }
        i = 0;
        while (i < n) {
            var d = vec_get(decls, i);
            if (ast_kind(d) != NK_IMPORT) {
                vec_push(out_decls, d);
            }
            i += 1;
        }
    }

    smap_remove(visiting, norm);
    smap_set(visited, norm, 1);
}

func mod_load_program(eb: int, entry_path: str, inc_dirs: int, std_dir: str): int {
    var visited = smap_new();
    var visiting = smap_new();
    var out_decls = vec_new();
    mod_load_dfs(eb, entry_path, inc_dirs, std_dir, visited, visiting, out_decls);
    smap_free(visited);
    smap_free(visiting);
    var prog = ast_new(NK_PROGRAM, 1, 1);
    ast_set_s1(prog, entry_path);
    ast_set_vec1(prog, out_decls);
    return prog;
}
