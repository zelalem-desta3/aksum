/// AKSUM 2.1 Self-Hosting Compiler — Semantic Context, Struct Layout, Enum Tags & Closure Collection

import "std/core";
import "std/collections";
import "std/str";
import "common";
import "ast";

/// StructRec (48 bytes):
/// [0]=name_ptr, [8]=is_repr_c, [16]=is_packed, [24]=size_bytes, [32]=align_bytes, [40]=fields_vec
func srec_size(r: int): int { return __ak_mem_read64(r, 24); }
func srec_align(r: int): int { return __ak_mem_read64(r, 32); }
func srec_fields(r: int): int { return __ak_mem_read64(r, 40); }

/// FieldRec (32 bytes): [0]=name_ptr, [8]=idx, [16]=ty, [24]=ty_name_ptr
func frec_idx(f: int): int { return __ak_mem_read64(f, 8); }
func frec_ty(f: int): int { return __ak_mem_read64(f, 16); }
func frec_ty_name(f: int): str { return __ak_ptr_to_str(__ak_mem_read64(f, 24)); }

/// SemaCtx (72 bytes):
/// [0]=eb, [8]=consts_smap (name->ast_node), [16]=structs_smap (name->StructRec),
/// [24]=enums_smap (name->tag_smap), [32]=funcs_smap (mangled->ast_node),
/// [40]=orig_funcs_smap (orig_name->mangled_str_ptr),
/// [48]=closures_vec (NK_CLOSURE nodes), [56]=closure_names_smap (closure_node->str_ptr),
/// [64]=top_stmts_vec (top-level non-fn stmts), [72]=all_fns_vec (ordered list of fn AST nodes)
/// [80]=globals_smap (name->ast_node), [88]=globals_vec
func sema_new(eb: int): int {
    var sc = __ak_alloc(96);
    __ak_mem_write64(sc, 0, eb);
    __ak_mem_write64(sc, 8, smap_new());
    __ak_mem_write64(sc, 16, smap_new());
    __ak_mem_write64(sc, 24, smap_new());
    __ak_mem_write64(sc, 32, smap_new());
    __ak_mem_write64(sc, 40, smap_new());
    __ak_mem_write64(sc, 48, vec_new());
    __ak_mem_write64(sc, 56, smap_new());
    __ak_mem_write64(sc, 64, vec_new());
    __ak_mem_write64(sc, 72, vec_new());
    __ak_mem_write64(sc, 80, smap_new());
    __ak_mem_write64(sc, 88, vec_new());
    return sc;
}

func sema_consts(sc: int): int { return __ak_mem_read64(sc, 8); }
func sema_structs(sc: int): int { return __ak_mem_read64(sc, 16); }
func sema_enums(sc: int): int { return __ak_mem_read64(sc, 24); }
func sema_funcs(sc: int): int { return __ak_mem_read64(sc, 32); }
func sema_orig_funcs(sc: int): int { return __ak_mem_read64(sc, 40); }
func sema_closures(sc: int): int { return __ak_mem_read64(sc, 48); }
func sema_top_stmts(sc: int): int { return __ak_mem_read64(sc, 64); }
func sema_all_fns(sc: int): int { return __ak_mem_read64(sc, 72); }
func sema_globals(sc: int): int { return __ak_mem_read64(sc, 80); }
func sema_globals_vec(sc: int): int { return __ak_mem_read64(sc, 88); }

func sema_type_layout(sc: int, ty: int, tname: str, out_pair: int): void {
    if (ty == TY_STRUCT) {
        var sr = smap_get(sema_structs(sc), tname, 0);
        if (sr != 0) {
            __ak_mem_write64(out_pair, 0, srec_size(sr));
            __ak_mem_write64(out_pair, 8, srec_align(sr));
            return;
        }
    }
    var sz = ty_byte_size(ty);
    if (sz == 0) { sz = 8; }
    __ak_mem_write64(out_pair, 0, sz);
    __ak_mem_write64(out_pair, 8, sz);
}

