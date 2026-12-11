/// AKSUM 2.1 Self-Hosting Compiler — Direct Native x86-64 Code Generator

import "std/core";
import "std/collections";
import "std/str";
import "common";
import "ast";
import "sema";
import "x64_rt";

func cg_arg_reg(idx: int): int {
    if (idx == 0) { return REG_RDI; }
    if (idx == 1) { return REG_RSI; }
    if (idx == 2) { return REG_RDX; }
    if (idx == 3) { return REG_RCX; }
    if (idx == 4) { return REG_R8; }
    return REG_R9;
}

/// Codegen context (160 bytes)
/// [0]=eb, [8]=sc, [16]=xa, [24]=rt
/// [32]=fn_lbls (smap mangled->lbl), [40]=sym_names (svec), [48]=sym_lbls (vec)
/// [56]=wrap_map (smap orig->wrap_lbl), [64]=wraps_vec (vec of [fn_node, wrap_lbl])
/// [72]=var_slots (smap name->rbp_off), [80]=var_types (smap name->ty), [88]=var_snames (smap name->str_ptr)
/// [96]=next_slot (int, -8..), [104]=min_slot (int), [112]=ret_lbl, [120]=is_async
/// [128]=defers_vec, [136]=drops_vec, [144]=break_lbls, [152]=cont_lbls
/// [160]=scope_depth, [168]=last_sname_ptr, [176]=cur_fn_orig_ptr, [184]=gen_idx
/// [192]=g_offs (smap name->bss_off), [200]=g_types (smap name->ty), [208]=g_snames (smap name->str_ptr)
func cg_new(eb: int, sc: int, xa: int, rt: int): int {
    var cg = __ak_alloc(216);
    __ak_mem_write64(cg, 0, eb);
    __ak_mem_write64(cg, 8, sc);
    __ak_mem_write64(cg, 16, xa);
    __ak_mem_write64(cg, 24, rt);
    __ak_mem_write64(cg, 32, smap_new());
    __ak_mem_write64(cg, 40, vec_new());
    __ak_mem_write64(cg, 48, vec_new());
    __ak_mem_write64(cg, 56, smap_new());
    __ak_mem_write64(cg, 64, vec_new());
    __ak_mem_write64(cg, 72, 0);
    __ak_mem_write64(cg, 80, 0);
    __ak_mem_write64(cg, 88, 0);
    __ak_mem_write64(cg, 96, -8);
    __ak_mem_write64(cg, 104, -8);
    __ak_mem_write64(cg, 112, 0);
    __ak_mem_write64(cg, 120, 0);
    __ak_mem_write64(cg, 128, 0);
    __ak_mem_write64(cg, 136, 0);
    __ak_mem_write64(cg, 144, vec_new());
    __ak_mem_write64(cg, 152, vec_new());
    __ak_mem_write64(cg, 160, 0);
    __ak_mem_write64(cg, 168, __ak_str_ptr(""));
    __ak_mem_write64(cg, 176, __ak_str_ptr(""));
    __ak_mem_write64(cg, 184, 0);
    __ak_mem_write64(cg, 192, smap_new());
    __ak_mem_write64(cg, 200, smap_new());
    __ak_mem_write64(cg, 208, smap_new());
    return cg;
}

func cg_eb(cg: int): int { return __ak_mem_read64(cg, 0); }
func cg_sc(cg: int): int { return __ak_mem_read64(cg, 8); }
func cg_xa(cg: int): int { return __ak_mem_read64(cg, 16); }
func cg_rt(cg: int): int { return __ak_mem_read64(cg, 24); }
func cg_fn_lbls(cg: int): int { return __ak_mem_read64(cg, 32); }
func cg_sym_names(cg: int): int { return __ak_mem_read64(cg, 40); }
func cg_sym_lbls(cg: int): int { return __ak_mem_read64(cg, 48); }
func cg_wrap_map(cg: int): int { return __ak_mem_read64(cg, 56); }
func cg_wraps(cg: int): int { return __ak_mem_read64(cg, 64); }
func cg_vslots(cg: int): int { return __ak_mem_read64(cg, 72); }
func cg_vtypes(cg: int): int { return __ak_mem_read64(cg, 80); }
func cg_vsnames(cg: int): int { return __ak_mem_read64(cg, 88); }
func cg_ret_lbl(cg: int): int { return __ak_mem_read64(cg, 112); }
func cg_is_async(cg: int): int { return __ak_mem_read64(cg, 120); }
func cg_defers(cg: int): int { return __ak_mem_read64(cg, 128); }
func cg_drops(cg: int): int { return __ak_mem_read64(cg, 136); }
func cg_breaks(cg: int): int { return __ak_mem_read64(cg, 144); }
func cg_conts(cg: int): int { return __ak_mem_read64(cg, 152); }
func cg_depth(cg: int): int { return __ak_mem_read64(cg, 160); }
func cg_set_depth(cg: int, d: int): void { __ak_mem_write64(cg, 160, d); }
func cg_last_sname(cg: int): str { return __ak_ptr_to_str(__ak_mem_read64(cg, 168)); }
func cg_set_last_sname(cg: int, s: str): void { __ak_mem_write64(cg, 168, __ak_str_ptr(s)); }
func cg_cur_fn(cg: int): str { return __ak_ptr_to_str(__ak_mem_read64(cg, 176)); }
func cg_g_offs(cg: int): int { return __ak_mem_read64(cg, 192); }
func cg_g_types(cg: int): int { return __ak_mem_read64(cg, 200); }
func cg_g_snames(cg: int): int { return __ak_mem_read64(cg, 208); }

func cg_alloc_slot(cg: int, count: int): int {
    var cur = __ak_mem_read64(cg, 96);
    var slot = cur;
    var nxt = cur - count * 8;
    __ak_mem_write64(cg, 96, nxt);
    var mn = __ak_mem_read64(cg, 104);
    if (nxt < mn) { __ak_mem_write64(cg, 104, nxt); }
    return slot;
}

func cg_bind_var(cg: int, name: str, ty: int, sname: str): int {
    var slot = 0;
    if (smap_has(cg_vslots(cg), name)) {
        slot = smap_get(cg_vslots(cg), name, 0);
    } else {
        slot = cg_alloc_slot(cg, 1);
        smap_set(cg_vslots(cg), name, slot);
    }
    smap_set(cg_vtypes(cg), name, ty);
    smap_set(cg_vsnames(cg), name, __ak_str_ptr(sname));
    return slot;
}

func cg_get_or_add_fn_wrap(cg: int, fnode: int): int {
    var orig = ast_s1(fnode);
    if (smap_has(cg_wrap_map(cg), orig)) {
        return smap_get(cg_wrap_map(cg), orig, 0);
    }
    var wlbl = x64_new_label(cg_xa(cg));
    smap_set(cg_wrap_map(cg), orig, wlbl);
    var rec = __ak_alloc(16);
    __ak_mem_write64(rec, 0, fnode);
    __ak_mem_write64(rec, 8, wlbl);
    vec_push(cg_wraps(cg), rec);
    return wlbl;
}

func cg_emit_normalize(xa: int, ty: int): void {
    if (ty == TY_I8) { x64_movsbq_rax_al(xa); }
    else if (ty == TY_U8) { x64_movzbq_rax_al(xa); }
    else if (ty == TY_I16) { x64_movswq_rax_ax(xa); }
    else if (ty == TY_U16) { x64_movzwq_rax_ax(xa); }
    else if (ty == TY_I32) { x64_movslq_rax_eax(xa); }
    else if (ty == TY_U32) { x64_mov_eax_eax(xa); }
}

func cg_emit_drop_call(cg: int, slot: int, drop_fn: int): void {
    var xa = cg_xa(cg);
    var mangled = __ak_ptr_to_str(ast_n2(drop_fn));
    var lbl = smap_get(cg_fn_lbls(cg), mangled, -1);
    if (lbl < 0) { return; }
    x64_load64(xa, REG_RDI, REG_RBP, slot);
    x64_call_lbl(xa, lbl);
}

func cg_emit_scope_drops(cg: int, min_depth: int, pop_list: int): void {
    var dv = cg_drops(cg);
    if (dv == 0) { return; }
    var i = vec_len(dv) - 1;
    while (i >= 0) {
        var rec = vec_get(dv, i);
        var d = __ak_mem_read64(rec, 16);
        if (d < min_depth) { break; }
        cg_emit_drop_call(cg, __ak_mem_read64(rec, 0), __ak_mem_read64(rec, 8));
        if (pop_list != 0) { vec_pop(dv); }
        i -= 1;
    }
}

