#include "ir.h"
#include "mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static IRType dt_to_ir(DataType dt) {
    switch (dt) {
        case TYPE_VOID: return IR_TY_VOID;
        case TYPE_I8:   return IR_TY_I8;
        case TYPE_I16:  return IR_TY_I16;
        case TYPE_I32:  return IR_TY_I32;
        case TYPE_I64:  return IR_TY_I64;
        case TYPE_U8:   return IR_TY_U8;
        case TYPE_U16:  return IR_TY_U16;
        case TYPE_U32:  return IR_TY_U32;
        case TYPE_U64:
        case TYPE_USIZE: return IR_TY_U64;
        case TYPE_F32:  return IR_TY_F32;
        case TYPE_F64:  return IR_TY_F64;
        case TYPE_BOOL: return IR_TY_BOOL;
        case TYPE_CHAR: return IR_TY_CHAR;
        case TYPE_STRING: return IR_TY_STR;
        case TYPE_ARRAY: return IR_TY_ARRAY;
        case TYPE_STRUCT:
        case TYPE_TUPLE:
        case TYPE_FN:   return IR_TY_STRUCT;
        case TYPE_PTR:
        case TYPE_REF:
        case TYPE_FUTURE: return IR_TY_PTR;
        default:        return IR_TY_I64;
    }
}

static bool ir_type_is_unsigned(IRType ty) {
    return ty == IR_TY_U8 || ty == IR_TY_U16 || ty == IR_TY_U32 || ty == IR_TY_U64;
}

static bool ir_type_is_float(IRType ty) {
    return ty == IR_TY_F32 || ty == IR_TY_F64;
}

static int64_t normalize_imm_i64(int64_t v, IRType ty) {
    switch (ty) {
        case IR_TY_I8:   return (int64_t)(int8_t)(uint8_t)v;
        case IR_TY_I16:  return (int64_t)(int16_t)(uint16_t)v;
        case IR_TY_I32:  return (int64_t)(int32_t)(uint32_t)v;
        case IR_TY_U8:   return (int64_t)(uint8_t)v;
        case IR_TY_U16:  return (int64_t)(uint16_t)v;
        case IR_TY_U32:  return (int64_t)(uint32_t)v;
        case IR_TY_BOOL: return (v != 0) ? 1 : 0;
        default:         return v;
    }
}

static int64_t ir_elem_kind(IRType ty) {
    switch (ty) {
        case IR_TY_F64: return 1;
        case IR_TY_BOOL: return 2;
        case IR_TY_STR:
        case IR_TY_CHAR: return 3;
        case IR_TY_ARRAY: return 4;
        case IR_TY_STRUCT: return 5;
        default: return 0;
    }
}

char *ir_mangle_func_name(const char *name) {
    if (strcmp(name, "main") == 0 || strcmp(name, "ዋና") == 0) {
        return ak_strdup("aksum_entry");
    }
    bool all_ascii = true;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '_')) {
            all_ascii = false;
            break;
        }
    }
    if (all_ascii) {
        size_t l = strlen(name) + 12;
        char *out = (char *)ak_malloc(l);
        snprintf(out, l, "aksum_fn_%s", name);
        return out;
    }
    size_t len = strlen(name);
    char *out = (char *)ak_malloc(12 + len * 2 + 1);
    strcpy(out, "aksum_u_");
    size_t pos = 8;
    for (size_t i = 0; i < len; i++) {
        snprintf(out + pos, 3, "%02x", (unsigned char)name[i]);
        pos += 2;
    }
    out[pos] = '\0';
    return out;
}

static IROperand op_i64(int64_t v, IRType ty) {
    IROperand o = {0};
    o.kind = OP_IMM_I64;
    o.type = ty;
    o.as.imm_i64 = v;
    return o;
}

static IROperand op_f64(double v, IRType ty) {
    IROperand o = {0};
    o.kind = OP_IMM_F64;
    o.type = ty;
    o.as.imm_f64 = v;
    return o;
}

static IROperand op_str(size_t str_id) {
    IROperand o = {0};
    o.kind = OP_IMM_STR;
    o.type = IR_TY_STR;
    o.as.str_id = str_id;
    return o;
}

static IROperand op_temp(int id, IRType ty) {
    IROperand o = {0};
    o.kind = OP_TEMP;
    o.type = ty;
    o.as.temp_id = id;
    return o;
}

static IROperand op_var(const char *name, int slot_id, IRType ty) {
    IROperand o = {0};
    o.kind = OP_VAR;
    o.type = ty;
    o.as.var.name = ak_strdup(name);
    o.as.var.slot_id = slot_id;
    return o;
}

static IROperand op_clone(const IROperand *src) {
    IROperand c = *src;
    if (src->kind == OP_VAR && src->as.var.name) {
        c.as.var.name = ak_strdup(src->as.var.name);
    }
    return c;
}

static void op_free(IROperand *o) {
    if (o && o->kind == OP_VAR) {
        free(o->as.var.name);
        o->as.var.name = NULL;
    }
}

static size_t intern_string(IRModule *m, const char *s) {
    for (size_t i = 0; i < m->string_count; i++) {
        if (strcmp(m->strings[i], s) == 0) return i;
    }
    if (m->string_count == m->string_cap) {
        m->string_cap = m->string_cap == 0 ? 16 : m->string_cap * 2;
        m->strings = (char **)ak_realloc(m->strings, m->string_cap * sizeof(char *));
    }
    m->strings[m->string_count] = ak_strdup(s);
    return m->string_count++;
}

typedef struct {
    char *name;
    int slot_id;
    IRType type;
    char *struct_name;
} LowerVar;

typedef struct {
    int slot_id;
    int flag_slot;
    char *name;
    const ASTNode *drop_fn;
    size_t scope_depth;
    bool is_ref_self;
} DropVar;

typedef struct {
    IRModule *mod;
    const SemanticContext *ctx;
    DiagList *diags;
    IRFunction *fn;
    size_t cur_bb;

    LowerVar *vars;
    size_t var_count;
    size_t var_cap;

    DropVar *drop_vars;
    size_t drop_count;
    size_t drop_cap;
    size_t scope_depth;
    bool is_drop_fn;

    size_t *break_bbs;
    size_t *continue_bbs;
    size_t *loop_scope_depths;
    size_t loop_depth;

    const ASTNode **defers;
    size_t defer_count;
    size_t defer_cap;
} Lowerer;

static size_t new_block(IRFunction *fn, const char *prefix) {
    if (fn->block_count == fn->block_cap) {
        fn->block_cap = fn->block_cap == 0 ? 8 : fn->block_cap * 2;
        fn->blocks = (IRBasicBlock *)ak_realloc(fn->blocks, fn->block_cap * sizeof(IRBasicBlock));
    }
    size_t id = fn->block_count++;
    IRBasicBlock *bb = &fn->blocks[id];
    memset(bb, 0, sizeof(*bb));
    bb->id = id;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s_%zu", prefix ? prefix : "bb", id);
    bb->label = ak_strdup(buf);
    return id;
}

static void add_cfg_edge(IRFunction *fn, size_t from, size_t to) {
    IRBasicBlock *a = &fn->blocks[from];
    IRBasicBlock *b = &fn->blocks[to];
    a->succs = (size_t *)ak_realloc(a->succs, (a->succ_count + 1) * sizeof(size_t));
    a->succs[a->succ_count++] = to;
    b->preds = (size_t *)ak_realloc(b->preds, (b->pred_count + 1) * sizeof(size_t));
    b->preds[b->pred_count++] = from;
}

void ir_rebuild_cfg(IRFunction *fn) {
    if (!fn) return;
    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        bb->id = b;
        free(bb->preds);
        bb->preds = NULL;
        bb->pred_count = 0;
        free(bb->succs);
        bb->succs = NULL;
        bb->succ_count = 0;
        bb->terminated = false;
    }
    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        if (bb->inst_count == 0) continue;
        const IRInst *last = &bb->insts[bb->inst_count - 1];
        if (last->opcode == IR_JMP) {
            bb->terminated = true;
            if (last->target_bb < fn->block_count) {
                add_cfg_edge(fn, b, last->target_bb);
            }
        } else if (last->opcode == IR_BR) {
            bb->terminated = true;
            if (last->target_bb < fn->block_count) {
                add_cfg_edge(fn, b, last->target_bb);
            }
            if (last->false_bb < fn->block_count) {
                add_cfg_edge(fn, b, last->false_bb);
            }
        } else if (last->opcode == IR_RET) {
            bb->terminated = true;
        }
    }
}

void ir_module_rebuild_cfg(IRModule *mod) {
    if (!mod) return;
    for (size_t f = 0; f < mod->function_count; f++) {
        ir_rebuild_cfg(&mod->functions[f]);
    }
}

static void emit_inst(Lowerer *l, IRInst inst) {
    IRBasicBlock *bb = &l->fn->blocks[l->cur_bb];
    if (bb->terminated) {
        op_free(&inst.dest);
        op_free(&inst.src1);
        op_free(&inst.src2);
        for (size_t pi = 0; pi < inst.phi_count; pi++) {
            op_free(&inst.phi_args[pi].value);
        }
        free(inst.phi_args);
        free(inst.call_target);
        return;
    }
    if (bb->inst_count == bb->inst_cap) {
        bb->inst_cap = bb->inst_cap == 0 ? 16 : bb->inst_cap * 2;
        bb->insts = (IRInst *)ak_realloc(bb->insts, bb->inst_cap * sizeof(IRInst));
    }
    bb->insts[bb->inst_count++] = inst;

    if (inst.opcode == IR_JMP) {
        bb->terminated = true;
        add_cfg_edge(l->fn, l->cur_bb, inst.target_bb);
    } else if (inst.opcode == IR_BR) {
        bb->terminated = true;
        add_cfg_edge(l->fn, l->cur_bb, inst.target_bb);
        add_cfg_edge(l->fn, l->cur_bb, inst.false_bb);
    } else if (inst.opcode == IR_RET) {
        bb->terminated = true;
    }
}

static int new_temp(Lowerer *l) { return l->fn->temp_count++; }

static int alloc_var_slot(Lowerer *l, const char *name, IRType ty, const char *sname) {
    for (size_t i = 0; i < l->var_count; i++) {
        if (strcmp(l->vars[i].name, name) == 0) {
            l->vars[i].type = ty;
            if (sname) {
                free(l->vars[i].struct_name);
                l->vars[i].struct_name = ak_strdup(sname);
            }
            return l->vars[i].slot_id;
        }
    }
    if (l->var_count == l->var_cap) {
        l->var_cap = l->var_cap == 0 ? 16 : l->var_cap * 2;
        l->vars = (LowerVar *)ak_realloc(l->vars, l->var_cap * sizeof(LowerVar));
    }
    int slot = l->fn->local_count++;
    l->fn->local_names = (char **)ak_realloc(l->fn->local_names, (size_t)l->fn->local_count * sizeof(char *));
    l->fn->local_names[slot] = ak_strdup(name);

    l->vars[l->var_count].name = ak_strdup(name);
    l->vars[l->var_count].slot_id = slot;
    l->vars[l->var_count].type = ty;
    l->vars[l->var_count].struct_name = sname ? ak_strdup(sname) : NULL;
    l->var_count++;
    return slot;
}

static LowerVar *lookup_var(Lowerer *l, const char *name) {
    for (size_t i = 0; i < l->var_count; i++) {
        if (strcmp(l->vars[i].name, name) == 0) return &l->vars[i];
    }
    return NULL;
}

static int lookup_global(const IRModule *mod, const char *name) {
    if (!mod || !name) return -1;
    for (size_t i = 0; i < mod->global_count; i++) {
        if (mod->globals[i].name && strcmp(mod->globals[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int register_global_full(IRModule *mod, const char *name, const char *asm_name, IRType ty,
                                bool is_const, bool is_no_mangle, bool is_static_data,
                                const char *section_name, uint64_t align_bytes, size_t byte_size) {
    int existing = lookup_global(mod, name);
    if (existing >= 0) return existing;
    if (mod->global_count == mod->global_cap) {
        mod->global_cap = mod->global_cap == 0 ? 8 : mod->global_cap * 2;
        mod->globals = (IRGlobal *)ak_realloc(mod->globals, mod->global_cap * sizeof(IRGlobal));
    }
    int idx = (int)mod->global_count++;
    memset(&mod->globals[idx], 0, sizeof(IRGlobal));
    mod->globals[idx].name = ak_strdup(name);
    if (asm_name) {
        mod->globals[idx].asm_name = ak_strdup(asm_name);
    } else if (is_no_mangle) {
        mod->globals[idx].asm_name = ak_strdup(name);
    } else {
        mod->globals[idx].asm_name = ir_mangle_func_name(name);
        if (strncmp(mod->globals[idx].asm_name, "aksum_fn_", 9) == 0) {
            memcpy(mod->globals[idx].asm_name, "aksum_gv_", 9);
        }
    }
    mod->globals[idx].type = (ty == IR_TY_VOID) ? IR_TY_I64 : ty;
    mod->globals[idx].is_const = is_const;
    mod->globals[idx].is_no_mangle = is_no_mangle;
    mod->globals[idx].is_static_data = is_static_data;
    mod->globals[idx].section_name = section_name ? ak_strdup(section_name) : NULL;
    mod->globals[idx].align_bytes = align_bytes;
    mod->globals[idx].byte_size = byte_size;
    return idx;
}

static size_t ir_align_up(size_t v, size_t a) {
    if (a <= 1) return v;
    return ((v + a - 1) / a) * a;
}

static bool ctx_raw_stack_mode(const SemanticContext *ctx) {
    return ctx && (ctx->opts.is_bare_metal || ctx->opts.no_stdlib || ctx->opts.freestanding);
}

static const ASTNode *find_c_struct_for_td_ctx(const SemanticContext *ctx, const TypeDesc *td) {
    if (!ctx || !td || td->kind != TYPE_STRUCT) return NULL;
    char *m = typedesc_mangle(td);
    const ASTNode *st = semantic_find_struct(ctx, m);
    if (!st && td->name) st = semantic_find_struct(ctx, td->name);
    free(m);
    if (st && semantic_struct_is_c_layout(st)) return st;
    return NULL;
}

static char *ir_fn_asm_name(const SemanticContext *ctx, const char *name) {
    const ASTNode *fn = semantic_find_func(ctx, name);
    if (fn) {
        const char *eff = fn->as.func.mangled_override ? fn->as.func.mangled_override : fn->as.func.name;
        if (fn->as.func.is_no_mangle) return ak_strdup(eff);
        return ir_mangle_func_name(eff);
    }
    return ir_mangle_func_name(name);
}

static size_t enum_total_slots(const ASTNode *en) {
    size_t max_p = 0;
    if (en && en->kind == AST_ENUM_DECL && en->as.enum_decl.variant_payloads) {
        for (size_t i = 0; i < en->as.enum_decl.variant_count; i++) {
            if (en->as.enum_decl.variant_payloads[i].count > max_p) {
                max_p = en->as.enum_decl.variant_payloads[i].count;
            }
        }
    }
    return 1 + max_p;
}

static IROperand lower_expr(Lowerer *l, const ASTNode *n);
static void lower_stmt(Lowerer *l, const ASTNode *n);
static void emit_defers(Lowerer *l);

static bool raw_stack_mode(const Lowerer *l) {
    return l && ctx_raw_stack_mode(l->ctx);
}

static bool td_is_fixed_array(const TypeDesc *td) {
    return td && td->kind == TYPE_ARRAY && td->array_len > 0;
}

static const char *infer_struct_name(Lowerer *l, const ASTNode *n) {
    if (!n) return NULL;
    if (n->inferred_struct_name) return n->inferred_struct_name;
    if (n->kind == AST_IDENTIFIER) {
        LowerVar *v = lookup_var(l, n->as.ident.name);
        if (v) return v->struct_name;
    }
    if (n->kind == AST_STRUCT_LIT) return n->as.struct_lit.struct_name;
    return NULL;
}

static size_t ptr_elem_size(const Lowerer *l, const TypeDesc *ptr_td) {
    if (!ptr_td || !ptr_td->inner || ptr_td->inner->kind == TYPE_VOID) return 1;
    size_t sz = 1;
    semantic_type_layout(l->ctx, ptr_td->inner, &sz, NULL);
    return sz > 0 ? sz : 1;
}

static const ASTNode *find_c_struct_for_td(const Lowerer *l, const TypeDesc *td) {
    return find_c_struct_for_td_ctx(l ? l->ctx : NULL, td);
}

static bool td_is_inline_aggregate(const Lowerer *l, const TypeDesc *td) {
    if (!td) return false;
    if (find_c_struct_for_td(l, td) != NULL) return true;
    if (td_is_fixed_array(td) && raw_stack_mode(l)) return true;
    return false;
}

static void emit_inline_memcpy(Lowerer *l, IROperand dst_ptr, IROperand src_ptr,
                               size_t nbytes, size_t line, size_t col) {
    if (nbytes == 0) {
        op_free(&dst_ptr);
        op_free(&src_ptr);
        return;
    }
    int dt = new_temp(l);
    IROperand d_base = op_temp(dt, IR_TY_PTR);
    IRInst md = {0}; md.opcode = IR_MOV; md.dest = op_clone(&d_base); md.src1 = dst_ptr;
    md.line = line; md.column = col;
    emit_inst(l, md);

    int st = new_temp(l);
    IROperand s_base = op_temp(st, IR_TY_PTR);
    IRInst ms = {0}; ms.opcode = IR_MOV; ms.dest = op_clone(&s_base); ms.src1 = src_ptr;
    ms.line = line; ms.column = col;
    emit_inst(l, ms);

    if (nbytes <= 64) {
        size_t off = 0;
        while (off + 8 <= nbytes) {
            int vt = new_temp(l);
            IROperand v = op_temp(vt, IR_TY_U64);
            IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&v);
            ld.src1 = op_clone(&s_base); ld.src2 = op_i64((int64_t)off, IR_TY_I64);
            ld.line = line; ld.column = col;
            emit_inst(l, ld);

            IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&d_base);
            sto.src1 = op_i64((int64_t)off, IR_TY_I64); sto.src2 = v;
            sto.line = line; sto.column = col;
            emit_inst(l, sto);
            off += 8;
        }
        while (off < nbytes) {
            int vt = new_temp(l);
            IROperand v = op_temp(vt, IR_TY_U8);
            IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&v);
            ld.src1 = op_clone(&s_base); ld.src2 = op_i64((int64_t)off, IR_TY_I64);
            ld.line = line; ld.column = col;
            emit_inst(l, ld);

            IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&d_base);
            sto.src1 = op_i64((int64_t)off, IR_TY_I64); sto.src2 = v;
            sto.line = line; sto.column = col;
            emit_inst(l, sto);
            off++;
        }
        op_free(&d_base);
        op_free(&s_base);
        return;
    }

    int idx_slot = alloc_var_slot(l, "__mcpy_i", IR_TY_I64, NULL);
    IRInst zi = {0}; zi.opcode = IR_MOV;
    zi.dest = op_var("__mcpy_i", idx_slot, IR_TY_I64);
    zi.src1 = op_i64(0, IR_TY_I64);
    emit_inst(l, zi);

    size_t cond_bb = new_block(l->fn, "mcpy_cond");
    size_t body_bb = new_block(l->fn, "mcpy_body");
    size_t end_bb = new_block(l->fn, "mcpy_end");

    IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb;
    emit_inst(l, j0);

    l->cur_bb = cond_bb;
    int ct = new_temp(l);
    IROperand cond = op_temp(ct, IR_TY_BOOL);
    IRInst cmp = {0}; cmp.opcode = IR_LT; cmp.dest = op_clone(&cond);
    cmp.src1 = op_var("__mcpy_i", idx_slot, IR_TY_I64);
    cmp.src2 = op_i64((int64_t)nbytes, IR_TY_I64);
    emit_inst(l, cmp);
    IRInst br = {0}; br.opcode = IR_BR; br.src1 = cond; br.target_bb = body_bb; br.false_bb = end_bb;
    emit_inst(l, br);

    l->cur_bb = body_bb;
    int bt = new_temp(l);
    IROperand bval = op_temp(bt, IR_TY_U8);
    IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&bval);
    ld.src1 = op_clone(&s_base); ld.src2 = op_var("__mcpy_i", idx_slot, IR_TY_I64);
    ld.line = line; ld.column = col;
    emit_inst(l, ld);

    IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&d_base);
    sto.src1 = op_var("__mcpy_i", idx_slot, IR_TY_I64); sto.src2 = bval;
    sto.line = line; sto.column = col;
    emit_inst(l, sto);

    IRInst inc = {0}; inc.opcode = IR_ADD;
    inc.dest = op_var("__mcpy_i", idx_slot, IR_TY_I64);
    inc.src1 = op_var("__mcpy_i", idx_slot, IR_TY_I64);
    inc.src2 = op_i64(1, IR_TY_I64);
    emit_inst(l, inc);
    IRInst jl = {0}; jl.opcode = IR_JMP; jl.target_bb = cond_bb;
    emit_inst(l, jl);

    l->cur_bb = end_bb;
    op_free(&d_base);
    op_free(&s_base);
}

static void emit_zero_mem(Lowerer *l, IROperand ptr, size_t nbytes, size_t line, size_t col) {
    if (nbytes == 0) { op_free(&ptr); return; }
    int bt = new_temp(l);
    IROperand base = op_temp(bt, IR_TY_PTR);
    IRInst mv = {0}; mv.opcode = IR_MOV; mv.dest = op_clone(&base); mv.src1 = ptr;
    emit_inst(l, mv);

    if (nbytes <= 64) {
        size_t off = 0;
        while (off + 8 <= nbytes) {
            IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&base);
            sto.src1 = op_i64((int64_t)off, IR_TY_I64); sto.src2 = op_i64(0, IR_TY_U64);
            sto.line = line; sto.column = col;
            emit_inst(l, sto);
            off += 8;
        }
        while (off < nbytes) {
            IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&base);
            sto.src1 = op_i64((int64_t)off, IR_TY_I64); sto.src2 = op_i64(0, IR_TY_U8);
            sto.line = line; sto.column = col;
            emit_inst(l, sto);
            off++;
        }
        op_free(&base);
        return;
    }

    int idx_slot = alloc_var_slot(l, "__zmem_i", IR_TY_I64, NULL);
    IRInst zi = {0}; zi.opcode = IR_MOV;
    zi.dest = op_var("__zmem_i", idx_slot, IR_TY_I64); zi.src1 = op_i64(0, IR_TY_I64);
    emit_inst(l, zi);

    size_t cond_bb = new_block(l->fn, "zmem_cond");
    size_t body_bb = new_block(l->fn, "zmem_body");
    size_t end_bb = new_block(l->fn, "zmem_end");
    IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb; emit_inst(l, j0);

    l->cur_bb = cond_bb;
    int ct = new_temp(l);
    IROperand cond = op_temp(ct, IR_TY_BOOL);
    IRInst cmp = {0}; cmp.opcode = IR_LT; cmp.dest = op_clone(&cond);
    cmp.src1 = op_var("__zmem_i", idx_slot, IR_TY_I64); cmp.src2 = op_i64((int64_t)nbytes, IR_TY_I64);
    emit_inst(l, cmp);
    IRInst br = {0}; br.opcode = IR_BR; br.src1 = cond; br.target_bb = body_bb; br.false_bb = end_bb;
    emit_inst(l, br);

    l->cur_bb = body_bb;
    IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&base);
    sto.src1 = op_var("__zmem_i", idx_slot, IR_TY_I64); sto.src2 = op_i64(0, IR_TY_U8);
    sto.line = line; sto.column = col;
    emit_inst(l, sto);

    IRInst inc = {0}; inc.opcode = IR_ADD;
    inc.dest = op_var("__zmem_i", idx_slot, IR_TY_I64);
    inc.src1 = op_var("__zmem_i", idx_slot, IR_TY_I64); inc.src2 = op_i64(1, IR_TY_I64);
    emit_inst(l, inc);
    IRInst jl = {0}; jl.opcode = IR_JMP; jl.target_bb = cond_bb; emit_inst(l, jl);

    l->cur_bb = end_bb;
    op_free(&base);
}

static bool eval_static_int(const SemanticContext *ctx, const ASTNode *e, int64_t *out) {
    if (!e) return false;
    switch (e->kind) {
        case AST_INTEGER:
            *out = e->as.int_lit.value;
            return true;
        case AST_BOOL:
            *out = e->as.bool_lit.value ? 1 : 0;
            return true;
        case AST_NULL:
            *out = 0;
            return true;
        case AST_CHAR: {
            const unsigned char *s = (const unsigned char *)e->as.char_lit.value;
            *out = (s && s[0]) ? (int64_t)s[0] : 0;
            return true;
        }
        case AST_CAST: {
            int64_t v = 0;
            if (!eval_static_int(ctx, e->as.cast_expr.expr, &v)) return false;
            *out = normalize_imm_i64(v, dt_to_ir(e->as.cast_expr.target_type));
            return true;
        }
        case AST_UNARY_OP: {
            if (e->as.unary.op == TOKEN_AMPERSAND || e->as.unary.op == TOKEN_STAR) return false;
            int64_t v = 0;
            if (!eval_static_int(ctx, e->as.unary.operand, &v)) return false;
            if (e->as.unary.op == TOKEN_MINUS) *out = -v;
            else if (e->as.unary.op == TOKEN_TILDE) *out = ~v;
            else if (e->as.unary.op == TOKEN_BANG) *out = (v == 0) ? 1 : 0;
            else return false;
            return true;
        }
        case AST_BINARY_OP: {
            int64_t l = 0, r = 0;
            if (!eval_static_int(ctx, e->as.binary.left, &l)) return false;
            if (!eval_static_int(ctx, e->as.binary.right, &r)) return false;
            switch (e->as.binary.op) {
                case TOKEN_PLUS: *out = (int64_t)((uint64_t)l + (uint64_t)r); return true;
                case TOKEN_MINUS: *out = (int64_t)((uint64_t)l - (uint64_t)r); return true;
                case TOKEN_STAR: *out = (int64_t)((uint64_t)l * (uint64_t)r); return true;
                case TOKEN_SLASH: if (r == 0) return false; *out = l / r; return true;
                case TOKEN_PERCENT: if (r == 0) return false; *out = l % r; return true;
                case TOKEN_AMPERSAND: *out = l & r; return true;
                case TOKEN_PIPE: *out = l | r; return true;
                case TOKEN_CARET: *out = l ^ r; return true;
                case TOKEN_LESS_LESS: *out = (int64_t)((uint64_t)l << ((uint64_t)r & 63u)); return true;
                case TOKEN_GREATER_GREATER: *out = (int64_t)((uint64_t)l >> ((uint64_t)r & 63u)); return true;
                case TOKEN_EQUAL_EQUAL: *out = (l == r) ? 1 : 0; return true;
                case TOKEN_BANG_EQUAL: *out = (l != r) ? 1 : 0; return true;
                case TOKEN_LESS: *out = (l < r) ? 1 : 0; return true;
                case TOKEN_LESS_EQUAL: *out = (l <= r) ? 1 : 0; return true;
                case TOKEN_GREATER: *out = (l > r) ? 1 : 0; return true;
                case TOKEN_GREATER_EQUAL: *out = (l >= r) ? 1 : 0; return true;
                default: return false;
            }
        }
        case AST_MEMBER_EXPR:
            if (e->is_enum_variant && e->resolved_variant_idx >= 0) {
                *out = e->resolved_variant_idx;
                return true;
            }
            return false;
        default:
            return false;
    }
}