func sema_eval_const(sc: int, n: int): int {
    if (n == 0) { return 0; }
    var k = ast_kind(n);
    if (k == NK_INT || k == NK_BOOL || k == NK_CHAR) { return ast_v1(n); }
    if (k == NK_IDENT) {
        var cnode = smap_get(sema_consts(sc), ast_s1(n), 0);
        if (cnode != 0) { return sema_eval_const(sc, ast_n1(cnode)); }
        return 0;
    }
    if (k == NK_UNOP) {
        var v = sema_eval_const(sc, ast_n1(n));
        if (ast_s1(n) == "-") { return -v; }
        if (ast_s1(n) == "~") { return ~v; }
        if (ast_s1(n) == "!") {
            if (v == 0) { return 1; }
            return 0;
        }
        return v;
    }
    if (k == NK_BINOP) {
        var l = sema_eval_const(sc, ast_n1(n));
        var r = sema_eval_const(sc, ast_n2(n));
        var op = ast_s1(n);
        if (op == "+") { return l + r; }
        if (op == "-") { return l - r; }
        if (op == "*") { return l * r; }
        if (op == "/" && r != 0) { return l / r; }
        if (op == "%" && r != 0) { return l % r; }
        if (op == "<<") { return l << r; }
        if (op == ">>") { return l >> r; }
        if (op == "&") { return l & r; }
        if (op == "|") { return l | r; }
        if (op == "^") { return l ^ r; }
    }
    return 0;
}

/// Collect NK_CLOSURE nodes recursively and record captures
func sema_collect_locals_stmt(n: int, loc_set: int): void {
    if (n == 0) { return; }
    var k = ast_kind(n);
    if (k == NK_VAR) {
        smap_set(loc_set, ast_s1(n), 1);
        return;
    }
    if (k == NK_TUPLE_DEST) {
        var nv = ast_vec1(n);
        var i = 0;
        while (i < vec_len(nv)) { smap_set(loc_set, svec_get(nv, i), 1); i += 1; }
        return;
    }
    if (k == NK_BLOCK || k == NK_UNSAFE) {
        var b = n;
        if (k == NK_UNSAFE) { b = ast_n1(n); }
        var sv = ast_vec1(b);
        if (sv != 0) {
            var i = 0;
            while (i < vec_len(sv)) { sema_collect_locals_stmt(vec_get(sv, i), loc_set); i += 1; }
        }
        return;
    }
    if (k == NK_IF) {
        sema_collect_locals_stmt(ast_n2(n), loc_set);
        sema_collect_locals_stmt(ast_n3(n), loc_set);
        return;
    }
    if (k == NK_WHILE) { sema_collect_locals_stmt(ast_n2(n), loc_set); return; }
    if (k == NK_FOR) {
        sema_collect_locals_stmt(ast_n1(n), loc_set);
        var bv = ast_vec1(n);
        if (bv != 0 && vec_len(bv) > 0) { sema_collect_locals_stmt(vec_get(bv, 0), loc_set); }
        return;
    }
    if (k == NK_FOR_IN) {
        smap_set(loc_set, ast_s1(n), 1);
        sema_collect_locals_stmt(ast_n3(n), loc_set);
        return;
    }
}