func cg_emit_all_defers_and_drops(cg: int): void {
    var df = cg_defers(cg);
    if (df != 0) {
        var i = vec_len(df) - 1;
        while (i >= 0) {
            cg_stmt(cg, vec_get(df, i));
            i -= 1;
        }
    }
    cg_emit_scope_drops(cg, 0, 0);
}

/// Emit call arguments L->R onto hardware stack, then populate RDI..R9 + stack args, call, cleanup stack
func cg_emit_call_seq(cg: int, args_vec: int, expected_tys: int, is_closure: int,
                      cl_slot: int, target_lbl: int, is_reg_call: int, call_reg: int): void {
    var xa = cg_xa(cg);
    var nargs = 0;
    if (args_vec != 0) { nargs = vec_len(args_vec); }

    var total_args = nargs;
    if (is_closure != 0) {
        /* push env_ptr first as arg0 */
        x64_load64(xa, REG_RDI, REG_RBP, cl_slot);
        x64_mov_imm32(xa, REG_RSI, 1);
        x64_call_lbl(xa, rt_lbl(cg_rt(cg), RT_STRUCT_GET));
        x64_push(xa, REG_RAX);
        total_args += 1;
    }

    var i = 0;
    while (i < nargs) {
        var exp_ty = TY_UNKNOWN;
        if (expected_tys != 0 && i < vec_len(expected_tys)) {
            exp_ty = vec_get(expected_tys, i);
        }
        cg_expr_typed(cg, vec_get(args_vec, i), exp_ty);
        x64_push(xa, REG_RAX);
        i += 1;
    }

    var extra = 0;
    if (total_args > 6) {
        extra = total_args - 6;
        var scratch_base = cg_alloc_slot(cg, extra);
        var k = extra - 1;
        while (k >= 0) {
            x64_pop(xa, REG_RAX);
            x64_store64(xa, REG_RBP, scratch_base - k * 8, REG_RAX);
            k -= 1;
        }
        var r = 5;
        while (r >= 0) {
            x64_pop(xa, cg_arg_reg(r));
            r -= 1;
        }
        k = extra - 1;
        while (k >= 0) {
            x64_load64(xa, REG_RAX, REG_RBP, scratch_base - k * 8);
            x64_push(xa, REG_RAX);
            k -= 1;
        }
    } else {
        var r = total_args - 1;
        while (r >= 0) {
            x64_pop(xa, cg_arg_reg(r));
            r -= 1;
        }
    }

    if (is_closure != 0) {
        x64_push(xa, REG_RDI);
        x64_push(xa, REG_RSI);
        x64_push(xa, REG_RDX);
        x64_push(xa, REG_RCX);
        x64_push(xa, REG_R8);
        x64_push(xa, REG_R9);
        x64_load64(xa, REG_RDI, REG_RBP, cl_slot);
        x64_xor_rr32(xa, REG_RSI, REG_RSI);
        x64_call_lbl(xa, rt_lbl(cg_rt(cg), RT_STRUCT_GET));
        x64_mov_rr(xa, REG_R11, REG_RAX);
        x64_pop(xa, REG_R9);
        x64_pop(xa, REG_R8);
        x64_pop(xa, REG_RCX);
        x64_pop(xa, REG_RDX);
        x64_pop(xa, REG_RSI);
        x64_pop(xa, REG_RDI);
        x64_call_reg(xa, REG_R11);
    } else if (is_reg_call != 0) {
        x64_call_reg(xa, call_reg);
    } else {
        x64_call_lbl(xa, target_lbl);
    }

    if (extra > 0) {
        x64_add_ri32(xa, REG_RSP, extra * 8);
    }
}

func cg_call_builtin(cg: int, name: str, args: int): int {
    var xa = cg_xa(cg);
    var rt = cg_rt(cg);
    var nargs = vec_len(args);

    if (name == "print" || name == "println" || name == "አትም" ||
        name == "aksum_print" || name == "aksum_println" || name == "aksum_print_int") {
        var i = 0;
        while (i < nargs) {
            if (i > 0) { x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_SPACE)); }
            var ty = cg_expr(cg, vec_get(args, i));
            if (ty == TY_STR || ty == TY_CHAR) {
                x64_mov_rr(xa, REG_RDI, REG_RAX);
                x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_STR));
            } else if (ty == TY_BOOL) {
                x64_mov_rr(xa, REG_RDI, REG_RAX);
                x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_BOOL));
            } else if (ty == TY_ARRAY) {
                x64_mov_rr(xa, REG_RDI, REG_RAX);
                x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_ARRAY));
            } else if (ty == TY_F64 || ty == TY_F32) {
                x64_movq_xmm_r(xa, 0, REG_RAX);
                x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_F64));
            } else {
                x64_mov_rr(xa, REG_RDI, REG_RAX);
                x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_I64));
            }
            i += 1;
        }
        if (name != "print" && name != "aksum_print") {
            x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_NL));
        }
        x64_xor_rr32(xa, REG_RAX, REG_RAX);
        return TY_VOID;
    }

    if (name == "len" || name == "ርዝመት") {
        var ty = cg_expr(cg, vec_get(args, 0));
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        if (ty == TY_STR) { x64_call_lbl(xa, rt_lbl(rt, RT_STR_LEN)); }
        else { x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_LEN)); }
        return TY_I64;
    }

    if (name == "push" || name == "ጨምር_አካል") {
        cg_emit_call_seq(cg, args, 0, 0, 0, rt_lbl(rt, RT_ARRAY_PUSH), 0, 0);
        return TY_VOID;
    }

    var slot = -1;
    var ret_ty = TY_I64;
    if (name == "__ak_syscall6") { slot = RT_SYSCALL6; }
    else if (name == "__ak_alloc") { slot = RT_ALLOC; }
    else if (name == "__ak_free") { slot = RT_FREE; ret_ty = TY_VOID; }
    else if (name == "__ak_mem_read8") { slot = RT_MEM_READ8; }
    else if (name == "__ak_mem_write8") { slot = RT_MEM_WRITE8; ret_ty = TY_VOID; }
    else if (name == "__ak_mem_read64") { slot = RT_MEM_READ64; }
    else if (name == "__ak_mem_write64") { slot = RT_MEM_WRITE64; ret_ty = TY_VOID; }
    else if (name == "__ak_str_ptr") { slot = RT_STR_PTR; }
    else if (name == "__ak_ptr_to_str") { slot = RT_PTR_TO_STR; ret_ty = TY_STR; }
    else if (name == "__ak_str_byte_len") { slot = RT_STR_BYTE_LEN; }
    else if (name == "__ak_argc") { slot = RT_ARGC; }
    else if (name == "__ak_argv") { slot = RT_ARGV; ret_ty = TY_STR; }
    else if (name == "__ak_i_to_str") { slot = RT_I64_TO_STR; ret_ty = TY_STR; }
    else if (name == "__ak_f_to_str") { slot = RT_F_TO_STR; ret_ty = TY_STR; }
    else if (name == "__ak_sqrt") { slot = RT_SQRT; ret_ty = TY_F64; }
    else if (name == "__ak_i_to_f") { slot = RT_I_TO_F; ret_ty = TY_F64; }
    else if (name == "__ak_f_to_i") { slot = RT_F_TO_I; }
    else if (name == "__ak_thread_spawn") { slot = RT_THREAD_SPAWN; }
    else if (name == "__ak_thread_join") { slot = RT_THREAD_JOIN; }
    else if (name == "__ak_atomic_load") { slot = RT_ATOMIC_LOAD; }
    else if (name == "__ak_atomic_store") { slot = RT_ATOMIC_STORE; ret_ty = TY_VOID; }
    else if (name == "__ak_atomic_add") { slot = RT_ATOMIC_ADD; }
    else if (name == "__ak_atomic_cas") { slot = RT_ATOMIC_CAS; }
    else if (name == "__ak_mem_live_bytes") { slot = RT_MEM_LIVE; }
    else if (name == "__ak_mem_peak_bytes") { slot = RT_MEM_PEAK; }
    else if (name == "__ak_mem_alloc_count") { slot = RT_MEM_ALLOC_CNT; }
    else if (name == "__ak_mem_free_count") { slot = RT_MEM_FREE_CNT; }
    else if (name == "abs" || name == "ፍጹም") { slot = RT_ABS; }
    else if (name == "min") { slot = RT_MIN; }
    else if (name == "max") { slot = RT_MAX; }
    else if (name == "to_geez_num" || name == "ወደ_ግዕዝ_ቁጥር") { slot = RT_TO_GEEZ_NUM; ret_ty = TY_STR; }
    else if (name == "read_line" || name == "አንብብ") { slot = RT_READ_LINE; ret_ty = TY_STR; }
    else if (name == "file_read") { slot = RT_FILE_READ; ret_ty = TY_STR; }
    else if (name == "file_write") { slot = RT_FILE_WRITE; }

    if (slot >= 0) {
        cg_emit_call_seq(cg, args, 0, 0, 0, rt_lbl(rt, slot), 0, 0);
        return ret_ty;
    }
    return -1;
}