static void add_global_reloc(IRGlobal *g, size_t off, const char *sym, int64_t addend) {
    g->relocs = (IRGlobalReloc *)ak_realloc(g->relocs, (g->reloc_count + 1) * sizeof(IRGlobalReloc));
    g->relocs[g->reloc_count].byte_offset = off;
    g->relocs[g->reloc_count].sym_name = ak_strdup(sym);
    g->relocs[g->reloc_count].addend = addend;
    g->reloc_count++;
}

static bool serialize_static_expr(IRModule *mod, const SemanticContext *ctx,
                                  const ASTNode *expr, const TypeDesc *td,
                                  uint8_t *buf, size_t off, size_t buf_sz, IRGlobal *g) {
    if (!expr) return true;
    const TypeDesc *eff_td = td ? td : expr->inferred_type_desc;

    if (expr->kind == AST_ARRAY_REPEAT) {
        size_t cnt = expr->as.array_repeat.resolved_count;
        const TypeDesc *etd = (eff_td && eff_td->inner) ? eff_td->inner : expr->as.array_repeat.value->inferred_type_desc;
        size_t esz = 8, eal = 8;
        if (etd) semantic_type_layout(ctx, etd, &esz, &eal);
        size_t stride = ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1);
        for (size_t i = 0; i < cnt; i++) {
            if (off + i * stride + esz > buf_sz) return false;
            if (!serialize_static_expr(mod, ctx, expr->as.array_repeat.value, etd, buf, off + i * stride, buf_sz, g)) {
                return false;
            }
        }
        return true;
    }

    if (expr->kind == AST_ARRAY_LIT) {
        const TypeDesc *etd = (eff_td && eff_td->inner) ? eff_td->inner : NULL;
        size_t esz = 8, eal = 8;
        if (etd) semantic_type_layout(ctx, etd, &esz, &eal);
        else if (expr->as.array_lit.element_count > 0 && expr->as.array_lit.elements[0]->inferred_type_desc) {
            semantic_type_layout(ctx, expr->as.array_lit.elements[0]->inferred_type_desc, &esz, &eal);
        }
        size_t stride = ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1);
        for (size_t i = 0; i < expr->as.array_lit.element_count; i++) {
            const ASTNode *el = expr->as.array_lit.elements[i];
            if (off + i * stride + esz > buf_sz) return false;
            if (!serialize_static_expr(mod, ctx, el, etd ? etd : el->inferred_type_desc, buf, off + i * stride, buf_sz, g)) {
                return false;
            }
        }
        return true;
    }

    if (expr->kind == AST_STRUCT_LIT) {
        const ASTNode *st = semantic_find_struct(ctx, expr->as.struct_lit.struct_name);
        if (!st || !semantic_struct_is_c_layout(st)) return false;
        for (size_t i = 0; i < expr->as.struct_lit.field_count; i++) {
            size_t foff = 0;
            const ASTStructField *sf = NULL;
            if (!semantic_struct_field_layout(ctx, st, expr->as.struct_lit.fields[i].name, &foff, &sf)) {
                return false;
            }
            if (!serialize_static_expr(mod, ctx, expr->as.struct_lit.fields[i].value,
                                       sf ? sf->type_desc : NULL, buf, off + foff, buf_sz, g)) {
                return false;
            }
        }
        return true;
    }

    if (expr->kind == AST_STRING) {
        size_t sid = intern_string(mod, expr->as.str_lit.value);
        char sbuf[48];
        snprintf(sbuf, sizeof(sbuf), "__ak_str_%zu", sid);
        if (off + 8 > buf_sz) return false;
        add_global_reloc(g, off, sbuf, 0);
        return true;
    }

    if (expr->kind == AST_UNARY_OP && expr->as.unary.op == TOKEN_AMPERSAND && expr->as.unary.operand) {
        const ASTNode *opnd = expr->as.unary.operand;
        if (opnd->kind == AST_IDENTIFIER) {
            if (semantic_find_func(ctx, opnd->as.ident.name)) {
                char *fn_sym = ir_fn_asm_name(ctx, opnd->as.ident.name);
                add_global_reloc(g, off, fn_sym, 0);
                free(fn_sym);
                return off + 8 <= buf_sz;
            }
            int gid = lookup_global(mod, opnd->as.ident.name);
            if (gid >= 0 && mod->globals[gid].asm_name) {
                add_global_reloc(g, off, mod->globals[gid].asm_name, 0);
                return off + 8 <= buf_sz;
            }
        }
    }

    if (expr->kind == AST_IDENTIFIER) {
        if (semantic_find_func(ctx, expr->as.ident.name)) {
            char *fn_sym = ir_fn_asm_name(ctx, expr->as.ident.name);
            add_global_reloc(g, off, fn_sym, 0);
            free(fn_sym);
            return off + 8 <= buf_sz;
        }
        int gid = lookup_global(mod, expr->as.ident.name);
        if (gid >= 0 && mod->globals[gid].is_static_data && mod->globals[gid].asm_name) {
            add_global_reloc(g, off, mod->globals[gid].asm_name, 0);
            return off + 8 <= buf_sz;
        }
    }

    if (expr->kind == AST_CAST && expr->as.cast_expr.target_type == TYPE_PTR) {
        const ASTNode *inner = expr->as.cast_expr.expr;
        if (inner && inner->kind == AST_UNARY_OP && inner->as.unary.op == TOKEN_AMPERSAND) {
            return serialize_static_expr(mod, ctx, inner, eff_td, buf, off, buf_sz, g);
        }
        if (inner && inner->kind == AST_IDENTIFIER && semantic_find_func(ctx, inner->as.ident.name)) {
            return serialize_static_expr(mod, ctx, inner, eff_td, buf, off, buf_sz, g);
        }
    }

    if (expr->kind == AST_FLOAT) {
        size_t fsz = (eff_td && eff_td->kind == TYPE_F32) ? 4 : 8;
        if (off + fsz > buf_sz) return false;
        if (fsz == 4) {
            float fv = (float)expr->as.float_lit.value;
            memcpy(buf + off, &fv, 4);
        } else {
            double dv = expr->as.float_lit.value;
            memcpy(buf + off, &dv, 8);
        }
        return true;
    }

    int64_t val = 0;
    if (!eval_static_int(ctx, expr, &val)) return false;
    size_t vsz = 8;
    if (eff_td) {
        size_t al = 1;
        semantic_type_layout(ctx, eff_td, &vsz, &al);
    }
    if (vsz != 1 && vsz != 2 && vsz != 4 && vsz != 8) vsz = 8;
    if (off + vsz > buf_sz) return false;
    uint64_t uv = (uint64_t)val;
    for (size_t b = 0; b < vsz; b++) {
        buf[off + b] = (uint8_t)((uv >> (b * 8)) & 0xffu);
    }
    return true;
}

static void register_drop_var(Lowerer *l, const char *name, int slot_id, const TypeDesc *td) {
    if (!l || l->is_drop_fn || !td) return;
    const ASTNode *drop_fn = semantic_find_drop_fn(l->ctx, td);
    if (!drop_fn) return;

    char flag_name[128];
    snprintf(flag_name, sizeof(flag_name), "__drop_flag_%s_%d", name, slot_id);
    int flag_slot = alloc_var_slot(l, flag_name, IR_TY_I64, NULL);
    IRInst init_f = {0};
    init_f.opcode = IR_MOV;
    init_f.dest = op_var(flag_name, flag_slot, IR_TY_I64);
    init_f.src1 = op_i64(1, IR_TY_I64);
    emit_inst(l, init_f);

    if (l->drop_count == l->drop_cap) {
        l->drop_cap = l->drop_cap == 0 ? 8 : l->drop_cap * 2;
        l->drop_vars = (DropVar *)ak_realloc(l->drop_vars, l->drop_cap * sizeof(DropVar));
    }
    DropVar *dv = &l->drop_vars[l->drop_count++];
    dv->slot_id = slot_id;
    dv->flag_slot = flag_slot;
    dv->name = ak_strdup(name);
    dv->drop_fn = drop_fn;
    dv->scope_depth = l->scope_depth;
    dv->is_ref_self = (drop_fn->as.func.param_count > 0 && drop_fn->as.func.params[0].type == TYPE_REF);
}

static void emit_drop_one(Lowerer *l, const DropVar *dv, bool clear_flag) {
    if (!l || !dv || l->fn->blocks[l->cur_bb].terminated) return;
    int ft = new_temp(l);
    IROperand flag = op_temp(ft, IR_TY_BOOL);
    IRInst cmp = {0};
    cmp.opcode = IR_NEQ;
    cmp.dest = op_clone(&flag);
    cmp.src1 = op_var("__drop_flag", dv->flag_slot, IR_TY_I64);
    cmp.src2 = op_i64(0, IR_TY_I64);
    emit_inst(l, cmp);

    size_t do_bb = new_block(l->fn, "drop_do");
    size_t skip_bb = new_block(l->fn, "drop_skip");
    IRInst br = {0};
    br.opcode = IR_BR;
    br.src1 = flag;
    br.target_bb = do_bb;
    br.false_bb = skip_bb;
    emit_inst(l, br);

    l->cur_bb = do_bb;
    if (clear_flag) {
        IRInst clr = {0};
        clr.opcode = IR_MOV;
        clr.dest = op_var("__drop_flag", dv->flag_slot, IR_TY_I64);
        clr.src1 = op_i64(0, IR_TY_I64);
        emit_inst(l, clr);
    }

    IROperand arg0;
    if (dv->is_ref_self) {
        int at = new_temp(l);
        arg0 = op_temp(at, IR_TY_PTR);
        IRInst ao = {0};
        ao.opcode = IR_ADDR_OF;
        ao.dest = op_clone(&arg0);
        ao.src1 = op_var(dv->name, dv->slot_id, IR_TY_STRUCT);
        emit_inst(l, ao);
    } else {
        arg0 = op_var(dv->name, dv->slot_id, IR_TY_STRUCT);
    }
    IRInst a = {0}; a.opcode = IR_ARG; a.src1 = arg0;
    emit_inst(l, a);

    const char *dname = dv->drop_fn->as.func.mangled_override
                            ? dv->drop_fn->as.func.mangled_override
                            : dv->drop_fn->as.func.name;
    int dt = new_temp(l);
    IRInst call = {0};
    call.opcode = IR_CALL;
    call.dest = op_temp(dt, IR_TY_I64);
    call.call_target = ir_mangle_func_name(dname);
    call.call_argc = 1;
    emit_inst(l, call);

    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = skip_bb;
    emit_inst(l, j);
    l->cur_bb = skip_bb;
}

static void emit_drops_down_to(Lowerer *l, size_t min_depth, bool pop) {
    if (!l || l->drop_count == 0) return;
    if (!l->fn->blocks[l->cur_bb].terminated) {
        for (size_t i = l->drop_count; i > 0; i--) {
            if (l->drop_vars[i - 1].scope_depth < min_depth) break;
            emit_drop_one(l, &l->drop_vars[i - 1], true);
        }
    }
    if (pop) {
        while (l->drop_count > 0 && l->drop_vars[l->drop_count - 1].scope_depth >= min_depth) {
            free(l->drop_vars[l->drop_count - 1].name);
            l->drop_count--;
        }
    }
}

static DropVar *find_drop_var_by_slot(Lowerer *l, int slot_id) {
    for (size_t i = l->drop_count; i > 0; i--) {
        if (l->drop_vars[i - 1].slot_id == slot_id) return &l->drop_vars[i - 1];
    }
    return NULL;
}

static IROperand emit_closure_struct(Lowerer *l, const char *lifted_name,
                                     const IROperand *caps, size_t cap_count,
                                     size_t line, size_t col) {
    int fnt = new_temp(l);
    IROperand fn_ptr = op_temp(fnt, IR_TY_I64);
    IRInst fa = {0};
    fa.opcode = IR_FN_ADDR;
    fa.dest = op_clone(&fn_ptr);
    fa.call_target = ir_mangle_func_name(lifted_name);
    fa.line = line;
    fa.column = col;
    emit_inst(l, fa);

    IROperand env_op;
    if (cap_count > 0) {
        int et = new_temp(l);
        env_op = op_temp(et, IR_TY_STRUCT);
        IRInst mk_env = {0};
        mk_env.opcode = IR_STRUCT_NEW;
        mk_env.dest = op_clone(&env_op);
        mk_env.src1 = op_i64((int64_t)cap_count, IR_TY_I64);
        mk_env.line = line;
        mk_env.column = col;
        emit_inst(l, mk_env);

        for (size_t i = 0; i < cap_count; i++) {
            IRInst st = {0};
            st.opcode = IR_STRUCT_SET;
            st.dest = op_clone(&env_op);
            st.src1 = op_i64((int64_t)i, IR_TY_I64);
            st.src2 = op_clone(&caps[i]);
            st.line = line;
            st.column = col;
            emit_inst(l, st);
        }
    } else {
        env_op = op_i64(0, IR_TY_I64);
    }

    int ct = new_temp(l);
    IROperand cl_obj = op_temp(ct, IR_TY_STRUCT);
    IRInst mk_cl = {0};
    mk_cl.opcode = IR_STRUCT_NEW;
    mk_cl.dest = op_clone(&cl_obj);
    mk_cl.src1 = op_i64(2, IR_TY_I64);
    mk_cl.line = line;
    mk_cl.column = col;
    emit_inst(l, mk_cl);

    IRInst s0 = {0};
    s0.opcode = IR_STRUCT_SET;
    s0.dest = op_clone(&cl_obj);
    s0.src1 = op_i64(0, IR_TY_I64);
    s0.src2 = fn_ptr;
    emit_inst(l, s0);

    IRInst s1 = {0};
    s1.opcode = IR_STRUCT_SET;
    s1.dest = op_clone(&cl_obj);
    s1.src1 = op_i64(1, IR_TY_I64);
    s1.src2 = env_op;
    emit_inst(l, s1);

    return cl_obj;
}

static bool is_stmt_only_ir(ASTNodeKind k) {
    return k == AST_VAR_DECL || k == AST_ASSIGN || k == AST_RETURN || k == AST_DEFER ||
           k == AST_IF || k == AST_WHILE || k == AST_FOR || k == AST_FOR_IN ||
           k == AST_SWITCH || k == AST_STATIC_ASSERT || k == AST_BREAK || k == AST_CONTINUE;
}

static void lower_pattern_test(Lowerer *l, IROperand val, const ASTPattern *pat,
                               const TypeDesc *td, size_t fail_bb) {
    if (!pat) return;
    switch (pat->kind) {
        case PAT_WILDCARD:
            break;

        case PAT_BIND: {
            char *sname = (td && (td->kind == TYPE_STRUCT || td->kind == TYPE_ENUM))
                              ? typedesc_mangle(td) : NULL;
            IRType ty = td ? dt_to_ir(td->kind) : val.type;
            int slot = alloc_var_slot(l, pat->name, ty, sname);
            free(sname);
            IRInst m = {0};
            m.opcode = IR_MOV;
            m.dest = op_var(pat->name, slot, ty);
            m.src1 = op_clone(&val);
            emit_inst(l, m);
            break;
        }

        case PAT_LITERAL: {
            IROperand lit = lower_expr(l, pat->lit_expr);
            int ct = new_temp(l);
            IROperand eq = op_temp(ct, IR_TY_BOOL);
            IRInst cmp = {0};
            cmp.opcode = ir_type_is_float(val.type) ? IR_FEQ : IR_EQ;
            cmp.dest = op_clone(&eq);
            cmp.src1 = op_clone(&val);
            cmp.src2 = lit;
            emit_inst(l, cmp);

            size_t ok_bb = new_block(l->fn, "pat_ok");
            IRInst br = {0};
            br.opcode = IR_BR;
            br.src1 = eq;
            br.target_bb = ok_bb;
            br.false_bb = fail_bb;
            emit_inst(l, br);
            l->cur_bb = ok_bb;
            break;
        }

        case PAT_RANGE: {
            IROperand lo = lower_expr(l, pat->lit_expr);
            IROperand hi = lower_expr(l, pat->range_end);
            bool uns = ir_type_is_unsigned(val.type);

            int t1 = new_temp(l);
            IROperand c1 = op_temp(t1, IR_TY_BOOL);
            IRInst ge = {0};
            ge.opcode = uns ? IR_UGTE : IR_GTE;
            ge.dest = op_clone(&c1);
            ge.src1 = op_clone(&val);
            ge.src2 = lo;
            emit_inst(l, ge);

            size_t step2_bb = new_block(l->fn, "pat_rng2");
            IRInst br1 = {0};
            br1.opcode = IR_BR;
            br1.src1 = c1;
            br1.target_bb = step2_bb;
            br1.false_bb = fail_bb;
            emit_inst(l, br1);
            l->cur_bb = step2_bb;

            int t2 = new_temp(l);
            IROperand c2 = op_temp(t2, IR_TY_BOOL);
            IRInst le = {0};
            if (pat->inclusive) le.opcode = uns ? IR_ULTE : IR_LTE;
            else le.opcode = uns ? IR_ULT : IR_LT;
            le.dest = op_clone(&c2);
            le.src1 = op_clone(&val);
            le.src2 = hi;
            emit_inst(l, le);

            size_t ok_bb = new_block(l->fn, "pat_rng_ok");
            IRInst br2 = {0};
            br2.opcode = IR_BR;
            br2.src1 = c2;
            br2.target_bb = ok_bb;
            br2.false_bb = fail_bb;
            emit_inst(l, br2);
            l->cur_bb = ok_bb;
            break;
        }

        case PAT_TUPLE: {
            for (size_t i = 0; i < pat->subpattern_count; i++) {
                const TypeDesc *sub_td = (td && td->kind == TYPE_TUPLE && i < td->param_count)
                                             ? td->params[i] : NULL;
                IRType sub_ty = sub_td ? dt_to_ir(sub_td->kind) : IR_TY_I64;
                int st = new_temp(l);
                IROperand elem = op_temp(st, sub_ty);
                IRInst get = {0};
                get.opcode = IR_STRUCT_GET;
                get.dest = op_clone(&elem);
                get.src1 = op_clone(&val);
                get.src2 = op_i64((int64_t)i, IR_TY_I64);
                emit_inst(l, get);

                lower_pattern_test(l, elem, pat->subpatterns[i], sub_td, fail_bb);
                op_free(&elem);
            }
            break;
        }

        case PAT_VARIANT: {
            int vidx = pat->resolved_variant_idx >= 0 ? pat->resolved_variant_idx : 0;
            if (!pat->is_payload_variant) {
                int ct = new_temp(l);
                IROperand eq = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0};
                cmp.opcode = IR_EQ;
                cmp.dest = op_clone(&eq);
                cmp.src1 = op_clone(&val);
                cmp.src2 = op_i64(vidx, IR_TY_I64);
                emit_inst(l, cmp);

                size_t ok_bb = new_block(l->fn, "pat_enum_ok");
                IRInst br = {0};
                br.opcode = IR_BR;
                br.src1 = eq;
                br.target_bb = ok_bb;
                br.false_bb = fail_bb;
                emit_inst(l, br);
                l->cur_bb = ok_bb;
            } else {
                int tt = new_temp(l);
                IROperand tag = op_temp(tt, IR_TY_I64);
                IRInst get_tag = {0};
                get_tag.opcode = IR_STRUCT_GET;
                get_tag.dest = op_clone(&tag);
                get_tag.src1 = op_clone(&val);
                get_tag.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, get_tag);

                int ct = new_temp(l);
                IROperand eq = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0};
                cmp.opcode = IR_EQ;
                cmp.dest = op_clone(&eq);
                cmp.src1 = tag;
                cmp.src2 = op_i64(vidx, IR_TY_I64);
                emit_inst(l, cmp);

                size_t pay_bb = new_block(l->fn, "pat_pay");
                IRInst br = {0};
                br.opcode = IR_BR;
                br.src1 = eq;
                br.target_bb = pay_bb;
                br.false_bb = fail_bb;
                emit_inst(l, br);
                l->cur_bb = pay_bb;

                const ASTNode *en = NULL;
                if (td && td->kind == TYPE_ENUM) {
                    char *ename = typedesc_mangle(td);
                    en = semantic_find_enum(l->ctx, ename);
                    free(ename);
                }
                if (!en && pat->enum_name) {
                    en = semantic_find_enum(l->ctx, pat->enum_name);
                }

                for (size_t i = 0; i < pat->subpattern_count; i++) {
                    const TypeDesc *ptd = (en && en->as.enum_decl.variant_payloads &&
                                           (size_t)vidx < en->as.enum_decl.variant_count &&
                                           i < en->as.enum_decl.variant_payloads[vidx].count)
                                              ? en->as.enum_decl.variant_payloads[vidx].types[i]
                                              : NULL;
                    IRType pty = ptd ? dt_to_ir(ptd->kind) : IR_TY_I64;
                    int pt = new_temp(l);
                    IROperand pval = op_temp(pt, pty);
                    IRInst gp = {0};
                    gp.opcode = IR_STRUCT_GET;
                    gp.dest = op_clone(&pval);
                    gp.src1 = op_clone(&val);
                    gp.src2 = op_i64((int64_t)(i + 1), IR_TY_I64);
                    emit_inst(l, gp);

                    lower_pattern_test(l, pval, pat->subpatterns[i], ptd, fail_bb);
                    op_free(&pval);
                }
            }
            break;
        }
    }
}