func sema_scan_free_vars(n: int, inner_locals: int, outer_vars: int, caps_vec: int, caps_seen: int, sc: int): void {
    if (n == 0) { return; }
    var k = ast_kind(n);
    if (k == NK_CLOSURE) {
        sema_register_closure(sc, n, outer_vars);
        /* Any captures of nested closure that exist in outer_vars also capture here */
        var nc = ast_vec2(n);
        if (nc != 0) {
            var i = 0;
            while (i < vec_len(nc)) {
                var nm = svec_get(nc, i);
                if (!smap_has(inner_locals, nm) && smap_has(outer_vars, nm) && !smap_has(caps_seen, nm)) {
                    smap_set(caps_seen, nm, 1);
                    svec_push(caps_vec, nm);
                }
                i += 1;
            }
        }
        return;
    }
    if (k == NK_IDENT) {
        var nm = ast_s1(n);
        if (!smap_has(inner_locals, nm) && smap_has(outer_vars, nm) && !smap_has(caps_seen, nm)) {
            smap_set(caps_seen, nm, 1);
            svec_push(caps_vec, nm);
        }
        return;
    }
    if (k == NK_VAR || k == NK_TUPLE_DEST || k == NK_RETURN || k == NK_DEFER ||
        k == NK_EXPR_STMT || k == NK_UNSAFE || k == NK_UNOP || k == NK_CAST || k == NK_AWAIT) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        return;
    }
    if (k == NK_ASSIGN || k == NK_BINOP || k == NK_INDEX || k == NK_ARRAY_REP) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n2(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        return;
    }
    if (k == NK_FIELD) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        return;
    }
    if (k == NK_IF) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n2(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n3(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        return;
    }
    if (k == NK_WHILE) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n2(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        return;
    }
    if (k == NK_FOR) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n2(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n3(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        var bv = ast_vec1(n);
        if (bv != 0 && vec_len(bv) > 0) {
            sema_scan_free_vars(vec_get(bv, 0), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        }
        return;
    }
    if (k == NK_FOR_IN) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n2(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        sema_scan_free_vars(ast_n3(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        return;
    }
    if (k == NK_CALL || k == NK_METHOD_CALL) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        var av = ast_vec1(n);
        if (av != 0) {
            var i = 0;
            while (i < vec_len(av)) {
                sema_scan_free_vars(vec_get(av, i), inner_locals, outer_vars, caps_vec, caps_seen, sc);
                i += 1;
            }
        }
        return;
    }
    if (k == NK_ARRAY_LIT || k == NK_TUPLE_LIT || k == NK_ENUM_INIT || k == NK_BLOCK) {
        var v = ast_vec1(n);
        if (v != 0) {
            var i = 0;
            while (i < vec_len(v)) {
                sema_scan_free_vars(vec_get(v, i), inner_locals, outer_vars, caps_vec, caps_seen, sc);
                i += 1;
            }
        }
        return;
    }
    if (k == NK_STRUCT_LIT) {
        var v = ast_vec2(n);
        if (v != 0) {
            var i = 0;
            while (i < vec_len(v)) {
                sema_scan_free_vars(vec_get(v, i), inner_locals, outer_vars, caps_vec, caps_seen, sc);
                i += 1;
            }
        }
        return;
    }
    if (k == NK_SWITCH || k == NK_MATCH) {
        sema_scan_free_vars(ast_n1(n), inner_locals, outer_vars, caps_vec, caps_seen, sc);
        var arms = ast_vec1(n);
        if (arms != 0) {
            var i = 0;
            while (i < vec_len(arms)) {
                var a = vec_get(arms, i);
                sema_scan_free_vars(arm_body(a), inner_locals, outer_vars, caps_vec, caps_seen, sc);
                i += 1;
            }
        }
        return;
    }
}

func sema_register_closure(sc: int, cl: int, outer_vars: int): void {
    if (ast_s2(cl) != "") { return; }
    var idx = vec_len(sema_closures(sc));
    var cname = "__sh_closure_" + int_to_str(idx);
    ast_set_s2(cl, cname);
    vec_push(sema_closures(sc), cl);

    var inner_locals = smap_new();
    var pvec = ast_vec1(cl);
    if (pvec != 0) {
        var i = 0;
        while (i < vec_len(pvec)) {
            smap_set(inner_locals, param_name(vec_get(pvec, i)), 1);
            i += 1;
        }
    }
    sema_collect_locals_stmt(ast_n1(cl), inner_locals);

    var inner_outer = smap_new();
    /* Merge outer_vars and inner_locals for nested closures */
    var caps = vec_new();
    var caps_seen = smap_new();
    sema_scan_free_vars(ast_n1(cl), inner_locals, outer_vars, caps, caps_seen, sc);
    ast_set_vec2(cl, caps);

    smap_free(inner_locals);
    smap_free(inner_outer);
    smap_free(caps_seen);
}

func sema_walk_fn_closures(sc: int, node: int, env_vars: int): void {
    if (node == 0) { return; }
    var k = ast_kind(node);
    if (k == NK_CLOSURE) {
        sema_register_closure(sc, node, env_vars);
        return;
    }
    if (k == NK_VAR) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        smap_set(env_vars, ast_s1(node), 1);
        return;
    }
    if (k == NK_TUPLE_DEST) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        var nv = ast_vec1(node);
        var i = 0;
        while (i < vec_len(nv)) { smap_set(env_vars, svec_get(nv, i), 1); i += 1; }
        return;
    }
    if (k == NK_FOR_IN) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        sema_walk_fn_closures(sc, ast_n2(node), env_vars);
        smap_set(env_vars, ast_s1(node), 1);
        sema_walk_fn_closures(sc, ast_n3(node), env_vars);
        return;
    }
    if (k == NK_RETURN || k == NK_DEFER || k == NK_EXPR_STMT || k == NK_UNSAFE ||
        k == NK_UNOP || k == NK_CAST || k == NK_AWAIT || k == NK_FIELD) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        return;
    }
    if (k == NK_ASSIGN || k == NK_BINOP || k == NK_INDEX || k == NK_ARRAY_REP || k == NK_WHILE) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        sema_walk_fn_closures(sc, ast_n2(node), env_vars);
        return;
    }
    if (k == NK_IF || k == NK_FOR) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        sema_walk_fn_closures(sc, ast_n2(node), env_vars);
        sema_walk_fn_closures(sc, ast_n3(node), env_vars);
        if (k == NK_FOR) {
            var bv = ast_vec1(node);
            if (bv != 0 && vec_len(bv) > 0) { sema_walk_fn_closures(sc, vec_get(bv, 0), env_vars); }
        }
        return;
    }
    if (k == NK_CALL || k == NK_METHOD_CALL) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        var av = ast_vec1(node);
        if (av != 0) {
            var i = 0;
            while (i < vec_len(av)) { sema_walk_fn_closures(sc, vec_get(av, i), env_vars); i += 1; }
        }
        return;
    }
    if (k == NK_BLOCK || k == NK_ARRAY_LIT || k == NK_TUPLE_LIT || k == NK_ENUM_INIT) {
        var v = ast_vec1(node);
        if (v != 0) {
            var i = 0;
            while (i < vec_len(v)) { sema_walk_fn_closures(sc, vec_get(v, i), env_vars); i += 1; }
        }
        return;
    }
    if (k == NK_STRUCT_LIT) {
        var v = ast_vec2(node);
        if (v != 0) {
            var i = 0;
            while (i < vec_len(v)) { sema_walk_fn_closures(sc, vec_get(v, i), env_vars); i += 1; }
        }
        return;
    }
    if (k == NK_SWITCH || k == NK_MATCH) {
        sema_walk_fn_closures(sc, ast_n1(node), env_vars);
        var arms = ast_vec1(node);
        if (arms != 0) {
            var i = 0;
            while (i < vec_len(arms)) {
                var a = vec_get(arms, i);
                var bv = arm_binds(a);
                if (bv != 0) {
                    var j = 0;
                    while (j < vec_len(bv)) { smap_set(env_vars, svec_get(bv, j), 1); j += 1; }
                }
                sema_walk_fn_closures(sc, arm_body(a), env_vars);
                i += 1;
            }
        }
        return;
    }
}