func cg_expr(cg: int, n: int): int {
    return cg_expr_typed(cg, n, TY_UNKNOWN);
}

func cg_expr_typed(cg: int, n: int, exp_ty: int): int {
    if (n == 0) {
        x64_xor_rr32(cg_xa(cg), REG_RAX, REG_RAX);
        return TY_I64;
    }
    var xa = cg_xa(cg);
    var rt = cg_rt(cg);
    var sc = cg_sc(cg);
    var k = ast_kind(n);
    cg_set_last_sname(cg, "");

    if (k == NK_INT) {
        x64_mov_imm64(xa, REG_RAX, ast_v1(n));
        return TY_I64;
    }
    if (k == NK_BOOL) {
        x64_mov_imm32(xa, REG_RAX, ast_v1(n));
        return TY_BOOL;
    }
    if (k == NK_CHAR) {
        x64_mov_imm64(xa, REG_RAX, ast_v1(n));
        return TY_CHAR;
    }
    if (k == NK_FLOAT) {
        x64_mov_imm64(xa, REG_RAX, 0);
        return TY_F64;
    }
    if (k == NK_STR) {
        var ro_off = x64_ro_add_cstr(xa, ast_s1(n));
        x64_lea_rodata(xa, REG_RAX, ro_off);
        return TY_STR;
    }

    if (k == NK_SIZEOF || k == NK_ALIGNOF) {
        var lp = __ak_alloc(16);
        sema_type_layout(sc, ast_v1(n), ast_s1(n), lp);
        var val = __ak_mem_read64(lp, 0);
        if (k == NK_ALIGNOF) { val = __ak_mem_read64(lp, 8); }
        __ak_free(lp);
        x64_mov_imm64(xa, REG_RAX, val);
        return TY_I64;
    }

    if (k == NK_IDENT) {
        var name = ast_s1(n);
        if (smap_has(cg_vslots(cg), name)) {
            var slot = smap_get(cg_vslots(cg), name, 0);
            var ty = smap_get(cg_vtypes(cg), name, TY_I64);
            var snp = smap_get(cg_vsnames(cg), name, 0);
            if (snp != 0) { cg_set_last_sname(cg, __ak_ptr_to_str(snp)); }
            x64_load64(xa, REG_RAX, REG_RBP, slot);
            return ty;
        }
        var cnode = smap_get(sema_consts(sc), name, 0);
        if (cnode != 0) {
            var init_e = ast_n1(cnode);
            if (init_e != 0 && ast_kind(init_e) == NK_STR) {
                var ro_off = x64_ro_add_cstr(xa, ast_s1(init_e));
                x64_lea_rodata(xa, REG_RAX, ro_off);
                return TY_STR;
            }
            x64_mov_imm64(xa, REG_RAX, sema_eval_const(sc, init_e));
            return TY_I64;
        }
        var fnode = sema_lookup_fn(sc, name);
        if (fnode != 0) {
            if (exp_ty == TY_FN) {
                var wlbl = cg_get_or_add_fn_wrap(cg, fnode);
                var cslot = cg_alloc_slot(cg, 1);
                x64_mov_imm32(xa, REG_RDI, 2);
                x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_NEW));
                x64_store64(xa, REG_RBP, cslot, REG_RAX);
                x64_mov_rr(xa, REG_RDI, REG_RAX);
                x64_xor_rr32(xa, REG_RSI, REG_RSI);
                x64_mov_lbl_abs64(xa, REG_RDX, wlbl);
                x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
                x64_load64(xa, REG_RDI, REG_RBP, cslot);
                x64_mov_imm32(xa, REG_RSI, 1);
                x64_xor_rr32(xa, REG_RDX, REG_RDX);
                x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
                x64_load64(xa, REG_RAX, REG_RBP, cslot);
                return TY_FN;
            }
            var flbl = smap_get(cg_fn_lbls(cg), __ak_ptr_to_str(ast_n2(fnode)), -1);
            if (flbl >= 0) { x64_mov_lbl_abs64(xa, REG_RAX, flbl); }
            else { x64_xor_rr32(xa, REG_RAX, REG_RAX); }
            return TY_I64;
        }
        if (smap_has(cg_g_offs(cg), name)) {
            var goff = smap_get(cg_g_offs(cg), name, 0);
            var gty = smap_get(cg_g_types(cg), name, TY_I64);
            var gsn = smap_get(cg_g_snames(cg), name, 0);
            if (gsn != 0) { cg_set_last_sname(cg, __ak_ptr_to_str(gsn)); }
            x64_lea_bss(xa, REG_RAX, goff);
            x64_load64(xa, REG_RAX, REG_RAX, 0);
            return gty;
        }
        sh_diag_error(cg_eb(cg), "codegen", ast_line(n), ast_col(n), "undeclared identifier '" + name + "'");
        x64_xor_rr32(xa, REG_RAX, REG_RAX);
        return TY_I64;
    }

    if (k == NK_UNOP) {
        var op = ast_s1(n);
        if (op == "&") {
            var inner = ast_n1(n);
            if (ast_kind(inner) == NK_IDENT) {
                var inm = ast_s1(inner);
                if (smap_has(cg_vslots(cg), inm)) {
                    var sl = smap_get(cg_vslots(cg), inm, 0);
                    x64_lea_mem(xa, REG_RAX, REG_RBP, sl);
                    return TY_PTR;
                }
                if (smap_has(cg_g_offs(cg), inm)) {
                    var goff = smap_get(cg_g_offs(cg), inm, 0);
                    x64_lea_bss(xa, REG_RAX, goff);
                    return TY_PTR;
                }
            }
            cg_expr(cg, inner);
            return TY_PTR;
        }
        if (op == "*") {
            cg_expr(cg, ast_n1(n));
            x64_load64(xa, REG_RAX, REG_RAX, 0);
            return TY_I64;
        }
        var ity = cg_expr(cg, ast_n1(n));
        if (op == "-") { x64_neg(xa, REG_RAX); return ity; }
        if (op == "~") { x64_not(xa, REG_RAX); return ity; }
        if (op == "!") {
            x64_cmp_ri32(xa, REG_RAX, 0);
            x64_setcc_al(xa, CC_E);
            return TY_BOOL;
        }
        return ity;
    }

    if (k == NK_CAST) {
        cg_expr(cg, ast_n1(n));
        var tty = ast_v1(n);
        cg_emit_normalize(xa, tty);
        cg_set_last_sname(cg, ast_s1(n));
        return tty;
    }

    if (k == NK_AWAIT) {
        cg_expr(cg, ast_n1(n));
        x64_load64(xa, REG_RAX, REG_RAX, 0);
        return TY_I64;
    }

    if (k == NK_CLOSURE) {
        var cname = ast_s2(n);
        var clbl = smap_get(cg_fn_lbls(cg), cname, -1);
        var caps = ast_vec2(n);
        var ncaps = 0;
        if (caps != 0) { ncaps = vec_len(caps); }

        var env_slot = cg_alloc_slot(cg, 1);
        if (ncaps > 0) {
            x64_mov_imm32(xa, REG_RDI, ncaps);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_NEW));
            x64_store64(xa, REG_RBP, env_slot, REG_RAX);
            var i = 0;
            while (i < ncaps) {
                var cnm = svec_get(caps, i);
                x64_load64(xa, REG_RDI, REG_RBP, env_slot);
                x64_mov_imm32(xa, REG_RSI, i);
                var vsl = smap_get(cg_vslots(cg), cnm, 0);
                if (vsl != 0) { x64_load64(xa, REG_RDX, REG_RBP, vsl); }
                else { x64_xor_rr32(xa, REG_RDX, REG_RDX); }
                x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
                i += 1;
            }
        } else {
            x64_xor_rr32(xa, REG_RAX, REG_RAX);
            x64_store64(xa, REG_RBP, env_slot, REG_RAX);
        }

        var cslot = cg_alloc_slot(cg, 1);
        x64_mov_imm32(xa, REG_RDI, 2);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_NEW));
        x64_store64(xa, REG_RBP, cslot, REG_RAX);
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_xor_rr32(xa, REG_RSI, REG_RSI);
        x64_mov_lbl_abs64(xa, REG_RDX, clbl);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
        x64_load64(xa, REG_RDI, REG_RBP, cslot);
        x64_mov_imm32(xa, REG_RSI, 1);
        x64_load64(xa, REG_RDX, REG_RBP, env_slot);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
        x64_load64(xa, REG_RAX, REG_RBP, cslot);
        return TY_FN;
    }

    if (k == NK_BINOP) {
        var op = ast_s1(n);
        if (op == "&&") {
            var l_false = x64_new_label(xa);
            var l_end = x64_new_label(xa);
            cg_expr(cg, ast_n1(n));
            x64_cmp_ri32(xa, REG_RAX, 0);
            x64_jcc_lbl(xa, CC_E, l_false);
            cg_expr(cg, ast_n2(n));
            x64_cmp_ri32(xa, REG_RAX, 0);
            x64_setcc_al(xa, CC_NE);
            x64_jmp_lbl(xa, l_end);
            x64_bind(xa, l_false);
            x64_xor_rr32(xa, REG_RAX, REG_RAX);
            x64_bind(xa, l_end);
            return TY_BOOL;
        }
        if (op == "||") {
            var l_true = x64_new_label(xa);
            var l_end = x64_new_label(xa);
            cg_expr(cg, ast_n1(n));
            x64_cmp_ri32(xa, REG_RAX, 0);
            x64_jcc_lbl(xa, CC_NE, l_true);
            cg_expr(cg, ast_n2(n));
            x64_cmp_ri32(xa, REG_RAX, 0);
            x64_setcc_al(xa, CC_NE);
            x64_jmp_lbl(xa, l_end);
            x64_bind(xa, l_true);
            x64_mov_imm32(xa, REG_RAX, 1);
            x64_bind(xa, l_end);
            return TY_BOOL;
        }

        var lty = cg_expr(cg, ast_n1(n));
        x64_push(xa, REG_RAX);
        var rty = cg_expr(cg, ast_n2(n));
        x64_mov_rr(xa, REG_RCX, REG_RAX);
        x64_pop(xa, REG_RAX);

        if (op == "+" && (lty == TY_STR || rty == TY_STR)) {
            x64_mov_rr(xa, REG_RDI, REG_RAX);
            x64_mov_rr(xa, REG_RSI, REG_RCX);
            x64_call_lbl(xa, rt_lbl(rt, RT_STR_CONCAT));
            return TY_STR;
        }
        if ((op == "==" || op == "!=") && (lty == TY_STR || rty == TY_STR)) {
            x64_mov_rr(xa, REG_RDI, REG_RAX);
            x64_mov_rr(xa, REG_RSI, REG_RCX);
            x64_call_lbl(xa, rt_lbl(rt, RT_STR_EQ));
            if (op == "!=") {
                x64_cmp_ri32(xa, REG_RAX, 0);
                x64_setcc_al(xa, CC_E);
            }
            return TY_BOOL;
        }

        var is_uns = ty_is_unsigned(lty) || ty_is_unsigned(rty);
        if (op == "+") { x64_add_rr(xa, REG_RAX, REG_RCX); return lty; }
        if (op == "-") { x64_sub_rr(xa, REG_RAX, REG_RCX); return lty; }
        if (op == "*") { x64_imul_rr(xa, REG_RAX, REG_RCX); return lty; }
        if (op == "/" || op == "%") {
            x64_push(xa, REG_RAX);
            x64_push(xa, REG_RCX);
            x64_mov_rr(xa, REG_RDI, REG_RCX);
            x64_call_lbl(xa, rt_lbl(rt, RT_DIV_CHECK));
            x64_pop(xa, REG_RCX);
            x64_pop(xa, REG_RAX);
            if (is_uns) {
                x64_xor_rr32(xa, REG_RDX, REG_RDX);
                x64_div_r(xa, REG_RCX);
            } else {
                x64_cqo(xa);
                x64_idiv_r(xa, REG_RCX);
            }
            if (op == "%") { x64_mov_rr(xa, REG_RAX, REG_RDX); }
            return lty;
        }
        if (op == "&") { x64_and_rr(xa, REG_RAX, REG_RCX); return lty; }
        if (op == "|") { x64_or_rr(xa, REG_RAX, REG_RCX); return lty; }
        if (op == "^") { x64_xor_rr(xa, REG_RAX, REG_RCX); return lty; }
        if (op == "<<") { x64_shl_cl(xa, REG_RAX); return lty; }
        if (op == ">>") {
            if (is_uns) { x64_shr_cl(xa, REG_RAX); }
            else { x64_sar_cl(xa, REG_RAX); }
            return lty;
        }
        x64_cmp_rr(xa, REG_RAX, REG_RCX);
        if (op == "==") { x64_setcc_al(xa, CC_E); }
        else if (op == "!=") { x64_setcc_al(xa, CC_NE); }
        else if (op == "<") { if (is_uns) { x64_setcc_al(xa, CC_B); } else { x64_setcc_al(xa, CC_L); } }
        else if (op == "<=") { if (is_uns) { x64_setcc_al(xa, CC_BE); } else { x64_setcc_al(xa, CC_LE); } }
        else if (op == ">") { if (is_uns) { x64_setcc_al(xa, CC_A); } else { x64_setcc_al(xa, CC_G); } }
        else if (op == ">=") { if (is_uns) { x64_setcc_al(xa, CC_AE); } else { x64_setcc_al(xa, CC_GE); } }
        return TY_BOOL;
    }

    if (k == NK_ARRAY_LIT) {
        var elems = ast_vec1(n);
        var aslot = cg_alloc_slot(cg, 1);
        x64_xor_rr32(xa, REG_RDI, REG_RDI);
        x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_NEW));
        x64_store64(xa, REG_RBP, aslot, REG_RAX);
        var i = 0;
        var ne = vec_len(elems);
        while (i < ne) {
            cg_expr(cg, vec_get(elems, i));
            x64_mov_rr(xa, REG_RSI, REG_RAX);
            x64_load64(xa, REG_RDI, REG_RBP, aslot);
            x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_PUSH));
            i += 1;
        }
        x64_load64(xa, REG_RAX, REG_RBP, aslot);
        return TY_ARRAY;
    }

    if (k == NK_ARRAY_REP) {
        var aslot = cg_alloc_slot(cg, 1);
        var vslot = cg_alloc_slot(cg, 1);
        var cslot = cg_alloc_slot(cg, 1);
        x64_xor_rr32(xa, REG_RDI, REG_RDI);
        x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_NEW));
        x64_store64(xa, REG_RBP, aslot, REG_RAX);
        cg_expr(cg, ast_n1(n));
        x64_store64(xa, REG_RBP, vslot, REG_RAX);
        cg_expr(cg, ast_n2(n));
        x64_store64(xa, REG_RBP, cslot, REG_RAX);
        var l_lp = x64_new_label(xa);
        var l_dn = x64_new_label(xa);
        x64_bind(xa, l_lp);
        x64_load64(xa, REG_RCX, REG_RBP, cslot);
        x64_cmp_ri32(xa, REG_RCX, 0);
        x64_jcc_lbl(xa, CC_LE, l_dn);
        x64_sub_ri32(xa, REG_RCX, 1);
        x64_store64(xa, REG_RBP, cslot, REG_RCX);
        x64_load64(xa, REG_RDI, REG_RBP, aslot);
        x64_load64(xa, REG_RSI, REG_RBP, vslot);
        x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_PUSH));
        x64_jmp_lbl(xa, l_lp);
        x64_bind(xa, l_dn);
        x64_load64(xa, REG_RAX, REG_RBP, aslot);
        return TY_ARRAY;
    }

    if (k == NK_TUPLE_LIT) {
        var items = ast_vec1(n);
        var cnt = vec_len(items);
        var alloc_cnt = cnt;
        if (alloc_cnt < 1) { alloc_cnt = 1; }
        var tslot = cg_alloc_slot(cg, 1);
        x64_mov_imm32(xa, REG_RDI, alloc_cnt);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_NEW));
        x64_store64(xa, REG_RBP, tslot, REG_RAX);
        var i = 0;
        while (i < cnt) {
            cg_expr(cg, vec_get(items, i));
            x64_mov_rr(xa, REG_RDX, REG_RAX);
            x64_load64(xa, REG_RDI, REG_RBP, tslot);
            x64_mov_imm32(xa, REG_RSI, i);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
            i += 1;
        }
        x64_load64(xa, REG_RAX, REG_RBP, tslot);
        return TY_TUPLE;
    }

    if (k == NK_STRUCT_LIT) {
        var sname = ast_s1(n);
        var sr = smap_get(sema_structs(sc), sname, 0);
        var nfields = 1;
        if (sr != 0) {
            var fv = srec_fields(sr);
            if (vec_len(fv) > 0) { nfields = vec_len(fv); }
        }
        var st_slot = cg_alloc_slot(cg, 1);
        x64_mov_imm32(xa, REG_RDI, nfields);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_NEW));
        x64_store64(xa, REG_RBP, st_slot, REG_RAX);

        var fnames = ast_vec1(n);
        var fvals = ast_vec2(n);
        var i = 0;
        while (i < vec_len(fnames)) {
            var fnm = svec_get(fnames, i);
            var fidx = i;
            var fty = TY_UNKNOWN;
            if (sr != 0) {
                var frec = sema_find_struct_field(sc, sname, fnm);
                if (frec > 0) {
                    fidx = frec_idx(frec);
                    fty = frec_ty(frec);
                }
            }
            cg_expr_typed(cg, vec_get(fvals, i), fty);
            x64_mov_rr(xa, REG_RDX, REG_RAX);
            x64_load64(xa, REG_RDI, REG_RBP, st_slot);
            x64_mov_imm32(xa, REG_RSI, fidx);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
            i += 1;
        }
        x64_load64(xa, REG_RAX, REG_RBP, st_slot);
        cg_set_last_sname(cg, sname);
        return TY_STRUCT;
    }

    if (k == NK_ENUM_INIT) {
        var ename = ast_s1(n);
        var vname = ast_s2(n);
        var tag_map = smap_get(sema_enums(sc), ename, 0);
        var tag = 0;
        if (tag_map != 0) { tag = smap_get(tag_map, vname, 0); }
        var args = ast_vec1(n);
        var nargs = 0;
        if (args != 0) { nargs = vec_len(args); }
        var eslot = cg_alloc_slot(cg, 1);
        x64_mov_imm32(xa, REG_RDI, 1 + nargs);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_NEW));
        x64_store64(xa, REG_RBP, eslot, REG_RAX);
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_xor_rr32(xa, REG_RSI, REG_RSI);
        x64_mov_imm32(xa, REG_RDX, tag);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
        var i = 0;
        while (i < nargs) {
            cg_expr(cg, vec_get(args, i));
            x64_mov_rr(xa, REG_RDX, REG_RAX);
            x64_load64(xa, REG_RDI, REG_RBP, eslot);
            x64_mov_imm32(xa, REG_RSI, 1 + i);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
            i += 1;
        }
        x64_load64(xa, REG_RAX, REG_RBP, eslot);
        cg_set_last_sname(cg, ename);
        return TY_ENUM;
    }

    if (k == NK_FIELD) {
        var obj_ty = cg_expr(cg, ast_n1(n));
        var obj_sn = cg_last_sname(cg);
        var fidx = ast_v1(n);
        var rty = TY_I64;
        var rsname = "";
        if (ast_v2(n) == 0 && obj_sn != "") {
            var frec = sema_find_struct_field(sc, obj_sn, ast_s1(n));
            if (frec > 0) {
                fidx = frec_idx(frec);
                rty = frec_ty(frec);
                rsname = frec_ty_name(frec);
            }
        }
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_mov_imm32(xa, REG_RSI, fidx);
        x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_GET));
        if (rty == TY_STRUCT) { cg_set_last_sname(cg, rsname); }
        return rty;
    }

    if (k == NK_INDEX) {
        var oty = cg_expr(cg, ast_n1(n));
        x64_push(xa, REG_RAX);
        cg_expr(cg, ast_n2(n));
        x64_mov_rr(xa, REG_RSI, REG_RAX);
        x64_pop(xa, REG_RDI);
        if (oty == TY_STR) {
            x64_call_lbl(xa, rt_lbl(rt, RT_STR_CHAR_AT));
            return TY_CHAR;
        }
        x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_GET));
        return TY_I64;
    }

    if (k == NK_METHOD_CALL) {
        var obj_node = ast_n1(n);
        var mname = ast_s1(n);
        var args = ast_vec1(n);
        var obj_ty = cg_expr(cg, obj_node);
        var sname = cg_last_sname(cg);
        if (sname == "" && ast_kind(obj_node) == NK_IDENT) {
            var snp = smap_get(cg_vsnames(cg), ast_s1(obj_node), 0);
            if (snp != 0) { sname = __ak_ptr_to_str(snp); }
        }
        var syn_fn = sname + "__" + mname;
        var fnode = sema_lookup_fn(sc, syn_fn);
        if (fnode == 0) {
            sh_diag_error(cg_eb(cg), "codegen", ast_line(n), ast_col(n), "unknown method '" + syn_fn + "'");
            return TY_I64;
        }
        var all_args = vec_new();
        vec_push(all_args, obj_node);
        var i = 0;
        while (i < vec_len(args)) { vec_push(all_args, vec_get(args, i)); i += 1; }
        var flbl = smap_get(cg_fn_lbls(cg), __ak_ptr_to_str(ast_n2(fnode)), -1);
        var exp_vec = vec_new();
        var fp = ast_vec1(fnode);
        i = 0;
        while (i < vec_len(fp)) { vec_push(exp_vec, param_ty(vec_get(fp, i))); i += 1; }
        cg_emit_call_seq(cg, all_args, exp_vec, 0, 0, flbl, 0, 0);
        vec_free(all_args);
        vec_free(exp_vec);
        return ast_v1(fnode);
    }

    if (k == NK_CALL) {
        var cname = ast_s1(n);
        var cexpr = ast_n1(n);
        var args = ast_vec1(n);

        if (cname != "") {
            var bres = cg_call_builtin(cg, cname, args);
            if (bres >= 0) { return bres; }
            var fnode = sema_lookup_fn(sc, cname);
            if (fnode != 0) {
                var exp_vec = vec_new();
                var fp = ast_vec1(fnode);
                var nfp = vec_len(fp);
                var i = 0;
                while (i < nfp) { vec_push(exp_vec, param_ty(vec_get(fp, i))); i += 1; }
                /* Append missing default parameter expressions if any */
                var call_args = vec_new();
                i = 0;
                while (i < vec_len(args)) { vec_push(call_args, vec_get(args, i)); i += 1; }
                while (i < nfp) {
                    var def_e = param_def(vec_get(fp, i));
                    if (def_e == 0) { break; }
                    vec_push(call_args, def_e);
                    i += 1;
                }
                var flbl = smap_get(cg_fn_lbls(cg), __ak_ptr_to_str(ast_n2(fnode)), -1);
                cg_emit_call_seq(cg, call_args, exp_vec, 0, 0, flbl, 0, 0);
                vec_free(call_args);
                vec_free(exp_vec);
                if (ast_v2(fnode) != 0) { return TY_FUTURE; }
                var rs = ast_s2(fnode);
                if (rs != "") { cg_set_last_sname(cg, rs); }
                return ast_v1(fnode);
            }
            if (smap_has(cg_vslots(cg), cname)) {
                var cl_slot = smap_get(cg_vslots(cg), cname, 0);
                cg_emit_call_seq(cg, args, 0, 1, cl_slot, 0, 0, 0);
                return TY_I64;
            }
            sh_diag_error(cg_eb(cg), "codegen", ast_line(n), ast_col(n), "undeclared callee '" + cname + "'");
            return TY_I64;
        }
        /* Indirect expression callee */
        cg_expr(cg, cexpr);
        var cl_slot = cg_alloc_slot(cg, 1);
        x64_store64(xa, REG_RBP, cl_slot, REG_RAX);
        cg_emit_call_seq(cg, args, 0, 1, cl_slot, 0, 0, 0);
        return TY_I64;
    }

    return TY_I64;
}