static IROperand lower_expr(Lowerer *l, const ASTNode *n) {
    if (!n) return op_i64(0, IR_TY_I64);
    switch (n->kind) {
        case AST_INTEGER: {
            IRType ty = dt_to_ir(n->inferred_type);
            if (ty == IR_TY_VOID) ty = IR_TY_I64;
            return op_i64(normalize_imm_i64(n->as.int_lit.value, ty), ty);
        }
        case AST_FLOAT: {
            IRType ty = (n->inferred_type == TYPE_F32) ? IR_TY_F32 : IR_TY_F64;
            return op_f64(n->as.float_lit.value, ty);
        }
        case AST_BOOL:    return op_i64(n->as.bool_lit.value ? 1 : 0, IR_TY_BOOL);
        case AST_NULL:    return op_i64(0, IR_TY_PTR);
        case AST_STRING:  return op_str(intern_string(l->mod, n->as.str_lit.value));
        case AST_CHAR:    return op_str(intern_string(l->mod, n->as.char_lit.value));

        case AST_IDENTIFIER: {
            LowerVar *v = lookup_var(l, n->as.ident.name);
            if (!v && n->is_enum_variant && n->resolved_variant_idx >= 0) {
                int tmp = new_temp(l);
                IROperand res = op_temp(tmp, IR_TY_STRUCT);
                IRInst mk = {0};
                mk.opcode = IR_STRUCT_NEW;
                mk.dest = op_clone(&res);
                mk.src1 = op_i64(2, IR_TY_I64);
                mk.line = n->line; mk.column = n->column;
                emit_inst(l, mk);

                IRInst set = {0};
                set.opcode = IR_STRUCT_SET;
                set.dest = op_clone(&res);
                set.src1 = op_i64(0, IR_TY_I64);
                set.src2 = op_i64(n->resolved_variant_idx, IR_TY_I64);
                emit_inst(l, set);
                return res;
            }
            if (!v && n->inferred_type == TYPE_FN && n->inferred_struct_name) {
                return emit_closure_struct(l, n->inferred_struct_name, NULL, 0, n->line, n->column);
            }
            if (!v && semantic_find_func(l->ctx, n->as.ident.name) != NULL) {
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, IR_TY_I64);
                IRInst fa = {0};
                fa.opcode = IR_FN_ADDR;
                fa.dest = op_clone(&dst);
                fa.call_target = ir_fn_asm_name(l->ctx, n->as.ident.name);
                fa.line = n->line;
                fa.column = n->column;
                emit_inst(l, fa);
                return dst;
            }
            if (!v) {
                int gid = lookup_global(l->mod, n->as.ident.name);
                if (gid >= 0) {
                    const IRGlobal *g = &l->mod->globals[gid];
                    if (g->is_static_data &&
                        (g->type == IR_TY_ARRAY ||
                         find_c_struct_for_td(l, n->inferred_type_desc) != NULL)) {
                        IRType rty = (g->type == IR_TY_ARRAY) ? IR_TY_PTR : IR_TY_STRUCT;
                        int tmp = new_temp(l);
                        IROperand dst = op_temp(tmp, rty);
                        IRInst ga = {0};
                        ga.opcode = IR_GLOBAL_ADDR;
                        ga.dest = op_clone(&dst);
                        ga.src1 = op_i64(gid, IR_TY_I64);
                        ga.line = n->line;
                        ga.column = n->column;
                        emit_inst(l, ga);
                        return dst;
                    }
                    IRType gty = g->type;
                    if (gty == IR_TY_VOID) gty = dt_to_ir(n->inferred_type);
                    if (gty == IR_TY_VOID) gty = IR_TY_I64;
                    int tmp = new_temp(l);
                    IROperand dst = op_temp(tmp, gty);
                    IRInst gg = {0};
                    gg.opcode = IR_GLOBAL_GET;
                    gg.dest = op_clone(&dst);
                    gg.src1 = op_i64(gid, IR_TY_I64);
                    gg.line = n->line;
                    gg.column = n->column;
                    emit_inst(l, gg);
                    return dst;
                }
            }
            int slot = v ? v->slot_id : alloc_var_slot(l, n->as.ident.name, dt_to_ir(n->inferred_type), n->inferred_struct_name);
            IRType ty = v ? v->type : dt_to_ir(n->inferred_type);
            if (n->is_move_out) {
                DropVar *dv = find_drop_var_by_slot(l, slot);
                if (dv) {
                    IRInst clr = {0};
                    clr.opcode = IR_MOV;
                    clr.dest = op_var("__drop_flag", dv->flag_slot, IR_TY_I64);
                    clr.src1 = op_i64(0, IR_TY_I64);
                    emit_inst(l, clr);
                }
            }
            return op_var(n->as.ident.name, slot, ty);
        }

        case AST_CLOSURE: {
            size_t cc = n->as.closure.capture_count;
            IROperand *caps = cc > 0 ? (IROperand *)ak_malloc(cc * sizeof(IROperand)) : NULL;
            for (size_t i = 0; i < cc; i++) {
                LowerVar *v = lookup_var(l, n->as.closure.captures[i]);
                IRType cty = v ? v->type : dt_to_ir(n->as.closure.capture_types[i]);
                int slot = v ? v->slot_id : alloc_var_slot(l, n->as.closure.captures[i], cty,
                                                           n->as.closure.capture_struct_names
                                                               ? n->as.closure.capture_struct_names[i] : NULL);
                caps[i] = op_var(n->as.closure.captures[i], slot, cty);
            }
            IROperand res = emit_closure_struct(l, n->as.closure.lifted_fn_name,
                                                caps, cc, n->line, n->column);
            for (size_t i = 0; i < cc; i++) op_free(&caps[i]);
            free(caps);
            return res;
        }

        case AST_ARRAY_LIT: {
            size_t cnt = n->as.array_lit.element_count;
            if (raw_stack_mode(l)) {
                const TypeDesc *atd = n->inferred_type_desc;
                const TypeDesc *etd = (atd && atd->inner) ? atd->inner
                                      : (cnt > 0 ? n->as.array_lit.elements[0]->inferred_type_desc : NULL);
                size_t esz = 8, eal = 8;
                if (etd) semantic_type_layout(l->ctx, etd, &esz, &eal);
                size_t stride = ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1);
                size_t total_sz = cnt > 0 ? cnt * stride : 1;
                size_t al = eal > 0 ? eal : 8;
                int tmp = new_temp(l);
                IROperand arr = op_temp(tmp, IR_TY_PTR);
                IRInst sa = {0}; sa.opcode = IR_STACK_ALLOC;
                sa.dest = op_clone(&arr);
                sa.src1 = op_i64((int64_t)total_sz, IR_TY_I64);
                sa.src2 = op_i64((int64_t)al, IR_TY_I64);
                sa.line = n->line; sa.column = n->column;
                emit_inst(l, sa);

                bool elem_agg = td_is_inline_aggregate(l, etd);
                IRType ety = etd ? dt_to_ir(etd->kind) : IR_TY_I64;
                if (ety == IR_TY_VOID) ety = IR_TY_I64;
                for (size_t i = 0; i < cnt; i++) {
                    IROperand ev = lower_expr(l, n->as.array_lit.elements[i]);
                    if (elem_agg) {
                        int pt = new_temp(l);
                        IROperand dstp = op_temp(pt, IR_TY_PTR);
                        IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dstp);
                        add.src1 = op_clone(&arr); add.src2 = op_i64((int64_t)(i * stride), IR_TY_I64);
                        emit_inst(l, add);
                        emit_inline_memcpy(l, dstp, ev, esz, n->line, n->column);
                    } else {
                        ev.type = ety;
                        IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&arr);
                        sto.src1 = op_i64((int64_t)(i * stride), IR_TY_I64); sto.src2 = ev;
                        sto.line = n->line; sto.column = n->column;
                        emit_inst(l, sto);
                    }
                }
                return arr;
            }
            IROperand *els = cnt > 0 ? (IROperand *)ak_malloc(cnt * sizeof(IROperand)) : NULL;
            for (size_t i = 0; i < cnt; i++) {
                els[i] = lower_expr(l, n->as.array_lit.elements[i]);
            }
            int64_t elem_kind = cnt > 0 ? ir_elem_kind(els[0].type) : 0;
            int tmp = new_temp(l);
            IROperand arr = op_temp(tmp, IR_TY_ARRAY);
            IRInst mk = {0};
            mk.opcode = IR_ARRAY_NEW;
            mk.dest = op_clone(&arr);
            mk.src1 = op_i64((int64_t)(cnt > 0 ? cnt : 4), IR_TY_I64);
            mk.src2 = op_i64(elem_kind, IR_TY_I64);
            mk.line = n->line;
            mk.column = n->column;
            emit_inst(l, mk);

            for (size_t i = 0; i < cnt; i++) {
                IRInst p = {0};
                p.opcode = IR_ARRAY_PUSH;
                p.src1 = op_clone(&arr);
                p.src2 = els[i];
                p.line = n->line;
                p.column = n->column;
                emit_inst(l, p);
            }
            free(els);
            return arr;
        }

        case AST_ARRAY_REPEAT: {
            size_t cnt = n->as.array_repeat.resolved_count;
            if (raw_stack_mode(l)) {
                const TypeDesc *atd = n->inferred_type_desc;
                const TypeDesc *etd = (atd && atd->inner) ? atd->inner : n->as.array_repeat.value->inferred_type_desc;
                size_t esz = 8, eal = 8;
                if (etd) semantic_type_layout(l->ctx, etd, &esz, &eal);
                size_t stride = ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1);
                size_t total_sz = cnt > 0 ? cnt * stride : 1;
                size_t al = eal > 0 ? eal : 8;

                IROperand val = lower_expr(l, n->as.array_repeat.value);
                int val_t = new_temp(l);
                IROperand val_saved = op_temp(val_t, val.type);
                IRInst mval = {0}; mval.opcode = IR_MOV; mval.dest = op_clone(&val_saved); mval.src1 = val;
                emit_inst(l, mval);

                int tmp = new_temp(l);
                IROperand arr = op_temp(tmp, IR_TY_PTR);
                IRInst sa = {0}; sa.opcode = IR_STACK_ALLOC;
                sa.dest = op_clone(&arr);
                sa.src1 = op_i64((int64_t)total_sz, IR_TY_I64);
                sa.src2 = op_i64((int64_t)al, IR_TY_I64);
                sa.line = n->line; sa.column = n->column;
                emit_inst(l, sa);

                bool elem_agg = td_is_inline_aggregate(l, etd);
                IRType ety = etd ? dt_to_ir(etd->kind) : val_saved.type;
                if (ety == IR_TY_VOID) ety = IR_TY_I64;

                if (cnt <= 16) {
                    for (size_t i = 0; i < cnt; i++) {
                        if (elem_agg) {
                            int pt = new_temp(l);
                            IROperand dstp = op_temp(pt, IR_TY_PTR);
                            IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dstp);
                            add.src1 = op_clone(&arr); add.src2 = op_i64((int64_t)(i * stride), IR_TY_I64);
                            emit_inst(l, add);
                            emit_inline_memcpy(l, dstp, op_clone(&val_saved), esz, n->line, n->column);
                        } else {
                            IROperand v = op_clone(&val_saved);
                            v.type = ety;
                            IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&arr);
                            sto.src1 = op_i64((int64_t)(i * stride), IR_TY_I64); sto.src2 = v;
                            sto.line = n->line; sto.column = n->column;
                            emit_inst(l, sto);
                        }
                    }
                } else {
                    int idx_slot = alloc_var_slot(l, "__srep_i", IR_TY_I64, NULL);
                    IRInst zi = {0}; zi.opcode = IR_MOV;
                    zi.dest = op_var("__srep_i", idx_slot, IR_TY_I64); zi.src1 = op_i64(0, IR_TY_I64);
                    emit_inst(l, zi);

                    size_t cond_bb = new_block(l->fn, "srep_cond");
                    size_t body_bb = new_block(l->fn, "srep_body");
                    size_t end_bb = new_block(l->fn, "srep_end");
                    IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb; emit_inst(l, j0);

                    l->cur_bb = cond_bb;
                    int ct = new_temp(l);
                    IROperand cond = op_temp(ct, IR_TY_BOOL);
                    IRInst cmp = {0}; cmp.opcode = IR_LT; cmp.dest = op_clone(&cond);
                    cmp.src1 = op_var("__srep_i", idx_slot, IR_TY_I64);
                    cmp.src2 = op_i64((int64_t)cnt, IR_TY_I64);
                    emit_inst(l, cmp);
                    IRInst br = {0}; br.opcode = IR_BR; br.src1 = cond; br.target_bb = body_bb; br.false_bb = end_bb;
                    emit_inst(l, br);

                    l->cur_bb = body_bb;
                    int ot = new_temp(l);
                    IROperand off_op = op_temp(ot, IR_TY_I64);
                    if (stride == 1) {
                        IRInst mo = {0}; mo.opcode = IR_MOV; mo.dest = op_clone(&off_op);
                        mo.src1 = op_var("__srep_i", idx_slot, IR_TY_I64);
                        emit_inst(l, mo);
                    } else {
                        IRInst mul = {0}; mul.opcode = IR_MUL; mul.dest = op_clone(&off_op);
                        mul.src1 = op_var("__srep_i", idx_slot, IR_TY_I64);
                        mul.src2 = op_i64((int64_t)stride, IR_TY_I64);
                        emit_inst(l, mul);
                    }
                    if (elem_agg) {
                        int pt = new_temp(l);
                        IROperand dstp = op_temp(pt, IR_TY_PTR);
                        IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dstp);
                        add.src1 = op_clone(&arr); add.src2 = off_op;
                        emit_inst(l, add);
                        emit_inline_memcpy(l, dstp, op_clone(&val_saved), esz, n->line, n->column);
                    } else {
                        IROperand v = op_clone(&val_saved);
                        v.type = ety;
                        IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = op_clone(&arr);
                        sto.src1 = off_op; sto.src2 = v;
                        sto.line = n->line; sto.column = n->column;
                        emit_inst(l, sto);
                    }
                    IRInst inc = {0}; inc.opcode = IR_ADD;
                    inc.dest = op_var("__srep_i", idx_slot, IR_TY_I64);
                    inc.src1 = op_var("__srep_i", idx_slot, IR_TY_I64);
                    inc.src2 = op_i64(1, IR_TY_I64);
                    emit_inst(l, inc);
                    IRInst jl = {0}; jl.opcode = IR_JMP; jl.target_bb = cond_bb; emit_inst(l, jl);

                    l->cur_bb = end_bb;
                }
                op_free(&val_saved);
                return arr;
            }
            IROperand val = lower_expr(l, n->as.array_repeat.value);
            int val_t = new_temp(l);
            IROperand val_saved = op_temp(val_t, val.type);
            IRInst mval = {0};
            mval.opcode = IR_MOV;
            mval.dest = op_clone(&val_saved);
            mval.src1 = val;
            emit_inst(l, mval);

            int64_t elem_kind = ir_elem_kind(val_saved.type);
            int tmp = new_temp(l);
            IROperand arr = op_temp(tmp, IR_TY_ARRAY);
            IRInst mk = {0};
            mk.opcode = IR_ARRAY_NEW;
            mk.dest = op_clone(&arr);
            mk.src1 = op_i64((int64_t)(cnt > 4 ? cnt : 4), IR_TY_I64);
            mk.src2 = op_i64(elem_kind, IR_TY_I64);
            mk.line = n->line;
            mk.column = n->column;
            emit_inst(l, mk);

            if (cnt <= 32) {
                for (size_t i = 0; i < cnt; i++) {
                    IRInst p = {0};
                    p.opcode = IR_ARRAY_PUSH;
                    p.src1 = op_clone(&arr);
                    p.src2 = op_clone(&val_saved);
                    emit_inst(l, p);
                }
            } else {
                int idx_slot = alloc_var_slot(l, "__rep_idx", IR_TY_I64, NULL);
                IRInst zi = {0};
                zi.opcode = IR_MOV;
                zi.dest = op_var("__rep_idx", idx_slot, IR_TY_I64);
                zi.src1 = op_i64(0, IR_TY_I64);
                emit_inst(l, zi);

                size_t cond_bb = new_block(l->fn, "rep_cond");
                size_t body_bb = new_block(l->fn, "rep_body");
                size_t end_bb = new_block(l->fn, "rep_end");

                IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb;
                emit_inst(l, j0);

                l->cur_bb = cond_bb;
                int ct = new_temp(l);
                IROperand cond = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0};
                cmp.opcode = IR_LT;
                cmp.dest = op_clone(&cond);
                cmp.src1 = op_var("__rep_idx", idx_slot, IR_TY_I64);
                cmp.src2 = op_i64((int64_t)cnt, IR_TY_I64);
                emit_inst(l, cmp);
                IRInst br = {0}; br.opcode = IR_BR; br.src1 = cond; br.target_bb = body_bb; br.false_bb = end_bb;
                emit_inst(l, br);

                l->cur_bb = body_bb;
                IRInst p = {0};
                p.opcode = IR_ARRAY_PUSH;
                p.src1 = op_clone(&arr);
                p.src2 = op_clone(&val_saved);
                emit_inst(l, p);
                IRInst inc = {0};
                inc.opcode = IR_ADD;
                inc.dest = op_var("__rep_idx", idx_slot, IR_TY_I64);
                inc.src1 = op_var("__rep_idx", idx_slot, IR_TY_I64);
                inc.src2 = op_i64(1, IR_TY_I64);
                emit_inst(l, inc);
                IRInst jloop = {0}; jloop.opcode = IR_JMP; jloop.target_bb = cond_bb;
                emit_inst(l, jloop);

                l->cur_bb = end_bb;
            }
            return arr;
        }

        case AST_TUPLE_LIT: {
            size_t cnt = n->as.tuple_lit.element_count;
            IROperand *els = cnt > 0 ? (IROperand *)ak_malloc(cnt * sizeof(IROperand)) : NULL;
            for (size_t i = 0; i < cnt; i++) {
                els[i] = lower_expr(l, n->as.tuple_lit.elements[i]);
            }
            int tmp = new_temp(l);
            IROperand tup = op_temp(tmp, IR_TY_STRUCT);
            IRInst mk = {0};
            mk.opcode = IR_STRUCT_NEW;
            mk.dest = op_clone(&tup);
            mk.src1 = op_i64((int64_t)(cnt > 0 ? cnt : 1), IR_TY_I64);
            emit_inst(l, mk);

            for (size_t i = 0; i < cnt; i++) {
                IRInst set = {0};
                set.opcode = IR_STRUCT_SET;
                set.dest = op_clone(&tup);
                set.src1 = op_i64((int64_t)i, IR_TY_I64);
                set.src2 = els[i];
                emit_inst(l, set);
            }
            free(els);
            return tup;
        }

        case AST_INDEX_EXPR: {
            IROperand obj = lower_expr(l, n->as.index_expr.object);
            IROperand idx = lower_expr(l, n->as.index_expr.index);
            if (obj.type == IR_TY_STR) {
                IROperand a1 = op_clone(&obj);
                IROperand a2 = op_clone(&idx);
                op_free(&obj);
                op_free(&idx);
                IRInst arg1 = {0}; arg1.opcode = IR_ARG; arg1.src1 = a1; emit_inst(l, arg1);
                IRInst arg2 = {0}; arg2.opcode = IR_ARG; arg2.src1 = a2; emit_inst(l, arg2);
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, IR_TY_CHAR);
                IRInst call = {0};
                call.opcode = IR_CALL;
                call.dest = op_clone(&dst);
                call.call_target = ak_strdup("aksum_rt_str_char_at");
                call.call_argc = 2;
                emit_inst(l, call);
                return dst;
            }
            const TypeDesc *obj_td = n->as.index_expr.object->inferred_type_desc;
            if (obj_td && obj_td->kind == TYPE_REF && obj_td->inner &&
                td_is_fixed_array(obj_td->inner) && raw_stack_mode(l)) {
                int dt = new_temp(l);
                IROperand deref = op_temp(dt, IR_TY_PTR);
                IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&deref);
                ld.src1 = obj; ld.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, ld);
                obj = deref;
                obj_td = obj_td->inner;
            }
            bool is_ptr_idx = (obj_td && obj_td->kind == TYPE_PTR);
            bool is_raw_arr = (obj_td && td_is_fixed_array(obj_td) &&
                               (raw_stack_mode(l) || obj.type == IR_TY_PTR));
            if (is_ptr_idx || is_raw_arr) {
                const TypeDesc *etd = obj_td->inner;
                size_t esz = 1, eal = 1;
                if (etd && etd->kind != TYPE_VOID) semantic_type_layout(l->ctx, etd, &esz, &eal);
                size_t stride = is_raw_arr ? ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1)
                                           : (esz > 0 ? esz : 1);
                IROperand off_op = idx;
                if (stride != 1) {
                    int ot = new_temp(l);
                    off_op = op_temp(ot, IR_TY_I64);
                    IRInst mul = {0}; mul.opcode = IR_MUL; mul.dest = op_clone(&off_op);
                    mul.src1 = idx; mul.src2 = op_i64((int64_t)stride, IR_TY_I64);
                    mul.line = n->line; mul.column = n->column;
                    emit_inst(l, mul);
                }
                if (td_is_inline_aggregate(l, etd) || find_c_struct_for_td(l, n->inferred_type_desc) != NULL) {
                    int pt = new_temp(l);
                    IRType pty = (etd && etd->kind == TYPE_STRUCT) ? IR_TY_STRUCT : IR_TY_PTR;
                    IROperand ptr_res = op_temp(pt, pty);
                    IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&ptr_res);
                    add.src1 = obj; add.src2 = off_op;
                    add.line = n->line; add.column = n->column;
                    emit_inst(l, add);
                    return ptr_res;
                }
                IRType elem_ty = etd ? dt_to_ir(etd->kind) : dt_to_ir(n->inferred_type);
                if (elem_ty == IR_TY_VOID) elem_ty = IR_TY_I64;
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, elem_ty);
                IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&dst);
                ld.src1 = obj; ld.src2 = off_op;
                ld.line = n->line; ld.column = n->column;
                emit_inst(l, ld);
                return dst;
            }
            IRType elem_ty = dt_to_ir(n->inferred_type);
            if (elem_ty == IR_TY_VOID) elem_ty = IR_TY_I64;
            int tmp = new_temp(l);
            IROperand dst = op_temp(tmp, elem_ty);
            IRInst get = {0};
            get.opcode = IR_ARRAY_GET;
            get.dest = op_clone(&dst);
            get.src1 = obj;
            get.src2 = idx;
            get.line = n->line;
            get.column = n->column;
            emit_inst(l, get);
            return dst;
        }

        case AST_STRUCT_LIT: {
            const ASTNode *st = semantic_find_struct(l->ctx, n->as.struct_lit.struct_name);
            if (st && semantic_struct_is_c_layout(st)) {
                TypeDesc *std_td = typedesc_named(TYPE_STRUCT, st->as.struct_decl.name);
                size_t total_sz = 0, al = 1;
                semantic_type_layout(l->ctx, std_td, &total_sz, &al);
                typedesc_free(std_td);
                if (total_sz == 0) total_sz = 1;

                int tmp = new_temp(l);
                IROperand sptr = op_temp(tmp, IR_TY_STRUCT);
                if (raw_stack_mode(l)) {
                    IRInst sa = {0}; sa.opcode = IR_STACK_ALLOC;
                    sa.dest = op_clone(&sptr);
                    sa.src1 = op_i64((int64_t)total_sz, IR_TY_I64);
                    sa.src2 = op_i64((int64_t)(al > 0 ? al : 8), IR_TY_I64);
                    sa.line = n->line; sa.column = n->column;
                    emit_inst(l, sa);
                    emit_zero_mem(l, op_clone(&sptr), total_sz, n->line, n->column);
                } else {
                    IRInst a0 = {0}; a0.opcode = IR_ARG; a0.src1 = op_i64((int64_t)total_sz, IR_TY_I64);
                    emit_inst(l, a0);
                    IRInst mk = {0};
                    mk.opcode = IR_CALL;
                    mk.dest = op_clone(&sptr);
                    mk.call_target = ak_strdup("aksum_rt_alloc");
                    mk.call_argc = 1;
                    mk.line = n->line; mk.column = n->column;
                    emit_inst(l, mk);
                }

                for (size_t i = 0; i < n->as.struct_lit.field_count; i++) {
                    size_t foff = 0;
                    const ASTStructField *sf = NULL;
                    semantic_struct_field_layout(l->ctx, st, n->as.struct_lit.fields[i].name, &foff, &sf);
                    ASTNode *fval_node = n->as.struct_lit.fields[i].value;
                    if (sf && sf->type_desc && td_is_fixed_array(sf->type_desc) && !raw_stack_mode(l)) {
                        const TypeDesc *etd = sf->type_desc->inner;
                        size_t esz = 8, eal = 8;
                        if (etd && etd->kind != TYPE_VOID) semantic_type_layout(l->ctx, etd, &esz, &eal);
                        size_t stride = ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1);
                        size_t cnt = sf->type_desc->array_len;
                        IRType ety = etd ? dt_to_ir(etd->kind) : IR_TY_I64;
                        if (ety == IR_TY_VOID) ety = IR_TY_I64;
                        if (fval_node->kind == AST_ARRAY_REPEAT) {
                            if (fval_node->as.array_repeat.value->kind == AST_INTEGER &&
                                fval_node->as.array_repeat.value->as.int_lit.value == 0) {
                                continue; /* aksum_rt_alloc already zero-initialized */
                            }
                            IROperand rv = lower_expr(l, fval_node->as.array_repeat.value);
                            rv.type = ety;
                            for (size_t k = 0; k < cnt; k++) {
                                IRInst store = {0};
                                store.opcode = IR_STORE;
                                store.dest = op_clone(&sptr);
                                store.src1 = op_i64((int64_t)(foff + k * stride), IR_TY_I64);
                                store.src2 = op_clone(&rv);
                                store.line = n->line; store.column = n->column;
                                emit_inst(l, store);
                            }
                            op_free(&rv);
                        } else if (fval_node->kind == AST_ARRAY_LIT) {
                            size_t lcnt = fval_node->as.array_lit.element_count;
                            for (size_t k = 0; k < lcnt && k < cnt; k++) {
                                IROperand ev = lower_expr(l, fval_node->as.array_lit.elements[k]);
                                ev.type = ety;
                                IRInst store = {0};
                                store.opcode = IR_STORE;
                                store.dest = op_clone(&sptr);
                                store.src1 = op_i64((int64_t)(foff + k * stride), IR_TY_I64);
                                store.src2 = ev;
                                store.line = n->line; store.column = n->column;
                                emit_inst(l, store);
                            }
                        } else {
                            IROperand arrv = lower_expr(l, fval_node);
                            for (size_t k = 0; k < cnt; k++) {
                                int gt = new_temp(l);
                                IROperand gv = op_temp(gt, ety);
                                IRInst get = {0};
                                get.opcode = IR_ARRAY_GET;
                                get.dest = op_clone(&gv);
                                get.src1 = op_clone(&arrv);
                                get.src2 = op_i64((int64_t)k, IR_TY_I64);
                                get.line = n->line; get.column = n->column;
                                emit_inst(l, get);
                                IRInst store = {0};
                                store.opcode = IR_STORE;
                                store.dest = op_clone(&sptr);
                                store.src1 = op_i64((int64_t)(foff + k * stride), IR_TY_I64);
                                store.src2 = gv;
                                store.line = n->line; store.column = n->column;
                                emit_inst(l, store);
                            }
                            op_free(&arrv);
                        }
                        continue;
                    }
                    IROperand val = lower_expr(l, fval_node);
                    if (sf && sf->type_desc && td_is_inline_aggregate(l, sf->type_desc)) {
                        size_t fsz = 0, fal = 1;
                        semantic_type_layout(l->ctx, sf->type_desc, &fsz, &fal);
                        int pt = new_temp(l);
                        IROperand dstp = op_temp(pt, IR_TY_PTR);
                        IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dstp);
                        add.src1 = op_clone(&sptr); add.src2 = op_i64((int64_t)foff, IR_TY_I64);
                        emit_inst(l, add);
                        emit_inline_memcpy(l, dstp, val, fsz, n->line, n->column);
                    } else {
                        if (sf) val.type = dt_to_ir(sf->type);
                        IRInst store = {0};
                        store.opcode = IR_STORE;
                        store.dest = op_clone(&sptr);
                        store.src1 = op_i64((int64_t)foff, IR_TY_I64);
                        store.src2 = val;
                        store.line = n->line; store.column = n->column;
                        emit_inst(l, store);
                    }
                }
                return sptr;
            }
            size_t fcount = st ? st->as.struct_decl.field_count : n->as.struct_lit.field_count;
            int tmp = new_temp(l);
            IROperand sptr = op_temp(tmp, IR_TY_STRUCT);
            IRInst mk = {0};
            mk.opcode = IR_STRUCT_NEW;
            mk.dest = op_clone(&sptr);
            mk.src1 = op_i64((int64_t)(fcount > 0 ? fcount : 1), IR_TY_I64);
            emit_inst(l, mk);

            for (size_t i = 0; i < n->as.struct_lit.field_count; i++) {
                int fidx = st ? semantic_struct_field_index(st, n->as.struct_lit.fields[i].name, NULL) : (int)i;
                if (fidx < 0) fidx = (int)i;
                IROperand val = lower_expr(l, n->as.struct_lit.fields[i].value);
                IRInst set = {0};
                set.opcode = IR_STRUCT_SET;
                set.dest = op_clone(&sptr);
                set.src1 = op_i64(fidx, IR_TY_I64);
                set.src2 = val;
                emit_inst(l, set);
            }
            return sptr;
        }

        case AST_MEMBER_EXPR: {
            if (n->is_enum_variant ||
                (n->as.member_expr.object->kind == AST_IDENTIFIER &&
                 semantic_find_enum(l->ctx, n->as.member_expr.object->as.ident.name) != NULL)) {
                const ASTNode *en = n->inferred_struct_name
                                        ? semantic_find_enum(l->ctx, n->inferred_struct_name) : NULL;
                if (!en && n->as.member_expr.object->kind == AST_IDENTIFIER) {
                    en = semantic_find_enum(l->ctx, n->as.member_expr.object->as.ident.name);
                }
                int vidx = n->resolved_variant_idx;
                if (vidx < 0 && en) {
                    vidx = semantic_enum_variant_index(en, n->as.member_expr.property);
                }
                if (vidx < 0) vidx = 0;

                if (en && semantic_enum_has_payload(en)) {
                    size_t slots = enum_total_slots(en);
                    int tmp = new_temp(l);
                    IROperand res = op_temp(tmp, IR_TY_STRUCT);
                    IRInst mk = {0};
                    mk.opcode = IR_STRUCT_NEW;
                    mk.dest = op_clone(&res);
                    mk.src1 = op_i64((int64_t)slots, IR_TY_I64);
                    emit_inst(l, mk);

                    IRInst set = {0};
                    set.opcode = IR_STRUCT_SET;
                    set.dest = op_clone(&res);
                    set.src1 = op_i64(0, IR_TY_I64);
                    set.src2 = op_i64(vidx, IR_TY_I64);
                    emit_inst(l, set);
                    return res;
                }
                return op_i64(vidx, IR_TY_I64);
            }

            /* Resolve base expression, peeling refs & ptrs cleanly without copying C-layout structs */
            const ASTNode *base_expr = n->as.member_expr.object;
            const TypeDesc *cur_td = base_expr->inferred_type_desc;
            bool suppress_one_ptr_deref = false;
            if (base_expr->kind == AST_UNARY_OP && base_expr->as.unary.op == TOKEN_STAR &&
                base_expr->as.unary.operand && base_expr->as.unary.operand->inferred_type == TYPE_PTR) {
                const TypeDesc *ptd = base_expr->as.unary.operand->inferred_type_desc;
                if (ptd && ptd->inner && find_c_struct_for_td(l, ptd->inner) != NULL) {
                    base_expr = base_expr->as.unary.operand;
                    cur_td = base_expr->inferred_type_desc;
                    suppress_one_ptr_deref = true;
                }
            }
            IROperand obj = lower_expr(l, base_expr);
            while (cur_td && (cur_td->kind == TYPE_REF || cur_td->kind == TYPE_PTR)) {
                if (cur_td->kind == TYPE_PTR && find_c_struct_for_td(l, cur_td->inner) != NULL) {
                    (void)suppress_one_ptr_deref;
                    cur_td = cur_td->inner;
                    break;
                }
                int dt = new_temp(l);
                IRType inner_ir = cur_td->inner ? dt_to_ir(cur_td->inner->kind) : IR_TY_I64;
                if (inner_ir == IR_TY_VOID) inner_ir = IR_TY_I64;
                IROperand derefed = op_temp(dt, inner_ir);
                IRInst ld = {0};
                ld.opcode = IR_LOAD;
                ld.dest = op_clone(&derefed);
                ld.src1 = obj;
                ld.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, ld);
                obj = derefed;
                cur_td = cur_td->inner;
            }

            if (n->as.member_expr.tuple_index >= 0) {
                IRType ety = dt_to_ir(n->inferred_type);
                if (ety == IR_TY_VOID) ety = IR_TY_I64;
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, ety);
                IRInst get = {0};
                get.opcode = IR_STRUCT_GET;
                get.dest = op_clone(&dst);
                get.src1 = obj;
                get.src2 = op_i64(n->as.member_expr.tuple_index, IR_TY_I64);
                emit_inst(l, get);
                return dst;
            }

            char *peeled_sname = (cur_td && (cur_td->kind == TYPE_STRUCT || cur_td->kind == TYPE_ENUM))
                                     ? typedesc_mangle(cur_td) : NULL;
            const char *sname = peeled_sname ? peeled_sname : infer_struct_name(l, base_expr);
            const ASTNode *st = semantic_find_struct(l->ctx, sname);
            free(peeled_sname);

            if (st && semantic_struct_is_c_layout(st)) {
                size_t foff = 0;
                const ASTStructField *sf = NULL;
                semantic_struct_field_layout(l->ctx, st, n->as.member_expr.property, &foff, &sf);
                if (sf && sf->type_desc &&
                    (find_c_struct_for_td(l, sf->type_desc) != NULL ||
                     td_is_fixed_array(sf->type_desc))) {
                    IRType rty = (sf->type_desc->kind == TYPE_STRUCT) ? IR_TY_STRUCT : IR_TY_PTR;
                    int tmp = new_temp(l);
                    IROperand dst = op_temp(tmp, rty);
                    IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dst);
                    add.src1 = obj; add.src2 = op_i64((int64_t)foff, IR_TY_I64);
                    add.line = n->line; add.column = n->column;
                    emit_inst(l, add);
                    return dst;
                }
                IRType fty = sf ? dt_to_ir(sf->type) : dt_to_ir(n->inferred_type);
                if (fty == IR_TY_VOID) fty = IR_TY_I64;
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, fty);
                IRInst ld = {0};
                ld.opcode = IR_LOAD;
                ld.dest = op_clone(&dst);
                ld.src1 = obj;
                ld.src2 = op_i64((int64_t)foff, IR_TY_I64);
                ld.line = n->line; ld.column = n->column;
                emit_inst(l, ld);
                return dst;
            }

            DataType ftype = TYPE_I64;
            int fidx = st ? semantic_struct_field_index(st, n->as.member_expr.property, &ftype) : 0;
            if (fidx < 0) fidx = 0;
            int tmp = new_temp(l);
            IROperand dst = op_temp(tmp, dt_to_ir(ftype));
            IRInst get = {0};
            get.opcode = IR_STRUCT_GET;
            get.dest = op_clone(&dst);
            get.src1 = obj;
            get.src2 = op_i64(fidx, IR_TY_I64);
            emit_inst(l, get);
            return dst;
        }

        case AST_CAST: {
            IROperand src = lower_expr(l, n->as.cast_expr.expr);
            const TypeDesc *src_td = n->as.cast_expr.expr->inferred_type_desc;
            const TypeDesc *dst_td = n->as.cast_expr.target_type_desc;
            if (src_td && src_td->kind == TYPE_REF && dst_td && dst_td->kind == TYPE_PTR &&
                find_c_struct_for_td(l, src_td->inner) != NULL) {
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, IR_TY_PTR);
                IRInst ld = {0};
                ld.opcode = IR_LOAD;
                ld.dest = op_clone(&dst);
                ld.src1 = src;
                ld.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, ld);
                return dst;
            }
            IRType dst_ty = dt_to_ir(n->as.cast_expr.target_type);
            if (dst_ty == IR_TY_VOID) dst_ty = IR_TY_I64;
            if (src.type == dst_ty) return src;
            int tmp = new_temp(l);
            IROperand dst = op_temp(tmp, dst_ty);
            IRInst c = {0};
            c.opcode = IR_CAST;
            c.dest = op_clone(&dst);
            c.src1 = src;
            c.line = n->line;
            c.column = n->column;
            emit_inst(l, c);
            return dst;
        }

        case AST_BLOCK:
        case AST_UNSAFE_BLOCK: {
            l->scope_depth++;
            size_t cnt = n->as.block.stmt_count;
            IROperand res = op_i64(0, IR_TY_I64);
            bool has_val = false;
            for (size_t i = 0; i < cnt; i++) {
                if (l->fn->blocks[l->cur_bb].terminated) break;
                const ASTNode *st = n->as.block.statements[i];
                if (i + 1 == cnt && !is_stmt_only_ir(st->kind) &&
                    st->inferred_type != TYPE_VOID && st->inferred_type != TYPE_ERROR) {
                    IROperand v = lower_expr(l, st);
                    int rt = new_temp(l);
                    res = op_temp(rt, v.type);
                    IRInst mv = {0}; mv.opcode = IR_MOV; mv.dest = op_clone(&res); mv.src1 = v;
                    emit_inst(l, mv);
                    has_val = true;
                } else {
                    lower_stmt(l, st);
                }
            }
            emit_drops_down_to(l, l->scope_depth, true);
            l->scope_depth--;
            return has_val ? res : op_i64(0, IR_TY_I64);
        }

        case AST_UNARY_OP: {
            if (n->as.unary.is_try) {
                IROperand val_expr = lower_expr(l, n->as.unary.operand);
                int vslot = alloc_var_slot(l, "__try_val", IR_TY_STRUCT, NULL);
                IROperand val = op_var("__try_val", vslot, IR_TY_STRUCT);
                IRInst mv_v = {0}; mv_v.opcode = IR_MOV;
                mv_v.dest = op_clone(&val); mv_v.src1 = val_expr;
                emit_inst(l, mv_v);

                int tt = new_temp(l);
                IROperand tag = op_temp(tt, IR_TY_I64);
                IRInst gtag = {0};
                gtag.opcode = IR_STRUCT_GET;
                gtag.dest = op_clone(&tag);
                gtag.src1 = op_clone(&val);
                gtag.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, gtag);

                int ct = new_temp(l);
                IROperand is_ok = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0};
                cmp.opcode = IR_EQ;
                cmp.dest = op_clone(&is_ok);
                cmp.src1 = tag;
                cmp.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, cmp);

                size_t ok_bb = new_block(l->fn, "try_ok");
                size_t err_bb = new_block(l->fn, "try_err");
                IRInst br = {0};
                br.opcode = IR_BR;
                br.src1 = is_ok;
                br.target_bb = ok_bb;
                br.false_bb = err_bb;
                emit_inst(l, br);

                l->cur_bb = err_bb;
                const char *op_sn = n->as.unary.operand->inferred_struct_name;
                const TypeDesc *op_td = n->as.unary.operand->inferred_type_desc;
                bool is_res = (op_sn && (strcmp(op_sn, "Result") == 0 || strncmp(op_sn, "Result__", 8) == 0));

                int et = new_temp(l);
                IROperand err_ret = op_temp(et, IR_TY_STRUCT);
                IRInst mk = {0};
                mk.opcode = IR_STRUCT_NEW;
                mk.dest = op_clone(&err_ret);
                mk.src1 = op_i64(2, IR_TY_I64);
                mk.line = n->line; mk.column = n->column;
                emit_inst(l, mk);

                IRInst st0 = {0};
                st0.opcode = IR_STRUCT_SET;
                st0.dest = op_clone(&err_ret);
                st0.src1 = op_i64(0, IR_TY_I64);
                st0.src2 = op_i64(1, IR_TY_I64);
                emit_inst(l, st0);

                if (is_res) {
                    IRType ety = (op_td && op_td->param_count >= 2 && op_td->params[1])
                                     ? dt_to_ir(op_td->params[1]->kind) : IR_TY_I64;
                    if (ety == IR_TY_VOID) ety = IR_TY_I64;
                    int pt = new_temp(l);
                    IROperand epay = op_temp(pt, ety);
                    IRInst gp = {0};
                    gp.opcode = IR_STRUCT_GET;
                    gp.dest = op_clone(&epay);
                    gp.src1 = op_clone(&val);
                    gp.src2 = op_i64(1, IR_TY_I64);
                    emit_inst(l, gp);

                    IRInst st1 = {0};
                    st1.opcode = IR_STRUCT_SET;
                    st1.dest = op_clone(&err_ret);
                    st1.src1 = op_i64(1, IR_TY_I64);
                    st1.src2 = epay;
                    emit_inst(l, st1);
                }

                int ret_slot = alloc_var_slot(l, "__try_err_ret", IR_TY_STRUCT, NULL);
                IRInst mv_e = {0}; mv_e.opcode = IR_MOV;
                mv_e.dest = op_var("__try_err_ret", ret_slot, IR_TY_STRUCT);
                mv_e.src1 = err_ret;
                emit_inst(l, mv_e);

                emit_defers(l);
                emit_drops_down_to(l, 0, false);
                if (!l->fn->blocks[l->cur_bb].terminated) {
                    IRInst ret = {0};
                    ret.opcode = IR_RET;
                    ret.src1 = op_var("__try_err_ret", ret_slot, IR_TY_STRUCT);
                    ret.line = n->line; ret.column = n->column;
                    emit_inst(l, ret);
                }

                l->cur_bb = ok_bb;
                IRType uty = dt_to_ir(n->inferred_type);
                if (uty == IR_TY_VOID) uty = IR_TY_I64;
                int dt = new_temp(l);
                IROperand dst = op_temp(dt, uty);
                IRInst gd = {0};
                gd.opcode = IR_STRUCT_GET;
                gd.dest = op_clone(&dst);
                gd.src1 = val;
                gd.src2 = op_i64(1, IR_TY_I64);
                gd.line = n->line; gd.column = n->column;
                emit_inst(l, gd);
                return dst;
            }
            if (n->as.unary.is_await) {
                IROperand fut = lower_expr(l, n->as.unary.operand);
                IRInst a0 = {0}; a0.opcode = IR_ARG; a0.src1 = fut;
                emit_inst(l, a0);
                IRType rty = dt_to_ir(n->inferred_type);
                if (rty == IR_TY_VOID) rty = IR_TY_I64;
                int rt = new_temp(l);
                IROperand dst = op_temp(rt, rty);
                IRInst call = {0};
                call.opcode = IR_CALL;
                call.dest = op_clone(&dst);
                call.call_target = ak_strdup("aksum_rt_thread_join");
                call.call_argc = 1;
                call.line = n->line; call.column = n->column;
                emit_inst(l, call);
                return dst;
            }
            if (n->as.unary.op == TOKEN_AMPERSAND) {
                const ASTNode *opnd = n->as.unary.operand;
                if (n->as.unary.is_raw_addr && opnd && opnd->kind == AST_IDENTIFIER) {
                    if (!lookup_var(l, opnd->as.ident.name)) {
                        if (semantic_find_func(l->ctx, opnd->as.ident.name)) {
                            int tmp = new_temp(l);
                            IROperand dst = op_temp(tmp, IR_TY_PTR);
                            IRInst fa = {0}; fa.opcode = IR_FN_ADDR; fa.dest = op_clone(&dst);
                            fa.call_target = ir_fn_asm_name(l->ctx, opnd->as.ident.name);
                            fa.line = n->line; fa.column = n->column;
                            emit_inst(l, fa);
                            return dst;
                        }
                        int gid = lookup_global(l->mod, opnd->as.ident.name);
                        if (gid >= 0 && l->mod->globals[gid].is_static_data) {
                            int tmp = new_temp(l);
                            IROperand dst = op_temp(tmp, IR_TY_PTR);
                            IRInst ga = {0}; ga.opcode = IR_GLOBAL_ADDR; ga.dest = op_clone(&dst);
                            ga.src1 = op_i64(gid, IR_TY_I64);
                            ga.line = n->line; ga.column = n->column;
                            emit_inst(l, ga);
                            return dst;
                        }
                    }
                }
                if (n->as.unary.is_raw_addr && opnd &&
                    ((opnd->inferred_type == TYPE_STRUCT && find_c_struct_for_td(l, opnd->inferred_type_desc) != NULL) ||
                     (td_is_fixed_array(opnd->inferred_type_desc) && raw_stack_mode(l)))) {
                    return lower_expr(l, opnd);
                }
                if (opnd && opnd->kind == AST_UNARY_OP && opnd->as.unary.op == TOKEN_STAR) {
                    return lower_expr(l, opnd->as.unary.operand);
                }
                if (opnd && opnd->kind == AST_INDEX_EXPR) {
                    const TypeDesc *obj_td = opnd->as.index_expr.object->inferred_type_desc;
                    bool is_c_layout_arr = false;
                    if (!raw_stack_mode(l) && td_is_fixed_array(obj_td) &&
                        opnd->as.index_expr.object->kind == AST_MEMBER_EXPR) {
                        const ASTNode *mbase = opnd->as.index_expr.object->as.member_expr.object;
                        const TypeDesc *mtd = mbase ? mbase->inferred_type_desc : NULL;
                        while (mtd && (mtd->kind == TYPE_REF || mtd->kind == TYPE_PTR)) {
                            if (mtd->kind == TYPE_PTR && find_c_struct_for_td(l, mtd->inner) != NULL) {
                                mtd = mtd->inner;
                                break;
                            }
                            mtd = mtd->inner;
                        }
                        if (mtd && find_c_struct_for_td(l, mtd) != NULL) {
                            is_c_layout_arr = true;
                        } else {
                            const char *msname = infer_struct_name(l, mbase);
                            const ASTNode *mst = semantic_find_struct(l->ctx, msname);
                            if (mst && semantic_struct_is_c_layout(mst)) is_c_layout_arr = true;
                        }
                    }
                    if (obj_td && (obj_td->kind == TYPE_PTR ||
                                   (td_is_fixed_array(obj_td) && (raw_stack_mode(l) || is_c_layout_arr)))) {
                        IROperand base = lower_expr(l, opnd->as.index_expr.object);
                        IROperand idx = lower_expr(l, opnd->as.index_expr.index);
                        size_t esz = 1, eal = 1;
                        if (obj_td->inner && obj_td->inner->kind != TYPE_VOID) {
                            semantic_type_layout(l->ctx, obj_td->inner, &esz, &eal);
                        }
                        size_t stride = (obj_td->kind == TYPE_ARRAY)
                                            ? ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1)
                                            : (esz > 0 ? esz : 1);
                        IROperand off_op = idx;
                        if (stride != 1) {
                            int ot = new_temp(l);
                            off_op = op_temp(ot, IR_TY_I64);
                            IRInst mul = {0}; mul.opcode = IR_MUL; mul.dest = op_clone(&off_op);
                            mul.src1 = idx; mul.src2 = op_i64((int64_t)stride, IR_TY_I64);
                            emit_inst(l, mul);
                        }
                        int pt = new_temp(l);
                        IROperand dst = op_temp(pt, IR_TY_PTR);
                        IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dst);
                        add.src1 = base; add.src2 = off_op;
                        emit_inst(l, add);
                        return dst;
                    }
                }
                if (opnd && opnd->kind == AST_MEMBER_EXPR &&
                    find_c_struct_for_td(l, opnd->as.member_expr.object->inferred_type_desc) != NULL) {
                    const ASTNode *st = find_c_struct_for_td(l, opnd->as.member_expr.object->inferred_type_desc);
                    size_t foff = 0;
                    semantic_struct_field_layout(l->ctx, st, opnd->as.member_expr.property, &foff, NULL);
                    IROperand base = lower_expr(l, opnd->as.member_expr.object);
                    if (foff == 0) return base;
                    int tmp = new_temp(l);
                    IROperand dst = op_temp(tmp, IR_TY_PTR);
                    IRInst add = {0};
                    add.opcode = IR_ADD;
                    add.dest = op_clone(&dst);
                    add.src1 = base;
                    add.src2 = op_i64((int64_t)foff, IR_TY_I64);
                    emit_inst(l, add);
                    return dst;
                }
                IROperand target = lower_expr(l, opnd);
                if (target.kind != OP_VAR && target.kind != OP_TEMP) {
                    int st = new_temp(l);
                    IROperand spilled = op_temp(st, target.type);
                    IRInst mv = {0}; mv.opcode = IR_MOV; mv.dest = op_clone(&spilled); mv.src1 = target;
                    emit_inst(l, mv);
                    target = spilled;
                }
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, IR_TY_PTR);
                IRInst ao = {0};
                ao.opcode = IR_ADDR_OF;
                ao.dest = op_clone(&dst);
                ao.src1 = target;
                ao.line = n->line; ao.column = n->column;
                emit_inst(l, ao);
                return dst;
            }
            if (n->as.unary.op == TOKEN_STAR) {
                IROperand ptr = lower_expr(l, n->as.unary.operand);
                const TypeDesc *ptd = n->as.unary.operand->inferred_type_desc;
                const ASTNode *cst = (ptd && ptd->kind == TYPE_PTR)
                                         ? find_c_struct_for_td(l, ptd->inner) : NULL;
                if (cst) {
                    size_t sz = 0, al = 1;
                    semantic_type_layout(l->ctx, ptd->inner, &sz, &al);
                    if (sz == 0) sz = 1;
                    int ct = new_temp(l);
                    IROperand copy = op_temp(ct, IR_TY_STRUCT);
                    if (raw_stack_mode(l)) {
                        IRInst sa = {0}; sa.opcode = IR_STACK_ALLOC; sa.dest = op_clone(&copy);
                        sa.src1 = op_i64((int64_t)sz, IR_TY_I64);
                        sa.src2 = op_i64((int64_t)(al > 0 ? al : 8), IR_TY_I64);
                        sa.line = n->line; sa.column = n->column;
                        emit_inst(l, sa);
                        emit_inline_memcpy(l, op_clone(&copy), ptr, sz, n->line, n->column);
                    } else {
                        IRInst a0 = {0}; a0.opcode = IR_ARG; a0.src1 = op_i64((int64_t)sz, IR_TY_I64);
                        emit_inst(l, a0);
                        IRInst mk = {0};
                        mk.opcode = IR_CALL;
                        mk.dest = op_clone(&copy);
                        mk.call_target = ak_strdup("aksum_rt_alloc");
                        mk.call_argc = 1;
                        emit_inst(l, mk);

                        IRInst m0 = {0}; m0.opcode = IR_ARG; m0.src1 = op_clone(&copy); emit_inst(l, m0);
                        IRInst m1 = {0}; m1.opcode = IR_ARG; m1.src1 = ptr; emit_inst(l, m1);
                        IRInst m2 = {0}; m2.opcode = IR_ARG; m2.src1 = op_i64((int64_t)sz, IR_TY_I64); emit_inst(l, m2);
                        int mt = new_temp(l);
                        IRInst mc = {0};
                        mc.opcode = IR_CALL;
                        mc.dest = op_temp(mt, IR_TY_PTR);
                        mc.call_target = ak_strdup("aksum_rt_memcpy");
                        mc.call_argc = 3;
                        emit_inst(l, mc);
                    }
                    return copy;
                }
                IRType rty = dt_to_ir(n->inferred_type);
                if (rty == IR_TY_VOID) rty = IR_TY_I64;
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, rty);
                IRInst ld = {0};
                ld.opcode = IR_LOAD;
                ld.dest = op_clone(&dst);
                ld.src1 = ptr;
                ld.src2 = op_i64(0, IR_TY_I64);
                ld.line = n->line; ld.column = n->column;
                emit_inst(l, ld);
                return dst;
            }

            IROperand sub = lower_expr(l, n->as.unary.operand);
            int tmp = new_temp(l);
            IRType rty = sub.type;
            IROpcode op = IR_NEG;
            if (n->as.unary.op == TOKEN_BANG) { op = IR_NOT; rty = IR_TY_BOOL; }
            else if (n->as.unary.op == TOKEN_TILDE) { op = IR_BIT_NOT; }
            else if (ir_type_is_float(sub.type)) { op = IR_FNEG; }

            IROperand dst = op_temp(tmp, rty);
            IRInst ins = {0};
            ins.opcode = op;
            ins.dest = op_clone(&dst);
            ins.src1 = sub;
            emit_inst(l, ins);
            return dst;
        }

        case AST_BINARY_OP: {
            TokenType op = n->as.binary.op;
            if (op == TOKEN_LOGICAL_AND || op == TOKEN_LOGICAL_OR) {
                int tmp = new_temp(l);
                IROperand res = op_temp(tmp, IR_TY_BOOL);
                IROperand lhs = lower_expr(l, n->as.binary.left);
                size_t rhs_bb = new_block(l->fn, "sc_rhs");
                size_t short_bb = new_block(l->fn, "sc_short");
                size_t merge_bb = new_block(l->fn, "sc_end");

                IRInst br = {0};
                br.opcode = IR_BR;
                br.src1 = lhs;
                if (op == TOKEN_LOGICAL_AND) {
                    br.target_bb = rhs_bb;
                    br.false_bb = short_bb;
                } else {
                    br.target_bb = short_bb;
                    br.false_bb = rhs_bb;
                }
                emit_inst(l, br);

                l->cur_bb = short_bb;
                IRInst smov = {0};
                smov.opcode = IR_MOV;
                smov.dest = op_clone(&res);
                smov.src1 = op_i64(op == TOKEN_LOGICAL_AND ? 0 : 1, IR_TY_BOOL);
                emit_inst(l, smov);
                IRInst sjmp = {0}; sjmp.opcode = IR_JMP; sjmp.target_bb = merge_bb;
                emit_inst(l, sjmp);

                l->cur_bb = rhs_bb;
                IROperand rhs = lower_expr(l, n->as.binary.right);
                IRInst cmp = {0};
                cmp.opcode = IR_NEQ;
                cmp.dest = op_clone(&res);
                cmp.src1 = rhs;
                cmp.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, cmp);
                IRInst rjmp = {0}; rjmp.opcode = IR_JMP; rjmp.target_bb = merge_bb;
                emit_inst(l, rjmp);

                l->cur_bb = merge_bb;
                return res;
            }

            IROperand lhs = lower_expr(l, n->as.binary.left);
            IROperand rhs = lower_expr(l, n->as.binary.right);

            if ((n->as.binary.left->inferred_type == TYPE_PTR && datatype_is_int(n->as.binary.right->inferred_type)) ||
                (datatype_is_int(n->as.binary.left->inferred_type) && n->as.binary.right->inferred_type == TYPE_PTR)) {
                bool left_ptr = (n->as.binary.left->inferred_type == TYPE_PTR);
                const TypeDesc *ptd = left_ptr ? n->as.binary.left->inferred_type_desc
                                               : n->as.binary.right->inferred_type_desc;
                size_t esz = ptr_elem_size(l, ptd);
                IROperand ptr_op = left_ptr ? lhs : rhs;
                IROperand idx_op = left_ptr ? rhs : lhs;
                if (esz > 1) {
                    int mt = new_temp(l);
                    IROperand scaled = op_temp(mt, IR_TY_I64);
                    IRInst mul = {0};
                    mul.opcode = IR_MUL;
                    mul.dest = op_clone(&scaled);
                    mul.src1 = idx_op;
                    mul.src2 = op_i64((int64_t)esz, IR_TY_I64);
                    emit_inst(l, mul);
                    idx_op = scaled;
                }
                int rt = new_temp(l);
                IROperand dst = op_temp(rt, IR_TY_PTR);
                IRInst bin = {0};
                bin.opcode = (op == TOKEN_MINUS) ? IR_SUB : IR_ADD;
                bin.dest = op_clone(&dst);
                bin.src1 = ptr_op;
                bin.src2 = idx_op;
                bin.line = n->line; bin.column = n->column;
                emit_inst(l, bin);
                return dst;
            }
            if (n->as.binary.left->inferred_type == TYPE_PTR &&
                n->as.binary.right->inferred_type == TYPE_PTR &&
                op == TOKEN_MINUS) {
                size_t esz = ptr_elem_size(l, n->as.binary.left->inferred_type_desc);
                int dt = new_temp(l);
                IROperand diff = op_temp(dt, IR_TY_I64);
                IRInst sub = {0};
                sub.opcode = IR_SUB;
                sub.dest = op_clone(&diff);
                sub.src1 = lhs;
                sub.src2 = rhs;
                emit_inst(l, sub);
                if (esz > 1) {
                    int qt = new_temp(l);
                    IROperand q = op_temp(qt, IR_TY_I64);
                    IRInst div = {0};
                    div.opcode = IR_DIV;
                    div.dest = op_clone(&q);
                    div.src1 = diff;
                    div.src2 = op_i64((int64_t)esz, IR_TY_I64);
                    emit_inst(l, div);
                    return q;
                }
                return diff;
            }

            if (op == TOKEN_PLUS && (lhs.type == IR_TY_STR || rhs.type == IR_TY_STR)) {
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, IR_TY_STR);
                IRInst cat = {0};
                cat.opcode = IR_STR_CONCAT;
                cat.dest = op_clone(&dst);
                cat.src1 = lhs;
                cat.src2 = rhs;
                emit_inst(l, cat);
                return dst;
            }

            bool is_float = ir_type_is_float(lhs.type) || ir_type_is_float(rhs.type);
            bool is_uns = ir_type_is_unsigned(lhs.type) || ir_type_is_unsigned(rhs.type);
            IRType val_ty = is_float
                                ? ((lhs.type == IR_TY_F32 || rhs.type == IR_TY_F32) ? IR_TY_F32 : IR_TY_F64)
                                : (dt_to_ir(n->inferred_type) != IR_TY_VOID && dt_to_ir(n->inferred_type) != IR_TY_BOOL
                                       ? dt_to_ir(n->inferred_type)
                                       : lhs.type);
            IRType rty = val_ty;
            IROpcode irop = IR_ADD;
            switch (op) {
                case TOKEN_PLUS:  irop = is_float ? IR_FADD : IR_ADD; break;
                case TOKEN_MINUS: irop = is_float ? IR_FSUB : IR_SUB; break;
                case TOKEN_STAR:  irop = is_float ? IR_FMUL : IR_MUL; break;
                case TOKEN_SLASH: irop = is_float ? IR_FDIV : (is_uns ? IR_UDIV : IR_DIV); break;
                case TOKEN_PERCENT: irop = is_uns ? IR_UMOD : IR_MOD; break;
                case TOKEN_AMPERSAND: irop = IR_BIT_AND; break;
                case TOKEN_PIPE: irop = IR_BIT_OR; break;
                case TOKEN_CARET: irop = IR_BIT_XOR; break;
                case TOKEN_LESS_LESS: irop = IR_SHL; break;
                case TOKEN_GREATER_GREATER: irop = is_uns ? IR_USHR : IR_SHR; break;
                case TOKEN_EQUAL_EQUAL: irop = is_float ? IR_FEQ : IR_EQ; rty = IR_TY_BOOL; break;
                case TOKEN_BANG_EQUAL: irop = is_float ? IR_FNEQ : IR_NEQ; rty = IR_TY_BOOL; break;
                case TOKEN_LESS: irop = is_float ? IR_FLT : (is_uns ? IR_ULT : IR_LT); rty = IR_TY_BOOL; break;
                case TOKEN_LESS_EQUAL: irop = is_float ? IR_FLTE : (is_uns ? IR_ULTE : IR_LTE); rty = IR_TY_BOOL; break;
                case TOKEN_GREATER: irop = is_float ? IR_FGT : (is_uns ? IR_UGT : IR_GT); rty = IR_TY_BOOL; break;
                case TOKEN_GREATER_EQUAL: irop = is_float ? IR_FGTE : (is_uns ? IR_UGTE : IR_GTE); rty = IR_TY_BOOL; break;
                default: break;
            }
            int tmp = new_temp(l);
            IROperand dst = op_temp(tmp, rty);
            IRInst bin = {0};
            bin.opcode = irop;
            bin.dest = op_clone(&dst);
            bin.src1 = lhs;
            bin.src2 = rhs;
            bin.line = n->line;
            bin.column = n->column;
            emit_inst(l, bin);
            return dst;
        }

        case AST_MATCH: {
            IROperand disc = lower_expr(l, n->as.match_stmt.discriminant);
            int dslot = alloc_var_slot(l, "__match_disc", disc.type, NULL);
            IRInst ms = {0};
            ms.opcode = IR_MOV;
            ms.dest = op_var("__match_disc", dslot, disc.type);
            ms.src1 = disc;
            emit_inst(l, ms);

            bool has_val = (n->inferred_type != TYPE_VOID && n->inferred_type != TYPE_ERROR &&
                            n->inferred_type != TYPE_NEVER);
            IRType res_ty = has_val ? dt_to_ir(n->inferred_type) : IR_TY_I64;
            int res_t = new_temp(l);
            IROperand res_op = op_temp(res_t, res_ty);
            IRInst init_r = {0};
            init_r.opcode = IR_MOV;
            init_r.dest = op_clone(&res_op);
            init_r.src1 = op_i64(0, res_ty);
            emit_inst(l, init_r);

            size_t end_bb = new_block(l->fn, "match_end");
            const TypeDesc *disc_td = n->as.match_stmt.discriminant->inferred_type_desc;

            for (size_t i = 0; i < n->as.match_stmt.arm_count; i++) {
                const ASTMatchArm *arm = &n->as.match_stmt.arms[i];
                size_t next_arm_bb = (i + 1 < n->as.match_stmt.arm_count)
                                         ? new_block(l->fn, "match_next")
                                         : end_bb;

                IROperand dv = op_var("__match_disc", dslot, disc.type);
                lower_pattern_test(l, dv, arm->pattern, disc_td, next_arm_bb);
                op_free(&dv);

                if (arm->guard) {
                    IROperand g = lower_expr(l, arm->guard);
                    size_t body_bb = new_block(l->fn, "match_guard_ok");
                    IRInst br = {0};
                    br.opcode = IR_BR;
                    br.src1 = g;
                    br.target_bb = body_bb;
                    br.false_bb = next_arm_bb;
                    emit_inst(l, br);
                    l->cur_bb = body_bb;
                }

                if (arm->body) {
                    if (arm->body->kind == AST_BLOCK && has_val && arm->body->as.block.stmt_count > 0) {
                        size_t cnt = arm->body->as.block.stmt_count;
                        for (size_t s = 0; s + 1 < cnt; s++) {
                            if (l->fn->blocks[l->cur_bb].terminated) break;
                            lower_stmt(l, arm->body->as.block.statements[s]);
                        }
                        if (!l->fn->blocks[l->cur_bb].terminated) {
                            ASTNode *last = arm->body->as.block.statements[cnt - 1];
                            if (!is_stmt_only_ir(last->kind)) {
                                IROperand v = lower_expr(l, last);
                                IRInst mv = {0};
                                mv.opcode = IR_MOV;
                                mv.dest = op_clone(&res_op);
                                mv.src1 = v;
                                emit_inst(l, mv);
                            } else {
                                lower_stmt(l, last);
                            }
                        }
                    } else if (is_stmt_only_ir(arm->body->kind) || !has_val ||
                               arm->body->inferred_type == TYPE_VOID) {
                        lower_stmt(l, arm->body);
                    } else {
                        IROperand v = lower_expr(l, arm->body);
                        IRInst mv = {0};
                        mv.opcode = IR_MOV;
                        mv.dest = op_clone(&res_op);
                        mv.src1 = v;
                        emit_inst(l, mv);
                    }
                }

                if (!l->fn->blocks[l->cur_bb].terminated) {
                    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = end_bb;
                    emit_inst(l, j);
                }
                if (i + 1 < n->as.match_stmt.arm_count) {
                    l->cur_bb = next_arm_bb;
                }
            }

            if (!l->fn->blocks[l->cur_bb].terminated && l->cur_bb != end_bb) {
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = end_bb;
                emit_inst(l, j);
            }
            l->cur_bb = end_bb;
            return res_op;
        }

        case AST_CALL: {
            /* Enum payload variant constructor: Some(x), Ok(v), Err(e), Shape::Circle(r) */
            if (n->is_enum_variant) {
                const ASTNode *en = n->inferred_struct_name
                                        ? semantic_find_enum(l->ctx, n->inferred_struct_name) : NULL;
                size_t slots = en ? enum_total_slots(en) : (1 + n->as.call.arg_count);
                if (slots < 1 + n->as.call.arg_count) slots = 1 + n->as.call.arg_count;

                IROperand *args = n->as.call.arg_count > 0
                                      ? (IROperand *)ak_malloc(n->as.call.arg_count * sizeof(IROperand))
                                      : NULL;
                for (size_t i = 0; i < n->as.call.arg_count; i++) {
                    args[i] = lower_expr(l, n->as.call.args[i]);
                }

                int tmp = new_temp(l);
                IROperand res = op_temp(tmp, IR_TY_STRUCT);
                IRInst mk = {0};
                mk.opcode = IR_STRUCT_NEW;
                mk.dest = op_clone(&res);
                mk.src1 = op_i64((int64_t)slots, IR_TY_I64);
                emit_inst(l, mk);

                IRInst stag = {0};
                stag.opcode = IR_STRUCT_SET;
                stag.dest = op_clone(&res);
                stag.src1 = op_i64(0, IR_TY_I64);
                stag.src2 = op_i64(n->resolved_variant_idx >= 0 ? n->resolved_variant_idx : 0, IR_TY_I64);
                emit_inst(l, stag);

                for (size_t i = 0; i < n->as.call.arg_count; i++) {
                    IRInst sp = {0};
                    sp.opcode = IR_STRUCT_SET;
                    sp.dest = op_clone(&res);
                    sp.src1 = op_i64((int64_t)(i + 1), IR_TY_I64);
                    sp.src2 = args[i];
                    emit_inst(l, sp);
                }
                free(args);
                return res;
            }

            /* Built-in Option<T> / Result<T, E> helper methods */
            if (n->as.call.resolved_callee &&
                (strncmp(n->as.call.resolved_callee, "__ak_opt_", 9) == 0 ||
                 strncmp(n->as.call.resolved_callee, "__ak_res_", 9) == 0)) {
                const char *rc = n->as.call.resolved_callee;
                IROperand obj = lower_expr(l, n->as.call.callee_expr->as.member_expr.object);
                int tt = new_temp(l);
                IROperand tag = op_temp(tt, IR_TY_I64);
                IRInst gtag = {0};
                gtag.opcode = IR_STRUCT_GET;
                gtag.dest = op_clone(&tag);
                gtag.src1 = op_clone(&obj);
                gtag.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, gtag);

                if (strcmp(rc, "__ak_opt_is_some") == 0 || strcmp(rc, "__ak_res_is_ok") == 0 ||
                    strcmp(rc, "__ak_opt_is_none") == 0 || strcmp(rc, "__ak_res_is_err") == 0) {
                    int want = (strcmp(rc, "__ak_opt_is_some") == 0 || strcmp(rc, "__ak_res_is_ok") == 0) ? 0 : 1;
                    int rt = new_temp(l);
                    IROperand res = op_temp(rt, IR_TY_BOOL);
                    IRInst cmp = {0};
                    cmp.opcode = IR_EQ;
                    cmp.dest = op_clone(&res);
                    cmp.src1 = tag;
                    cmp.src2 = op_i64(want, IR_TY_I64);
                    emit_inst(l, cmp);
                    op_free(&obj);
                    return res;
                }

                IRType inner_ty = dt_to_ir(n->inferred_type);
                if (inner_ty == IR_TY_VOID) inner_ty = IR_TY_I64;

                if (strcmp(rc, "__ak_opt_unwrap") == 0) {
                    int ct = new_temp(l);
                    IROperand ok = op_temp(ct, IR_TY_BOOL);
                    IRInst cmp = {0};
                    cmp.opcode = IR_EQ;
                    cmp.dest = op_clone(&ok);
                    cmp.src1 = tag;
                    cmp.src2 = op_i64(0, IR_TY_I64);
                    emit_inst(l, cmp);

                    size_t ok_bb = new_block(l->fn, "unwrap_ok");
                    size_t fail_bb = new_block(l->fn, "unwrap_fail");
                    IRInst br = {0};
                    br.opcode = IR_BR;
                    br.src1 = ok;
                    br.target_bb = ok_bb;
                    br.false_bb = fail_bb;
                    emit_inst(l, br);

                    l->cur_bb = fail_bb;
                    IRInst a0 = {0}; a0.opcode = IR_ARG; a0.src1 = op_i64(0, IR_TY_I64); emit_inst(l, a0);
                    IRInst a1 = {0}; a1.opcode = IR_ARG; a1.src1 = op_i64((int64_t)n->line, IR_TY_I64); emit_inst(l, a1);
                    IRInst a2 = {0}; a2.opcode = IR_ARG; a2.src1 = op_i64((int64_t)n->column, IR_TY_I64); emit_inst(l, a2);
                    int pt = new_temp(l);
                    IRInst pcall = {0};
                    pcall.opcode = IR_CALL;
                    pcall.dest = op_temp(pt, IR_TY_I64);
                    pcall.call_target = ak_strdup("aksum_rt_div_check");
                    pcall.call_argc = 3;
                    emit_inst(l, pcall);
                    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = ok_bb;
                    emit_inst(l, j);

                    l->cur_bb = ok_bb;
                    int vt = new_temp(l);
                    IROperand res = op_temp(vt, inner_ty);
                    IRInst gval = {0};
                    gval.opcode = IR_STRUCT_GET;
                    gval.dest = op_clone(&res);
                    gval.src1 = obj;
                    gval.src2 = op_i64(1, IR_TY_I64);
                    emit_inst(l, gval);
                    return res;
                }

                /* __ak_opt_unwrap_or */
                IROperand def = n->as.call.arg_count > 0 ? lower_expr(l, n->as.call.args[0]) : op_i64(0, inner_ty);
                int rt = new_temp(l);
                IROperand res = op_temp(rt, inner_ty);
                int ct = new_temp(l);
                IROperand ok = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0};
                cmp.opcode = IR_EQ;
                cmp.dest = op_clone(&ok);
                cmp.src1 = tag;
                cmp.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, cmp);

                size_t some_bb = new_block(l->fn, "uor_some");
                size_t none_bb = new_block(l->fn, "uor_none");
                size_t end_bb = new_block(l->fn, "uor_end");
                IRInst br = {0};
                br.opcode = IR_BR;
                br.src1 = ok;
                br.target_bb = some_bb;
                br.false_bb = none_bb;
                emit_inst(l, br);

                l->cur_bb = some_bb;
                IRInst gval = {0};
                gval.opcode = IR_STRUCT_GET;
                gval.dest = op_clone(&res);
                gval.src1 = op_clone(&obj);
                gval.src2 = op_i64(1, IR_TY_I64);
                emit_inst(l, gval);
                IRInst j1 = {0}; j1.opcode = IR_JMP; j1.target_bb = end_bb; emit_inst(l, j1);

                l->cur_bb = none_bb;
                IRInst mdef = {0};
                mdef.opcode = IR_MOV;
                mdef.dest = op_clone(&res);
                mdef.src1 = def;
                emit_inst(l, mdef);
                IRInst j2 = {0}; j2.opcode = IR_JMP; j2.target_bb = end_bb; emit_inst(l, j2);

                l->cur_bb = end_bb;
                op_free(&obj);
                return res;
            }

            /* Indirect closure/fn call */
            if (n->as.call.is_indirect_fn) {
                IROperand cl_val;
                if (n->as.call.callee_expr) {
                    cl_val = lower_expr(l, n->as.call.callee_expr);
                } else {
                    LowerVar *v = lookup_var(l, n->as.call.callee);
                    int slot = v ? v->slot_id : alloc_var_slot(l, n->as.call.callee, IR_TY_STRUCT, NULL);
                    cl_val = op_var(n->as.call.callee, slot, IR_TY_STRUCT);
                }

                IROperand *args = n->as.call.arg_count > 0
                                      ? (IROperand *)ak_malloc(n->as.call.arg_count * sizeof(IROperand))
                                      : NULL;
                for (size_t i = 0; i < n->as.call.arg_count; i++) {
                    args[i] = lower_expr(l, n->as.call.args[i]);
                }

                int fpt = new_temp(l);
                IROperand fn_ptr = op_temp(fpt, IR_TY_I64);
                IRInst gfp = {0};
                gfp.opcode = IR_STRUCT_GET;
                gfp.dest = op_clone(&fn_ptr);
                gfp.src1 = op_clone(&cl_val);
                gfp.src2 = op_i64(0, IR_TY_I64);
                emit_inst(l, gfp);

                int ept = new_temp(l);
                IROperand env_ptr = op_temp(ept, IR_TY_STRUCT);
                IRInst gep = {0};
                gep.opcode = IR_STRUCT_GET;
                gep.dest = op_clone(&env_ptr);
                gep.src1 = cl_val;
                gep.src2 = op_i64(1, IR_TY_I64);
                emit_inst(l, gep);

                IRInst ea = {0}; ea.opcode = IR_ARG; ea.src1 = env_ptr;
                emit_inst(l, ea);
                for (size_t i = 0; i < n->as.call.arg_count; i++) {
                    IRInst a = {0}; a.opcode = IR_ARG; a.src1 = args[i];
                    emit_inst(l, a);
                }
                free(args);

                IRType ret_ty = dt_to_ir(n->inferred_type);
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, ret_ty == IR_TY_VOID ? IR_TY_I64 : ret_ty);
                IRInst call = {0};
                call.opcode = IR_CALL_INDIRECT;
                call.dest = op_clone(&dst);
                call.src1 = fn_ptr;
                call.call_argc = (int)(n->as.call.arg_count + 1);
                call.line = n->line;
                call.column = n->column;
                emit_inst(l, call);
                return dst;
            }

            const char *c = n->as.call.resolved_callee
                                ? n->as.call.resolved_callee
                                : (n->as.call.callee ? n->as.call.callee : "");
            if (strcmp(c, "print") == 0 || strcmp(c, "println") == 0 ||
                strcmp(c, "አትም") == 0 || strcmp(c, "aksum_print") == 0 ||
                strcmp(c, "aksum_println") == 0 || strcmp(c, "aksum_print_int") == 0) {
                for (size_t i = 0; i < n->as.call.arg_count; i++) {
                    if (i > 0) {
                        IRInst sp = {0}; sp.opcode = IR_PRINT_SPACE;
                        emit_inst(l, sp);
                    }
                    IROperand val = lower_expr(l, n->as.call.args[i]);
                    IRInst pv = {0}; pv.opcode = IR_PRINT_VAL; pv.src1 = val;
                    emit_inst(l, pv);
                }
                if (strcmp(c, "aksum_print") != 0) {
                    IRInst nl = {0}; nl.opcode = IR_PRINT_NL;
                    emit_inst(l, nl);
                }
                return op_i64(0, IR_TY_I64);
            }

            if (strcmp(c, "push") == 0 || strcmp(c, "ጨምር_አካል") == 0) {
                IROperand arr = lower_expr(l, n->as.call.args[0]);
                IROperand val = lower_expr(l, n->as.call.args[1]);
                IRInst p = {0};
                p.opcode = IR_ARRAY_PUSH;
                p.src1 = arr;
                p.src2 = val;
                emit_inst(l, p);
                return op_i64(0, IR_TY_I64);
            }

            const char *rt_target = NULL;
            IRType ret_ty = IR_TY_I64;
            if (strcmp(c, "len") == 0 || strcmp(c, "ርዝመት") == 0) {
                const ASTNode *a0n = n->as.call.arg_count > 0 ? n->as.call.args[0] : NULL;
                const TypeDesc *atd = a0n ? a0n->inferred_type_desc : NULL;
                if (atd && td_is_fixed_array(atd)) {
                    bool is_static_g = (a0n->kind == AST_IDENTIFIER && !lookup_var(l, a0n->as.ident.name) &&
                                        lookup_global(l->mod, a0n->as.ident.name) >= 0 &&
                                        l->mod->globals[lookup_global(l->mod, a0n->as.ident.name)].is_static_data);
                    if (raw_stack_mode(l) || is_static_g) {
                        IROperand unused = lower_expr(l, a0n);
                        op_free(&unused);
                        return op_i64((int64_t)atd->array_len, IR_TY_I64);
                    }
                }
                IROperand arg0 = lower_expr(l, n->as.call.args[0]);
                bool is_str = (arg0.type == IR_TY_STR);
                IRInst a = {0}; a.opcode = IR_ARG; a.src1 = arg0;
                emit_inst(l, a);
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, IR_TY_I64);
                IRInst call = {0};
                call.opcode = IR_CALL;
                call.dest = op_clone(&dst);
                call.call_target = ak_strdup(is_str ? "aksum_rt_str_len" : "aksum_rt_array_len");
                call.call_argc = 1;
                emit_inst(l, call);
                return dst;
            }
            /* Bare-metal volatile MMIO & hardware intrinsics */
            if (strcmp(c, "volatile_read8") == 0 || strcmp(c, "volatile_read16") == 0 ||
                strcmp(c, "volatile_read32") == 0 || strcmp(c, "volatile_read64") == 0) {
                IRType rty = strcmp(c, "volatile_read8") == 0 ? IR_TY_U8
                           : strcmp(c, "volatile_read16") == 0 ? IR_TY_U16
                           : strcmp(c, "volatile_read32") == 0 ? IR_TY_U32 : IR_TY_U64;
                IROperand ptr = lower_expr(l, n->as.call.args[0]);
                int tmp = new_temp(l);
                IROperand dst = op_temp(tmp, rty);
                IRInst vl = {0}; vl.opcode = IR_VLOAD; vl.dest = op_clone(&dst);
                vl.src1 = ptr; vl.src2 = op_i64(0, IR_TY_I64);
                vl.line = n->line; vl.column = n->column;
                emit_inst(l, vl);
                return dst;
            }
            if (strcmp(c, "volatile_write8") == 0 || strcmp(c, "volatile_write16") == 0 ||
                strcmp(c, "volatile_write32") == 0 || strcmp(c, "volatile_write64") == 0) {
                IRType vty = strcmp(c, "volatile_write8") == 0 ? IR_TY_U8
                           : strcmp(c, "volatile_write16") == 0 ? IR_TY_U16
                           : strcmp(c, "volatile_write32") == 0 ? IR_TY_U32 : IR_TY_U64;
                IROperand ptr = lower_expr(l, n->as.call.args[0]);
                IROperand val = lower_expr(l, n->as.call.args[1]);
                val.type = vty;
                IRInst vs = {0}; vs.opcode = IR_VSTORE; vs.dest = ptr;
                vs.src1 = op_i64(0, IR_TY_I64); vs.src2 = val;
                vs.line = n->line; vs.column = n->column;
                emit_inst(l, vs);
                return op_i64(0, IR_TY_I64);
            }
            if (strcmp(c, "inb") == 0 || strcmp(c, "inw") == 0 || strcmp(c, "inl") == 0 ||
                strcmp(c, "outb") == 0 || strcmp(c, "outw") == 0 || strcmp(c, "outl") == 0 ||
                strcmp(c, "cli") == 0 || strcmp(c, "sti") == 0 || strcmp(c, "hlt") == 0 ||
                strcmp(c, "pause") == 0 || strcmp(c, "nop") == 0 || strcmp(c, "mfence") == 0 ||
                strcmp(c, "lfence") == 0 || strcmp(c, "sfence") == 0 || strcmp(c, "wbinvd") == 0 ||
                strcmp(c, "swapgs") == 0 || strcmp(c, "int3") == 0 || strcmp(c, "ud2") == 0 ||
                strcmp(c, "iretq") == 0 || strcmp(c, "cpu_int") == 0 ||
                strcmp(c, "rdmsr") == 0 || strcmp(c, "wrmsr") == 0 ||
                strcmp(c, "read_cr0") == 0 || strcmp(c, "read_cr2") == 0 ||
                strcmp(c, "read_cr3") == 0 || strcmp(c, "read_cr4") == 0 ||
                strcmp(c, "write_cr0") == 0 || strcmp(c, "write_cr3") == 0 || strcmp(c, "write_cr4") == 0 ||
                strcmp(c, "invlpg") == 0 || strcmp(c, "lgdt") == 0 || strcmp(c, "lidt") == 0 ||
                strcmp(c, "sgdt") == 0 || strcmp(c, "sidt") == 0 || strcmp(c, "ltr") == 0 ||
                strcmp(c, "cpuid_eax") == 0 || strcmp(c, "cpuid_ebx") == 0 ||
                strcmp(c, "cpuid_ecx") == 0 || strcmp(c, "cpuid_edx") == 0 ||
                strcmp(c, "rdtsc") == 0 || strcmp(c, "rflags_read") == 0 ||
                strcmp(c, "atomic_load64") == 0 || strcmp(c, "atomic_store64") == 0 ||
                strcmp(c, "atomic_add64") == 0 || strcmp(c, "atomic_xchg64") == 0 ||
                strcmp(c, "atomic_cas64") == 0) {
                size_t ac = n->as.call.arg_count;
                IROperand *args = ac > 0 ? (IROperand *)ak_malloc(ac * sizeof(IROperand)) : NULL;
                for (size_t i = 0; i < ac; i++) args[i] = lower_expr(l, n->as.call.args[i]);
                for (size_t i = 0; i < ac; i++) {
                    IRInst a = {0}; a.opcode = IR_ARG; a.src1 = args[i];
                    emit_inst(l, a);
                }
                free(args);

                IRType hw_ret = IR_TY_VOID;
                if (strcmp(c, "inb") == 0) hw_ret = IR_TY_U8;
                else if (strcmp(c, "inw") == 0) hw_ret = IR_TY_U16;
                else if (strcmp(c, "inl") == 0 || strncmp(c, "cpuid_", 6) == 0) hw_ret = IR_TY_U32;
                else if (strcmp(c, "rdmsr") == 0 || strncmp(c, "read_cr", 7) == 0 ||
                         strcmp(c, "rdtsc") == 0 || strcmp(c, "rflags_read") == 0 ||
                         strcmp(c, "atomic_load64") == 0 || strcmp(c, "atomic_add64") == 0 ||
                         strcmp(c, "atomic_xchg64") == 0 || strcmp(c, "atomic_cas64") == 0) {
                    hw_ret = IR_TY_U64;
                }

                IRInst hw = {0};
                hw.opcode = IR_HW_OP;
                hw.call_target = ak_strdup(strcmp(c, "cpu_int") == 0 ? "int" : c);
                hw.call_argc = (int)ac;
                hw.line = n->line; hw.column = n->column;
                if (hw_ret != IR_TY_VOID) {
                    int tmp = new_temp(l);
                    IROperand dst = op_temp(tmp, hw_ret);
                    hw.dest = op_clone(&dst);
                    emit_inst(l, hw);
                    return dst;
                } else {
                    emit_inst(l, hw);
                    return op_i64(0, IR_TY_I64);
                }
            }
            if (strcmp(c, "abs") == 0 || strcmp(c, "ፍጹም") == 0) rt_target = "aksum_rt_abs";
            else if (strcmp(c, "min") == 0) rt_target = "aksum_rt_min";
            else if (strcmp(c, "max") == 0) rt_target = "aksum_rt_max";
            else if (strcmp(c, "to_geez_num") == 0 || strcmp(c, "ወደ_ግዕዝ_ቁጥር") == 0) {
                rt_target = "aksum_rt_to_geez_num";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "read_line") == 0 || strcmp(c, "አንብብ") == 0) {
                rt_target = "aksum_rt_read_line";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "file_read") == 0) {
                rt_target = "aksum_rt_file_read";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "file_write") == 0) {
                rt_target = "aksum_rt_file_write";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_syscall6") == 0) {
                rt_target = "aksum_rt_syscall6";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_ccall") == 0) {
                rt_target = "aksum_rt_ccall";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_alloc") == 0) {
                rt_target = "aksum_rt_alloc";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_free") == 0) {
                rt_target = "aksum_rt_free";
                ret_ty = IR_TY_VOID;
            } else if (strcmp(c, "__ak_mem_read8") == 0) {
                rt_target = "aksum_rt_mem_read8";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_mem_write8") == 0) {
                rt_target = "aksum_rt_mem_write8";
                ret_ty = IR_TY_VOID;
            } else if (strcmp(c, "__ak_mem_read64") == 0) {
                rt_target = "aksum_rt_mem_read64";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_mem_write64") == 0) {
                rt_target = "aksum_rt_mem_write64";
                ret_ty = IR_TY_VOID;
            } else if (strcmp(c, "__ak_str_ptr") == 0) {
                rt_target = "aksum_rt_str_ptr";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_ptr_to_str") == 0) {
                rt_target = "aksum_rt_ptr_to_str";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "__ak_str_byte_len") == 0) {
                rt_target = "aksum_rt_str_byte_len";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_argc") == 0) {
                rt_target = "aksum_rt_argc";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_argv") == 0) {
                rt_target = "aksum_rt_argv";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "__ak_sqrt") == 0) {
                rt_target = "aksum_rt_sqrt";
                ret_ty = IR_TY_F64;
            } else if (strcmp(c, "__ak_f_to_i") == 0) {
                rt_target = "aksum_rt_f_to_i";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_i_to_f") == 0) {
                rt_target = "aksum_rt_i_to_f";
                ret_ty = IR_TY_F64;
            } else if (strcmp(c, "__ak_i_to_str") == 0) {
                rt_target = "aksum_rt_i64_to_str";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "__ak_f_to_str") == 0) {
                rt_target = "aksum_rt_f_to_str";
                ret_ty = IR_TY_STR;
            } else if (strcmp(c, "__ak_thread_spawn") == 0) {
                rt_target = "aksum_rt_thread_spawn";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_thread_join") == 0) {
                rt_target = "aksum_rt_thread_join";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_atomic_load") == 0) {
                rt_target = "aksum_rt_atomic_load";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_atomic_store") == 0) {
                rt_target = "aksum_rt_atomic_store";
                ret_ty = IR_TY_VOID;
            } else if (strcmp(c, "__ak_atomic_add") == 0) {
                rt_target = "aksum_rt_atomic_add";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_atomic_cas") == 0) {
                rt_target = "aksum_rt_atomic_cas";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_mem_live_bytes") == 0) {
                rt_target = "aksum_rt_mem_live_bytes";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_mem_peak_bytes") == 0) {
                rt_target = "aksum_rt_mem_peak_bytes";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_mem_alloc_count") == 0) {
                rt_target = "aksum_rt_mem_alloc_count";
                ret_ty = IR_TY_I64;
            } else if (strcmp(c, "__ak_mem_free_count") == 0) {
                rt_target = "aksum_rt_mem_free_count";
                ret_ty = IR_TY_I64;
            }

            if (n->as.call.is_async_call) {
                const char *eff_fn = (n->as.call.resolved_callee && n->as.call.resolved_callee[0])
                                         ? n->as.call.resolved_callee : c;
                size_t ac = n->as.call.arg_count;
                IROperand *args = ac > 0 ? (IROperand *)ak_malloc(ac * sizeof(IROperand)) : NULL;
                for (size_t i = 0; i < ac; i++) {
                    args[i] = lower_expr(l, n->as.call.args[i]);
                }
                IROperand args_ptr = op_i64(0, IR_TY_PTR);
                if (ac > 0) {
                    IRInst aa = {0}; aa.opcode = IR_ARG; aa.src1 = op_i64((int64_t)(ac * 8), IR_TY_I64);
                    emit_inst(l, aa);
                    int apt = new_temp(l);
                    args_ptr = op_temp(apt, IR_TY_PTR);
                    IRInst acall = {0};
                    acall.opcode = IR_CALL;
                    acall.dest = op_clone(&args_ptr);
                    acall.call_target = ak_strdup("aksum_rt_alloc");
                    acall.call_argc = 1;
                    emit_inst(l, acall);
                    for (size_t i = 0; i < ac; i++) {
                        IRInst st = {0};
                        st.opcode = IR_STORE;
                        st.dest = op_clone(&args_ptr);
                        st.src1 = op_i64((int64_t)(i * 8), IR_TY_I64);
                        st.src2 = args[i];
                        emit_inst(l, st);
                    }
                    free(args);
                }
                size_t tlen = strlen(eff_fn) + 24;
                char *tname = (char *)ak_malloc(tlen);
                snprintf(tname, tlen, "__ak_async_thunk_%s", eff_fn);
                char *tasm = ir_mangle_func_name(tname);
                free(tname);

                int fnt = new_temp(l);
                IROperand fn_op = op_temp(fnt, IR_TY_PTR);
                IRInst fa = {0};
                fa.opcode = IR_FN_ADDR;
                fa.dest = op_clone(&fn_op);
                fa.call_target = tasm;
                emit_inst(l, fa);

                IRInst a0 = {0}; a0.opcode = IR_ARG; a0.src1 = fn_op; emit_inst(l, a0);
                IRInst a1 = {0}; a1.opcode = IR_ARG; a1.src1 = args_ptr; emit_inst(l, a1);
                int ht = new_temp(l);
                IROperand handle = op_temp(ht, IR_TY_PTR);
                IRInst sp = {0};
                sp.opcode = IR_CALL;
                sp.dest = op_clone(&handle);
                sp.call_target = ak_strdup("aksum_rt_thread_spawn");
                sp.call_argc = 2;
                sp.line = n->line; sp.column = n->column;
                emit_inst(l, sp);
                return handle;
            }

            IROperand *args = n->as.call.arg_count > 0
                                  ? (IROperand *)ak_malloc(n->as.call.arg_count * sizeof(IROperand))
                                  : NULL;
            for (size_t i = 0; i < n->as.call.arg_count; i++) {
                args[i] = lower_expr(l, n->as.call.args[i]);
            }
            for (size_t i = 0; i < n->as.call.arg_count; i++) {
                IRInst a = {0}; a.opcode = IR_ARG; a.src1 = args[i];
                emit_inst(l, a);
            }
            free(args);

            char *target_name = NULL;
            bool is_c_abi = false;
            if (rt_target) {
                target_name = ak_strdup(rt_target);
            } else {
                const ASTNode *fn = semantic_find_func(l->ctx, c);
                if (fn) {
                    ret_ty = dt_to_ir(fn->as.func.return_type);
                    target_name = ir_fn_asm_name(l->ctx, c);
                } else {
                    const ASTNode *xfn = semantic_find_extern(l->ctx, c);
                    if (xfn) {
                        ret_ty = dt_to_ir(xfn->as.func.return_type);
                        target_name = ak_strdup(xfn->as.func.name);
                        is_c_abi = true;
                    } else {
                        ret_ty = dt_to_ir(n->inferred_type);
                        target_name = ir_mangle_func_name(c);
                    }
                }
            }
            int tmp = new_temp(l);
            IROperand dst = op_temp(tmp, ret_ty == IR_TY_VOID ? IR_TY_I64 : ret_ty);
            IRInst call = {0};
            call.opcode = IR_CALL;
            call.dest = op_clone(&dst);
            call.call_target = target_name;
            call.call_argc = (int)n->as.call.arg_count;
            call.is_c_abi = is_c_abi;
            call.line = n->line;
            call.column = n->column;
            emit_inst(l, call);
            return dst;
        }

        default:
            return op_i64(0, IR_TY_I64);
    }
}