func sema_analyze(eb: int, prog: int): int {
    var sc = sema_new(eb);
    var decls = ast_vec1(prog);
    var n = vec_len(decls);

    /* Pass 1: Collect structs, enums, consts */
    var i = 0;
    while (i < n) {
        var d = vec_get(decls, i);
        var dk = ast_kind(d);
        if (dk == NK_CONST) {
            smap_set(sema_consts(sc), ast_s1(d), d);
        } else if (dk == NK_ENUM) {
            var tag_map = smap_new();
            var vars_vec = ast_vec1(d);
            var j = 0;
            while (j < vec_len(vars_vec)) {
                var vp = vec_get(vars_vec, j);
                smap_set(tag_map, param_name(vp), j);
                j += 1;
            }
            smap_set(sema_enums(sc), ast_s1(d), tag_map);
        } else if (dk == NK_STRUCT) {
            var sr = __ak_alloc(48);
            var fvec = vec_new();
            __ak_mem_write64(sr, 0, __ak_str_ptr(ast_s1(d)));
            __ak_mem_write64(sr, 8, ast_v1(d));
            __ak_mem_write64(sr, 16, ast_v2(d));
            __ak_mem_write64(sr, 24, 0);
            __ak_mem_write64(sr, 32, 1);
            __ak_mem_write64(sr, 40, fvec);
            var raw_f = ast_vec1(d);
            var j = 0;
            while (j < vec_len(raw_f)) {
                var fp = vec_get(raw_f, j);
                var frec = __ak_alloc(32);
                __ak_mem_write64(frec, 0, __ak_str_ptr(param_name(fp)));
                __ak_mem_write64(frec, 8, j);
                __ak_mem_write64(frec, 16, param_ty(fp));
                __ak_mem_write64(frec, 24, __ak_str_ptr(param_ty_name(fp)));
                vec_push(fvec, frec);
                j += 1;
            }
            smap_set(sema_structs(sc), ast_s1(d), sr);
        }
        i += 1;
    }

    /* Pass 2: Compute @repr(C) / @packed struct sizes & alignments */
    i = 0;
    while (i < n) {
        var d = vec_get(decls, i);
        if (ast_kind(d) == NK_STRUCT) {
            var sr = smap_get(sema_structs(sc), ast_s1(d), 0);
            var is_packed = ast_v2(d);
            var fvec = srec_fields(sr);
            var off = 0;
            var max_al = 1;
            var lpair = __ak_alloc(16);
            var j = 0;
            while (j < vec_len(fvec)) {
                var f = vec_get(fvec, j);
                sema_type_layout(sc, frec_ty(f), frec_ty_name(f), lpair);
                var fsz = __ak_mem_read64(lpair, 0);
                var fal = __ak_mem_read64(lpair, 8);
                if (is_packed != 0) { fal = 1; }
                off = sh_align_up(off, fal);
                off += fsz;
                if (fal > max_al) { max_al = fal; }
                j += 1;
            }
            __ak_free(lpair);
            if (is_packed != 0) { max_al = 1; }
            var tot = sh_align_up(off, max_al);
            __ak_mem_write64(sr, 24, tot);
            __ak_mem_write64(sr, 32, max_al);
        }
        i += 1;
    }

    /* Pass 3: Collect functions, impl methods, top-level statements, and closures */
    i = 0;
    while (i < n) {
        var d = vec_get(decls, i);
        var dk = ast_kind(d);
        if (dk == NK_FUNC) {
            var orig = ast_s1(d);
            var m = sh_mangle_fn(orig);
            ast_set_n2(d, __ak_str_ptr(m));
            smap_set(sema_funcs(sc), m, d);
            smap_set(sema_orig_funcs(sc), orig, __ak_str_ptr(m));
            vec_push(sema_all_fns(sc), d);

            var env_v = smap_new();
            var pv = ast_vec1(d);
            var j = 0;
            while (j < vec_len(pv)) { smap_set(env_v, param_name(vec_get(pv, j)), 1); j += 1; }
            sema_walk_fn_closures(sc, ast_n1(d), env_v);
            smap_free(env_v);
        } else if (dk == NK_IMPL) {
            var target_st = ast_s1(d);
            var methods = ast_vec1(d);
            var j = 0;
            while (j < vec_len(methods)) {
                var mf = vec_get(methods, j);
                var syn_name = target_st + "__" + ast_s1(mf);
                var m = sh_mangle_fn(syn_name);
                ast_set_n2(mf, __ak_str_ptr(m));
                smap_set(sema_funcs(sc), m, mf);
                smap_set(sema_orig_funcs(sc), syn_name, __ak_str_ptr(m));
                vec_push(sema_all_fns(sc), mf);

                var env_v = smap_new();
                var pv = ast_vec1(mf);
                var p = 0;
                while (p < vec_len(pv)) { smap_set(env_v, param_name(vec_get(pv, p)), 1); p += 1; }
                sema_walk_fn_closures(sc, ast_n1(mf), env_v);
                smap_free(env_v);
                j += 1;
            }
        } else if (dk == NK_VAR) {
            if (!smap_has(sema_globals(sc), ast_s1(d))) {
                smap_set(sema_globals(sc), ast_s1(d), d);
                vec_push(sema_globals_vec(sc), d);
            }
            var env_v = smap_new();
            sema_walk_fn_closures(sc, ast_n1(d), env_v);
            smap_free(env_v);
        } else if (dk != NK_STRUCT && dk != NK_ENUM && dk != NK_TRAIT && dk != NK_CONST && dk != NK_EXTERN) {
            vec_push(sema_top_stmts(sc), d);
            var env_v = smap_new();
            sema_walk_fn_closures(sc, d, env_v);
            smap_free(env_v);
        }
        i += 1;
    }

    return sc;
}

func sema_find_struct_field(sc: int, sname: str, fname: str): int {
    var sr = smap_get(sema_structs(sc), sname, 0);
    if (sr == 0) { return -1; }
    var fv = srec_fields(sr);
    var i = 0;
    while (i < vec_len(fv)) {
        var f = vec_get(fv, i);
        if (__ak_ptr_to_str(__ak_mem_read64(f, 0)) == fname) { return f; }
        i += 1;
    }
    return -1;
}

func sema_lookup_fn(sc: int, orig_name: str): int {
    var mp = smap_get(sema_orig_funcs(sc), orig_name, 0);
    if (mp == 0) { return 0; }
    return smap_get(sema_funcs(sc), __ak_ptr_to_str(mp), 0);
}