func cg_stmt(cg: int, n: int): void {
    if (n == 0) { return; }
    var xa = cg_xa(cg);
    var rt = cg_rt(cg);
    var sc = cg_sc(cg);
    var k = ast_kind(n);

    if (k == NK_BLOCK || k == NK_UNSAFE) {
        var blk = n;
        if (k == NK_UNSAFE) { blk = ast_n1(n); }
        var sv = ast_vec1(blk);
        var saved_d = cg_depth(cg);
        cg_set_depth(cg, saved_d + 1);
        var i = 0;
        var m = vec_len(sv);
        while (i < m) {
            cg_stmt(cg, vec_get(sv, i));
            i += 1;
        }
        cg_emit_scope_drops(cg, saved_d + 1, 1);
        cg_set_depth(cg, saved_d);
        return;
    }

    if (k == NK_VAR) {
        var vname = ast_s1(n);
        var decl_ty = ast_v1(n);
        var decl_sn = ast_s2(n);
        var init_e = ast_n1(n);
        var val_ty = TY_I64;
        var val_sn = "";
        if (init_e != 0) {
            val_ty = cg_expr_typed(cg, init_e, decl_ty);
            val_sn = cg_last_sname(cg);
        } else {
            x64_xor_rr32(xa, REG_RAX, REG_RAX);
        }
        if (decl_ty != TY_UNKNOWN) { val_ty = decl_ty; }
        if (decl_sn != "") { val_sn = decl_sn; }
        var slot = cg_bind_var(cg, vname, val_ty, val_sn);
        x64_store64(xa, REG_RBP, slot, REG_RAX);
        if (val_ty == TY_STRUCT && val_sn != "" && cg_cur_fn(cg) != "drop") {
            var dfn = sema_lookup_fn(sc, val_sn + "__drop");
            if (dfn != 0 && cg_drops(cg) != 0) {
                var rec = __ak_alloc(24);
                __ak_mem_write64(rec, 0, slot);
                __ak_mem_write64(rec, 8, dfn);
                __ak_mem_write64(rec, 16, cg_depth(cg));
                vec_push(cg_drops(cg), rec);
            }
        }
        return;
    }

    if (k == NK_TUPLE_DEST) {
        cg_expr(cg, ast_n1(n));
        var tslot = cg_alloc_slot(cg, 1);
        x64_store64(xa, REG_RBP, tslot, REG_RAX);
        var nv = ast_vec1(n);
        var i = 0;
        while (i < vec_len(nv)) {
            x64_load64(xa, REG_RDI, REG_RBP, tslot);
            x64_mov_imm32(xa, REG_RSI, i);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_GET));
            var bsl = cg_bind_var(cg, svec_get(nv, i), TY_I64, "");
            x64_store64(xa, REG_RBP, bsl, REG_RAX);
            i += 1;
        }
        return;
    }

    if (k == NK_ASSIGN) {
        var op = ast_s1(n);
        var lhs = ast_n1(n);
        var rhs = ast_n2(n);
        var lk = ast_kind(lhs);

        if (lk == NK_IDENT) {
            var nm = ast_s1(lhs);
            var is_glob = !smap_has(cg_vslots(cg), nm) && smap_has(cg_g_offs(cg), nm);
            var sl = 0;
            var goff = 0;
            var ty = TY_I64;
            if (is_glob) {
                goff = smap_get(cg_g_offs(cg), nm, 0);
                ty = smap_get(cg_g_types(cg), nm, TY_I64);
            } else {
                sl = smap_get(cg_vslots(cg), nm, 0);
                ty = smap_get(cg_vtypes(cg), nm, TY_I64);
            }
            if (op == "=") {
                cg_expr_typed(cg, rhs, ty);
            } else {
                cg_expr(cg, rhs);
                x64_mov_rr(xa, REG_RCX, REG_RAX);
                if (is_glob) {
                    x64_lea_bss(xa, REG_RAX, goff);
                    x64_load64(xa, REG_RAX, REG_RAX, 0);
                } else {
                    x64_load64(xa, REG_RAX, REG_RBP, sl);
                }
                if (op == "+=") {
                    if (ty == TY_STR) {
                        x64_mov_rr(xa, REG_RDI, REG_RAX);
                        x64_mov_rr(xa, REG_RSI, REG_RCX);
                        x64_call_lbl(xa, rt_lbl(rt, RT_STR_CONCAT));
                    } else { x64_add_rr(xa, REG_RAX, REG_RCX); }
                } else if (op == "-=") { x64_sub_rr(xa, REG_RAX, REG_RCX); }
                else if (op == "*=") { x64_imul_rr(xa, REG_RAX, REG_RCX); }
                else if (op == "/=" || op == "%=") {
                    x64_push(xa, REG_RAX); x64_push(xa, REG_RCX);
                    x64_mov_rr(xa, REG_RDI, REG_RCX); x64_call_lbl(xa, rt_lbl(rt, RT_DIV_CHECK));
                    x64_pop(xa, REG_RCX); x64_pop(xa, REG_RAX);
                    x64_cqo(xa); x64_idiv_r(xa, REG_RCX);
                    if (op == "%=") { x64_mov_rr(xa, REG_RAX, REG_RDX); }
                }
            }
            if (is_glob) {
                x64_lea_bss(xa, REG_RCX, goff);
                x64_store64(xa, REG_RCX, 0, REG_RAX);
            } else {
                x64_store64(xa, REG_RBP, sl, REG_RAX);
            }
            return;
        }

        if (lk == NK_UNOP && ast_s1(lhs) == "*") {
            cg_expr(cg, rhs);
            x64_push(xa, REG_RAX);
            cg_expr(cg, ast_n1(lhs));
            x64_pop(xa, REG_RCX);
            x64_store64(xa, REG_RAX, 0, REG_RCX);
            return;
        }

        if (lk == NK_FIELD) {
            cg_expr(cg, ast_n1(lhs));
            var sn = cg_last_sname(cg);
            var fidx = ast_v1(lhs);
            if (ast_v2(lhs) == 0 && sn != "") {
                var frec = sema_find_struct_field(sc, sn, ast_s1(lhs));
                if (frec > 0) { fidx = frec_idx(frec); }
            }
            x64_push(xa, REG_RAX);
            cg_expr(cg, rhs);
            x64_pop(xa, REG_RDI);
            x64_mov_imm32(xa, REG_RSI, fidx);
            x64_mov_rr(xa, REG_RDX, REG_RAX);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_SET));
            return;
        }

        if (lk == NK_INDEX) {
            cg_expr(cg, ast_n1(lhs));
            x64_push(xa, REG_RAX);
            cg_expr(cg, ast_n2(lhs));
            x64_push(xa, REG_RAX);
            cg_expr(cg, rhs);
            x64_mov_rr(xa, REG_RDX, REG_RAX);
            x64_pop(xa, REG_RSI);
            x64_pop(xa, REG_RDI);
            if (op == "+=") {
                x64_push(xa, REG_RDI); x64_push(xa, REG_RSI); x64_push(xa, REG_RDX);
                x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_GET));
                x64_pop(xa, REG_RDX); x64_pop(xa, REG_RSI); x64_pop(xa, REG_RDI);
                x64_add_rr(xa, REG_RDX, REG_RAX);
            }
            x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_SET));
            return;
        }
        return;
    }

    if (k == NK_EXPR_STMT) {
        cg_expr(cg, ast_n1(n));
        return;
    }

    if (k == NK_DEFER) {
        vec_push(cg_defers(cg), ast_n1(n));
        return;
    }

    if (k == NK_RETURN) {
        var rv = cg_alloc_slot(cg, 1);
        if (ast_n1(n) != 0) {
            cg_expr(cg, ast_n1(n));
        } else {
            x64_xor_rr32(xa, REG_RAX, REG_RAX);
        }
        if (cg_is_async(cg) != 0) {
            x64_store64(xa, REG_RBP, rv, REG_RAX);
            x64_mov_imm32(xa, REG_RDI, 8);
            x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
            x64_load64(xa, REG_RDX, REG_RBP, rv);
            x64_store64(xa, REG_RAX, 0, REG_RDX);
        }
        x64_store64(xa, REG_RBP, rv, REG_RAX);
        cg_emit_all_defers_and_drops(cg);
        x64_load64(xa, REG_RAX, REG_RBP, rv);
        x64_jmp_lbl(xa, cg_ret_lbl(cg));
        return;
    }

    if (k == NK_IF) {
        var l_else = x64_new_label(xa);
        var l_end = x64_new_label(xa);
        cg_expr(cg, ast_n1(n));
        x64_cmp_ri32(xa, REG_RAX, 0);
        if (ast_n3(n) != 0) {
            x64_jcc_lbl(xa, CC_E, l_else);
            cg_stmt(cg, ast_n2(n));
            x64_jmp_lbl(xa, l_end);
            x64_bind(xa, l_else);
            cg_stmt(cg, ast_n3(n));
            x64_bind(xa, l_end);
        } else {
            x64_jcc_lbl(xa, CC_E, l_end);
            cg_stmt(cg, ast_n2(n));
            x64_bind(xa, l_end);
        }
        return;
    }

    if (k == NK_WHILE) {
        var l_cond = x64_new_label(xa);
        var l_end = x64_new_label(xa);
        vec_push(cg_breaks(cg), l_end);
        vec_push(cg_conts(cg), l_cond);
        x64_bind(xa, l_cond);
        cg_expr(cg, ast_n1(n));
        x64_cmp_ri32(xa, REG_RAX, 0);
        x64_jcc_lbl(xa, CC_E, l_end);
        cg_stmt(cg, ast_n2(n));
        x64_jmp_lbl(xa, l_cond);
        x64_bind(xa, l_end);
        vec_pop(cg_conts(cg));
        vec_pop(cg_breaks(cg));
        return;
    }

    if (k == NK_FOR) {
        if (ast_n1(n) != 0) { cg_stmt(cg, ast_n1(n)); }
        var l_cond = x64_new_label(xa);
        var l_cont = x64_new_label(xa);
        var l_end = x64_new_label(xa);
        vec_push(cg_breaks(cg), l_end);
        vec_push(cg_conts(cg), l_cont);
        x64_bind(xa, l_cond);
        if (ast_n2(n) != 0) {
            cg_expr(cg, ast_n2(n));
            x64_cmp_ri32(xa, REG_RAX, 0);
            x64_jcc_lbl(xa, CC_E, l_end);
        }
        var bv = ast_vec1(n);
        if (bv != 0 && vec_len(bv) > 0) { cg_stmt(cg, vec_get(bv, 0)); }
        x64_bind(xa, l_cont);
        if (ast_n3(n) != 0) { cg_stmt(cg, ast_n3(n)); }
        x64_jmp_lbl(xa, l_cond);
        x64_bind(xa, l_end);
        vec_pop(cg_conts(cg));
        vec_pop(cg_breaks(cg));
        return;
    }

    if (k == NK_FOR_IN) {
        var vname = ast_s1(n);
        var incl = ast_v1(n);
        cg_expr(cg, ast_n1(n));
        var vslot = cg_bind_var(cg, vname, TY_I64, "");
        x64_store64(xa, REG_RBP, vslot, REG_RAX);
        var eslot = cg_alloc_slot(cg, 1);
        cg_expr(cg, ast_n2(n));
        x64_store64(xa, REG_RBP, eslot, REG_RAX);

        var l_cond = x64_new_label(xa);
        var l_cont = x64_new_label(xa);
        var l_end = x64_new_label(xa);
        vec_push(cg_breaks(cg), l_end);
        vec_push(cg_conts(cg), l_cont);
        x64_bind(xa, l_cond);
        x64_load64(xa, REG_RAX, REG_RBP, vslot);
        x64_load64(xa, REG_RCX, REG_RBP, eslot);
        x64_cmp_rr(xa, REG_RAX, REG_RCX);
        if (incl != 0) { x64_jcc_lbl(xa, CC_G, l_end); }
        else { x64_jcc_lbl(xa, CC_GE, l_end); }
        cg_stmt(cg, ast_n3(n));
        x64_bind(xa, l_cont);
        x64_load64(xa, REG_RAX, REG_RBP, vslot);
        x64_add_ri32(xa, REG_RAX, 1);
        x64_store64(xa, REG_RBP, vslot, REG_RAX);
        x64_jmp_lbl(xa, l_cond);
        x64_bind(xa, l_end);
        vec_pop(cg_conts(cg));
        vec_pop(cg_breaks(cg));
        return;
    }

    if (k == NK_SWITCH) {
        cg_expr(cg, ast_n1(n));
        var dslot = cg_alloc_slot(cg, 1);
        x64_store64(xa, REG_RBP, dslot, REG_RAX);
        var l_end = x64_new_label(xa);
        vec_push(cg_breaks(cg), l_end);
        var arms = ast_vec1(n);
        var na = vec_len(arms);
        var lbls = vec_new();
        var def_lbl = l_end;
        var i = 0;
        while (i < na) {
            var a = vec_get(arms, i);
            var al = x64_new_label(xa);
            vec_push(lbls, al);
            if (arm_name(a) == "default") {
                def_lbl = al;
            } else {
                cg_expr(cg, arm_val(a));
                x64_load64(xa, REG_RCX, REG_RBP, dslot);
                x64_cmp_rr(xa, REG_RCX, REG_RAX);
                x64_jcc_lbl(xa, CC_E, al);
            }
            i += 1;
        }
        x64_jmp_lbl(xa, def_lbl);
        i = 0;
        while (i < na) {
            var a = vec_get(arms, i);
            x64_bind(xa, vec_get(lbls, i));
            cg_stmt(cg, arm_body(a));
            x64_jmp_lbl(xa, l_end);
            i += 1;
        }
        vec_free(lbls);
        x64_bind(xa, l_end);
        vec_pop(cg_breaks(cg));
        return;
    }

    if (k == NK_MATCH) {
        var dty = cg_expr(cg, ast_n1(n));
        var dsn = cg_last_sname(cg);
        var dslot = cg_alloc_slot(cg, 1);
        x64_store64(xa, REG_RBP, dslot, REG_RAX);
        var tslot = cg_alloc_slot(cg, 1);
        if (dty == TY_ENUM || dsn != "") {
            x64_mov_rr(xa, REG_RDI, REG_RAX);
            x64_xor_rr32(xa, REG_RSI, REG_RSI);
            x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_GET));
        }
        x64_store64(xa, REG_RBP, tslot, REG_RAX);

        var l_end = x64_new_label(xa);
        var arms = ast_vec1(n);
        var na = vec_len(arms);
        var i = 0;
        while (i < na) {
            var a = vec_get(arms, i);
            var pkey = arm_name(a);
            var flag = arm_val(a);
            var l_next = x64_new_label(xa);
            if (flag != -1) {
                var want = 0;
                if (flag > 0) {
                    want = (flag - 1) / 2;
                } else {
                    var sep = str_find(pkey, "::");
                    var ename = dsn;
                    var vname = pkey;
                    if (sep >= 0) {
                        ename = str_slice_bytes(pkey, 0, sep);
                        vname = str_slice_bytes(pkey, sep + 2, str_byte_len(pkey));
                    }
                    var tmap = smap_get(sema_enums(sc), ename, 0);
                    if (tmap != 0) { want = smap_get(tmap, vname, 0); }
                }
                x64_load64(xa, REG_RAX, REG_RBP, tslot);
                x64_cmp_ri32(xa, REG_RAX, want);
                x64_jcc_lbl(xa, CC_NE, l_next);
            }
            var binds = arm_binds(a);
            if (binds != 0) {
                var b = 0;
                while (b < vec_len(binds)) {
                    var bnm = svec_get(binds, b);
                    x64_load64(xa, REG_RDI, REG_RBP, dslot);
                    x64_mov_imm32(xa, REG_RSI, 1 + b);
                    x64_call_lbl(xa, rt_lbl(rt, RT_STRUCT_GET));
                    var bsl = cg_bind_var(cg, bnm, TY_I64, "");
                    x64_store64(xa, REG_RBP, bsl, REG_RAX);
                    b += 1;
                }
            }
            cg_stmt(cg, arm_body(a));
            x64_jmp_lbl(xa, l_end);
            x64_bind(xa, l_next);
            i += 1;
        }
        x64_bind(xa, l_end);
        return;
    }

    if (k == NK_BREAK) {
        var bv = cg_breaks(cg);
        if (vec_len(bv) > 0) { x64_jmp_lbl(xa, vec_get(bv, vec_len(bv) - 1)); }
        return;
    }

    if (k == NK_CONTINUE) {
        var cv = cg_conts(cg);
        if (vec_len(cv) > 0) { x64_jmp_lbl(xa, vec_get(cv, vec_len(cv) - 1)); }
        return;
    }
}