static void emit_defers(Lowerer *l) {
    for (size_t i = l->defer_count; i > 0; i--) {
        lower_stmt(l, l->defers[i - 1]);
    }
}

static void lower_stmt(Lowerer *l, const ASTNode *n) {
    if (!n || l->fn->blocks[l->cur_bb].terminated) return;
    switch (n->kind) {
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            l->scope_depth++;
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                if (l->fn->blocks[l->cur_bb].terminated) break;
                lower_stmt(l, n->as.block.statements[i]);
            }
            emit_drops_down_to(l, l->scope_depth, true);
            l->scope_depth--;
            break;

        case AST_VAR_DECL: {
            if (n->as.var_decl.tuple_name_count > 0) {
                IROperand rhs = lower_expr(l, n->as.var_decl.init);
                int tt = new_temp(l);
                IROperand tup = op_temp(tt, IR_TY_STRUCT);
                IRInst mv = {0}; mv.opcode = IR_MOV; mv.dest = op_clone(&tup); mv.src1 = rhs;
                emit_inst(l, mv);

                const TypeDesc *itd = n->inferred_type_desc;
                for (size_t i = 0; i < n->as.var_decl.tuple_name_count; i++) {
                    const TypeDesc *etd = (itd && itd->kind == TYPE_TUPLE && i < itd->param_count)
                                              ? itd->params[i] : NULL;
                    IRType ety = etd ? dt_to_ir(etd->kind) : IR_TY_I64;
                    char *esname = (etd && (etd->kind == TYPE_STRUCT || etd->kind == TYPE_ENUM))
                                       ? typedesc_mangle(etd) : NULL;
                    int slot = alloc_var_slot(l, n->as.var_decl.tuple_names[i], ety, esname);
                    free(esname);

                    IRInst get = {0};
                    get.opcode = IR_STRUCT_GET;
                    get.dest = op_var(n->as.var_decl.tuple_names[i], slot, ety);
                    get.src1 = op_clone(&tup);
                    get.src2 = op_i64((int64_t)i, IR_TY_I64);
                    emit_inst(l, get);
                    register_drop_var(l, n->as.var_decl.tuple_names[i], slot, etd);
                }
                op_free(&tup);
                break;
            }

            IRType ty = dt_to_ir(n->inferred_type);
            if (ty == IR_TY_ARRAY && td_is_fixed_array(n->inferred_type_desc) && raw_stack_mode(l)) {
                ty = IR_TY_PTR;
            }
            const char *sname = n->inferred_struct_name
                                    ? n->inferred_struct_name
                                    : (n->as.var_decl.declared_struct_name
                                           ? n->as.var_decl.declared_struct_name
                                           : (n->as.var_decl.init ? infer_struct_name(l, n->as.var_decl.init) : NULL));
            int slot = alloc_var_slot(l, n->as.var_decl.name, ty, sname);
            IROperand rhs;
            if (n->as.var_decl.init) {
                rhs = lower_expr(l, n->as.var_decl.init);
            } else if (raw_stack_mode(l) && n->inferred_type_desc && td_is_inline_aggregate(l, n->inferred_type_desc)) {
                size_t sz = 1, al = 8;
                semantic_type_layout(l->ctx, n->inferred_type_desc, &sz, &al);
                if (sz == 0) sz = 1;
                int tmp = new_temp(l);
                rhs = op_temp(tmp, ty == IR_TY_STRUCT ? IR_TY_STRUCT : IR_TY_PTR);
                IRInst sa = {0}; sa.opcode = IR_STACK_ALLOC; sa.dest = op_clone(&rhs);
                sa.src1 = op_i64((int64_t)sz, IR_TY_I64);
                sa.src2 = op_i64((int64_t)(al > 0 ? al : 8), IR_TY_I64);
                sa.line = n->line; sa.column = n->column;
                emit_inst(l, sa);
                emit_zero_mem(l, op_clone(&rhs), sz, n->line, n->column);
            } else {
                rhs = op_i64(0, ty);
            }
            IRInst mov = {0};
            mov.opcode = IR_MOV;
            mov.dest = op_var(n->as.var_decl.name, slot, ty);
            mov.src1 = rhs;
            emit_inst(l, mov);
            if (n->as.var_decl.init != NULL) {
                register_drop_var(l, n->as.var_decl.name, slot, n->inferred_type_desc);
            }
            break;
        }

        case AST_ASSIGN: {
            IROperand rhs = lower_expr(l, n->as.assign.expr);
            if (n->as.assign.target_kind == ASSIGN_TARGET_VAR) {
                LowerVar *v = lookup_var(l, n->as.assign.var_name);
                int gid = !v ? lookup_global(l->mod, n->as.assign.var_name) : -1;
                if (gid >= 0) {
                    const IRGlobal *g = &l->mod->globals[gid];
                    if (g->is_static_data && g->byte_size > 0 &&
                        (g->type == IR_TY_ARRAY ||
                         (n->as.assign.expr && find_c_struct_for_td(l, n->as.assign.expr->inferred_type_desc) != NULL)) &&
                        n->as.assign.op == TOKEN_EQUAL) {
                        int pt = new_temp(l);
                        IROperand dstp = op_temp(pt, IR_TY_PTR);
                        IRInst ga = {0}; ga.opcode = IR_GLOBAL_ADDR; ga.dest = op_clone(&dstp);
                        ga.src1 = op_i64(gid, IR_TY_I64); ga.line = n->line; ga.column = n->column;
                        emit_inst(l, ga);
                        emit_inline_memcpy(l, dstp, rhs, g->byte_size, n->line, n->column);
                        break;
                    }
                    IRType gty = g->type;
                    if (gty == IR_TY_VOID) gty = rhs.type != IR_TY_VOID ? rhs.type : IR_TY_I64;
                    IROperand val = rhs;
                    if (n->as.assign.op != TOKEN_EQUAL) {
                        int ct = new_temp(l);
                        IROperand cur = op_temp(ct, gty);
                        IRInst gg = {0};
                        gg.opcode = IR_GLOBAL_GET;
                        gg.dest = op_clone(&cur);
                        gg.src1 = op_i64(gid, IR_TY_I64);
                        gg.line = n->line; gg.column = n->column;
                        emit_inst(l, gg);

                        bool is_flt = ir_type_is_float(gty);
                        bool is_uns = ir_type_is_unsigned(gty);
                        IROpcode irop = IR_ADD;
                        if (n->as.assign.op == TOKEN_MINUS_EQUAL) irop = is_flt ? IR_FSUB : IR_SUB;
                        else if (n->as.assign.op == TOKEN_STAR_EQUAL) irop = is_flt ? IR_FMUL : IR_MUL;
                        else if (n->as.assign.op == TOKEN_SLASH_EQUAL) irop = is_flt ? IR_FDIV : (is_uns ? IR_UDIV : IR_DIV);
                        else if (is_flt) irop = IR_FADD;
                        else if (gty == IR_TY_STR) irop = IR_STR_CONCAT;

                        int rt = new_temp(l);
                        val = op_temp(rt, gty);
                        IRInst bin = {0};
                        bin.opcode = irop;
                        bin.dest = op_clone(&val);
                        bin.src1 = cur;
                        bin.src2 = rhs;
                        emit_inst(l, bin);
                    }
                    IRInst gs = {0};
                    gs.opcode = IR_GLOBAL_SET;
                    gs.src1 = op_i64(gid, IR_TY_I64);
                    gs.src2 = val;
                    gs.line = n->line; gs.column = n->column;
                    emit_inst(l, gs);
                    break;
                }
                if (v && n->as.assign.op == TOKEN_EQUAL &&
                    n->as.assign.expr && td_is_inline_aggregate(l, n->as.assign.expr->inferred_type_desc) &&
                    raw_stack_mode(l)) {
                    size_t sz = 0, al = 1;
                    semantic_type_layout(l->ctx, n->as.assign.expr->inferred_type_desc, &sz, &al);
                    if (sz > 0) {
                        IROperand dstp = op_var(n->as.assign.var_name, v->slot_id, v->type);
                        emit_inline_memcpy(l, dstp, rhs, sz, n->line, n->column);
                        break;
                    }
                }
                IRType ty = v ? v->type : IR_TY_I64;
                int slot = v ? v->slot_id : alloc_var_slot(l, n->as.assign.var_name, ty, NULL);
                IROperand dst = op_var(n->as.assign.var_name, slot, ty);
                if (n->as.assign.op == TOKEN_EQUAL) {
                    DropVar *dv = find_drop_var_by_slot(l, slot);
                    if (dv) emit_drop_one(l, dv, true);
                    IRInst mov = {0}; mov.opcode = IR_MOV; mov.dest = dst; mov.src1 = rhs;
                    emit_inst(l, mov);
                    if (dv) {
                        IRInst setf = {0};
                        setf.opcode = IR_MOV;
                        setf.dest = op_var("__drop_flag", dv->flag_slot, IR_TY_I64);
                        setf.src1 = op_i64(1, IR_TY_I64);
                        emit_inst(l, setf);
                    }
                } else {
                    bool is_flt = ir_type_is_float(ty);
                    bool is_uns = ir_type_is_unsigned(ty);
                    IROpcode irop = IR_ADD;
                    if (n->as.assign.op == TOKEN_MINUS_EQUAL) irop = is_flt ? IR_FSUB : IR_SUB;
                    else if (n->as.assign.op == TOKEN_STAR_EQUAL) irop = is_flt ? IR_FMUL : IR_MUL;
                    else if (n->as.assign.op == TOKEN_SLASH_EQUAL) irop = is_flt ? IR_FDIV : (is_uns ? IR_UDIV : IR_DIV);
                    else if (is_flt) irop = IR_FADD;
                    else if (ty == IR_TY_STR) irop = IR_STR_CONCAT;

                    IRInst bin = {0};
                    bin.opcode = irop;
                    bin.dest = op_clone(&dst);
                    bin.src1 = dst;
                    bin.src2 = rhs;
                    emit_inst(l, bin);
                }
            } else if (n->as.assign.target_kind == ASSIGN_TARGET_INDEX) {
                IROperand arr = lower_expr(l, n->as.assign.target_obj);
                IROperand idx = lower_expr(l, n->as.assign.target_index);
                const TypeDesc *obj_td = n->as.assign.target_obj->inferred_type_desc;
                if (obj_td && obj_td->kind == TYPE_REF && obj_td->inner &&
                    td_is_fixed_array(obj_td->inner) && raw_stack_mode(l)) {
                    int dt = new_temp(l);
                    IROperand deref = op_temp(dt, IR_TY_PTR);
                    IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&deref);
                    ld.src1 = arr; ld.src2 = op_i64(0, IR_TY_I64);
                    emit_inst(l, ld);
                    arr = deref;
                    obj_td = obj_td->inner;
                }
                bool is_ptr_idx = (obj_td && obj_td->kind == TYPE_PTR);
                bool is_raw_arr = (obj_td && td_is_fixed_array(obj_td) &&
                                   (raw_stack_mode(l) || arr.type == IR_TY_PTR));
                if (is_ptr_idx || is_raw_arr) {
                    const TypeDesc *etd = obj_td->inner;
                    size_t esz = 1, eal = 1;
                    if (etd && etd->kind != TYPE_VOID) semantic_type_layout(l->ctx, etd, &esz, &eal);
                    size_t stride = is_raw_arr ? ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1)
                                               : (esz > 0 ? esz : 1);
                    IROperand off_op = idx;
                    if (stride != 1) {
                        int ot = new_temp(l);
                        off_op = op_temp(ot, IR_TY_I64);
                        IRInst mul = {0}; mul.opcode = IR_MUL; mul.dest = op_clone(&off_op);
                        mul.src1 = idx; mul.src2 = op_i64((int64_t)stride, IR_TY_I64);
                        emit_inst(l, mul);
                    }
                    if (td_is_inline_aggregate(l, etd) && n->as.assign.op == TOKEN_EQUAL) {
                        int pt = new_temp(l);
                        IROperand dstp = op_temp(pt, IR_TY_PTR);
                        IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dstp);
                        add.src1 = arr; add.src2 = off_op;
                        emit_inst(l, add);
                        emit_inline_memcpy(l, dstp, rhs, esz, n->line, n->column);
                        break;
                    }
                    IRType ety = etd ? dt_to_ir(etd->kind) : rhs.type;
                    if (ety == IR_TY_VOID) ety = IR_TY_I64;
                    IROperand val = rhs;
                    if (n->as.assign.op != TOKEN_EQUAL) {
                        int cur_t = new_temp(l);
                        IROperand cur_op = op_temp(cur_t, ety);
                        IRInst ld = {0}; ld.opcode = IR_LOAD; ld.dest = op_clone(&cur_op);
                        ld.src1 = op_clone(&arr); ld.src2 = op_clone(&off_op);
                        ld.line = n->line; ld.column = n->column;
                        emit_inst(l, ld);
                        bool is_flt = ir_type_is_float(ety);
                        bool is_uns = ir_type_is_unsigned(ety);
                        IROpcode irop = IR_ADD;
                        if (n->as.assign.op == TOKEN_MINUS_EQUAL) irop = is_flt ? IR_FSUB : IR_SUB;
                        else if (n->as.assign.op == TOKEN_STAR_EQUAL) irop = is_flt ? IR_FMUL : IR_MUL;
                        else if (n->as.assign.op == TOKEN_SLASH_EQUAL) irop = is_flt ? IR_FDIV : (is_uns ? IR_UDIV : IR_DIV);
                        else if (is_flt) irop = IR_FADD;
                        int res_t = new_temp(l);
                        val = op_temp(res_t, ety);
                        IRInst bin = {0}; bin.opcode = irop; bin.dest = op_clone(&val);
                        bin.src1 = cur_op; bin.src2 = rhs;
                        emit_inst(l, bin);
                    }
                    val.type = ety;
                    IRInst sto = {0}; sto.opcode = IR_STORE; sto.dest = arr;
                    sto.src1 = off_op; sto.src2 = val;
                    sto.line = n->line; sto.column = n->column;
                    emit_inst(l, sto);
                    break;
                }
                IROperand val = rhs;
                if (n->as.assign.op != TOKEN_EQUAL) {
                    int cur_t = new_temp(l);
                    IROperand cur_op = op_temp(cur_t, IR_TY_I64);
                    IRInst get = {0};
                    get.opcode = IR_ARRAY_GET;
                    get.dest = op_clone(&cur_op);
                    get.src1 = op_clone(&arr);
                    get.src2 = op_clone(&idx);
                    emit_inst(l, get);

                    int res_t = new_temp(l);
                    val = op_temp(res_t, IR_TY_I64);
                    IRInst bin = {0};
                    bin.opcode = n->as.assign.op == TOKEN_MINUS_EQUAL ? IR_SUB
                                 : n->as.assign.op == TOKEN_STAR_EQUAL ? IR_MUL
                                 : n->as.assign.op == TOKEN_SLASH_EQUAL ? IR_DIV
                                 : IR_ADD;
                    bin.dest = op_clone(&val);
                    bin.src1 = cur_op;
                    bin.src2 = rhs;
                    emit_inst(l, bin);
                }
                IRInst set = {0};
                set.opcode = IR_ARRAY_SET;
                set.dest = arr;
                set.src1 = idx;
                set.src2 = val;
                emit_inst(l, set);
            } else if (n->as.assign.target_kind == ASSIGN_TARGET_DEREF) {
                IROperand ptr = lower_expr(l, n->as.assign.target_obj);
                const TypeDesc *ptd = n->as.assign.target_obj->inferred_type_desc;
                const ASTNode *cst = (ptd && ptd->kind == TYPE_PTR)
                                         ? find_c_struct_for_td(l, ptd->inner) : NULL;
                if (cst && n->as.assign.op == TOKEN_EQUAL) {
                    size_t sz = 0, al = 1;
                    semantic_type_layout(l->ctx, ptd->inner, &sz, &al);
                    if (sz == 0) sz = 1;
                    if (raw_stack_mode(l)) {
                        emit_inline_memcpy(l, ptr, rhs, sz, n->line, n->column);
                    } else {
                        IRInst m0 = {0}; m0.opcode = IR_ARG; m0.src1 = ptr; emit_inst(l, m0);
                        IRInst m1 = {0}; m1.opcode = IR_ARG; m1.src1 = rhs; emit_inst(l, m1);
                        IRInst m2 = {0}; m2.opcode = IR_ARG; m2.src1 = op_i64((int64_t)sz, IR_TY_I64); emit_inst(l, m2);
                        int mt = new_temp(l);
                        IRInst mc = {0};
                        mc.opcode = IR_CALL;
                        mc.dest = op_temp(mt, IR_TY_PTR);
                        mc.call_target = ak_strdup("aksum_rt_memcpy");
                        mc.call_argc = 3;
                        mc.line = n->line; mc.column = n->column;
                        emit_inst(l, mc);
                    }
                } else {
                    IRType ety = (ptd && ptd->inner) ? dt_to_ir(ptd->inner->kind) : rhs.type;
                    if (ety == IR_TY_VOID) ety = IR_TY_I64;
                    IROperand val = rhs;
                    if (n->as.assign.op != TOKEN_EQUAL) {
                        int cur_t = new_temp(l);
                        IROperand cur_op = op_temp(cur_t, ety);
                        IRInst ld = {0};
                        ld.opcode = IR_LOAD;
                        ld.dest = op_clone(&cur_op);
                        ld.src1 = op_clone(&ptr);
                        ld.src2 = op_i64(0, IR_TY_I64);
                        ld.line = n->line; ld.column = n->column;
                        emit_inst(l, ld);

                        bool is_flt = ir_type_is_float(ety);
                        bool is_uns = ir_type_is_unsigned(ety);
                        IROpcode irop = IR_ADD;
                        if (n->as.assign.op == TOKEN_MINUS_EQUAL) irop = is_flt ? IR_FSUB : IR_SUB;
                        else if (n->as.assign.op == TOKEN_STAR_EQUAL) irop = is_flt ? IR_FMUL : IR_MUL;
                        else if (n->as.assign.op == TOKEN_SLASH_EQUAL) irop = is_flt ? IR_FDIV : (is_uns ? IR_UDIV : IR_DIV);
                        else if (is_flt) irop = IR_FADD;

                        int res_t = new_temp(l);
                        val = op_temp(res_t, ety);
                        IRInst bin = {0};
                        bin.opcode = irop;
                        bin.dest = op_clone(&val);
                        bin.src1 = cur_op;
                        bin.src2 = rhs;
                        emit_inst(l, bin);
                    }
                    val.type = ety;
                    IRInst store = {0};
                    store.opcode = IR_STORE;
                    store.dest = ptr;
                    store.src1 = op_i64(0, IR_TY_I64);
                    store.src2 = val;
                    store.line = n->line; store.column = n->column;
                    emit_inst(l, store);
                }
            } else {
                const ASTNode *base_expr = n->as.assign.target_obj;
                const TypeDesc *cur_td = base_expr->inferred_type_desc;
                if (base_expr->kind == AST_UNARY_OP && base_expr->as.unary.op == TOKEN_STAR &&
                    base_expr->as.unary.operand && base_expr->as.unary.operand->inferred_type == TYPE_PTR) {
                    const TypeDesc *ptd = base_expr->as.unary.operand->inferred_type_desc;
                    if (ptd && ptd->inner && find_c_struct_for_td(l, ptd->inner) != NULL) {
                        base_expr = base_expr->as.unary.operand;
                        cur_td = base_expr->inferred_type_desc;
                    }
                }
                IROperand obj = lower_expr(l, base_expr);
                while (cur_td && (cur_td->kind == TYPE_REF || cur_td->kind == TYPE_PTR)) {
                    if (cur_td->kind == TYPE_PTR && find_c_struct_for_td(l, cur_td->inner) != NULL) {
                        cur_td = cur_td->inner;
                        break;
                    }
                    int dt = new_temp(l);
                    IRType inner_ir = cur_td->inner ? dt_to_ir(cur_td->inner->kind) : IR_TY_I64;
                    if (inner_ir == IR_TY_VOID) inner_ir = IR_TY_I64;
                    IROperand derefed = op_temp(dt, inner_ir);
                    IRInst ld = {0};
                    ld.opcode = IR_LOAD;
                    ld.dest = op_clone(&derefed);
                    ld.src1 = obj;
                    ld.src2 = op_i64(0, IR_TY_I64);
                    emit_inst(l, ld);
                    obj = derefed;
                    cur_td = cur_td->inner;
                }

                char *peeled_sname = (cur_td && (cur_td->kind == TYPE_STRUCT || cur_td->kind == TYPE_ENUM))
                                         ? typedesc_mangle(cur_td) : NULL;
                const char *sname = peeled_sname ? peeled_sname : infer_struct_name(l, base_expr);
                const ASTNode *st = semantic_find_struct(l->ctx, sname);
                free(peeled_sname);

                if (st && semantic_struct_is_c_layout(st)) {
                    size_t foff = 0;
                    const ASTStructField *sf = NULL;
                    semantic_struct_field_layout(l->ctx, st, n->as.assign.target_prop, &foff, &sf);
                    if (sf && sf->type_desc &&
                        (find_c_struct_for_td(l, sf->type_desc) != NULL ||
                         td_is_fixed_array(sf->type_desc)) &&
                        n->as.assign.op == TOKEN_EQUAL) {
                        size_t fsz = 0, fal = 1;
                        semantic_type_layout(l->ctx, sf->type_desc, &fsz, &fal);
                        int pt = new_temp(l);
                        IROperand dstp = op_temp(pt, IR_TY_PTR);
                        IRInst add = {0}; add.opcode = IR_ADD; add.dest = op_clone(&dstp);
                        add.src1 = obj; add.src2 = op_i64((int64_t)foff, IR_TY_I64);
                        emit_inst(l, add);
                        emit_inline_memcpy(l, dstp, rhs, fsz, n->line, n->column);
                        break;
                    }
                    IRType fty = sf ? dt_to_ir(sf->type) : rhs.type;
                    if (fty == IR_TY_VOID) fty = IR_TY_I64;
                    IROperand val = rhs;
                    if (n->as.assign.op != TOKEN_EQUAL) {
                        int cur_t = new_temp(l);
                        IROperand cur_op = op_temp(cur_t, fty);
                        IRInst ld = {0};
                        ld.opcode = IR_LOAD;
                        ld.dest = op_clone(&cur_op);
                        ld.src1 = op_clone(&obj);
                        ld.src2 = op_i64((int64_t)foff, IR_TY_I64);
                        ld.line = n->line; ld.column = n->column;
                        emit_inst(l, ld);

                        bool is_flt = ir_type_is_float(fty);
                        bool is_uns = ir_type_is_unsigned(fty);
                        IROpcode irop = IR_ADD;
                        if (n->as.assign.op == TOKEN_MINUS_EQUAL) irop = is_flt ? IR_FSUB : IR_SUB;
                        else if (n->as.assign.op == TOKEN_STAR_EQUAL) irop = is_flt ? IR_FMUL : IR_MUL;
                        else if (n->as.assign.op == TOKEN_SLASH_EQUAL) irop = is_flt ? IR_FDIV : (is_uns ? IR_UDIV : IR_DIV);
                        else if (is_flt) irop = IR_FADD;

                        int res_t = new_temp(l);
                        val = op_temp(res_t, fty);
                        IRInst bin = {0};
                        bin.opcode = irop;
                        bin.dest = op_clone(&val);
                        bin.src1 = cur_op;
                        bin.src2 = rhs;
                        emit_inst(l, bin);
                    }
                    val.type = fty;
                    IRInst store = {0};
                    store.opcode = IR_STORE;
                    store.dest = obj;
                    store.src1 = op_i64((int64_t)foff, IR_TY_I64);
                    store.src2 = val;
                    store.line = n->line; store.column = n->column;
                    emit_inst(l, store);
                    break;
                }

                int fidx = st ? semantic_struct_field_index(st, n->as.assign.target_prop, NULL) : 0;
                if (fidx < 0) fidx = 0;

                IROperand val = rhs;
                if (n->as.assign.op != TOKEN_EQUAL) {
                    int cur_t = new_temp(l);
                    IROperand cur_op = op_temp(cur_t, IR_TY_I64);
                    IRInst get = {0};
                    get.opcode = IR_STRUCT_GET;
                    get.dest = op_clone(&cur_op);
                    get.src1 = op_clone(&obj);
                    get.src2 = op_i64(fidx, IR_TY_I64);
                    emit_inst(l, get);

                    int res_t = new_temp(l);
                    val = op_temp(res_t, IR_TY_I64);
                    IRInst bin = {0};
                    bin.opcode = n->as.assign.op == TOKEN_MINUS_EQUAL ? IR_SUB
                                 : n->as.assign.op == TOKEN_STAR_EQUAL ? IR_MUL
                                 : n->as.assign.op == TOKEN_SLASH_EQUAL ? IR_DIV
                                 : IR_ADD;
                    bin.dest = op_clone(&val);
                    bin.src1 = cur_op;
                    bin.src2 = rhs;
                    emit_inst(l, bin);
                }
                IRInst set = {0};
                set.opcode = IR_STRUCT_SET;
                set.dest = obj;
                set.src1 = op_i64(fidx, IR_TY_I64);
                set.src2 = val;
                emit_inst(l, set);
            }
            break;
        }

        case AST_DEFER: {
            if (l->defer_count == l->defer_cap) {
                l->defer_cap = l->defer_cap == 0 ? 8 : l->defer_cap * 2;
                l->defers = (const ASTNode **)ak_realloc(l->defers, l->defer_cap * sizeof(ASTNode *));
            }
            l->defers[l->defer_count++] = n->as.defer.statement;
            break;
        }

        case AST_RETURN: {
            IROperand rv = n->as.ret.expr ? lower_expr(l, n->as.ret.expr) : op_i64(0, IR_TY_I64);
            int tmp = new_temp(l);
            IROperand saved = op_temp(tmp, rv.type);
            IRInst mov = {0}; mov.opcode = IR_MOV; mov.dest = op_clone(&saved); mov.src1 = rv;
            emit_inst(l, mov);

            emit_defers(l);
            emit_drops_down_to(l, 0, false);

            IRInst ret = {0}; ret.opcode = IR_RET; ret.src1 = saved;
            emit_inst(l, ret);
            break;
        }

        case AST_IF: {
            IROperand cond = lower_expr(l, n->as.if_stmt.condition);
            size_t then_bb = new_block(l->fn, "if_then");
            size_t else_bb = n->as.if_stmt.else_branch ? new_block(l->fn, "if_else") : 0;
            size_t end_bb = new_block(l->fn, "if_end");

            IRInst br = {0};
            br.opcode = IR_BR;
            br.src1 = cond;
            br.target_bb = then_bb;
            br.false_bb = n->as.if_stmt.else_branch ? else_bb : end_bb;
            emit_inst(l, br);

            l->cur_bb = then_bb;
            lower_stmt(l, n->as.if_stmt.then_branch);
            if (!l->fn->blocks[l->cur_bb].terminated) {
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = end_bb;
                emit_inst(l, j);
            }

            if (n->as.if_stmt.else_branch) {
                l->cur_bb = else_bb;
                lower_stmt(l, n->as.if_stmt.else_branch);
                if (!l->fn->blocks[l->cur_bb].terminated) {
                    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = end_bb;
                    emit_inst(l, j);
                }
            }

            l->cur_bb = end_bb;
            break;
        }

        case AST_WHILE: {
            size_t cond_bb = new_block(l->fn, "while_cond");
            size_t body_bb = new_block(l->fn, "while_body");
            size_t end_bb = new_block(l->fn, "while_end");

            IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb;
            emit_inst(l, j0);

            l->cur_bb = cond_bb;
            IROperand cond = lower_expr(l, n->as.while_stmt.condition);
            IRInst br = {0}; br.opcode = IR_BR; br.src1 = cond; br.target_bb = body_bb; br.false_bb = end_bb;
            emit_inst(l, br);

            l->break_bbs = (size_t *)ak_realloc(l->break_bbs, (l->loop_depth + 1) * sizeof(size_t));
            l->continue_bbs = (size_t *)ak_realloc(l->continue_bbs, (l->loop_depth + 1) * sizeof(size_t));
            l->loop_scope_depths = (size_t *)ak_realloc(l->loop_scope_depths, (l->loop_depth + 1) * sizeof(size_t));
            l->break_bbs[l->loop_depth] = end_bb;
            l->continue_bbs[l->loop_depth] = cond_bb;
            l->loop_scope_depths[l->loop_depth] = l->scope_depth;
            l->loop_depth++;

            l->cur_bb = body_bb;
            lower_stmt(l, n->as.while_stmt.body);
            if (!l->fn->blocks[l->cur_bb].terminated) {
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = cond_bb;
                emit_inst(l, j);
            }

            l->loop_depth--;
            l->cur_bb = end_bb;
            break;
        }

        case AST_FOR: {
            l->scope_depth++;
            if (n->as.for_stmt.init) lower_stmt(l, n->as.for_stmt.init);
            size_t cond_bb = new_block(l->fn, "for_cond");
            size_t body_bb = new_block(l->fn, "for_body");
            size_t upd_bb = new_block(l->fn, "for_upd");
            size_t end_bb = new_block(l->fn, "for_end");

            IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb;
            emit_inst(l, j0);

            l->cur_bb = cond_bb;
            if (n->as.for_stmt.condition) {
                IROperand cond = lower_expr(l, n->as.for_stmt.condition);
                IRInst br = {0}; br.opcode = IR_BR; br.src1 = cond; br.target_bb = body_bb; br.false_bb = end_bb;
                emit_inst(l, br);
            } else {
                IRInst j1 = {0}; j1.opcode = IR_JMP; j1.target_bb = body_bb;
                emit_inst(l, j1);
            }

            l->break_bbs = (size_t *)ak_realloc(l->break_bbs, (l->loop_depth + 1) * sizeof(size_t));
            l->continue_bbs = (size_t *)ak_realloc(l->continue_bbs, (l->loop_depth + 1) * sizeof(size_t));
            l->loop_scope_depths = (size_t *)ak_realloc(l->loop_scope_depths, (l->loop_depth + 1) * sizeof(size_t));
            l->break_bbs[l->loop_depth] = end_bb;
            l->continue_bbs[l->loop_depth] = upd_bb;
            l->loop_scope_depths[l->loop_depth] = l->scope_depth;
            l->loop_depth++;

            l->cur_bb = body_bb;
            lower_stmt(l, n->as.for_stmt.body);
            if (!l->fn->blocks[l->cur_bb].terminated) {
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = upd_bb;
                emit_inst(l, j);
            }

            l->cur_bb = upd_bb;
            if (n->as.for_stmt.update) lower_stmt(l, n->as.for_stmt.update);
            if (!l->fn->blocks[l->cur_bb].terminated) {
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = cond_bb;
                emit_inst(l, j);
            }

            l->loop_depth--;
            l->cur_bb = end_bb;
            emit_drops_down_to(l, l->scope_depth, true);
            l->scope_depth--;
            break;
        }

        case AST_FOR_IN: {
            int var_slot = alloc_var_slot(l, n->as.for_in.variable, IR_TY_I64, NULL);
            if (n->as.for_in.range_end) {
                IROperand s = lower_expr(l, n->as.for_in.iterable);
                IROperand e = lower_expr(l, n->as.for_in.range_end);
                int end_slot = alloc_var_slot(l, "__forin_end", IR_TY_I64, NULL);

                IRInst m1 = {0}; m1.opcode = IR_MOV;
                m1.dest = op_var(n->as.for_in.variable, var_slot, IR_TY_I64); m1.src1 = s;
                emit_inst(l, m1);

                IRInst m2 = {0}; m2.opcode = IR_MOV;
                m2.dest = op_var("__forin_end", end_slot, IR_TY_I64); m2.src1 = e;
                emit_inst(l, m2);

                size_t cond_bb = new_block(l->fn, "forin_cond");
                size_t body_bb = new_block(l->fn, "forin_body");
                size_t upd_bb = new_block(l->fn, "forin_upd");
                size_t end_bb = new_block(l->fn, "forin_end");

                IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb;
                emit_inst(l, j0);

                l->cur_bb = cond_bb;
                int ct = new_temp(l);
                IROperand cmp_res = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0};
                cmp.opcode = n->as.for_in.inclusive ? IR_LTE : IR_LT;
                cmp.dest = op_clone(&cmp_res);
                cmp.src1 = op_var(n->as.for_in.variable, var_slot, IR_TY_I64);
                cmp.src2 = op_var("__forin_end", end_slot, IR_TY_I64);
                emit_inst(l, cmp);
                IRInst br = {0}; br.opcode = IR_BR; br.src1 = cmp_res; br.target_bb = body_bb; br.false_bb = end_bb;
                emit_inst(l, br);

                l->break_bbs = (size_t *)ak_realloc(l->break_bbs, (l->loop_depth + 1) * sizeof(size_t));
                l->continue_bbs = (size_t *)ak_realloc(l->continue_bbs, (l->loop_depth + 1) * sizeof(size_t));
                l->loop_scope_depths = (size_t *)ak_realloc(l->loop_scope_depths, (l->loop_depth + 1) * sizeof(size_t));
                l->break_bbs[l->loop_depth] = end_bb;
                l->continue_bbs[l->loop_depth] = upd_bb;
                l->loop_scope_depths[l->loop_depth] = l->scope_depth;
                l->loop_depth++;

                l->cur_bb = body_bb;
                lower_stmt(l, n->as.for_in.body);
                if (!l->fn->blocks[l->cur_bb].terminated) {
                    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = upd_bb;
                    emit_inst(l, j);
                }

                l->cur_bb = upd_bb;
                IRInst inc = {0};
                inc.opcode = IR_ADD;
                inc.dest = op_var(n->as.for_in.variable, var_slot, IR_TY_I64);
                inc.src1 = op_var(n->as.for_in.variable, var_slot, IR_TY_I64);
                inc.src2 = op_i64(1, IR_TY_I64);
                emit_inst(l, inc);
                IRInst jloop = {0}; jloop.opcode = IR_JMP; jloop.target_bb = cond_bb;
                emit_inst(l, jloop);

                l->loop_depth--;
                l->cur_bb = end_bb;
            } else {
                const TypeDesc *it_td = n->as.for_in.iterable->inferred_type_desc;
                IROperand arr = lower_expr(l, n->as.for_in.iterable);
                bool is_raw_arr = (it_td && td_is_fixed_array(it_td) &&
                                   (raw_stack_mode(l) || arr.type == IR_TY_PTR));
                if (is_raw_arr) {
                    const TypeDesc *etd = it_td->inner;
                    size_t esz = 8, eal = 8;
                    if (etd) semantic_type_layout(l->ctx, etd, &esz, &eal);
                    size_t stride = ir_align_up(esz > 0 ? esz : 1, eal > 0 ? eal : 1);
                    IRType vty = etd ? dt_to_ir(etd->kind) : IR_TY_I64;
                    if (vty == IR_TY_VOID) vty = IR_TY_I64;
                    var_slot = alloc_var_slot(l, n->as.for_in.variable, vty, NULL);
                    int arr_slot = alloc_var_slot(l, "__forin_arr", IR_TY_PTR, NULL);
                    int idx_slot = alloc_var_slot(l, "__forin_idx", IR_TY_I64, NULL);

                    IRInst ma = {0}; ma.opcode = IR_MOV;
                    ma.dest = op_var("__forin_arr", arr_slot, IR_TY_PTR); ma.src1 = arr;
                    emit_inst(l, ma);
                    IRInst mi = {0}; mi.opcode = IR_MOV;
                    mi.dest = op_var("__forin_idx", idx_slot, IR_TY_I64); mi.src1 = op_i64(0, IR_TY_I64);
                    emit_inst(l, mi);

                    size_t cond_bb = new_block(l->fn, "forarr_cond");
                    size_t body_bb = new_block(l->fn, "forarr_body");
                    size_t upd_bb = new_block(l->fn, "forarr_upd");
                    size_t end_bb = new_block(l->fn, "forarr_end");
                    IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb; emit_inst(l, j0);

                    l->cur_bb = cond_bb;
                    int ct = new_temp(l);
                    IROperand cmp_res = op_temp(ct, IR_TY_BOOL);
                    IRInst cmp = {0}; cmp.opcode = IR_LT; cmp.dest = op_clone(&cmp_res);
                    cmp.src1 = op_var("__forin_idx", idx_slot, IR_TY_I64);
                    cmp.src2 = op_i64((int64_t)it_td->array_len, IR_TY_I64);
                    emit_inst(l, cmp);
                    IRInst br = {0}; br.opcode = IR_BR; br.src1 = cmp_res; br.target_bb = body_bb; br.false_bb = end_bb;
                    emit_inst(l, br);

                    l->break_bbs = (size_t *)ak_realloc(l->break_bbs, (l->loop_depth + 1) * sizeof(size_t));
                    l->continue_bbs = (size_t *)ak_realloc(l->continue_bbs, (l->loop_depth + 1) * sizeof(size_t));
                    l->loop_scope_depths = (size_t *)ak_realloc(l->loop_scope_depths, (l->loop_depth + 1) * sizeof(size_t));
                    l->break_bbs[l->loop_depth] = end_bb;
                    l->continue_bbs[l->loop_depth] = upd_bb;
                    l->loop_scope_depths[l->loop_depth] = l->scope_depth;
                    l->loop_depth++;

                    l->cur_bb = body_bb;
                    IROperand off_op;
                    if (stride == 1) {
                        off_op = op_var("__forin_idx", idx_slot, IR_TY_I64);
                    } else {
                        int ot = new_temp(l);
                        off_op = op_temp(ot, IR_TY_I64);
                        IRInst mul = {0}; mul.opcode = IR_MUL; mul.dest = op_clone(&off_op);
                        mul.src1 = op_var("__forin_idx", idx_slot, IR_TY_I64);
                        mul.src2 = op_i64((int64_t)stride, IR_TY_I64);
                        emit_inst(l, mul);
                    }
                    if (td_is_inline_aggregate(l, etd)) {
                        IRInst add = {0}; add.opcode = IR_ADD;
                        add.dest = op_var(n->as.for_in.variable, var_slot, vty);
                        add.src1 = op_var("__forin_arr", arr_slot, IR_TY_PTR);
                        add.src2 = off_op;
                        emit_inst(l, add);
                    } else {
                        IRInst ld = {0}; ld.opcode = IR_LOAD;
                        ld.dest = op_var(n->as.for_in.variable, var_slot, vty);
                        ld.src1 = op_var("__forin_arr", arr_slot, IR_TY_PTR);
                        ld.src2 = off_op;
                        emit_inst(l, ld);
                    }

                    lower_stmt(l, n->as.for_in.body);
                    if (!l->fn->blocks[l->cur_bb].terminated) {
                        IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = upd_bb;
                        emit_inst(l, j);
                    }

                    l->cur_bb = upd_bb;
                    IRInst inc = {0}; inc.opcode = IR_ADD;
                    inc.dest = op_var("__forin_idx", idx_slot, IR_TY_I64);
                    inc.src1 = op_var("__forin_idx", idx_slot, IR_TY_I64);
                    inc.src2 = op_i64(1, IR_TY_I64);
                    emit_inst(l, inc);
                    IRInst jloop = {0}; jloop.opcode = IR_JMP; jloop.target_bb = cond_bb;
                    emit_inst(l, jloop);

                    l->loop_depth--;
                    l->cur_bb = end_bb;
                    break;
                }
                int arr_slot = alloc_var_slot(l, "__forin_arr", IR_TY_ARRAY, NULL);
                int idx_slot = alloc_var_slot(l, "__forin_idx", IR_TY_I64, NULL);
                int len_slot = alloc_var_slot(l, "__forin_len", IR_TY_I64, NULL);

                IRInst ma = {0}; ma.opcode = IR_MOV;
                ma.dest = op_var("__forin_arr", arr_slot, IR_TY_ARRAY); ma.src1 = arr;
                emit_inst(l, ma);

                IRInst mi = {0}; mi.opcode = IR_MOV;
                mi.dest = op_var("__forin_idx", idx_slot, IR_TY_I64); mi.src1 = op_i64(0, IR_TY_I64);
                emit_inst(l, mi);

                IRInst alen_arg = {0}; alen_arg.opcode = IR_ARG;
                alen_arg.src1 = op_var("__forin_arr", arr_slot, IR_TY_ARRAY);
                emit_inst(l, alen_arg);
                IRInst alen_call = {0}; alen_call.opcode = IR_CALL;
                alen_call.dest = op_var("__forin_len", len_slot, IR_TY_I64);
                alen_call.call_target = ak_strdup("aksum_rt_array_len");
                alen_call.call_argc = 1;
                emit_inst(l, alen_call);

                size_t cond_bb = new_block(l->fn, "forarr_cond");
                size_t body_bb = new_block(l->fn, "forarr_body");
                size_t upd_bb = new_block(l->fn, "forarr_upd");
                size_t end_bb = new_block(l->fn, "forarr_end");

                IRInst j0 = {0}; j0.opcode = IR_JMP; j0.target_bb = cond_bb;
                emit_inst(l, j0);

                l->cur_bb = cond_bb;
                int ct = new_temp(l);
                IROperand cmp_res = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0}; cmp.opcode = IR_LT; cmp.dest = op_clone(&cmp_res);
                cmp.src1 = op_var("__forin_idx", idx_slot, IR_TY_I64);
                cmp.src2 = op_var("__forin_len", len_slot, IR_TY_I64);
                emit_inst(l, cmp);
                IRInst br = {0}; br.opcode = IR_BR; br.src1 = cmp_res; br.target_bb = body_bb; br.false_bb = end_bb;
                emit_inst(l, br);

                l->break_bbs = (size_t *)ak_realloc(l->break_bbs, (l->loop_depth + 1) * sizeof(size_t));
                l->continue_bbs = (size_t *)ak_realloc(l->continue_bbs, (l->loop_depth + 1) * sizeof(size_t));
                l->loop_scope_depths = (size_t *)ak_realloc(l->loop_scope_depths, (l->loop_depth + 1) * sizeof(size_t));
                l->break_bbs[l->loop_depth] = end_bb;
                l->continue_bbs[l->loop_depth] = upd_bb;
                l->loop_scope_depths[l->loop_depth] = l->scope_depth;
                l->loop_depth++;

                l->cur_bb = body_bb;
                IRInst get = {0}; get.opcode = IR_ARRAY_GET;
                get.dest = op_var(n->as.for_in.variable, var_slot, IR_TY_I64);
                get.src1 = op_var("__forin_arr", arr_slot, IR_TY_ARRAY);
                get.src2 = op_var("__forin_idx", idx_slot, IR_TY_I64);
                emit_inst(l, get);

                lower_stmt(l, n->as.for_in.body);
                if (!l->fn->blocks[l->cur_bb].terminated) {
                    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = upd_bb;
                    emit_inst(l, j);
                }

                l->cur_bb = upd_bb;
                IRInst inc = {0}; inc.opcode = IR_ADD;
                inc.dest = op_var("__forin_idx", idx_slot, IR_TY_I64);
                inc.src1 = op_var("__forin_idx", idx_slot, IR_TY_I64);
                inc.src2 = op_i64(1, IR_TY_I64);
                emit_inst(l, inc);
                IRInst jloop = {0}; jloop.opcode = IR_JMP; jloop.target_bb = cond_bb;
                emit_inst(l, jloop);

                l->loop_depth--;
                l->cur_bb = end_bb;
            }
            break;
        }

        case AST_SWITCH: {
            IROperand disc = lower_expr(l, n->as.switch_stmt.discriminant);
            int dslot = alloc_var_slot(l, "__sw_disc", disc.type, NULL);
            IRInst ms = {0}; ms.opcode = IR_MOV;
            ms.dest = op_var("__sw_disc", dslot, disc.type); ms.src1 = disc;
            emit_inst(l, ms);

            size_t end_bb = new_block(l->fn, "sw_end");
            size_t count = n->as.switch_stmt.case_count;
            size_t *case_bbs = count > 0 ? (size_t *)ak_malloc(count * sizeof(size_t)) : NULL;
            size_t default_bb = end_bb;
            bool has_default = false;

            for (size_t i = 0; i < count; i++) {
                case_bbs[i] = new_block(l->fn, n->as.switch_stmt.cases[i].value ? "sw_case" : "sw_def");
                if (!n->as.switch_stmt.cases[i].value) {
                    default_bb = case_bbs[i];
                    has_default = true;
                }
            }

            for (size_t i = 0; i < count; i++) {
                if (!n->as.switch_stmt.cases[i].value) continue;
                IROperand cv = lower_expr(l, n->as.switch_stmt.cases[i].value);
                int ct = new_temp(l);
                IROperand eq_op = op_temp(ct, IR_TY_BOOL);
                IRInst cmp = {0}; cmp.opcode = IR_EQ; cmp.dest = op_clone(&eq_op);
                cmp.src1 = op_var("__sw_disc", dslot, disc.type); cmp.src2 = cv;
                emit_inst(l, cmp);

                size_t next_cmp = new_block(l->fn, "sw_next");
                IRInst br = {0}; br.opcode = IR_BR; br.src1 = eq_op;
                br.target_bb = case_bbs[i]; br.false_bb = next_cmp;
                emit_inst(l, br);
                l->cur_bb = next_cmp;
            }

            IRInst jdef = {0}; jdef.opcode = IR_JMP; jdef.target_bb = has_default ? default_bb : end_bb;
            emit_inst(l, jdef);

            for (size_t i = 0; i < count; i++) {
                l->cur_bb = case_bbs[i];
                for (size_t s = 0; s < n->as.switch_stmt.cases[i].stmt_count; s++) {
                    if (l->fn->blocks[l->cur_bb].terminated) break;
                    lower_stmt(l, n->as.switch_stmt.cases[i].statements[s]);
                }
                if (!l->fn->blocks[l->cur_bb].terminated) {
                    IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = end_bb;
                    emit_inst(l, j);
                }
            }

            free(case_bbs);
            l->cur_bb = end_bb;
            break;
        }

        case AST_BREAK:
            if (l->loop_depth > 0) {
                emit_drops_down_to(l, l->loop_scope_depths[l->loop_depth - 1] + 1, false);
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = l->break_bbs[l->loop_depth - 1];
                emit_inst(l, j);
            }
            break;

        case AST_CONTINUE:
            if (l->loop_depth > 0) {
                emit_drops_down_to(l, l->loop_scope_depths[l->loop_depth - 1] + 1, false);
                IRInst j = {0}; j.opcode = IR_JMP; j.target_bb = l->continue_bbs[l->loop_depth - 1];
                emit_inst(l, j);
            }
            break;

        case AST_ASM: {
            const char *p = n->as.inline_asm.code;
            while (p && *p) {
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ';') p++;
                if (!*p) break;
                const char *seg_end = p;
                while (*seg_end && *seg_end != ';' && *seg_end != '\n') seg_end++;
                const char *tok_end = p;
                while (tok_end < seg_end && *tok_end != ' ' && *tok_end != '\t' && *tok_end != '\r') tok_end++;
                size_t len = (size_t)(tok_end - p);
                char mnem[64];
                if (len >= sizeof(mnem)) len = sizeof(mnem) - 1;
                for (size_t i = 0; i < len; i++) {
                    char ch = p[i];
                    mnem[i] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + ('a' - 'A')) : ch;
                }
                mnem[len] = '\0';
                const char *rest = tok_end;
                while (rest < seg_end && (*rest == ' ' || *rest == '\t' || *rest == '\r')) rest++;
                if (strcmp(mnem, "int") == 0) {
                    long vec = strtol(rest, NULL, 0);
                    IRInst a = {0}; a.opcode = IR_ARG; a.src1 = op_i64((int64_t)(vec & 0xff), IR_TY_U8);
                    a.line = n->line; a.column = n->column;
                    emit_inst(l, a);
                    IRInst hw = {0}; hw.opcode = IR_HW_OP; hw.call_target = ak_strdup("int");
                    hw.call_argc = 1; hw.line = n->line; hw.column = n->column;
                    emit_inst(l, hw);
                } else {
                    IRInst hw = {0}; hw.opcode = IR_HW_OP; hw.call_target = ak_strdup(mnem);
                    hw.call_argc = 0; hw.line = n->line; hw.column = n->column;
                    emit_inst(l, hw);
                }
                p = *seg_end ? seg_end + 1 : seg_end;
            }
            break;
        }

        case AST_STATIC_ASSERT:
            break;

        default: {
            IROperand unused = lower_expr(l, n);
            op_free(&unused);
            break;
        }
    }
}

static void lower_function_with_prog(IRModule *mod, const SemanticContext *ctx, DiagList *diags,
                                     const ASTNode *fn_ast, const ASTNode *program) {
    if (mod->function_count == mod->function_cap) {
        mod->function_cap = mod->function_cap == 0 ? 8 : mod->function_cap * 2;
        mod->functions = (IRFunction *)ak_realloc(mod->functions, mod->function_cap * sizeof(IRFunction));
    }
    IRFunction *fn = &mod->functions[mod->function_count++];
    memset(fn, 0, sizeof(*fn));

    const char *eff_name = fn_ast->as.func.mangled_override
                               ? fn_ast->as.func.mangled_override
                               : fn_ast->as.func.name;
    fn->name = ak_strdup(eff_name);
    fn->is_no_mangle = fn_ast->as.func.is_no_mangle;
    fn->is_entry = fn_ast->as.func.is_entry;
    fn->is_naked = fn_ast->as.func.is_naked;
    fn->section_name = fn_ast->as.func.section_name ? ak_strdup(fn_ast->as.func.section_name) : NULL;
    fn->align_bytes = fn_ast->as.func.align_bytes;
    fn->asm_name = fn->is_no_mangle ? ak_strdup(eff_name) : ir_mangle_func_name(eff_name);
    fn->export_name = fn_ast->as.func.export_name ? ak_strdup(fn_ast->as.func.export_name) : NULL;
    {
        const char *fn_src = NULL;
        if (program && program->kind == AST_PROGRAM &&
            fn_ast->source_module_id >= 0 &&
            (size_t)fn_ast->source_module_id < program->as.program.module_count &&
            program->as.program.module_paths &&
            program->as.program.module_paths[fn_ast->source_module_id]) {
            fn_src = program->as.program.module_paths[fn_ast->source_module_id];
        } else if (program && program->kind == AST_PROGRAM &&
                   program->as.program.module_count > 0 &&
                   program->as.program.module_paths &&
                   program->as.program.module_paths[program->as.program.module_count - 1]) {
            fn_src = program->as.program.module_paths[program->as.program.module_count - 1];
        } else if (mod->source_file) {
            fn_src = mod->source_file;
        }
        fn->source_file = (fn_src && fn_src[0]) ? ak_strdup(fn_src) : NULL;
    }
    fn->return_type = dt_to_ir(fn_ast->as.func.return_type);
    fn->param_count = (int)fn_ast->as.func.param_count;

    Lowerer l = {0};
    l.mod = mod;
    l.ctx = ctx;
    l.diags = diags;
    l.fn = fn;
    l.cur_bb = new_block(fn, "entry");
    {
        size_t nl = strlen(eff_name);
        l.is_drop_fn = (nl > 6 && strcmp(eff_name + nl - 6, "__drop") == 0);
    }

    if (fn->param_count > 0) {
        fn->param_names = (char **)ak_malloc((size_t)fn->param_count * sizeof(char *));
        fn->param_types = (IRType *)ak_malloc((size_t)fn->param_count * sizeof(IRType));
        fn->param_slots = (int *)ak_malloc((size_t)fn->param_count * sizeof(int));
        for (int i = 0; i < fn->param_count; i++) {
            const ASTParam *p = &fn_ast->as.func.params[i];
            IRType pt = dt_to_ir(p->type);
            char *sname = p->struct_name ? ak_strdup(p->struct_name)
                                         : (p->type_desc && (p->type_desc->kind == TYPE_STRUCT || p->type_desc->kind == TYPE_ENUM)
                                                ? typedesc_mangle(p->type_desc) : NULL);
            int slot = alloc_var_slot(&l, p->name, pt, sname);
            free(sname);
            fn->param_names[i] = ak_strdup(p->name);
            fn->param_types[i] = pt;
            fn->param_slots[i] = slot;
            register_drop_var(&l, p->name, slot, p->type_desc);
        }
    }

    if (program && strcmp(fn->asm_name, "aksum_entry") == 0 && program->as.program.function_count > 0) {
        for (size_t gi = 0; gi < program->as.program.stmt_count; gi++) {
            const ASTNode *st = program->as.program.statements[gi];
            if (!st || st->kind != AST_VAR_DECL || !st->as.var_decl.name) continue;
            int gid = lookup_global(mod, st->as.var_decl.name);
            if (gid < 0 || mod->globals[gid].is_static_data) continue;
            IRType gty = mod->globals[gid].type;
            IROperand rhs = st->as.var_decl.init ? lower_expr(&l, st->as.var_decl.init) : op_i64(0, gty);
            IRInst gs = {0};
            gs.opcode = IR_GLOBAL_SET;
            gs.src1 = op_i64(gid, IR_TY_I64);
            gs.src2 = rhs;
            gs.line = st->line;
            gs.column = st->column;
            emit_inst(&l, gs);
        }
    }

    lower_stmt(&l, fn_ast->as.func.body);

    if (!fn->blocks[l.cur_bb].terminated) {
        emit_defers(&l);
        emit_drops_down_to(&l, 0, true);
        IRInst ret = {0};
        ret.opcode = IR_RET;
        ret.src1 = op_i64(0, IR_TY_I64);
        emit_inst(&l, ret);
    }

    char *orig_asm_name = ak_strdup(fn->asm_name);
    char *orig_eff_name = ak_strdup(eff_name);
    IRType orig_ret = fn->return_type;

    for (size_t i = 0; i < l.drop_count; i++) free(l.drop_vars[i].name);
    free(l.drop_vars);
    for (size_t i = 0; i < l.var_count; i++) {
        free(l.vars[i].name);
        free(l.vars[i].struct_name);
    }
    free(l.vars);
    free(l.break_bbs);
    free(l.continue_bbs);
    free(l.loop_scope_depths);
    free(l.defers);

    if (fn_ast->as.func.is_async) {
        size_t thunk_len = strlen(orig_eff_name) + 24;
        char *thunk_name = (char *)ak_malloc(thunk_len);
        snprintf(thunk_name, thunk_len, "__ak_async_thunk_%s", orig_eff_name);
        char *orig_src_file = fn->source_file ? ak_strdup(fn->source_file) : NULL;

        if (mod->function_count == mod->function_cap) {
            mod->function_cap = mod->function_cap == 0 ? 8 : mod->function_cap * 2;
            mod->functions = (IRFunction *)ak_realloc(mod->functions, mod->function_cap * sizeof(IRFunction));
        }
        IRFunction *tfn = &mod->functions[mod->function_count++];
        memset(tfn, 0, sizeof(*tfn));
        tfn->name = thunk_name;
        tfn->asm_name = ir_mangle_func_name(thunk_name);
        tfn->source_file = orig_src_file;
        tfn->return_type = IR_TY_I64;
        tfn->param_count = 1;
        tfn->param_names = (char **)ak_malloc(sizeof(char *));
        tfn->param_types = (IRType *)ak_malloc(sizeof(IRType));
        tfn->param_slots = (int *)ak_malloc(sizeof(int));

        Lowerer tl = {0};
        tl.mod = mod; tl.ctx = ctx; tl.diags = diags; tl.fn = tfn;
        tl.cur_bb = new_block(tfn, "entry");
        int ap_slot = alloc_var_slot(&tl, "__ak_async_args", IR_TY_PTR, NULL);
        tfn->param_names[0] = ak_strdup("__ak_async_args");
        tfn->param_types[0] = IR_TY_PTR;
        tfn->param_slots[0] = ap_slot;

        size_t pc = fn_ast->as.func.param_count;
        IROperand *pvals = pc > 0 ? (IROperand *)ak_malloc(pc * sizeof(IROperand)) : NULL;
        if (pc > 0) {
            IROperand ap_op = op_var("__ak_async_args", ap_slot, IR_TY_PTR);
            for (size_t i = 0; i < pc; i++) {
                IRType pty = dt_to_ir(fn_ast->as.func.params[i].type);
                if (pty == IR_TY_VOID) pty = IR_TY_I64;
                int tmp = new_temp(&tl);
                pvals[i] = op_temp(tmp, pty);
                IRInst ld = {0};
                ld.opcode = IR_LOAD;
                ld.dest = op_clone(&pvals[i]);
                ld.src1 = op_clone(&ap_op);
                ld.src2 = op_i64((int64_t)(i * 8), IR_TY_I64);
                emit_inst(&tl, ld);
            }
            IRInst fa = {0}; fa.opcode = IR_ARG; fa.src1 = ap_op;
            emit_inst(&tl, fa);
            int ft = new_temp(&tl);
            IRInst fcall = {0};
            fcall.opcode = IR_CALL;
            fcall.dest = op_temp(ft, IR_TY_I64);
            fcall.call_target = ak_strdup("aksum_rt_free");
            fcall.call_argc = 1;
            emit_inst(&tl, fcall);
            for (size_t i = 0; i < pc; i++) {
                IRInst arg = {0}; arg.opcode = IR_ARG; arg.src1 = pvals[i];
                emit_inst(&tl, arg);
            }
            free(pvals);
        }
        int rt = new_temp(&tl);
        IROperand rdst = op_temp(rt, orig_ret == IR_TY_VOID ? IR_TY_I64 : orig_ret);
        IRInst call = {0};
        call.opcode = IR_CALL;
        call.dest = op_clone(&rdst);
        call.call_target = orig_asm_name;
        call.call_argc = (int)pc;
        emit_inst(&tl, call);
        IRInst ret = {0}; ret.opcode = IR_RET; ret.src1 = rdst;
        emit_inst(&tl, ret);
        for (size_t i = 0; i < tl.var_count; i++) {
            free(tl.vars[i].name); free(tl.vars[i].struct_name);
        }
        free(tl.vars);
    } else {
        free(orig_asm_name);
    }
    free(orig_eff_name);
}