func cg_emit_global_inits(cg: int): void {
    var xa = cg_xa(cg);
    var gv = sema_globals_vec(cg_sc(cg));
    var i = 0;
    while (i < vec_len(gv)) {
        var g = vec_get(gv, i);
        var nm = ast_s1(g);
        var decl_ty = ast_v1(g);
        var decl_sn = ast_s2(g);
        var init_e = ast_n1(g);
        var val_ty = TY_I64;
        var val_sn = "";
        if (init_e != 0) {
            val_ty = cg_expr_typed(cg, init_e, decl_ty);
            val_sn = cg_last_sname(cg);
        } else {
            x64_xor_rr32(xa, REG_RAX, REG_RAX);
        }
        if (decl_ty != TY_UNKNOWN) { val_ty = decl_ty; }
        if (decl_sn != "") { val_sn = decl_sn; }
        smap_set(cg_g_types(cg), nm, val_ty);
        smap_set(cg_g_snames(cg), nm, __ak_str_ptr(val_sn));
        var goff = smap_get(cg_g_offs(cg), nm, 0);
        x64_lea_bss(xa, REG_RCX, goff);
        x64_store64(xa, REG_RCX, 0, REG_RAX);
        i += 1;
    }
}

func cg_emit_fn_body(cg: int, orig_name: str, flbl: int, params: int, body: int,
                     is_async: int, caps: int, is_entry: int): void {
    var xa = cg_xa(cg);
    x64_bind(xa, flbl);
    x64_push(xa, REG_RBP);
    x64_mov_rr(xa, REG_RBP, REG_RSP);
    /* sub rsp, imm32(0) patched after body */
    x64_emit_u8(xa, 0x48);
    x64_emit_u8(xa, 0x81);
    x64_emit_u8(xa, 0xEC);
    var sub_patch = x64_pos(xa);
    x64_emit_u32(xa, 0);

    var vs = smap_new();
    var vt = smap_new();
    var vsn = smap_new();
    var df = vec_new();
    var dr = vec_new();
    __ak_mem_write64(cg, 72, vs);
    __ak_mem_write64(cg, 80, vt);
    __ak_mem_write64(cg, 88, vsn);
    __ak_mem_write64(cg, 96, -8);
    __ak_mem_write64(cg, 104, -8);
    var rlbl = x64_new_label(xa);
    __ak_mem_write64(cg, 112, rlbl);
    __ak_mem_write64(cg, 120, is_async);
    __ak_mem_write64(cg, 128, df);
    __ak_mem_write64(cg, 136, dr);
    __ak_mem_write64(cg, 160, 0);
    __ak_mem_write64(cg, 176, __ak_str_ptr(orig_name));

    var abi_idx = 0;
    var env_slot = 0;
    if (caps != 0) {
        /* arg0 is __env; save it before params or helper calls */
        env_slot = cg_alloc_slot(cg, 1);
        x64_store64(xa, REG_RBP, env_slot, REG_RDI);
        abi_idx = 1;
    }

    if (params != 0) {
        var i = 0;
        var np = vec_len(params);
        while (i < np) {
            var p = vec_get(params, i);
            var sl = cg_bind_var(cg, param_name(p), param_ty(p), param_ty_name(p));
            if (abi_idx < 6) {
                x64_store64(xa, REG_RBP, sl, cg_arg_reg(abi_idx));
            } else {
                var stk_off = 16 + (abi_idx - 6) * 8;
                x64_load64(xa, REG_RAX, REG_RBP, stk_off);
                x64_store64(xa, REG_RBP, sl, REG_RAX);
            }
            abi_idx += 1;
            i += 1;
        }
    }

    if (caps != 0) {
        var i = 0;
        while (i < vec_len(caps)) {
            var cnm = svec_get(caps, i);
            if (!smap_has(cg_vslots(cg), cnm)) {
                x64_load64(xa, REG_RDI, REG_RBP, env_slot);
                x64_mov_imm32(xa, REG_RSI, i);
                x64_call_lbl(xa, rt_lbl(cg_rt(cg), RT_STRUCT_GET));
                var cslot = cg_bind_var(cg, cnm, TY_I64, "");
                x64_store64(xa, REG_RBP, cslot, REG_RAX);
            }
            i += 1;
        }
    }

    if (is_entry != 0) { cg_emit_global_inits(cg); }
    if (body != 0) { cg_stmt(cg, body); }

    x64_xor_rr32(xa, REG_RAX, REG_RAX);
    if (is_async != 0) {
        x64_mov_imm32(xa, REG_RDI, 8);
        x64_call_lbl(xa, rt_lbl(cg_rt(cg), RT_ALLOC));
        x64_xor_rr32(xa, REG_RCX, REG_RCX);
        x64_store64(xa, REG_RAX, 0, REG_RCX);
    }
    var def_ret = cg_alloc_slot(cg, 1);
    x64_store64(xa, REG_RBP, def_ret, REG_RAX);
    cg_emit_all_defers_and_drops(cg);
    x64_load64(xa, REG_RAX, REG_RBP, def_ret);

    x64_bind(xa, rlbl);
    x64_leave(xa);
    x64_ret(xa);

    var used = -__ak_mem_read64(cg, 104);
    var frame_sz = sh_align_up(used + 64, 16);
    bb_patch_u32_le(x64_code(xa), sub_patch, frame_sz);

    smap_free(vs); smap_free(vt); smap_free(vsn);
    vec_free(df); vec_free(dr);
}