static void lower_closure_fn(IRModule *mod, const SemanticContext *ctx, DiagList *diags, const ASTNode *cl_ast) {
    if (mod->function_count == mod->function_cap) {
        mod->function_cap = mod->function_cap == 0 ? 8 : mod->function_cap * 2;
        mod->functions = (IRFunction *)ak_realloc(mod->functions, mod->function_cap * sizeof(IRFunction));
    }
    IRFunction *fn = &mod->functions[mod->function_count++];
    memset(fn, 0, sizeof(*fn));

    fn->name = ak_strdup(cl_ast->as.closure.lifted_fn_name);
    fn->asm_name = ir_mangle_func_name(cl_ast->as.closure.lifted_fn_name);
    fn->return_type = dt_to_ir(cl_ast->as.closure.return_type);
    fn->param_count = (int)cl_ast->as.closure.param_count + 1;

    Lowerer l = {0};
    l.mod = mod;
    l.ctx = ctx;
    l.diags = diags;
    l.fn = fn;
    l.cur_bb = new_block(fn, "entry");

    fn->param_names = (char **)ak_malloc((size_t)fn->param_count * sizeof(char *));
    fn->param_types = (IRType *)ak_malloc((size_t)fn->param_count * sizeof(IRType));
    fn->param_slots = (int *)ak_malloc((size_t)fn->param_count * sizeof(int));

    int env_slot = alloc_var_slot(&l, "__ak_env", IR_TY_STRUCT, NULL);
    fn->param_names[0] = ak_strdup("__ak_env");
    fn->param_types[0] = IR_TY_STRUCT;
    fn->param_slots[0] = env_slot;

    for (size_t i = 0; i < cl_ast->as.closure.param_count; i++) {
        const ASTParam *p = &cl_ast->as.closure.params[i];
        IRType pt = dt_to_ir(p->type);
        char *sname = p->struct_name ? ak_strdup(p->struct_name)
                                     : (p->type_desc && (p->type_desc->kind == TYPE_STRUCT || p->type_desc->kind == TYPE_ENUM)
                                            ? typedesc_mangle(p->type_desc) : NULL);
        int slot = alloc_var_slot(&l, p->name, pt, sname);
        free(sname);
        fn->param_names[i + 1] = ak_strdup(p->name);
        fn->param_types[i + 1] = pt;
        fn->param_slots[i + 1] = slot;
    }

    for (size_t i = 0; i < cl_ast->as.closure.capture_count; i++) {
        const char *cname = cl_ast->as.closure.captures[i];
        IRType cty = dt_to_ir(cl_ast->as.closure.capture_types[i]);
        const char *csn = cl_ast->as.closure.capture_struct_names
                              ? cl_ast->as.closure.capture_struct_names[i] : NULL;
        int cslot = alloc_var_slot(&l, cname, cty, csn);
        IRInst get = {0};
        get.opcode = IR_STRUCT_GET;
        get.dest = op_var(cname, cslot, cty);
        get.src1 = op_var("__ak_env", env_slot, IR_TY_STRUCT);
        get.src2 = op_i64((int64_t)i, IR_TY_I64);
        emit_inst(&l, get);
    }

    lower_stmt(&l, cl_ast->as.closure.body);

    if (!fn->blocks[l.cur_bb].terminated) {
        emit_defers(&l);
        emit_drops_down_to(&l, 0, true);
        IRInst ret = {0};
        ret.opcode = IR_RET;
        ret.src1 = op_i64(0, IR_TY_I64);
        emit_inst(&l, ret);
    }

    for (size_t i = 0; i < l.drop_count; i++) free(l.drop_vars[i].name);
    free(l.drop_vars);
    for (size_t i = 0; i < l.var_count; i++) {
        free(l.vars[i].name);
        free(l.vars[i].struct_name);
    }
    free(l.vars);
    free(l.break_bbs);
    free(l.continue_bbs);
    free(l.loop_scope_depths);
    free(l.defers);
}

IRModule *ir_lower(const ASTNode *program, const SemanticContext *ctx, DiagList *diags) {
    if (!program || program->kind != AST_PROGRAM) return NULL;
    IRModule *mod = (IRModule *)ak_calloc(1, sizeof(IRModule));

    if (program->as.program.function_count > 0) {
        /* Pass 1: register all globals first so forward references / relocs resolve cleanly */
        for (size_t i = 0; i < program->as.program.stmt_count; i++) {
            const ASTNode *st = program->as.program.statements[i];
            if (!st || st->kind != AST_VAR_DECL || !st->as.var_decl.name) continue;
            bool is_static = (st->as.var_decl.section_name != NULL ||
                              st->as.var_decl.is_no_mangle ||
                              st->as.var_decl.align_bytes > 0 ||
                              ctx_raw_stack_mode(ctx));
            size_t bsz = 8, bal = 8;
            if (st->inferred_type_desc) {
                semantic_type_layout(ctx, st->inferred_type_desc, &bsz, &bal);
                if (bsz == 0) bsz = 1;
            }
            uint64_t align_b = st->as.var_decl.align_bytes > 0 ? st->as.var_decl.align_bytes : (uint64_t)bal;
            register_global_full(mod, st->as.var_decl.name, NULL,
                                 dt_to_ir(st->inferred_type),
                                 !st->as.var_decl.is_mutable,
                                 st->as.var_decl.is_no_mangle,
                                 is_static,
                                 st->as.var_decl.section_name,
                                 align_b, bsz);
        }
        /* Pass 2: serialize constant initializers & relocs for static globals */
        for (size_t i = 0; i < program->as.program.stmt_count; i++) {
            const ASTNode *st = program->as.program.statements[i];
            if (!st || st->kind != AST_VAR_DECL || !st->as.var_decl.name) continue;
            int gid = lookup_global(mod, st->as.var_decl.name);
            if (gid < 0) continue;
            IRGlobal *g = &mod->globals[gid];
            if (!g->is_static_data || !st->as.var_decl.init) continue;
            size_t bsz = g->byte_size > 0 ? g->byte_size : 8;
            uint8_t *buf = (uint8_t *)ak_calloc(1, bsz);
            if (!serialize_static_expr(mod, ctx, st->as.var_decl.init, st->inferred_type_desc, buf, 0, bsz, g)) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, st->line, st->column,
                         "Static/bare-metal global '%s' requires a compile-time constant initializer",
                         st->as.var_decl.name);
                free(buf);
                continue;
            }
            bool all_zero = (g->reloc_count == 0);
            for (size_t b = 0; b < bsz && all_zero; b++) {
                if (buf[b] != 0) all_zero = false;
            }
            bool force_progbits = (g->section_name != NULL && strncmp(g->section_name, ".bss", 4) != 0);
            if (all_zero && !force_progbits) {
                free(buf);
            } else {
                g->init_bytes = buf;
            }
        }
    }

    for (size_t i = 0; i < program->as.program.function_count; i++) {
        const ASTNode *fn = program->as.program.functions[i];
        if (fn->as.func.type_param_count > 0) continue;
        lower_function_with_prog(mod, ctx, diags, fn, program);
    }

    if (ctx) {
        for (size_t i = 0; i < ctx->lifted_closure_count; i++) {
            lower_closure_fn(mod, ctx, diags, ctx->lifted_closures[i]);
        }
    }

    if (program->as.program.function_count == 0 && program->as.program.stmt_count > 0) {
        ASTNode synth = {0};
        synth.kind = AST_FUNCTION;
        synth.as.func.name = "ዋና";
        synth.as.func.return_type = TYPE_I64;
        ASTNode blk = {0};
        blk.kind = AST_BLOCK;
        blk.as.block.statements = program->as.program.statements;
        blk.as.block.stmt_count = program->as.program.stmt_count;
        synth.as.func.body = &blk;
        lower_function_with_prog(mod, ctx, diags, &synth, NULL);
    }

    if (program->as.program.extern_fn_count > 0) {
        mod->extern_fn_count = program->as.program.extern_fn_count;
        mod->extern_fns = (IRExternFn *)ak_calloc(mod->extern_fn_count, sizeof(IRExternFn));
        for (size_t i = 0; i < mod->extern_fn_count; i++) {
            const ASTNode *xfn = program->as.program.extern_fns[i];
            mod->extern_fns[i].name = ak_strdup(xfn->as.func.name);
            mod->extern_fns[i].return_type = dt_to_ir(xfn->as.func.return_type);
            mod->extern_fns[i].param_count = (int)xfn->as.func.param_count;
            mod->extern_fns[i].is_variadic = xfn->as.func.is_variadic;
            if (xfn->as.func.param_count > 0) {
                mod->extern_fns[i].param_types = (IRType *)ak_malloc(xfn->as.func.param_count * sizeof(IRType));
                for (size_t p = 0; p < xfn->as.func.param_count; p++) {
                    mod->extern_fns[i].param_types[p] = dt_to_ir(xfn->as.func.params[p].type);
                }
            }
        }
    }

    return mod;
}