func cg_compile_program(eb: int, sc: int, xa: int): int {
    var entry_lbl = x64_new_label(xa);
    var rt = rt_emit_all(xa, entry_lbl, 1);
    var cg = cg_new(eb, sc, xa, rt);

    /* Allocate .bss slots for module-level globals */
    var gvec = sema_globals_vec(sc);
    var gi = 0;
    while (gi < vec_len(gvec)) {
        var g = vec_get(gvec, gi);
        var gname = ast_s1(g);
        var goff = x64_bss_alloc(xa, 8);
        smap_set(cg_g_offs(cg), gname, goff);
        var gty = ast_v1(g);
        if (gty == TY_UNKNOWN) { gty = TY_I64; }
        smap_set(cg_g_types(cg), gname, gty);
        smap_set(cg_g_snames(cg), gname, __ak_str_ptr(ast_s2(g)));
        gi += 1;
    }

    var fns = sema_all_fns(sc);
    var has_main = false;
    var i = 0;
    while (i < vec_len(fns)) {
        var fnode = vec_get(fns, i);
        var mangled = __ak_ptr_to_str(ast_n2(fnode));
        var lbl = 0;
        if (mangled == "aksum_entry") {
            lbl = entry_lbl;
            has_main = true;
        } else {
            lbl = x64_new_label(xa);
        }
        smap_set(cg_fn_lbls(cg), mangled, lbl);
        svec_push(cg_sym_names(cg), mangled);
        vec_push(cg_sym_lbls(cg), lbl);
        i += 1;
    }

    var closures = sema_closures(sc);
    i = 0;
    while (i < vec_len(closures)) {
        var cl = vec_get(closures, i);
        var cname = ast_s2(cl);
        var lbl = x64_new_label(xa);
        smap_set(cg_fn_lbls(cg), cname, lbl);
        svec_push(cg_sym_names(cg), cname);
        vec_push(cg_sym_lbls(cg), lbl);
        i += 1;
    }

    /* Emit user functions */
    i = 0;
    while (i < vec_len(fns)) {
        var fnode = vec_get(fns, i);
        if (ast_n1(fnode) != 0) {
            var mangled = __ak_ptr_to_str(ast_n2(fnode));
            var lbl = smap_get(cg_fn_lbls(cg), mangled, 0);
            var is_ent = 0;
            if (lbl == entry_lbl) { is_ent = 1; }
            cg_emit_fn_body(cg, ast_s1(fnode), lbl, ast_vec1(fnode), ast_n1(fnode), ast_v2(fnode), 0, is_ent);
        }
        i += 1;
    }

    /* Emit lifted closures */
    i = 0;
    while (i < vec_len(closures)) {
        var cl = vec_get(closures, i);
        var lbl = smap_get(cg_fn_lbls(cg), ast_s2(cl), 0);
        cg_emit_fn_body(cg, ast_s2(cl), lbl, ast_vec1(cl), ast_n1(cl), 0, ast_vec2(cl), 0);
        i += 1;
    }

    /* Emit top-level script statements as aksum_entry if no main() */
    if (!has_main) {
        var stmts = sema_top_stmts(sc);
        var blk = ast_new(NK_BLOCK, 1, 1);
        ast_set_vec1(blk, stmts);
        cg_emit_fn_body(cg, "main", entry_lbl, 0, blk, 0, 0, 1);
    }

    /* Emit named-function closure wrappers (__env, arg0..argN -> orig(arg0..argN)) */
    var wraps = cg_wraps(cg);
    i = 0;
    while (i < vec_len(wraps)) {
        var rec = vec_get(wraps, i);
        var fnode = __ak_mem_read64(rec, 0);
        var wlbl = __ak_mem_read64(rec, 8);
        var orig_lbl = smap_get(cg_fn_lbls(cg), __ak_ptr_to_str(ast_n2(fnode)), 0);
        x64_bind(xa, wlbl);
        x64_mov_rr(xa, REG_RDI, REG_RSI);
        x64_mov_rr(xa, REG_RSI, REG_RDX);
        x64_mov_rr(xa, REG_RDX, REG_RCX);
        x64_mov_rr(xa, REG_RCX, REG_R8);
        x64_mov_rr(xa, REG_R8, REG_R9);
        x64_jmp_lbl(xa, orig_lbl);
        i += 1;
    }

    return cg;
}