void ir_module_free(IRModule *mod) {
    if (!mod) return;
    free(mod->source_file);
    for (size_t i = 0; i < mod->string_count; i++) free(mod->strings[i]);
    free(mod->strings);
    for (size_t i = 0; i < mod->global_count; i++) {
        free(mod->globals[i].name);
        free(mod->globals[i].asm_name);
        free(mod->globals[i].section_name);
        free(mod->globals[i].init_bytes);
        for (size_t r = 0; r < mod->globals[i].reloc_count; r++) {
            free(mod->globals[i].relocs[r].sym_name);
        }
        free(mod->globals[i].relocs);
    }
    free(mod->globals);

    for (size_t i = 0; i < mod->extern_fn_count; i++) {
        free(mod->extern_fns[i].name);
        free(mod->extern_fns[i].param_types);
    }
    free(mod->extern_fns);

    for (size_t f = 0; f < mod->function_count; f++) {
        IRFunction *fn = &mod->functions[f];
        free(fn->name);
        free(fn->asm_name);
        free(fn->export_name);
        free(fn->source_file);
        free(fn->section_name);
        for (int p = 0; p < fn->param_count; p++) free(fn->param_names[p]);
        free(fn->param_names);
        free(fn->param_types);
        free(fn->param_slots);
        for (int l = 0; l < fn->local_count; l++) free(fn->local_names[l]);
        free(fn->local_names);
        for (size_t b = 0; b < fn->block_count; b++) {
            IRBasicBlock *bb = &fn->blocks[b];
            free(bb->label);
            for (size_t k = 0; k < bb->inst_count; k++) {
                op_free(&bb->insts[k].dest);
                op_free(&bb->insts[k].src1);
                op_free(&bb->insts[k].src2);
                for (size_t pi = 0; pi < bb->insts[k].phi_count; pi++) {
                    op_free(&bb->insts[k].phi_args[pi].value);
                }
                free(bb->insts[k].phi_args);
                free(bb->insts[k].call_target);
            }
            free(bb->insts);
            free(bb->preds);
            free(bb->succs);
        }
        free(fn->blocks);
    }
    free(mod->functions);
    free(mod);
}

static void print_op(const IROperand *o) {
    switch (o->kind) {
        case OP_NONE: printf("_"); break;
        case OP_IMM_I64: printf("%lld", (long long)o->as.imm_i64); break;
        case OP_IMM_F64: printf("%g", o->as.imm_f64); break;
        case OP_IMM_STR: printf("@str%zu", o->as.str_id); break;
        case OP_TEMP: printf("t%d", o->as.temp_id); break;
        case OP_VAR: printf("%s#%d", o->as.var.name, o->as.var.slot_id); break;
    }
}

void ir_module_dump(const IRModule *mod) {
    if (!mod) return;
    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        printf("ተግባር %s (%s):\n", fn->name, fn->asm_name);
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            printf("  %s:\n", bb->label);
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                printf("    ");
                switch (ins->opcode) {
                    case IR_MOV: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); break;
                    case IR_PHI:
                        print_op(&ins->dest);
                        printf(" = phi [");
                        for (size_t pi = 0; pi < ins->phi_count; pi++) {
                            if (pi > 0) printf(", ");
                            printf("bb_%zu: ", ins->phi_args[pi].pred_bb);
                            print_op(&ins->phi_args[pi].value);
                        }
                        printf("]");
                        break;
                    case IR_ADD: case IR_FADD: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" + "); print_op(&ins->src2); break;
                    case IR_SUB: case IR_FSUB: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" - "); print_op(&ins->src2); break;
                    case IR_MUL: case IR_FMUL: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" * "); print_op(&ins->src2); break;
                    case IR_DIV: case IR_UDIV: case IR_FDIV: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" / "); print_op(&ins->src2); break;
                    case IR_MOD: case IR_UMOD: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" %% "); print_op(&ins->src2); break;
                    case IR_EQ: case IR_FEQ: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" == "); print_op(&ins->src2); break;
                    case IR_NEQ: case IR_FNEQ: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" != "); print_op(&ins->src2); break;
                    case IR_LT: case IR_ULT: case IR_FLT: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" < "); print_op(&ins->src2); break;
                    case IR_LTE: case IR_ULTE: case IR_FLTE: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" <= "); print_op(&ins->src2); break;
                    case IR_GT: case IR_UGT: case IR_FGT: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" > "); print_op(&ins->src2); break;
                    case IR_GTE: case IR_UGTE: case IR_FGTE: print_op(&ins->dest); printf(" = "); print_op(&ins->src1); printf(" >= "); print_op(&ins->src2); break;
                    case IR_CAST: print_op(&ins->dest); printf(" = cast "); print_op(&ins->src1); break;
                    case IR_ADDR_OF: print_op(&ins->dest); printf(" = addrof "); print_op(&ins->src1); break;
                    case IR_LOAD: print_op(&ins->dest); printf(" = load ["); print_op(&ins->src1); printf(" + "); print_op(&ins->src2); printf("]"); break;
                    case IR_STORE: printf("store ["); print_op(&ins->dest); printf(" + "); print_op(&ins->src1); printf("] = "); print_op(&ins->src2); break;
                    case IR_ARG: printf("param "); print_op(&ins->src1); break;
                    case IR_CALL: print_op(&ins->dest); printf(" = call %s(%d)", ins->call_target, ins->call_argc); break;
                    case IR_CALL_INDIRECT: print_op(&ins->dest); printf(" = call_indirect "); print_op(&ins->src1); printf("(%d)", ins->call_argc); break;
                    case IR_FN_ADDR: print_op(&ins->dest); printf(" = fnaddr %s", ins->call_target); break;
                    case IR_GLOBAL_GET: print_op(&ins->dest); printf(" = global_get "); print_op(&ins->src1); break;
                    case IR_GLOBAL_SET: printf("global_set "); print_op(&ins->src1); printf(" = "); print_op(&ins->src2); break;
                    case IR_PRINT_VAL: printf("print "); print_op(&ins->src1); break;
                    case IR_PRINT_SPACE: printf("print_space"); break;
                    case IR_PRINT_NL: printf("print_nl"); break;
                    case IR_STACK_ALLOC: print_op(&ins->dest); printf(" = stack_alloc "); print_op(&ins->src1); printf(" align "); print_op(&ins->src2); break;
                    case IR_GLOBAL_ADDR: print_op(&ins->dest); printf(" = global_addr "); print_op(&ins->src1); break;
                    case IR_VLOAD: print_op(&ins->dest); printf(" = vload ["); print_op(&ins->src1); printf(" + "); print_op(&ins->src2); printf("]"); break;
                    case IR_VSTORE: printf("vstore ["); print_op(&ins->dest); printf(" + "); print_op(&ins->src1); printf("] = "); print_op(&ins->src2); break;
                    case IR_HW_OP:
                        if (ins->dest.kind != OP_NONE) { print_op(&ins->dest); printf(" = "); }
                        printf("hw_op %s(%d)", ins->call_target ? ins->call_target : "", ins->call_argc);
                        break;
                    case IR_JMP: printf("jmp bb_%zu", ins->target_bb); break;
                    case IR_BR: printf("br "); print_op(&ins->src1); printf(", bb_%zu, bb_%zu", ins->target_bb, ins->false_bb); break;
                    case IR_RET: printf("ret "); print_op(&ins->src1); break;
                    default: printf("op_%d ", ins->opcode); print_op(&ins->dest); break;
                }
                printf("\n");
            }
        }
        printf("ተግባር_ማብቂያ %s\n\n", fn->name);
    }
}
