#include "ir.h"
#include "mem.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static bool is_pure_instruction(IROpcode op) {
    switch (op) {
        case IR_MOV:
        case IR_PHI:
        case IR_ADD: case IR_SUB: case IR_MUL:
        case IR_FADD: case IR_FSUB: case IR_FMUL:
        case IR_BIT_AND: case IR_BIT_OR: case IR_BIT_XOR:
        case IR_SHL: case IR_SHR: case IR_USHR:
        case IR_EQ: case IR_NEQ: case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
        case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE:
        case IR_FEQ: case IR_FNEQ: case IR_FLT: case IR_FLTE: case IR_FGT: case IR_FGTE:
        case IR_NEG: case IR_FNEG: case IR_NOT: case IR_BIT_NOT:
        case IR_CAST:
        case IR_FN_ADDR:
            return true;
        default:
            /* Never eliminate DIV/UDIV/MOD/UMOD, FDIV, CALL, CALL_INDIRECT, PRINT_*, ARRAY_*, STRUCT_* */
            return false;
    }
}

static bool inst_writes_dest_op(const IRInst *ins) {
    switch (ins->opcode) {
        case IR_STORE:
        case IR_VSTORE:
        case IR_ARRAY_SET:
        case IR_STRUCT_SET:
        case IR_GLOBAL_SET:
        case IR_ARG:
        case IR_PRINT_VAL:
        case IR_PRINT_SPACE:
        case IR_PRINT_NL:
        case IR_JMP:
        case IR_BR:
        case IR_RET:
            return false;
        default:
            return ins->dest.kind == OP_TEMP || ins->dest.kind == OP_VAR;
    }
}

static bool inst_reads_dest_op(IROpcode op) {
    return op == IR_STORE || op == IR_VSTORE || op == IR_ARRAY_SET || op == IR_STRUCT_SET;
}

static void free_operand_var(IROperand *o) {
    if (o && o->kind == OP_VAR) {
        free(o->as.var.name);
        o->as.var.name = NULL;
    }
}

static void free_inst_fields(IRInst *ins) {
    if (!ins) return;
    free_operand_var(&ins->dest);
    free_operand_var(&ins->src1);
    free_operand_var(&ins->src2);
    for (size_t i = 0; i < ins->phi_count; i++) {
        free_operand_var(&ins->phi_args[i].value);
    }
    free(ins->phi_args);
    ins->phi_args = NULL;
    ins->phi_count = 0;
    free(ins->call_target);
    ins->call_target = NULL;
}

static IROperand clone_operand_exact(const IROperand *o) {
    IROperand r = *o;
    if (r.kind == OP_VAR && r.as.var.name) {
        r.as.var.name = ak_strdup(r.as.var.name);
    }
    return r;
}

static IROperand clone_operand_remap(const IROperand *o, int slot_off, int temp_off) {
    IROperand r = *o;
    if (r.kind == OP_VAR) {
        r.as.var.name = r.as.var.name ? ak_strdup(r.as.var.name) : NULL;
        r.as.var.slot_id += slot_off;
    } else if (r.kind == OP_TEMP) {
        r.as.temp_id += temp_off;
    }
    return r;
}

static int64_t normalize_const_width(int64_t v, IRType ty) {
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

static bool eval_const_i64(IROpcode op, IRType dest_ty, int64_t a, int64_t b, int64_t *out) {
    int64_t r = 0;
    switch (op) {
        case IR_ADD: r = (int64_t)((uint64_t)a + (uint64_t)b); break;
        case IR_SUB: r = (int64_t)((uint64_t)a - (uint64_t)b); break;
        case IR_MUL: r = (int64_t)((uint64_t)a * (uint64_t)b); break;
        case IR_DIV:
            if (b == 0 || (a == INT64_MIN && b == -1)) return false;
            r = a / b;
            break;
        case IR_MOD:
            if (b == 0 || (a == INT64_MIN && b == -1)) return false;
            r = a % b;
            break;
        case IR_UDIV:
            if (b == 0) return false;
            r = (int64_t)((uint64_t)a / (uint64_t)b);
            break;
        case IR_UMOD:
            if (b == 0) return false;
            r = (int64_t)((uint64_t)a % (uint64_t)b);
            break;
        case IR_BIT_AND: r = a & b; break;
        case IR_BIT_OR:  r = a | b; break;
        case IR_BIT_XOR: r = a ^ b; break;
        case IR_SHL:
            if (b < 0 || b >= 64) return false;
            r = (int64_t)((uint64_t)a << b);
            break;
        case IR_SHR:
            if (b < 0 || b >= 64) return false;
            r = a >> b;
            break;
        case IR_USHR:
            if (b < 0 || b >= 64) return false;
            r = (int64_t)((uint64_t)a >> b);
            break;
        case IR_EQ:   r = (a == b) ? 1 : 0; break;
        case IR_NEQ:  r = (a != b) ? 1 : 0; break;
        case IR_LT:   r = (a < b) ? 1 : 0; break;
        case IR_LTE:  r = (a <= b) ? 1 : 0; break;
        case IR_GT:   r = (a > b) ? 1 : 0; break;
        case IR_GTE:  r = (a >= b) ? 1 : 0; break;
        case IR_ULT:  r = ((uint64_t)a < (uint64_t)b) ? 1 : 0; break;
        case IR_ULTE: r = ((uint64_t)a <= (uint64_t)b) ? 1 : 0; break;
        case IR_UGT:  r = ((uint64_t)a > (uint64_t)b) ? 1 : 0; break;
        case IR_UGTE: r = ((uint64_t)a >= (uint64_t)b) ? 1 : 0; break;
        default: return false;
    }
    *out = normalize_const_width(r, dest_ty);
    return true;
}

static bool eval_const_f64(IROpcode op, IRType ty, double a, double b,
                           double *out_f, int64_t *out_i, bool *out_is_cmp) {
    *out_is_cmp = false;
    if (ty == IR_TY_F32) {
        a = (double)(float)a;
        b = (double)(float)b;
    }
    switch (op) {
        case IR_FADD: *out_f = (ty == IR_TY_F32) ? (double)((float)a + (float)b) : (a + b); return true;
        case IR_FSUB: *out_f = (ty == IR_TY_F32) ? (double)((float)a - (float)b) : (a - b); return true;
        case IR_FMUL: *out_f = (ty == IR_TY_F32) ? (double)((float)a * (float)b) : (a * b); return true;
        case IR_FDIV:
            if (b == 0.0) return false;
            *out_f = (ty == IR_TY_F32) ? (double)((float)a / (float)b) : (a / b);
            return true;
        case IR_FEQ:  *out_is_cmp = true; *out_i = (a == b) ? 1 : 0; return true;
        case IR_FNEQ: *out_is_cmp = true; *out_i = (a != b) ? 1 : 0; return true;
        case IR_FLT:  *out_is_cmp = true; *out_i = (a < b) ? 1 : 0; return true;
        case IR_FLTE: *out_is_cmp = true; *out_i = (a <= b) ? 1 : 0; return true;
        case IR_FGT:  *out_is_cmp = true; *out_i = (a > b) ? 1 : 0; return true;
        case IR_FGTE: *out_is_cmp = true; *out_i = (a >= b) ? 1 : 0; return true;
        default: return false;
    }
}

static int power_of_two_exp(int64_t v) {
    if (v <= 1) return -1;
    uint64_t u = (uint64_t)v;
    if ((u & (u - 1)) != 0) return -1;
    int shift = 0;
    while (u > 1) {
        u >>= 1;
        shift++;
    }
    return shift <= 30 ? shift : -1;
}

static bool operand_same_pure(const IROperand *a, const IROperand *b) {
    if (a->kind != b->kind || a->type != b->type) return false;
    switch (a->kind) {
        case OP_NONE: return true;
        case OP_IMM_I64: return a->as.imm_i64 == b->as.imm_i64;
        case OP_IMM_F64: return a->as.imm_f64 == b->as.imm_f64;
        case OP_IMM_STR: return a->as.str_id == b->as.str_id;
        case OP_TEMP: return a->as.temp_id == b->as.temp_id;
        case OP_VAR: return a->as.var.slot_id == b->as.var.slot_id;
    }
    return false;
}

static bool simplify_algebraic_inst(IRInst *ins) {
    if (ins->dest.kind != OP_TEMP) return false;
    if (ins->dest.type != IR_TY_I64 && ins->dest.type != IR_TY_U64 &&
        ins->dest.type != IR_TY_I32 && ins->dest.type != IR_TY_U32) return false;

    if (ins->opcode == IR_ADD) {
        if (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 0) {
            ins->opcode = IR_MOV;
            ins->src2.kind = OP_NONE;
            return true;
        }
        if (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 == 0) {
            ins->opcode = IR_MOV;
            ins->src1 = ins->src2;
            ins->src2.kind = OP_NONE;
            return true;
        }
    } else if (ins->opcode == IR_SUB) {
        if (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 0) {
            ins->opcode = IR_MOV;
            ins->src2.kind = OP_NONE;
            return true;
        }
        if (ins->src1.kind == OP_TEMP && operand_same_pure(&ins->src1, &ins->src2)) {
            ins->opcode = IR_MOV;
            ins->src1.kind = OP_IMM_I64;
            ins->src1.type = ins->dest.type;
            ins->src1.as.imm_i64 = 0;
            ins->src2.kind = OP_NONE;
            return true;
        }
    } else if (ins->opcode == IR_MUL) {
        if ((ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 0) ||
            (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 == 0)) {
            free_operand_var(&ins->src1);
            free_operand_var(&ins->src2);
            ins->opcode = IR_MOV;
            ins->src1.kind = OP_IMM_I64;
            ins->src1.type = ins->dest.type;
            ins->src1.as.imm_i64 = 0;
            ins->src2.kind = OP_NONE;
            return true;
        }
        if (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 1) {
            ins->opcode = IR_MOV;
            ins->src2.kind = OP_NONE;
            return true;
        }
        if (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 == 1) {
            ins->opcode = IR_MOV;
            ins->src1 = ins->src2;
            ins->src2.kind = OP_NONE;
            return true;
        }
        if (ins->dest.type == IR_TY_I64 || ins->dest.type == IR_TY_U64) {
            if (ins->src2.kind == OP_IMM_I64) {
                int sh = power_of_two_exp(ins->src2.as.imm_i64);
                if (sh > 0) {
                    ins->opcode = IR_SHL;
                    ins->src2.as.imm_i64 = sh;
                    return true;
                }
            } else if (ins->src1.kind == OP_IMM_I64) {
                int sh = power_of_two_exp(ins->src1.as.imm_i64);
                if (sh > 0) {
                    IROperand tmp = ins->src2;
                    ins->opcode = IR_SHL;
                    ins->src1 = tmp;
                    ins->src2.kind = OP_IMM_I64;
                    ins->src2.type = ins->dest.type;
                    ins->src2.as.imm_i64 = sh;
                    return true;
                }
            }
        }
    } else if ((ins->opcode == IR_BIT_OR || ins->opcode == IR_BIT_XOR ||
                ins->opcode == IR_SHL || ins->opcode == IR_SHR || ins->opcode == IR_USHR) &&
               ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 0) {
        ins->opcode = IR_MOV;
        ins->src2.kind = OP_NONE;
        return true;
    } else if (ins->opcode == IR_BIT_XOR && ins->src1.kind == OP_TEMP &&
               operand_same_pure(&ins->src1, &ins->src2)) {
        ins->opcode = IR_MOV;
        ins->src1.kind = OP_IMM_I64;
        ins->src1.type = ins->dest.type;
        ins->src1.as.imm_i64 = 0;
        ins->src2.kind = OP_NONE;
        return true;
    } else if (ins->opcode == IR_BIT_AND &&
               ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 0) {
        free_operand_var(&ins->src1);
        ins->opcode = IR_MOV;
        ins->src1.kind = OP_IMM_I64;
        ins->src1.type = ins->dest.type;
        ins->src1.as.imm_i64 = 0;
        ins->src2.kind = OP_NONE;
        return true;
    }
    return false;
}

static bool is_int_like_ir(IRType ty) {
    return ty == IR_TY_I8 || ty == IR_TY_I16 || ty == IR_TY_I32 || ty == IR_TY_I64 ||
           ty == IR_TY_U8 || ty == IR_TY_U16 || ty == IR_TY_U32 || ty == IR_TY_U64 ||
           ty == IR_TY_BOOL;
}

static void mark_addr_taken_locals(const IRFunction *fn, bool *addr_taken) {
    if (fn->local_count <= 0) return;
    memset(addr_taken, 0, (size_t)fn->local_count * sizeof(bool));
    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_ADDR_OF && ins->src1.kind == OP_VAR &&
                ins->src1.as.var.slot_id >= 0 && ins->src1.as.var.slot_id < fn->local_count) {
                addr_taken[ins->src1.as.var.slot_id] = true;
            }
        }
    }
}

static void prune_unreachable_blocks_in_fn(IRFunction *fn) {
    if (!fn || fn->block_count == 0) return;
    bool *reach = (bool *)ak_calloc(fn->block_count, sizeof(bool));
    size_t *queue = (size_t *)ak_malloc(fn->block_count * sizeof(size_t));
    size_t qh = 0, qt = 0;
    reach[0] = true;
    queue[qt++] = 0;

    while (qh < qt) {
        size_t bid = queue[qh++];
        const IRBasicBlock *bb = &fn->blocks[bid];
        if (bb->inst_count == 0) continue;
        const IRInst *last = &bb->insts[bb->inst_count - 1];
        if (last->opcode == IR_JMP) {
            if (last->target_bb < fn->block_count && !reach[last->target_bb]) {
                reach[last->target_bb] = true;
                queue[qt++] = last->target_bb;
            }
        } else if (last->opcode == IR_BR) {
            if (last->target_bb < fn->block_count && !reach[last->target_bb]) {
                reach[last->target_bb] = true;
                queue[qt++] = last->target_bb;
            }
            if (last->false_bb < fn->block_count && !reach[last->false_bb]) {
                reach[last->false_bb] = true;
                queue[qt++] = last->false_bb;
            }
        }
    }

    size_t old_cnt = fn->block_count;
    size_t *remap = (size_t *)ak_malloc(old_cnt * sizeof(size_t));
    size_t new_cnt = 0;
    for (size_t b = 0; b < old_cnt; b++) {
        remap[b] = reach[b] ? new_cnt++ : SIZE_MAX;
    }

    if (new_cnt < old_cnt) {
        size_t w = 0;
        for (size_t b = 0; b < old_cnt; b++) {
            IRBasicBlock *bb = &fn->blocks[b];
            if (!reach[b]) {
                free(bb->label);
                for (size_t k = 0; k < bb->inst_count; k++) {
                    free_inst_fields(&bb->insts[k]);
                }
                free(bb->insts);
                free(bb->preds);
                free(bb->succs);
                continue;
            }
            bb->id = w;
            for (size_t k = 0; k < bb->inst_count; k++) {
                IRInst *ins = &bb->insts[k];
                if (ins->opcode == IR_PHI) {
                    size_t pw = 0;
                    for (size_t pi = 0; pi < ins->phi_count; pi++) {
                        size_t op = ins->phi_args[pi].pred_bb;
                        if (op < old_cnt && remap[op] != SIZE_MAX) {
                            ins->phi_args[pw] = ins->phi_args[pi];
                            ins->phi_args[pw].pred_bb = remap[op];
                            pw++;
                        } else {
                            free_operand_var(&ins->phi_args[pi].value);
                        }
                    }
                    ins->phi_count = pw;
                    if (pw == 1) {
                        IROperand v = ins->phi_args[0].value;
                        ins->phi_args[0].value.kind = OP_NONE;
                        free(ins->phi_args);
                        ins->phi_args = NULL;
                        ins->phi_count = 0;
                        ins->opcode = IR_MOV;
                        ins->src1 = v;
                        ins->src2.kind = OP_NONE;
                    }
                }
            }
            if (bb->inst_count > 0) {
                IRInst *last = &bb->insts[bb->inst_count - 1];
                if (last->opcode == IR_JMP) {
                    last->target_bb = remap[last->target_bb];
                } else if (last->opcode == IR_BR) {
                    last->target_bb = remap[last->target_bb];
                    last->false_bb = remap[last->false_bb];
                }
            }
            fn->blocks[w++] = *bb;
        }
        fn->block_count = w;
        ir_rebuild_cfg(fn);
    }

    free(remap);
    free(queue);
    free(reach);
}

static void sync_block_phis_with_preds(IRFunction *fn) {
    if (!fn || !fn->in_ssa) return;
    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        if (!bb->inst_count || bb->insts[0].opcode != IR_PHI) continue;

        bool *matched = bb->pred_count > 0 ? (bool *)ak_calloc(bb->pred_count, sizeof(bool)) : NULL;
        for (size_t k = 0; k < bb->inst_count && bb->insts[k].opcode == IR_PHI; k++) {
            IRInst *phi = &bb->insts[k];
            if (bb->pred_count > 0) memset(matched, 0, bb->pred_count * sizeof(bool));
            size_t pw = 0;
            for (size_t pi = 0; pi < phi->phi_count; pi++) {
                size_t pbb = phi->phi_args[pi].pred_bb;
                bool keep = false;
                for (size_t pk = 0; pk < bb->pred_count; pk++) {
                    if (!matched[pk] && bb->preds[pk] == pbb) {
                        matched[pk] = true;
                        keep = true;
                        break;
                    }
                }
                if (keep) {
                    phi->phi_args[pw++] = phi->phi_args[pi];
                } else {
                    free_operand_var(&phi->phi_args[pi].value);
                }
            }
            phi->phi_count = pw;
            if (pw == 1) {
                IROperand v = phi->phi_args[0].value;
                phi->phi_args[0].value.kind = OP_NONE;
                free(phi->phi_args);
                phi->phi_args = NULL;
                phi->phi_count = 0;
                phi->opcode = IR_MOV;
                phi->src1 = v;
                phi->src2.kind = OP_NONE;
            } else if (pw == 0) {
                free(phi->phi_args);
                phi->phi_args = NULL;
                phi->phi_count = 0;
                phi->opcode = IR_MOV;
                phi->src1.kind = (phi->dest.type == IR_TY_F32 || phi->dest.type == IR_TY_F64)
                                     ? OP_IMM_F64
                                     : OP_IMM_I64;
                phi->src1.type = phi->dest.type;
                if (phi->src1.kind == OP_IMM_F64) phi->src1.as.imm_f64 = 0.0;
                else phi->src1.as.imm_i64 = 0;
                phi->src2.kind = OP_NONE;
            }
        }
        free(matched);
    }
}

static void fold_constants_and_copies_in_fn(IRFunction *fn, bool algebraic_and_copies) {
    int tc = fn->temp_count > 0 ? fn->temp_count : 1;
    int lc = fn->local_count > 0 ? fn->local_count : 1;

    bool *has_const = (bool *)ak_calloc((size_t)tc, sizeof(bool));
    bool *has_fconst = (bool *)ak_calloc((size_t)tc, sizeof(bool));
    int64_t *const_vals = (int64_t *)ak_calloc((size_t)tc, sizeof(int64_t));
    double *fconst_vals = (double *)ak_calloc((size_t)tc, sizeof(double));
    int *copy_of = (int *)ak_malloc((size_t)tc * sizeof(int));

    bool *addr_taken = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    mark_addr_taken_locals(fn, addr_taken);
    bool *var_has_const = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    int64_t *var_consts = (int64_t *)ak_calloc((size_t)lc, sizeof(int64_t));
    int *var_temp = (int *)ak_malloc((size_t)lc * sizeof(int));
    bool cfg_changed = false;

    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        memset(has_const, 0, (size_t)tc * sizeof(bool));
        memset(has_fconst, 0, (size_t)tc * sizeof(bool));
        memset(var_has_const, 0, (size_t)lc * sizeof(bool));
        for (int i = 0; i < tc; i++) copy_of[i] = -1;
        for (int i = 0; i < lc; i++) var_temp[i] = -1;

        for (size_t k = 0; k < bb->inst_count; k++) {
            IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_PHI) continue;

            /* Invalidate prior copy aliases if dest is redefined */
            if (algebraic_and_copies && ins->dest.kind == OP_TEMP &&
                ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                int dt = ins->dest.as.temp_id;
                for (int i = 0; i < fn->temp_count; i++) {
                    if (copy_of[i] == dt) copy_of[i] = -1;
                }
                for (int i = 0; i < fn->local_count; i++) {
                    if (var_temp[i] == dt) var_temp[i] = -1;
                }
            }

            /* Local non-address-taken variable value forwarding (non-SSA only) */
            if (!fn->in_ssa && algebraic_and_copies && ins->opcode != IR_ADDR_OF &&
                ins->opcode != IR_ARRAY_SET && ins->opcode != IR_STRUCT_SET &&
                ins->opcode != IR_STORE && ins->opcode != IR_VSTORE) {
                if (ins->src1.kind == OP_VAR && ins->src1.as.var.slot_id >= 0 &&
                    ins->src1.as.var.slot_id < fn->local_count &&
                    !addr_taken[ins->src1.as.var.slot_id]) {
                    int vs = ins->src1.as.var.slot_id;
                    if (var_has_const[vs] && is_int_like_ir(ins->src1.type)) {
                        IRType ty = ins->src1.type;
                        free_operand_var(&ins->src1);
                        ins->src1.kind = OP_IMM_I64;
                        ins->src1.type = ty;
                        ins->src1.as.imm_i64 = var_consts[vs];
                    } else if (var_temp[vs] >= 0) {
                        IRType ty = ins->src1.type;
                        free_operand_var(&ins->src1);
                        ins->src1.kind = OP_TEMP;
                        ins->src1.type = ty;
                        ins->src1.as.temp_id = var_temp[vs];
                    }
                }
                if (ins->src2.kind == OP_VAR && ins->src2.as.var.slot_id >= 0 &&
                    ins->src2.as.var.slot_id < fn->local_count &&
                    !addr_taken[ins->src2.as.var.slot_id]) {
                    int vs = ins->src2.as.var.slot_id;
                    if (var_has_const[vs] && is_int_like_ir(ins->src2.type)) {
                        IRType ty = ins->src2.type;
                        free_operand_var(&ins->src2);
                        ins->src2.kind = OP_IMM_I64;
                        ins->src2.type = ty;
                        ins->src2.as.imm_i64 = var_consts[vs];
                    } else if (var_temp[vs] >= 0) {
                        IRType ty = ins->src2.type;
                        free_operand_var(&ins->src2);
                        ins->src2.kind = OP_TEMP;
                        ins->src2.type = ty;
                        ins->src2.as.temp_id = var_temp[vs];
                    }
                }
            }

            /* Copy propagation on local temps */
            if (algebraic_and_copies) {
                if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id >= 0 &&
                    ins->src1.as.temp_id < fn->temp_count &&
                    copy_of[ins->src1.as.temp_id] >= 0) {
                    ins->src1.as.temp_id = copy_of[ins->src1.as.temp_id];
                }
                if (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id >= 0 &&
                    ins->src2.as.temp_id < fn->temp_count &&
                    copy_of[ins->src2.as.temp_id] >= 0) {
                    ins->src2.as.temp_id = copy_of[ins->src2.as.temp_id];
                }
            }

            /* Substitute known temp constants in operands */
            if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id >= 0 &&
                ins->src1.as.temp_id < fn->temp_count) {
                int tid = ins->src1.as.temp_id;
                if (has_const[tid]) {
                    IRType ty = ins->src1.type;
                    ins->src1.kind = OP_IMM_I64;
                    ins->src1.type = ty;
                    ins->src1.as.imm_i64 = const_vals[tid];
                } else if (has_fconst[tid]) {
                    IRType ty = ins->src1.type;
                    ins->src1.kind = OP_IMM_F64;
                    ins->src1.type = ty;
                    ins->src1.as.imm_f64 = fconst_vals[tid];
                }
            }
            if (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id >= 0 &&
                ins->src2.as.temp_id < fn->temp_count) {
                int tid = ins->src2.as.temp_id;
                if (has_const[tid]) {
                    IRType ty = ins->src2.type;
                    ins->src2.kind = OP_IMM_I64;
                    ins->src2.type = ty;
                    ins->src2.as.imm_i64 = const_vals[tid];
                } else if (has_fconst[tid]) {
                    IRType ty = ins->src2.type;
                    ins->src2.kind = OP_IMM_F64;
                    ins->src2.type = ty;
                    ins->src2.as.imm_f64 = fconst_vals[tid];
                }
            }

            /* Track variable writes */
            if (ins->opcode == IR_MOV && ins->dest.kind == OP_VAR &&
                ins->dest.as.var.slot_id >= 0 && ins->dest.as.var.slot_id < fn->local_count) {
                int vs = ins->dest.as.var.slot_id;
                var_has_const[vs] = false;
                var_temp[vs] = -1;
                if (!addr_taken[vs]) {
                    if (ins->src1.kind == OP_IMM_I64 && is_int_like_ir(ins->dest.type)) {
                        int64_t nv = normalize_const_width(ins->src1.as.imm_i64, ins->dest.type);
                        ins->src1.as.imm_i64 = nv;
                        var_has_const[vs] = true;
                        var_consts[vs] = nv;
                    } else if (ins->src1.kind == OP_TEMP && ins->dest.type == ins->src1.type &&
                               ins->src1.as.temp_id >= 0 && ins->src1.as.temp_id < fn->temp_count) {
                        var_temp[vs] = ins->src1.as.temp_id;
                    }
                }
                continue;
            } else if (ins->dest.kind == OP_VAR && ins->dest.as.var.slot_id >= 0 &&
                       ins->dest.as.var.slot_id < fn->local_count) {
                int vs = ins->dest.as.var.slot_id;
                var_has_const[vs] = false;
                var_temp[vs] = -1;
            }

            /* Fold constant conditional branch */
            if (algebraic_and_copies && ins->opcode == IR_BR && ins->src1.kind == OP_IMM_I64) {
                size_t taken = (ins->src1.as.imm_i64 != 0) ? ins->target_bb : ins->false_bb;
                size_t untaken = (ins->src1.as.imm_i64 != 0) ? ins->false_bb : ins->target_bb;
                ins->opcode = IR_JMP;
                ins->src1.kind = OP_NONE;
                ins->target_bb = taken;
                ins->false_bb = 0;
                cfg_changed = true;
                if (fn->in_ssa && untaken < fn->block_count) {
                    for (size_t pk = 0; pk < fn->blocks[untaken].inst_count && fn->blocks[untaken].insts[pk].opcode == IR_PHI; pk++) {
                        IRInst *phi = &fn->blocks[untaken].insts[pk];
                        bool removed = false;
                        size_t pw = 0;
                        for (size_t pi = 0; pi < phi->phi_count; pi++) {
                            if (!removed && phi->phi_args[pi].pred_bb == b) {
                                removed = true;
                                free_operand_var(&phi->phi_args[pi].value);
                            } else {
                                phi->phi_args[pw++] = phi->phi_args[pi];
                            }
                        }
                        phi->phi_count = pw;
                        if (pw == 1) {
                            IROperand v = phi->phi_args[0].value;
                            phi->phi_args[0].value.kind = OP_NONE;
                            free(phi->phi_args);
                            phi->phi_args = NULL;
                            phi->phi_count = 0;
                            phi->opcode = IR_MOV;
                            phi->src1 = v;
                            phi->src2.kind = OP_NONE;
                        }
                    }
                }
                continue;
            }

            if (ins->opcode == IR_MOV && ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_IMM_I64 && ins->dest.as.temp_id >= 0 &&
                ins->dest.as.temp_id < fn->temp_count && is_int_like_ir(ins->dest.type)) {
                int64_t nv = normalize_const_width(ins->src1.as.imm_i64, ins->dest.type);
                ins->src1.as.imm_i64 = nv;
                has_const[ins->dest.as.temp_id] = true;
                has_fconst[ins->dest.as.temp_id] = false;
                const_vals[ins->dest.as.temp_id] = nv;
                copy_of[ins->dest.as.temp_id] = -1;
                continue;
            }

            if (ins->opcode == IR_MOV && ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_IMM_F64 && ins->dest.as.temp_id >= 0 &&
                ins->dest.as.temp_id < fn->temp_count &&
                (ins->dest.type == IR_TY_F32 || ins->dest.type == IR_TY_F64)) {
                has_const[ins->dest.as.temp_id] = false;
                has_fconst[ins->dest.as.temp_id] = true;
                fconst_vals[ins->dest.as.temp_id] = ins->src1.as.imm_f64;
                copy_of[ins->dest.as.temp_id] = -1;
                continue;
            }

            if (ins->opcode == IR_CAST && ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_IMM_I64 && is_int_like_ir(ins->src1.type) &&
                is_int_like_ir(ins->dest.type)) {
                int64_t nv = normalize_const_width(ins->src1.as.imm_i64, ins->dest.type);
                ins->opcode = IR_MOV;
                ins->src1.type = ins->dest.type;
                ins->src1.as.imm_i64 = nv;
                if (ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    has_fconst[ins->dest.as.temp_id] = false;
                    const_vals[ins->dest.as.temp_id] = nv;
                    copy_of[ins->dest.as.temp_id] = -1;
                }
                continue;
            }

            if (algebraic_and_copies && ins->opcode == IR_MOV &&
                ins->dest.kind == OP_TEMP && ins->src1.kind == OP_TEMP &&
                ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count &&
                ins->src1.as.temp_id >= 0 && ins->src1.as.temp_id < fn->temp_count &&
                ins->dest.type == ins->src1.type) {
                has_const[ins->dest.as.temp_id] = false;
                has_fconst[ins->dest.as.temp_id] = false;
                copy_of[ins->dest.as.temp_id] = ins->src1.as.temp_id;
                continue;
            }

            if ((ins->opcode == IR_NEG || ins->opcode == IR_NOT || ins->opcode == IR_BIT_NOT) &&
                ins->dest.kind == OP_TEMP && ins->src1.kind == OP_IMM_I64) {
                int64_t v = ins->src1.as.imm_i64;
                int64_t out = 0;
                if (ins->opcode == IR_NEG) out = (v == INT64_MIN) ? v : -v;
                else if (ins->opcode == IR_BIT_NOT) out = ~v;
                else out = (v == 0) ? 1 : 0;
                out = normalize_const_width(out, ins->dest.type);

                ins->opcode = IR_MOV;
                ins->src1.type = ins->dest.type;
                ins->src1.as.imm_i64 = out;
                if (ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    has_fconst[ins->dest.as.temp_id] = false;
                    const_vals[ins->dest.as.temp_id] = out;
                    copy_of[ins->dest.as.temp_id] = -1;
                }
                continue;
            }

            if (ins->opcode == IR_FNEG && ins->dest.kind == OP_TEMP && ins->src1.kind == OP_IMM_F64) {
                double fv = -ins->src1.as.imm_f64;
                ins->opcode = IR_MOV;
                ins->src1.type = ins->dest.type;
                ins->src1.as.imm_f64 = fv;
                if (ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = false;
                    has_fconst[ins->dest.as.temp_id] = true;
                    fconst_vals[ins->dest.as.temp_id] = fv;
                    copy_of[ins->dest.as.temp_id] = -1;
                }
                continue;
            }

            int64_t res = 0;
            if (ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_IMM_I64 && ins->src2.kind == OP_IMM_I64 &&
                eval_const_i64(ins->opcode, ins->dest.type, ins->src1.as.imm_i64, ins->src2.as.imm_i64, &res)) {
                ins->opcode = IR_MOV;
                ins->src1.kind = OP_IMM_I64;
                ins->src1.type = ins->dest.type;
                ins->src1.as.imm_i64 = res;
                ins->src2.kind = OP_NONE;
                if (ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    has_fconst[ins->dest.as.temp_id] = false;
                    const_vals[ins->dest.as.temp_id] = res;
                    copy_of[ins->dest.as.temp_id] = -1;
                }
                continue;
            }

            double fres = 0.0;
            int64_t icres = 0;
            bool is_fcmp = false;
            if (ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_IMM_F64 && ins->src2.kind == OP_IMM_F64 &&
                eval_const_f64(ins->opcode, ins->src1.type, ins->src1.as.imm_f64, ins->src2.as.imm_f64,
                               &fres, &icres, &is_fcmp)) {
                ins->opcode = IR_MOV;
                ins->src2.kind = OP_NONE;
                if (is_fcmp) {
                    ins->src1.kind = OP_IMM_I64;
                    ins->src1.type = ins->dest.type;
                    ins->src1.as.imm_i64 = icres;
                    if (ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                        has_const[ins->dest.as.temp_id] = true;
                        has_fconst[ins->dest.as.temp_id] = false;
                        const_vals[ins->dest.as.temp_id] = icres;
                        copy_of[ins->dest.as.temp_id] = -1;
                    }
                } else {
                    ins->src1.kind = OP_IMM_F64;
                    ins->src1.type = ins->dest.type;
                    ins->src1.as.imm_f64 = fres;
                    if (ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                        has_const[ins->dest.as.temp_id] = false;
                        has_fconst[ins->dest.as.temp_id] = true;
                        fconst_vals[ins->dest.as.temp_id] = fres;
                        copy_of[ins->dest.as.temp_id] = -1;
                    }
                }
                continue;
            }

            if (algebraic_and_copies && simplify_algebraic_inst(ins)) {
                if (ins->opcode == IR_MOV && ins->src1.kind == OP_IMM_I64 &&
                    ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    has_fconst[ins->dest.as.temp_id] = false;
                    const_vals[ins->dest.as.temp_id] = ins->src1.as.imm_i64;
                } else if (ins->opcode == IR_MOV && ins->src1.kind == OP_TEMP &&
                           ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count &&
                           ins->src1.as.temp_id >= 0 && ins->src1.as.temp_id < fn->temp_count &&
                           ins->dest.type == ins->src1.type) {
                    has_const[ins->dest.as.temp_id] = false;
                    has_fconst[ins->dest.as.temp_id] = false;
                    copy_of[ins->dest.as.temp_id] = ins->src1.as.temp_id;
                }
                continue;
            }

            if (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 &&
                ins->dest.as.temp_id < fn->temp_count) {
                has_const[ins->dest.as.temp_id] = false;
                has_fconst[ins->dest.as.temp_id] = false;
                copy_of[ins->dest.as.temp_id] = -1;
            }
        }
    }

    free(has_const);
    free(has_fconst);
    free(const_vals);
    free(fconst_vals);
    free(copy_of);
    free(addr_taken);
    free(var_has_const);
    free(var_consts);
    free(var_temp);
    if (cfg_changed) {
        ir_rebuild_cfg(fn);
        sync_block_phis_with_preds(fn);
        prune_unreachable_blocks_in_fn(fn);
    }
}

static bool block_has_phi(const IRBasicBlock *bb) {
    return bb && bb->inst_count > 0 && bb->insts[0].opcode == IR_PHI;
}

static size_t resolve_jump_trampoline(const IRFunction *fn, size_t b, bool ssa_safe) {
    for (size_t step = 0; step < fn->block_count && b < fn->block_count; step++) {
        const IRBasicBlock *tb = &fn->blocks[b];
        if (tb->inst_count == 1 && tb->insts[0].opcode == IR_JMP && tb->insts[0].target_bb != b) {
            size_t nxt = tb->insts[0].target_bb;
            if (ssa_safe && nxt < fn->block_count && block_has_phi(&fn->blocks[nxt])) {
                break;
            }
            b = nxt;
        } else {
            break;
        }
    }
    return b;
}

static void deduplicate_phi_edge_in_block(IRBasicBlock *tb, size_t pred_b) {
    for (size_t k = 0; k < tb->inst_count && tb->insts[k].opcode == IR_PHI; k++) {
        IRInst *phi = &tb->insts[k];
        bool seen_once = false;
        size_t w = 0;
        for (size_t pi = 0; pi < phi->phi_count; pi++) {
            if (phi->phi_args[pi].pred_bb == pred_b) {
                if (!seen_once) {
                    seen_once = true;
                    phi->phi_args[w++] = phi->phi_args[pi];
                } else {
                    free_operand_var(&phi->phi_args[pi].value);
                }
            } else {
                phi->phi_args[w++] = phi->phi_args[pi];
            }
        }
        phi->phi_count = w;
        if (w == 1) {
            IROperand v = phi->phi_args[0].value;
            phi->phi_args[0].value.kind = OP_NONE;
            free(phi->phi_args);
            phi->phi_args = NULL;
            phi->phi_count = 0;
            phi->opcode = IR_MOV;
            phi->src1 = v;
            phi->src2.kind = OP_NONE;
        }
    }
}

static void simplify_cfg_in_fn(IRFunction *fn) {
    if (fn->block_count <= 1) return;

    /* 1. Thread jumps & fold identical-target IR_BR */
    bool cfg_changed = false;
    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        if (bb->inst_count == 0) continue;
        IRInst *last = &bb->insts[bb->inst_count - 1];
        if (last->opcode == IR_BR) {
            size_t nt = resolve_jump_trampoline(fn, last->target_bb, fn->in_ssa);
            size_t nf = resolve_jump_trampoline(fn, last->false_bb, fn->in_ssa);
            if (nt != last->target_bb || nf != last->false_bb) cfg_changed = true;
            last->target_bb = nt;
            last->false_bb = nf;
            if (last->target_bb == last->false_bb) {
                last->opcode = IR_JMP;
                free_operand_var(&last->src1);
                last->src1.kind = OP_NONE;
                last->false_bb = 0;
                cfg_changed = true;
                if (fn->in_ssa && nt < fn->block_count) {
                    deduplicate_phi_edge_in_block(&fn->blocks[nt], b);
                }
            }
        } else if (last->opcode == IR_JMP) {
            size_t nt = resolve_jump_trampoline(fn, last->target_bb, fn->in_ssa);
            if (nt != last->target_bb) cfg_changed = true;
            last->target_bb = nt;
        }
    }
    if (cfg_changed) {
        ir_rebuild_cfg(fn);
        sync_block_phis_with_preds(fn);
    }
    prune_unreachable_blocks_in_fn(fn);

    /* 2. Merge single-predecessor fallthrough blocks */
    bool merged = true;
    while (merged && fn->block_count > 1) {
        merged = false;
        size_t *pred_count = (size_t *)ak_calloc(fn->block_count, sizeof(size_t));
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) continue;
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            if (last->opcode == IR_JMP && last->target_bb < fn->block_count) {
                pred_count[last->target_bb]++;
            } else if (last->opcode == IR_BR) {
                if (last->target_bb < fn->block_count) pred_count[last->target_bb]++;
                if (last->false_bb < fn->block_count && last->false_bb != last->target_bb) {
                    pred_count[last->false_bb]++;
                }
            }
        }

        for (size_t b = 0; b < fn->block_count; b++) {
            IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) continue;
            IRInst *last = &bb->insts[bb->inst_count - 1];
            if (last->opcode != IR_JMP) continue;
            size_t t = last->target_bb;
            if (t == 0 || t == b || t >= fn->block_count) continue;
            if (pred_count[t] != 1) continue;

            IRBasicBlock *tb = &fn->blocks[t];
            if (tb->inst_count == 0) continue;

            /* Collapse any 1-pred phi nodes at top of tb before merging */
            for (size_t pi = 0; pi < tb->inst_count; pi++) {
                if (tb->insts[pi].opcode == IR_PHI) {
                    IRInst *phi = &tb->insts[pi];
                    IROperand v = (phi->phi_count > 0) ? phi->phi_args[0].value
                                                      : (IROperand){.kind = OP_IMM_I64, .type = phi->dest.type, .as.imm_i64 = 0};
                    if (phi->phi_count > 0) phi->phi_args[0].value.kind = OP_NONE;
                    for (size_t r = 1; r < phi->phi_count; r++) free_operand_var(&phi->phi_args[r].value);
                    free(phi->phi_args);
                    phi->phi_args = NULL;
                    phi->phi_count = 0;
                    phi->opcode = IR_MOV;
                    phi->src1 = v;
                    phi->src2.kind = OP_NONE;
                } else {
                    break;
                }
            }

            /* Update phis in successors of tb whose pred_bb was t -> b */
            if (fn->in_ssa) {
                const IRInst *tlast = &tb->insts[tb->inst_count - 1];
                size_t succs[2] = {SIZE_MAX, SIZE_MAX};
                int sc = 0;
                if (tlast->opcode == IR_JMP) succs[sc++] = tlast->target_bb;
                else if (tlast->opcode == IR_BR) {
                    succs[sc++] = tlast->target_bb;
                    if (tlast->false_bb != tlast->target_bb) succs[sc++] = tlast->false_bb;
                }
                for (int si = 0; si < sc; si++) {
                    size_t sb_idx = succs[si];
                    if (sb_idx >= fn->block_count) continue;
                    IRBasicBlock *sbb = &fn->blocks[sb_idx];
                    for (size_t k = 0; k < sbb->inst_count && sbb->insts[k].opcode == IR_PHI; k++) {
                        IRInst *sphi = &sbb->insts[k];
                        for (size_t pi = 0; pi < sphi->phi_count; pi++) {
                            if (sphi->phi_args[pi].pred_bb == t) sphi->phi_args[pi].pred_bb = b;
                        }
                    }
                }
            }

            size_t need = (bb->inst_count - 1) + tb->inst_count;
            if (need > bb->inst_cap) {
                size_t nc = bb->inst_cap == 0 ? 16 : bb->inst_cap * 2;
                while (nc < need) nc *= 2;
                bb->insts = (IRInst *)ak_realloc(bb->insts, nc * sizeof(IRInst));
                bb->inst_cap = nc;
            }
            free_inst_fields(&bb->insts[bb->inst_count - 1]);
            bb->inst_count--;
            memcpy(&bb->insts[bb->inst_count], tb->insts, tb->inst_count * sizeof(IRInst));
            bb->inst_count += tb->inst_count;
            tb->inst_count = 0;
            merged = true;
            break;
        }
        free(pred_count);
        if (merged) {
            ir_rebuild_cfg(fn);
            prune_unreachable_blocks_in_fn(fn);
        }
    }
}

static void eliminate_dead_temps_and_locals_in_fn(IRFunction *fn) {
    int tc = fn->temp_count > 0 ? fn->temp_count : 1;
    int lc = fn->local_count > 0 ? fn->local_count : 1;
    bool *used = (bool *)ak_calloc((size_t)tc, sizeof(bool));
    bool *var_used = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    bool *addr_taken = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    mark_addr_taken_locals(fn, addr_taken);

    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_PHI) {
                for (size_t pi = 0; pi < ins->phi_count; pi++) {
                    const IROperand *pv = &ins->phi_args[pi].value;
                    if (pv->kind == OP_TEMP && pv->as.temp_id >= 0 && pv->as.temp_id < fn->temp_count) {
                        used[pv->as.temp_id] = true;
                    }
                }
                continue;
            }
            if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id >= 0 && ins->src1.as.temp_id < fn->temp_count) {
                used[ins->src1.as.temp_id] = true;
            }
            if (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id >= 0 && ins->src2.as.temp_id < fn->temp_count) {
                used[ins->src2.as.temp_id] = true;
            }
            if (ins->src1.kind == OP_VAR && ins->src1.as.var.slot_id >= 0 && ins->src1.as.var.slot_id < fn->local_count) {
                var_used[ins->src1.as.var.slot_id] = true;
            }
            if (ins->src2.kind == OP_VAR && ins->src2.as.var.slot_id >= 0 && ins->src2.as.var.slot_id < fn->local_count) {
                var_used[ins->src2.as.var.slot_id] = true;
            }
            if (inst_reads_dest_op(ins->opcode)) {
                if (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    used[ins->dest.as.temp_id] = true;
                }
                if (ins->dest.kind == OP_VAR && ins->dest.as.var.slot_id >= 0 && ins->dest.as.var.slot_id < fn->local_count) {
                    var_used[ins->dest.as.var.slot_id] = true;
                }
            }
        }
    }

    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        size_t w = 0;
        for (size_t k = 0; k < bb->inst_count; k++) {
            IRInst *ins = &bb->insts[k];
            if (is_pure_instruction(ins->opcode) &&
                ins->dest.kind == OP_TEMP &&
                ins->dest.as.temp_id >= 0 &&
                ins->dest.as.temp_id < fn->temp_count &&
                !used[ins->dest.as.temp_id]) {
                free_inst_fields(ins);
                continue;
            }
            if (ins->opcode == IR_MOV &&
                ins->dest.kind == OP_VAR &&
                ins->dest.as.var.slot_id >= 0 &&
                ins->dest.as.var.slot_id < fn->local_count &&
                !addr_taken[ins->dest.as.var.slot_id] &&
                !var_used[ins->dest.as.var.slot_id]) {
                free_inst_fields(ins);
                continue;
            }
            bb->insts[w++] = bb->insts[k];
        }
        bb->inst_count = w;
    }

    free(used);
    free(var_used);
    free(addr_taken);
}

/* Tail-Call Optimization for self-recursive tail calls */
static void tco_in_fn(IRFunction *fn) {
    if (!fn->asm_name || strcmp(fn->name, "_start") == 0 || fn->is_entry || fn->is_naked) return;
    bool cfg_changed = false;

    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        if (bb->inst_count < 2) continue;

        size_t ret_idx = bb->inst_count - 1;
        IRInst *ret = &bb->insts[ret_idx];
        if (ret->opcode != IR_RET) continue;

        size_t call_idx = ret_idx - 1;
        bool has_bridge_mov = false;
        if (bb->insts[call_idx].opcode == IR_MOV && call_idx >= 1 &&
            ret->src1.kind == OP_TEMP &&
            bb->insts[call_idx].dest.kind == OP_TEMP &&
            bb->insts[call_idx].dest.as.temp_id == ret->src1.as.temp_id &&
            bb->insts[call_idx].src1.kind == OP_TEMP &&
            bb->insts[call_idx - 1].opcode == IR_CALL) {
            has_bridge_mov = true;
            call_idx--;
        }

        IRInst *call = &bb->insts[call_idx];
        if (call->opcode != IR_CALL || call->is_c_abi || !call->call_target) continue;
        if (strcmp(call->call_target, fn->asm_name) != 0) continue;
        if (call->call_argc != fn->param_count) continue;

        if (!has_bridge_mov) {
            bool ret_matches = (ret->src1.kind == OP_NONE && call->dest.kind == OP_NONE) ||
                               (ret->src1.kind == OP_TEMP && call->dest.kind == OP_TEMP &&
                                ret->src1.as.temp_id == call->dest.as.temp_id) ||
                               (fn->return_type == IR_TY_VOID && ret->src1.kind == OP_NONE);
            if (!ret_matches) continue;
        }

        if ((int)call_idx < fn->param_count) continue;
        size_t first_arg = call_idx - (size_t)fn->param_count;
        bool args_ok = true;
        for (int p = 0; p < fn->param_count; p++) {
            if (bb->insts[first_arg + (size_t)p].opcode != IR_ARG) {
                args_ok = false;
                break;
            }
        }
        if (!args_ok) continue;

        int base_tmp = fn->temp_count;
        fn->temp_count += fn->param_count;

        size_t extra_needed = (size_t)fn->param_count * 2 + 1;
        size_t new_count = first_arg + extra_needed;
        if (new_count > bb->inst_cap) {
            size_t nc = new_count + 8;
            bb->insts = (IRInst *)ak_realloc(bb->insts, nc * sizeof(IRInst));
            bb->inst_cap = nc;
        }

        IROperand *saved_args = fn->param_count > 0
                                    ? (IROperand *)ak_malloc((size_t)fn->param_count * sizeof(IROperand))
                                    : NULL;
        for (int p = 0; p < fn->param_count; p++) {
            saved_args[p] = bb->insts[first_arg + (size_t)p].src1;
            bb->insts[first_arg + (size_t)p].src1.kind = OP_NONE;
        }

        for (size_t k = first_arg; k <= ret_idx; k++) {
            free_inst_fields(&bb->insts[k]);
        }

        size_t w = first_arg;
        for (int p = 0; p < fn->param_count; p++) {
            IRInst mv1 = {0};
            mv1.opcode = IR_MOV;
            mv1.dest.kind = OP_TEMP;
            mv1.dest.type = fn->param_types[p];
            mv1.dest.as.temp_id = base_tmp + p;
            mv1.src1 = saved_args[p];
            mv1.line = call->line;
            mv1.column = call->column;
            bb->insts[w++] = mv1;
        }
        for (int p = 0; p < fn->param_count; p++) {
            IRInst mv2 = {0};
            mv2.opcode = IR_MOV;
            mv2.dest.kind = OP_VAR;
            mv2.dest.type = fn->param_types[p];
            mv2.dest.as.var.name = fn->param_names[p] ? ak_strdup(fn->param_names[p]) : NULL;
            mv2.dest.as.var.slot_id = fn->param_slots[p];
            mv2.src1.kind = OP_TEMP;
            mv2.src1.type = fn->param_types[p];
            mv2.src1.as.temp_id = base_tmp + p;
            bb->insts[w++] = mv2;
        }
        free(saved_args);

        IRInst jmp = {0};
        jmp.opcode = IR_JMP;
        jmp.target_bb = 0;
        bb->insts[w++] = jmp;
        bb->inst_count = w;
        cfg_changed = true;
    }

    if (cfg_changed) {
        ir_rebuild_cfg(fn);
    }
}

/* Inline small single-basic-block non-recursive functions */
static bool fn_is_inline_candidate(const IRFunction *fn, size_t max_insts) {
    if (!fn || fn->block_count != 1) return false;
    if ((fn->export_name && fn->export_name[0]) || fn->is_entry || fn->is_naked || fn->section_name) return false;
    if (strcmp(fn->asm_name, "aksum_entry") == 0 || strcmp(fn->name, "_start") == 0) return false;
    const IRBasicBlock *bb = &fn->blocks[0];
    if (bb->inst_count == 0 || bb->inst_count > max_insts) return false;
    if (bb->insts[bb->inst_count - 1].opcode != IR_RET) return false;
    for (size_t k = 0; k < bb->inst_count; k++) {
        if (bb->insts[k].opcode == IR_ADDR_OF || bb->insts[k].opcode == IR_STACK_ALLOC) return false;
    }
    return true;
}

static const IRFunction *find_inline_callee(const IRModule *mod, const char *asm_name,
                                            const IRFunction *caller, size_t max_insts) {
    for (size_t i = 0; i < mod->function_count; i++) {
        const IRFunction *c = &mod->functions[i];
        if (c == caller) continue;
        if (strcmp(c->asm_name, asm_name) == 0 && fn_is_inline_candidate(c, max_insts)) {
            return c;
        }
    }
    return NULL;
}

static void inline_small_functions(IRModule *mod, size_t max_insts) {
    if (max_insts == 0) return;

    for (size_t f = 0; f < mod->function_count; f++) {
        IRFunction *caller = &mod->functions[f];
        if (caller->is_naked) continue;
        int inlines_done = 0;
        for (size_t b = 0; b < caller->block_count && inlines_done < 8; b++) {
            IRBasicBlock *bb = &caller->blocks[b];
            for (size_t k = 0; k < bb->inst_count && inlines_done < 8; k++) {
                IRInst *call = &bb->insts[k];
                if (call->opcode != IR_CALL || call->is_c_abi || !call->call_target) continue;
                const IRFunction *callee = find_inline_callee(mod, call->call_target, caller, max_insts);
                if (!callee || call->call_argc != callee->param_count) continue;
                if ((int)k < callee->param_count) continue;

                size_t first_arg = k - (size_t)callee->param_count;
                bool args_ok = true;
                for (int p = 0; p < callee->param_count; p++) {
                    if (bb->insts[first_arg + (size_t)p].opcode != IR_ARG) {
                        args_ok = false;
                        break;
                    }
                }
                if (!args_ok) continue;

                int base_slot = caller->local_count;
                int base_temp = caller->temp_count;
                int new_lc = base_slot + callee->local_count;
                if (new_lc > caller->local_count) {
                    caller->local_names = (char **)ak_realloc(caller->local_names, (size_t)new_lc * sizeof(char *));
                    for (int l = 0; l < callee->local_count; l++) {
                        const char *ln = callee->local_names[l] ? callee->local_names[l] : "inl";
                        caller->local_names[base_slot + l] = ak_strdup(ln);
                    }
                    caller->local_count = new_lc;
                }
                caller->temp_count += callee->temp_count;

                const IRBasicBlock *cbb = &callee->blocks[0];
                size_t body_len = cbb->inst_count - 1;
                size_t repl_len = (size_t)callee->param_count + body_len + (call->dest.kind != OP_NONE ? 1 : 0);
                size_t old_span = (size_t)callee->param_count + 1;
                size_t new_total = bb->inst_count - old_span + repl_len;

                IRInst *new_insts = (IRInst *)ak_calloc(new_total, sizeof(IRInst));
                size_t w = 0;
                for (size_t x = 0; x < first_arg; x++) {
                    new_insts[w++] = bb->insts[x];
                }
                for (int p = 0; p < callee->param_count; p++) {
                    IRInst mv = {0};
                    mv.opcode = IR_MOV;
                    mv.dest.kind = OP_VAR;
                    mv.dest.type = callee->param_types[p];
                    mv.dest.as.var.name = callee->param_names[p] ? ak_strdup(callee->param_names[p]) : NULL;
                    mv.dest.as.var.slot_id = base_slot + callee->param_slots[p];
                    mv.src1 = bb->insts[first_arg + (size_t)p].src1;
                    bb->insts[first_arg + (size_t)p].src1.kind = OP_NONE;
                    mv.line = call->line;
                    mv.column = call->column;
                    new_insts[w++] = mv;
                }
                for (size_t ci = 0; ci < body_len; ci++) {
                    IRInst cinst = cbb->insts[ci];
                    cinst.phi_args = NULL;
                    cinst.phi_count = 0;
                    cinst.dest = clone_operand_remap(&cbb->insts[ci].dest, base_slot, base_temp);
                    cinst.src1 = clone_operand_remap(&cbb->insts[ci].src1, base_slot, base_temp);
                    cinst.src2 = clone_operand_remap(&cbb->insts[ci].src2, base_slot, base_temp);
                    cinst.call_target = cbb->insts[ci].call_target ? ak_strdup(cbb->insts[ci].call_target) : NULL;
                    new_insts[w++] = cinst;
                }
                const IRInst *cret = &cbb->insts[cbb->inst_count - 1];
                if (call->dest.kind != OP_NONE) {
                    IRInst rmov = {0};
                    rmov.opcode = IR_MOV;
                    rmov.dest = call->dest;
                    call->dest.kind = OP_NONE;
                    rmov.src1 = (cret->src1.kind != OP_NONE)
                                    ? clone_operand_remap(&cret->src1, base_slot, base_temp)
                                    : (IROperand){.kind = OP_IMM_I64, .type = call->dest.type, .as.imm_i64 = 0};
                    rmov.line = call->line;
                    rmov.column = call->column;
                    new_insts[w++] = rmov;
                }
                for (size_t x = k + 1; x < bb->inst_count; x++) {
                    new_insts[w++] = bb->insts[x];
                }

                for (size_t x = first_arg; x <= k; x++) {
                    free_inst_fields(&bb->insts[x]);
                }
                free(bb->insts);
                bb->insts = new_insts;
                bb->inst_count = w;
                bb->inst_cap = new_total;
                k = first_arg + repl_len;
                if (k > 0) k--;
                inlines_done++;
            }
        }
    }
}

static IROperand clone_operand_with_tmap(const IROperand *o, const int *temp_map, int temp_map_len) {
    IROperand r = *o;
    if (r.kind == OP_VAR) {
        r.as.var.name = r.as.var.name ? ak_strdup(r.as.var.name) : NULL;
    } else if (r.kind == OP_TEMP && r.as.temp_id >= 0 && r.as.temp_id < temp_map_len) {
        r.as.temp_id = temp_map[r.as.temp_id];
    }
    return r;
}

/* Small constant-trip-count loop unrolling for -O3 (disabled for -Os/-Oz) */
static void unroll_small_loops_in_fn(IRFunction *fn) {
    if (fn->block_count < 3) return;
    int lc = fn->local_count > 0 ? fn->local_count : 1;
    bool *addr_taken = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    mark_addr_taken_locals(fn, addr_taken);
    bool cfg_changed = false;

    for (size_t h = 1; h < fn->block_count; h++) {
        size_t pre = SIZE_MAX, body = SIZE_MAX;
        int pre_cnt = 0, back_cnt = 0;
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) continue;
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            bool goes_h = (last->opcode == IR_JMP && last->target_bb == h) ||
                          (last->opcode == IR_BR && (last->target_bb == h || last->false_bb == h));
            if (!goes_h) continue;
            if (b < h) { pre = b; pre_cnt++; }
            else { body = b; back_cnt++; }
        }
        if (pre_cnt != 1 || back_cnt != 1) continue;

        IRBasicBlock *pre_bb = &fn->blocks[pre];
        IRBasicBlock *h_bb = &fn->blocks[h];
        IRBasicBlock *b_bb = &fn->blocks[body];
        if (pre_bb->inst_count == 0 || pre_bb->insts[pre_bb->inst_count - 1].opcode != IR_JMP) continue;
        if (b_bb->inst_count == 0 || b_bb->insts[b_bb->inst_count - 1].opcode != IR_JMP ||
            b_bb->insts[b_bb->inst_count - 1].target_bb != h) continue;
        if (b_bb->inst_count > 16) continue;

        if (h_bb->inst_count != 2) continue;
        const IRInst *cmp = &h_bb->insts[0];
        const IRInst *br = &h_bb->insts[1];
        if ((cmp->opcode != IR_LT && cmp->opcode != IR_LTE) ||
            br->opcode != IR_BR || br->target_bb != body ||
            cmp->dest.kind != OP_TEMP || br->src1.kind != OP_TEMP ||
            cmp->dest.as.temp_id != br->src1.as.temp_id) {
            continue;
        }
        if (cmp->src1.kind != OP_VAR || cmp->src2.kind != OP_IMM_I64) continue;
        int iv_slot = cmp->src1.as.var.slot_id;
        if (iv_slot < 0 || iv_slot >= fn->local_count || addr_taken[iv_slot]) continue;

        int64_t start_val = 0;
        bool found_init = false;
        for (ptrdiff_t k = (ptrdiff_t)pre_bb->inst_count - 2; k >= 0; k--) {
            const IRInst *pi = &pre_bb->insts[k];
            if (pi->opcode == IR_MOV && pi->dest.kind == OP_VAR && pi->dest.as.var.slot_id == iv_slot) {
                if (pi->src1.kind == OP_IMM_I64) {
                    start_val = pi->src1.as.imm_i64;
                    found_init = true;
                }
                break;
            }
        }
        if (!found_init) continue;

        int iv_writes = 0;
        int64_t step_val = 0;
        bool step_ok = false;
        for (size_t k = 0; k + 1 < b_bb->inst_count; k++) {
            const IRInst *bi = &b_bb->insts[k];
            if (bi->dest.kind == OP_VAR && bi->dest.as.var.slot_id == iv_slot) {
                iv_writes++;
                if (k >= 1 && bi->opcode == IR_MOV && bi->src1.kind == OP_TEMP &&
                    b_bb->insts[k - 1].opcode == IR_ADD &&
                    b_bb->insts[k - 1].dest.kind == OP_TEMP &&
                    b_bb->insts[k - 1].dest.as.temp_id == bi->src1.as.temp_id &&
                    b_bb->insts[k - 1].src1.kind == OP_VAR &&
                    b_bb->insts[k - 1].src1.as.var.slot_id == iv_slot &&
                    b_bb->insts[k - 1].src2.kind == OP_IMM_I64 &&
                    b_bb->insts[k - 1].src2.as.imm_i64 > 0) {
                    step_val = b_bb->insts[k - 1].src2.as.imm_i64;
                    step_ok = true;
                }
            }
        }
        if (iv_writes != 1 || !step_ok || step_val <= 0) continue;

        int64_t end_limit = cmp->src2.as.imm_i64 + (cmp->opcode == IR_LTE ? 1 : 0);
        if (end_limit <= start_val) continue;
        int64_t trips = (end_limit - start_val + step_val - 1) / step_val;
        if (trips <= 0 || trips > 8) continue;

        int orig_tc = fn->temp_count > 0 ? fn->temp_count : 1;
        bool *def_in_body = (bool *)ak_calloc((size_t)orig_tc, sizeof(bool));
        bool *seen_in_body = (bool *)ak_calloc((size_t)orig_tc, sizeof(bool));
        size_t body_len = b_bb->inst_count - 1;
        bool temps_safe = true;
        for (size_t ci = 0; ci < body_len; ci++) {
            const IRInst *bi = &b_bb->insts[ci];
            if (bi->dest.kind == OP_TEMP && bi->dest.as.temp_id >= 0 && bi->dest.as.temp_id < orig_tc &&
                inst_writes_dest_op(bi)) {
                def_in_body[bi->dest.as.temp_id] = true;
            }
        }
        for (size_t ci = 0; ci < body_len && temps_safe; ci++) {
            const IRInst *bi = &b_bb->insts[ci];
            const IROperand *reads[3] = {
                &bi->src1,
                &bi->src2,
                inst_reads_dest_op(bi->opcode) ? &bi->dest : NULL
            };
            for (int r = 0; r < 3; r++) {
                if (reads[r] && reads[r]->kind == OP_TEMP &&
                    reads[r]->as.temp_id >= 0 && reads[r]->as.temp_id < orig_tc) {
                    int tid = reads[r]->as.temp_id;
                    if (def_in_body[tid] && !seen_in_body[tid]) {
                        temps_safe = false;
                        break;
                    }
                }
            }
            if (bi->dest.kind == OP_TEMP && bi->dest.as.temp_id >= 0 && bi->dest.as.temp_id < orig_tc &&
                inst_writes_dest_op(bi)) {
                seen_in_body[bi->dest.as.temp_id] = true;
            }
        }
        for (size_t ob = 0; ob < fn->block_count && temps_safe; ob++) {
            if (ob == body) continue;
            const IRBasicBlock *obb = &fn->blocks[ob];
            for (size_t oi = 0; oi < obb->inst_count; oi++) {
                const IRInst *ins = &obb->insts[oi];
                if ((ins->src1.kind == OP_TEMP && ins->src1.as.temp_id >= 0 && ins->src1.as.temp_id < orig_tc && def_in_body[ins->src1.as.temp_id]) ||
                    (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id >= 0 && ins->src2.as.temp_id < orig_tc && def_in_body[ins->src2.as.temp_id])) {
                    temps_safe = false;
                    break;
                }
                if (inst_reads_dest_op(ins->opcode) &&
                    ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < orig_tc &&
                    def_in_body[ins->dest.as.temp_id]) {
                    temps_safe = false;
                    break;
                }
            }
        }

        if (!temps_safe) {
            free(seen_in_body);
            free(def_in_body);
            continue;
        }

        size_t exit_bb = br->false_bb;
        int *temp_map = (int *)ak_malloc((size_t)orig_tc * sizeof(int));

        size_t total_insts = (size_t)trips * body_len + 1;
        IRInst *unrolled = (IRInst *)ak_calloc(total_insts, sizeof(IRInst));
        size_t w = 0;
        for (int64_t t = 0; t < trips; t++) {
            for (int i = 0; i < orig_tc; i++) {
                temp_map[i] = def_in_body[i] ? fn->temp_count++ : i;
            }
            for (size_t ci = 0; ci < body_len; ci++) {
                IRInst ni = b_bb->insts[ci];
                ni.phi_args = NULL;
                ni.phi_count = 0;
                ni.dest = clone_operand_with_tmap(&b_bb->insts[ci].dest, temp_map, orig_tc);
                ni.src1 = clone_operand_with_tmap(&b_bb->insts[ci].src1, temp_map, orig_tc);
                ni.src2 = clone_operand_with_tmap(&b_bb->insts[ci].src2, temp_map, orig_tc);
                ni.call_target = b_bb->insts[ci].call_target ? ak_strdup(b_bb->insts[ci].call_target) : NULL;
                unrolled[w++] = ni;
            }
        }
        IRInst jexit = {0};
        jexit.opcode = IR_JMP;
        jexit.target_bb = exit_bb;
        unrolled[w++] = jexit;

        for (size_t k = 0; k < h_bb->inst_count; k++) free_inst_fields(&h_bb->insts[k]);
        free(h_bb->insts);
        h_bb->insts = unrolled;
        h_bb->inst_count = w;
        h_bb->inst_cap = total_insts;
        cfg_changed = true;

        free(temp_map);
        free(seen_in_body);
        free(def_in_body);
    }

    if (cfg_changed) {
        ir_rebuild_cfg(fn);
        prune_unreachable_blocks_in_fn(fn);
    }

    free(addr_taken);
}

/* Loop-Invariant Code Motion (LICM) for natural loops with preheader */
static void licm_in_fn(IRFunction *fn) {
    if (fn->block_count < 3) return;
    int tc = fn->temp_count > 0 ? fn->temp_count : 1;
    int lc = fn->local_count > 0 ? fn->local_count : 1;

    bool *addr_taken = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    mark_addr_taken_locals(fn, addr_taken);

    for (size_t h = 1; h < fn->block_count; h++) {
        size_t pre = SIZE_MAX, back_tail = SIZE_MAX;
        int pre_cnt = 0, back_cnt = 0;
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) continue;
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            bool goes_h = (last->opcode == IR_JMP && last->target_bb == h) ||
                          (last->opcode == IR_BR && (last->target_bb == h || last->false_bb == h));
            if (!goes_h) continue;
            if (b < h) { pre = b; pre_cnt++; }
            else { back_tail = b; back_cnt++; }
        }
        if (pre_cnt != 1 || back_cnt != 1) continue;
        IRBasicBlock *pre_bb = &fn->blocks[pre];
        if (pre_bb->inst_count == 0 || pre_bb->insts[pre_bb->inst_count - 1].opcode != IR_JMP) continue;

        const IRBasicBlock *hbb = &fn->blocks[h];
        if (hbb->inst_count == 0 || hbb->insts[hbb->inst_count - 1].opcode != IR_BR) continue;
        size_t body_bb_idx = SIZE_MAX;
        const IRInst *hbr = &hbb->insts[hbb->inst_count - 1];
        if (hbr->target_bb >= h && hbr->target_bb <= back_tail && hbr->false_bb > back_tail) {
            body_bb_idx = hbr->target_bb;
        } else if (hbr->false_bb >= h && hbr->false_bb <= back_tail && hbr->target_bb > back_tail) {
            body_bb_idx = hbr->false_bb;
        } else {
            continue;
        }

        if (body_bb_idx != back_tail) continue;
        IRBasicBlock *body_bb = &fn->blocks[body_bb_idx];
        if (body_bb->inst_count == 0 || body_bb->insts[body_bb->inst_count - 1].opcode != IR_JMP ||
            body_bb->insts[body_bb->inst_count - 1].target_bb != h) {
            continue;
        }

        bool *var_mod = (bool *)ak_calloc((size_t)lc, sizeof(bool));
        int *temp_loop_defs = (int *)ak_calloc((size_t)tc, sizeof(int));
        for (int pass = 0; pass < 2; pass++) {
            const IRBasicBlock *lbb = (pass == 0) ? hbb : body_bb;
            for (size_t k = 0; k < lbb->inst_count; k++) {
                const IRInst *ins = &lbb->insts[k];
                if (ins->dest.kind == OP_VAR && ins->dest.as.var.slot_id >= 0 && ins->dest.as.var.slot_id < fn->local_count) {
                    var_mod[ins->dest.as.var.slot_id] = true;
                } else if (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < fn->temp_count) {
                    temp_loop_defs[ins->dest.as.temp_id]++;
                }
            }
        }

        bool hoisted_any = true;
        while (hoisted_any) {
            hoisted_any = false;
            for (size_t k = 0; k + 1 < body_bb->inst_count; k++) {
                IRInst *ins = &body_bb->insts[k];
                if (!is_pure_instruction(ins->opcode) || ins->opcode == IR_MOV || ins->opcode == IR_PHI) continue;
                if (ins->dest.kind != OP_TEMP || ins->dest.as.temp_id < 0 || ins->dest.as.temp_id >= fn->temp_count) continue;
                if (temp_loop_defs[ins->dest.as.temp_id] != 1) continue;

                bool op1_inv = (ins->src1.kind == OP_NONE || ins->src1.kind == OP_IMM_I64 ||
                                ins->src1.kind == OP_IMM_F64 || ins->src1.kind == OP_IMM_STR) ||
                               (ins->src1.kind == OP_VAR && ins->src1.as.var.slot_id >= 0 &&
                                ins->src1.as.var.slot_id < fn->local_count &&
                                !addr_taken[ins->src1.as.var.slot_id] && !var_mod[ins->src1.as.var.slot_id]) ||
                               (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id >= 0 &&
                                ins->src1.as.temp_id < fn->temp_count &&
                                temp_loop_defs[ins->src1.as.temp_id] == 0);
                bool op2_inv = (ins->src2.kind == OP_NONE || ins->src2.kind == OP_IMM_I64 ||
                                ins->src2.kind == OP_IMM_F64 || ins->src2.kind == OP_IMM_STR) ||
                               (ins->src2.kind == OP_VAR && ins->src2.as.var.slot_id >= 0 &&
                                ins->src2.as.var.slot_id < fn->local_count &&
                                !addr_taken[ins->src2.as.var.slot_id] && !var_mod[ins->src2.as.var.slot_id]) ||
                               (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id >= 0 &&
                                ins->src2.as.temp_id < fn->temp_count &&
                                temp_loop_defs[ins->src2.as.temp_id] == 0);
                if (!op1_inv || !op2_inv) continue;

                if (pre_bb->inst_count == pre_bb->inst_cap) {
                    size_t nc = pre_bb->inst_cap == 0 ? 16 : pre_bb->inst_cap * 2;
                    pre_bb->insts = (IRInst *)ak_realloc(pre_bb->insts, nc * sizeof(IRInst));
                    pre_bb->inst_cap = nc;
                }
                IRInst moved = *ins;
                pre_bb->insts[pre_bb->inst_count] = pre_bb->insts[pre_bb->inst_count - 1];
                pre_bb->insts[pre_bb->inst_count - 1] = moved;
                pre_bb->inst_count++;

                temp_loop_defs[moved.dest.as.temp_id] = 0;
                for (size_t m = k; m + 1 < body_bb->inst_count; m++) {
                    body_bb->insts[m] = body_bb->insts[m + 1];
                }
                body_bb->inst_count--;
                hoisted_any = true;
                break;
            }
        }

        free(var_mod);
        free(temp_loop_defs);
    }

    free(addr_taken);
}

/* ==================== Dominator Tree & Dominance Frontiers ==================== */

typedef struct {
    size_t n;
    size_t rpo_count;
    size_t *rpo;
    ptrdiff_t *rpo_pos;
    size_t *idom;
    size_t **dom_children;
    size_t *dom_child_cnt;
    size_t **df;
    size_t *df_cnt;
} DomInfo;

static void dfs_postorder(const IRFunction *fn, size_t b, bool *vis, size_t *post, size_t *post_len) {
    vis[b] = true;
    const IRBasicBlock *bb = &fn->blocks[b];
    for (size_t si = 0; si < bb->succ_count; si++) {
        size_t s = bb->succs[si];
        if (s < fn->block_count && !vis[s]) {
            dfs_postorder(fn, s, vis, post, post_len);
        }
    }
    post[(*post_len)++] = b;
}

static size_t dom_intersect(const size_t *idom, const ptrdiff_t *rpo_pos, size_t b1, size_t b2) {
    size_t f1 = b1, f2 = b2;
    while (f1 != f2) {
        while (rpo_pos[f1] > rpo_pos[f2]) f1 = idom[f1];
        while (rpo_pos[f2] > rpo_pos[f1]) f2 = idom[f2];
    }
    return f1;
}

static void build_dom_info(const IRFunction *fn, DomInfo *di) {
    memset(di, 0, sizeof(*di));
    size_t n = fn->block_count;
    di->n = n;
    if (n == 0) return;

    bool *vis = (bool *)ak_calloc(n, sizeof(bool));
    size_t *post = (size_t *)ak_malloc(n * sizeof(size_t));
    size_t post_len = 0;
    dfs_postorder(fn, 0, vis, post, &post_len);
    free(vis);

    di->rpo_count = post_len;
    di->rpo = (size_t *)ak_malloc(post_len * sizeof(size_t));
    di->rpo_pos = (ptrdiff_t *)ak_malloc(n * sizeof(ptrdiff_t));
    for (size_t i = 0; i < n; i++) di->rpo_pos[i] = -1;
    for (size_t i = 0; i < post_len; i++) {
        size_t b = post[post_len - 1 - i];
        di->rpo[i] = b;
        di->rpo_pos[b] = (ptrdiff_t)i;
    }
    free(post);

    di->idom = (size_t *)ak_malloc(n * sizeof(size_t));
    for (size_t i = 0; i < n; i++) di->idom[i] = SIZE_MAX;
    di->idom[0] = 0;

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t ri = 1; ri < di->rpo_count; ri++) {
            size_t b = di->rpo[ri];
            const IRBasicBlock *bb = &fn->blocks[b];
            size_t new_idom = SIZE_MAX;
            for (size_t pi = 0; pi < bb->pred_count; pi++) {
                size_t p = bb->preds[pi];
                if (p < n && di->idom[p] != SIZE_MAX) {
                    if (new_idom == SIZE_MAX) new_idom = p;
                    else new_idom = dom_intersect(di->idom, di->rpo_pos, p, new_idom);
                }
            }
            if (new_idom != SIZE_MAX && di->idom[b] != new_idom) {
                di->idom[b] = new_idom;
                changed = true;
            }
        }
    }

    di->dom_children = (size_t **)ak_calloc(n, sizeof(size_t *));
    di->dom_child_cnt = (size_t *)ak_calloc(n, sizeof(size_t));
    for (size_t ri = 1; ri < di->rpo_count; ri++) {
        size_t b = di->rpo[ri];
        size_t p = di->idom[b];
        if (p < n && p != b) {
            di->dom_children[p] = (size_t *)ak_realloc(
                di->dom_children[p], (di->dom_child_cnt[p] + 1) * sizeof(size_t));
            di->dom_children[p][di->dom_child_cnt[p]++] = b;
        }
    }

    di->df = (size_t **)ak_calloc(n, sizeof(size_t *));
    di->df_cnt = (size_t *)ak_calloc(n, sizeof(size_t));
    for (size_t b = 0; b < n; b++) {
        if (di->rpo_pos[b] < 0) continue;
        const IRBasicBlock *bb = &fn->blocks[b];
        if (bb->pred_count < 2) continue;
        for (size_t pi = 0; pi < bb->pred_count; pi++) {
            size_t runner = bb->preds[pi];
            if (runner >= n || di->rpo_pos[runner] < 0) continue;
            while (runner != di->idom[b] && runner < n) {
                bool dup = false;
                for (size_t k = 0; k < di->df_cnt[runner]; k++) {
                    if (di->df[runner][k] == b) { dup = true; break; }
                }
                if (!dup) {
                    di->df[runner] = (size_t *)ak_realloc(
                        di->df[runner], (di->df_cnt[runner] + 1) * sizeof(size_t));
                    di->df[runner][di->df_cnt[runner]++] = b;
                }
                if (runner == 0 || runner == di->idom[runner]) break;
                runner = di->idom[runner];
            }
        }
    }
}

static void free_dom_info(DomInfo *di) {
    if (!di) return;
    for (size_t i = 0; i < di->n; i++) {
        if (di->dom_children) free(di->dom_children[i]);
        if (di->df) free(di->df[i]);
    }
    free(di->dom_children);
    free(di->dom_child_cnt);
    free(di->df);
    free(di->df_cnt);
    free(di->idom);
    free(di->rpo);
    free(di->rpo_pos);
    memset(di, 0, sizeof(*di));
}

/* ==================== SSA Construction (mem2reg + multi-def temps) ==================== */

typedef struct {
    IROperand *items;
    size_t count;
    size_t cap;
} OpStack;

typedef struct {
    IRFunction *fn;
    const DomInfo *di;
    size_t num_cands;
    int lc;
    int orig_tc;
    bool *cand_promotable;
    IRType *cand_ty;
    OpStack *stacks;
    size_t init_param_movs;
    size_t **phi_cand_ids; /* [b][k] -> candidate ID */
} SsaRenameCtx;

static void opstack_push(OpStack *st, IROperand op) {
    if (st->count == st->cap) {
        size_t nc = st->cap == 0 ? 8 : st->cap * 2;
        st->items = (IROperand *)ak_realloc(st->items, nc * sizeof(IROperand));
        st->cap = nc;
    }
    st->items[st->count++] = clone_operand_exact(&op);
}

static IROperand opstack_top(const OpStack *st, IRType fallback_ty) {
    if (st->count > 0) {
        return clone_operand_exact(&st->items[st->count - 1]);
    }
    IROperand z = {0};
    if (fallback_ty == IR_TY_F32 || fallback_ty == IR_TY_F64) {
        z.kind = OP_IMM_F64;
        z.type = fallback_ty;
        z.as.imm_f64 = 0.0;
    } else {
        z.kind = OP_IMM_I64;
        z.type = fallback_ty;
        z.as.imm_i64 = 0;
    }
    return z;
}

static void opstack_pop_to(OpStack *st, size_t target_sz) {
    while (st->count > target_sz) {
        st->count--;
        free_operand_var(&st->items[st->count]);
    }
}

static ptrdiff_t cand_id_of_op(const SsaRenameCtx *rc, const IROperand *op) {
    if (op->kind == OP_VAR && op->as.var.slot_id >= 0 && op->as.var.slot_id < rc->lc) {
        ptrdiff_t c = (ptrdiff_t)op->as.var.slot_id;
        return rc->cand_promotable[c] ? c : -1;
    }
    if (op->kind == OP_TEMP && op->as.temp_id >= 0 && op->as.temp_id < rc->orig_tc) {
        ptrdiff_t c = (ptrdiff_t)rc->lc + (ptrdiff_t)op->as.temp_id;
        return rc->cand_promotable[c] ? c : -1;
    }
    return -1;
}

static void rename_ssa_block(SsaRenameCtx *rc, size_t b) {
    IRFunction *fn = rc->fn;
    IRBasicBlock *bb = &fn->blocks[b];
    size_t *saved_sz = (size_t *)ak_malloc(rc->num_cands * sizeof(size_t));
    for (size_t c = 0; c < rc->num_cands; c++) {
        saved_sz[c] = rc->stacks[c].count;
    }

    size_t start_k = 0;
    while (start_k < bb->inst_count && bb->insts[start_k].opcode == IR_PHI) {
        IRInst *phi = &bb->insts[start_k];
        size_t c = rc->phi_cand_ids[b][start_k];
        int nt = fn->temp_count++;
        phi->dest.kind = OP_TEMP;
        phi->dest.type = rc->cand_ty[c];
        phi->dest.as.temp_id = nt;
        opstack_push(&rc->stacks[c], phi->dest);
        start_k++;
    }

    if (b == 0) {
        start_k += rc->init_param_movs;
    }

    for (size_t k = start_k; k < bb->inst_count; k++) {
        IRInst *ins = &bb->insts[k];

        /* Rewrite reads first */
        if (ins->opcode != IR_ADDR_OF) {
            IROperand *reads[3] = {
                &ins->src1,
                &ins->src2,
                inst_reads_dest_op(ins->opcode) ? &ins->dest : NULL
            };
            for (int r = 0; r < 3; r++) {
                if (!reads[r]) continue;
                ptrdiff_t c = cand_id_of_op(rc, reads[r]);
                if (c >= 0) {
                    IROperand cur = opstack_top(&rc->stacks[c], rc->cand_ty[c]);
                    cur.type = reads[r]->type;
                    free_operand_var(reads[r]);
                    *reads[r] = cur;
                }
            }
        }

        /* Rewrite write destination */
        if (inst_writes_dest_op(ins)) {
            ptrdiff_t c = cand_id_of_op(rc, &ins->dest);
            if (c >= 0) {
                int nt = fn->temp_count++;
                IRType dty = rc->cand_ty[c];
                free_operand_var(&ins->dest);
                ins->dest.kind = OP_TEMP;
                ins->dest.type = dty;
                ins->dest.as.temp_id = nt;
                opstack_push(&rc->stacks[c], ins->dest);
            }
        }
    }

    /* Fill incoming phi operands in CFG successors */
    for (size_t si = 0; si < bb->succ_count; si++) {
        size_t succ = bb->succs[si];
        if (succ >= fn->block_count) continue;
        IRBasicBlock *sbb = &fn->blocks[succ];
        size_t occ = 0;
        for (size_t psi = 0; psi < si; psi++) {
            if (bb->succs[psi] == succ) occ++;
        }
        for (size_t k = 0; k < sbb->inst_count && sbb->insts[k].opcode == IR_PHI; k++) {
            IRInst *phi = &sbb->insts[k];
            size_t c = rc->phi_cand_ids[succ][k];
            size_t seen = 0;
            for (size_t pi = 0; pi < phi->phi_count; pi++) {
                if (phi->phi_args[pi].pred_bb == b) {
                    if (seen == occ) {
                        free_operand_var(&phi->phi_args[pi].value);
                        phi->phi_args[pi].value = opstack_top(&rc->stacks[c], rc->cand_ty[c]);
                        break;
                    }
                    seen++;
                }
            }
        }
    }

    /* Recurse down dominator tree */
    for (size_t ci = 0; ci < rc->di->dom_child_cnt[b]; ci++) {
        rename_ssa_block(rc, rc->di->dom_children[b][ci]);
    }

    for (size_t c = 0; c < rc->num_cands; c++) {
        opstack_pop_to(&rc->stacks[c], saved_sz[c]);
    }
    free(saved_sz);
}

static void construct_ssa_in_fn(IRFunction *fn) {
    if (!fn || fn->block_count == 0 || fn->in_ssa) return;
    prune_unreachable_blocks_in_fn(fn);

    /* Ensure entry block 0 has zero predecessors (split if TCO jumps to 0) */
    if (fn->blocks[0].pred_count > 0) {
        size_t old_n = fn->block_count;
        if (old_n == fn->block_cap) {
            fn->block_cap = fn->block_cap == 0 ? 8 : fn->block_cap * 2;
            fn->blocks = (IRBasicBlock *)ak_realloc(fn->blocks, fn->block_cap * sizeof(IRBasicBlock));
        }
        for (size_t b = old_n; b > 0; b--) {
            fn->blocks[b] = fn->blocks[b - 1];
            fn->blocks[b].id = b;
            IRBasicBlock *bb = &fn->blocks[b];
            for (size_t k = 0; k < bb->inst_count; k++) {
                IRInst *ins = &bb->insts[k];
                if (ins->opcode == IR_JMP) ins->target_bb += 1;
                else if (ins->opcode == IR_BR) {
                    ins->target_bb += 1;
                    ins->false_bb += 1;
                } else if (ins->opcode == IR_PHI) {
                    for (size_t pi = 0; pi < ins->phi_count; pi++) {
                        ins->phi_args[pi].pred_bb += 1;
                    }
                }
            }
        }
        IRBasicBlock entry = {0};
        entry.id = 0;
        entry.label = ak_strdup("ssa_entry");
        entry.insts = (IRInst *)ak_calloc(1, sizeof(IRInst));
        entry.inst_count = 1;
        entry.inst_cap = 1;
        entry.insts[0].opcode = IR_JMP;
        entry.insts[0].target_bb = 1;
        entry.terminated = true;
        fn->blocks[0] = entry;
        fn->block_count = old_n + 1;
        ir_rebuild_cfg(fn);
    }

    int lc = fn->local_count;
    int tc = fn->temp_count;
    size_t num_cands = (size_t)lc + (size_t)tc;
    if (num_cands == 0) {
        fn->in_ssa = true;
        return;
    }

    bool *addr_taken = lc > 0 ? (bool *)ak_calloc((size_t)lc, sizeof(bool)) : NULL;
    mark_addr_taken_locals(fn, addr_taken);

    bool *is_param_slot = lc > 0 ? (bool *)ak_calloc((size_t)lc, sizeof(bool)) : NULL;
    bool *cand_promotable = (bool *)ak_calloc(num_cands, sizeof(bool));
    bool *cand_mixed = (bool *)ak_calloc(num_cands, sizeof(bool));
    IRType *cand_ty = (IRType *)ak_calloc(num_cands, sizeof(IRType));
    int *temp_defs = tc > 0 ? (int *)ak_calloc((size_t)tc, sizeof(int)) : NULL;

    for (int p = 0; p < fn->param_count; p++) {
        int s = fn->param_slots[p];
        if (s >= 0 && s < lc) {
            is_param_slot[s] = true;
            if (fn->param_types[p] != IR_TY_VOID) cand_ty[s] = fn->param_types[p];
        }
    }

    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (inst_writes_dest_op(ins) && ins->dest.kind == OP_TEMP &&
                ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < tc) {
                temp_defs[ins->dest.as.temp_id]++;
            }
            const IROperand *ops[3] = {&ins->dest, &ins->src1, &ins->src2};
            for (int oi = 0; oi < 3; oi++) {
                const IROperand *op = ops[oi];
                ptrdiff_t c = -1;
                if (op->kind == OP_VAR && op->as.var.slot_id >= 0 && op->as.var.slot_id < lc) {
                    c = (ptrdiff_t)op->as.var.slot_id;
                } else if (op->kind == OP_TEMP && op->as.temp_id >= 0 && op->as.temp_id < tc) {
                    c = (ptrdiff_t)lc + (ptrdiff_t)op->as.temp_id;
                }
                if (c >= 0 && op->type != IR_TY_VOID) {
                    if (cand_ty[c] == IR_TY_VOID) cand_ty[c] = op->type;
                    else if (cand_ty[c] != op->type) cand_mixed[c] = true;
                }
            }
        }
    }

    for (int s = 0; s < lc; s++) {
        if (!addr_taken[s] && !cand_mixed[s]) {
            if (cand_ty[s] == IR_TY_VOID) cand_ty[s] = IR_TY_I64;
            cand_promotable[s] = true;
        }
    }
    for (int t = 0; t < tc; t++) {
        size_t c = (size_t)lc + (size_t)t;
        if (temp_defs[t] > 1 && !cand_mixed[c]) {
            if (cand_ty[c] == IR_TY_VOID) cand_ty[c] = IR_TY_I64;
            cand_promotable[c] = true;
        }
    }

    /* Insert initial param MOVs at top of entry block 0 for non-addr-taken params */
    size_t init_param_movs = 0;
    OpStack *stacks = (OpStack *)ak_calloc(num_cands, sizeof(OpStack));
    for (int s = 0; s < lc; s++) {
        if (!cand_promotable[s]) continue;
        if (!is_param_slot[s]) {
            IROperand z = {0};
            if (cand_ty[s] == IR_TY_F32 || cand_ty[s] == IR_TY_F64) {
                z.kind = OP_IMM_F64; z.type = cand_ty[s]; z.as.imm_f64 = 0.0;
            } else {
                z.kind = OP_IMM_I64; z.type = cand_ty[s]; z.as.imm_i64 = 0;
            }
            opstack_push(&stacks[s], z);
        }
    }

    if (fn->param_count > 0) {
        size_t pmov_cnt = 0;
        for (int p = 0; p < fn->param_count; p++) {
            int s = fn->param_slots[p];
            if (s >= 0 && s < lc && cand_promotable[s]) pmov_cnt++;
        }
        if (pmov_cnt > 0) {
            IRBasicBlock *b0 = &fn->blocks[0];
            size_t need = b0->inst_count + pmov_cnt;
            if (need > b0->inst_cap) {
                b0->insts = (IRInst *)ak_realloc(b0->insts, need * sizeof(IRInst));
                b0->inst_cap = need;
            }
            memmove(&b0->insts[pmov_cnt], b0->insts, b0->inst_count * sizeof(IRInst));
            b0->inst_count += pmov_cnt;
            size_t wi = 0;
            for (int p = 0; p < fn->param_count; p++) {
                int s = fn->param_slots[p];
                if (s < 0 || s >= lc || !cand_promotable[s]) continue;
                int pt = fn->temp_count++;
                IRInst mv = {0};
                mv.opcode = IR_MOV;
                mv.dest.kind = OP_TEMP;
                mv.dest.type = cand_ty[s];
                mv.dest.as.temp_id = pt;
                mv.src1.kind = OP_VAR;
                mv.src1.type = cand_ty[s];
                mv.src1.as.var.name = (fn->local_names && fn->local_names[s])
                                          ? ak_strdup(fn->local_names[s])
                                          : ak_strdup("param");
                mv.src1.as.var.slot_id = s;
                b0->insts[wi++] = mv;
                opstack_push(&stacks[s], mv.dest);
            }
            init_param_movs = pmov_cnt;
        }
    }

    DomInfo di;
    build_dom_info(fn, &di);

    size_t n = fn->block_count;
    size_t **phi_cands = (size_t **)ak_calloc(n, sizeof(size_t *));
    size_t *block_phi_cnt = (size_t *)ak_calloc(n, sizeof(size_t));

    /* Collect defining blocks + uses per candidate and place IR_PHI at DF */
    size_t *def_b_cnt = (size_t *)ak_calloc(num_cands, sizeof(size_t));
    size_t **def_bs = (size_t **)ak_calloc(num_cands, sizeof(size_t *));
    bool *cand_used = (bool *)ak_calloc(num_cands, sizeof(bool));

    for (size_t b = 0; b < n; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        size_t start_k = (b == 0) ? init_param_movs : 0;
        for (size_t k = start_k; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            const IROperand *reads[3] = {
                &ins->src1,
                &ins->src2,
                inst_reads_dest_op(ins->opcode) ? &ins->dest : NULL
            };
            for (int r = 0; r < 3; r++) {
                if (!reads[r]) continue;
                size_t c = SIZE_MAX;
                if (reads[r]->kind == OP_VAR && reads[r]->as.var.slot_id >= 0 && reads[r]->as.var.slot_id < lc) {
                    c = (size_t)reads[r]->as.var.slot_id;
                } else if (reads[r]->kind == OP_TEMP && reads[r]->as.temp_id >= 0 && reads[r]->as.temp_id < tc) {
                    c = (size_t)lc + (size_t)reads[r]->as.temp_id;
                }
                if (c < num_cands && cand_promotable[c]) cand_used[c] = true;
            }
            if (inst_writes_dest_op(ins)) {
                size_t c = SIZE_MAX;
                if (ins->dest.kind == OP_VAR && ins->dest.as.var.slot_id >= 0 && ins->dest.as.var.slot_id < lc) {
                    c = (size_t)ins->dest.as.var.slot_id;
                } else if (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < tc) {
                    c = (size_t)lc + (size_t)ins->dest.as.temp_id;
                }
                if (c < num_cands && cand_promotable[c]) {
                    bool dup = false;
                    for (size_t i = 0; i < def_b_cnt[c]; i++) {
                        if (def_bs[c][i] == b) { dup = true; break; }
                    }
                    if (!dup) {
                        def_bs[c] = (size_t *)ak_realloc(def_bs[c], (def_b_cnt[c] + 1) * sizeof(size_t));
                        def_bs[c][def_b_cnt[c]++] = b;
                    }
                }
            }
        }
    }

    size_t *work = (size_t *)ak_malloc(n * sizeof(size_t));
    bool *in_work = (bool *)ak_malloc(n * sizeof(bool));
    bool *has_phi = (bool *)ak_malloc(n * sizeof(bool));

    for (size_t c = 0; c < num_cands; c++) {
        if (!cand_promotable[c] || !cand_used[c] || def_b_cnt[c] == 0) continue;
        /* Only need phis if defined in > 1 block OR param + body redef */
        bool has_param_entry_def = (c < (size_t)lc && is_param_slot[c]);
        if (!has_param_entry_def && def_b_cnt[c] < 2) {
            /* If single def does not dominate entry-less blocks? No, single def might not dominate all uses if inside a branch; check DF anyway */
        }

        memset(in_work, 0, n * sizeof(bool));
        memset(has_phi, 0, n * sizeof(bool));
        size_t wcnt = 0;
        if (c < (size_t)lc) {
            work[wcnt++] = 0;
            in_work[0] = true;
        }
        for (size_t i = 0; i < def_b_cnt[c]; i++) {
            size_t db = def_bs[c][i];
            if (!in_work[db]) {
                work[wcnt++] = db;
                in_work[db] = true;
            }
        }

        size_t head = 0;
        while (head < wcnt) {
            size_t x = work[head++];
            for (size_t fi = 0; fi < di.df_cnt[x]; fi++) {
                size_t y = di.df[x][fi];
                if (has_phi[y] || fn->blocks[y].pred_count < 2) continue;
                has_phi[y] = true;
                phi_cands[y] = (size_t *)ak_realloc(phi_cands[y], (block_phi_cnt[y] + 1) * sizeof(size_t));
                phi_cands[y][block_phi_cnt[y]++] = c;
                if (!in_work[y]) {
                    work[wcnt++] = y;
                    in_work[y] = true;
                }
            }
        }
    }
    free(work);
    free(in_work);
    free(has_phi);
    for (size_t c = 0; c < num_cands; c++) free(def_bs[c]);
    free(def_bs);
    free(def_b_cnt);
    free(cand_used);

    /* Materialize placeholder IR_PHI instructions at top of blocks */
    for (size_t b = 0; b < n; b++) {
        size_t pcnt = block_phi_cnt[b];
        if (pcnt == 0) continue;
        IRBasicBlock *bb = &fn->blocks[b];
        size_t need = bb->inst_count + pcnt;
        if (need > bb->inst_cap) {
            bb->insts = (IRInst *)ak_realloc(bb->insts, need * sizeof(IRInst));
            bb->inst_cap = need;
        }
        memmove(&bb->insts[pcnt], bb->insts, bb->inst_count * sizeof(IRInst));
        bb->inst_count += pcnt;
        for (size_t k = 0; k < pcnt; k++) {
            IRInst phi = {0};
            phi.opcode = IR_PHI;
            phi.dest.kind = OP_TEMP;
            phi.dest.type = cand_ty[phi_cands[b][k]];
            phi.dest.as.temp_id = 0;
            phi.phi_count = bb->pred_count;
            phi.phi_args = bb->pred_count > 0
                               ? (IRPhiIncoming *)ak_calloc(bb->pred_count, sizeof(IRPhiIncoming))
                               : NULL;
            for (size_t pi = 0; pi < bb->pred_count; pi++) {
                phi.phi_args[pi].pred_bb = bb->preds[pi];
                phi.phi_args[pi].value.kind = OP_NONE;
            }
            bb->insts[k] = phi;
        }
    }

    SsaRenameCtx rc = {0};
    rc.fn = fn;
    rc.di = &di;
    rc.num_cands = num_cands;
    rc.lc = lc;
    rc.orig_tc = tc;
    rc.cand_promotable = cand_promotable;
    rc.cand_ty = cand_ty;
    rc.stacks = stacks;
    rc.init_param_movs = init_param_movs;
    rc.phi_cand_ids = phi_cands;

    rename_ssa_block(&rc, 0);

    for (size_t b = 0; b < n; b++) free(phi_cands[b]);
    free(phi_cands);
    free(block_phi_cnt);
    for (size_t c = 0; c < num_cands; c++) {
        opstack_pop_to(&stacks[c], 0);
        free(stacks[c].items);
    }
    free(stacks);
    free_dom_info(&di);
    free(addr_taken);
    free(is_param_slot);
    free(cand_promotable);
    free(cand_mixed);
    free(cand_ty);
    free(temp_defs);

    fn->in_ssa = true;
}

/* ==================== SSA Sparse Conditional Constant Propagation (SCCP) ==================== */

typedef enum { LAT_TOP = 0, LAT_CONST_I64, LAT_CONST_F64, LAT_BOTTOM } LatKind;

typedef struct {
    LatKind kind;
    IRType ty;
    int64_t iv;
    double fv;
} SsaLat;

static void ssa_lat_meet_into(SsaLat *acc, const SsaLat *v) {
    if (v->kind == LAT_TOP || acc->kind == LAT_BOTTOM) return;
    if (acc->kind == LAT_TOP) {
        *acc = *v;
        return;
    }
    if (acc->kind != v->kind) {
        acc->kind = LAT_BOTTOM;
        return;
    }
    if (acc->kind == LAT_CONST_I64 && acc->iv != v->iv) acc->kind = LAT_BOTTOM;
    else if (acc->kind == LAT_CONST_F64 && acc->fv != v->fv) acc->kind = LAT_BOTTOM;
}

static SsaLat eval_op_lat(const IROperand *op, const SsaLat *tlat, int tc) {
    SsaLat r = {0};
    switch (op->kind) {
        case OP_IMM_I64:
            r.kind = LAT_CONST_I64;
            r.ty = op->type;
            r.iv = is_int_like_ir(op->type) ? normalize_const_width(op->as.imm_i64, op->type) : op->as.imm_i64;
            return r;
        case OP_IMM_F64:
            r.kind = LAT_CONST_F64;
            r.ty = op->type;
            r.fv = op->as.imm_f64;
            return r;
        case OP_TEMP:
            if (op->as.temp_id >= 0 && op->as.temp_id < tc) {
                return tlat[op->as.temp_id];
            }
            r.kind = LAT_BOTTOM;
            return r;
        default:
            r.kind = LAT_BOTTOM;
            return r;
    }
}

typedef struct {
    size_t bb;
    size_t inst;
} InstLoc;

typedef struct {
    InstLoc *items;
    size_t count;
    size_t cap;
} UseList;

static void add_temp_use(UseList *uses, int tc, const IROperand *op, size_t b, size_t k) {
    if (!op || op->kind != OP_TEMP) return;
    int tid = op->as.temp_id;
    if (tid < 0 || tid >= tc) return;
    UseList *ul = &uses[tid];
    if (ul->count == ul->cap) {
        size_t nc = ul->cap == 0 ? 4 : ul->cap * 2;
        ul->items = (InstLoc *)ak_realloc(ul->items, nc * sizeof(InstLoc));
        ul->cap = nc;
    }
    ul->items[ul->count++] = (InstLoc){b, k};
}

static void sccp_ssa_in_fn(IRFunction *fn) {
    if (!fn || !fn->in_ssa || fn->block_count == 0) return;
    int tc = fn->temp_count > 0 ? fn->temp_count : 1;
    size_t n = fn->block_count;

    SsaLat *tlat = (SsaLat *)ak_calloc((size_t)tc, sizeof(SsaLat));
    UseList *uses = (UseList *)ak_calloc((size_t)tc, sizeof(UseList));
    for (size_t b = 0; b < n; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_PHI) {
                for (size_t pi = 0; pi < ins->phi_count; pi++) {
                    add_temp_use(uses, tc, &ins->phi_args[pi].value, b, k);
                }
            } else {
                add_temp_use(uses, tc, &ins->src1, b, k);
                add_temp_use(uses, tc, &ins->src2, b, k);
                if (inst_reads_dest_op(ins->opcode)) {
                    add_temp_use(uses, tc, &ins->dest, b, k);
                }
            }
        }
    }

    bool *bb_exec = (bool *)ak_calloc(n, sizeof(bool));
    bool *edge_taken = (bool *)ak_calloc(n * 2, sizeof(bool)); /* [b*2 + 0/1] for succ_idx 0/1 */
    size_t *cfg_wl = (size_t *)ak_malloc(n * 4 * sizeof(size_t));
    size_t cfg_cnt = 0;
    int *ssa_wl = (int *)ak_malloc((size_t)tc * sizeof(int));
    bool *in_ssa_wl = (bool *)ak_calloc((size_t)tc, sizeof(bool));
    size_t ssa_cnt = 0;

    bb_exec[0] = true;
    cfg_wl[cfg_cnt++] = 0;

    while (cfg_cnt > 0 || ssa_cnt > 0) {
        while (cfg_cnt > 0) {
            size_t b = cfg_wl[--cfg_cnt];
            const IRBasicBlock *bb = &fn->blocks[b];
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->opcode == IR_PHI) {
                    if (ins->dest.kind != OP_TEMP) continue;
                    int dt = ins->dest.as.temp_id;
                    SsaLat res = {0};
                    for (size_t pi = 0; pi < ins->phi_count; pi++) {
                        size_t pbb = ins->phi_args[pi].pred_bb;
                        if (pbb >= n || !bb_exec[pbb]) continue;
                        /* Check if edge pbb -> b is executable */
                        const IRBasicBlock *pb = &fn->blocks[pbb];
                        bool e_exec = false;
                        for (size_t si = 0; si < pb->succ_count && si < 2; si++) {
                            if (pb->succs[si] == b && edge_taken[pbb * 2 + si]) {
                                e_exec = true;
                                break;
                            }
                        }
                        if (!e_exec) continue;
                        SsaLat argl = eval_op_lat(&ins->phi_args[pi].value, tlat, tc);
                        ssa_lat_meet_into(&res, &argl);
                    }
                    SsaLat old = tlat[dt];
                    if (res.kind != old.kind ||
                        (res.kind == LAT_CONST_I64 && res.iv != old.iv) ||
                        (res.kind == LAT_CONST_F64 && res.fv != old.fv)) {
                        tlat[dt] = res;
                        if (!in_ssa_wl[dt]) {
                            in_ssa_wl[dt] = true;
                            ssa_wl[ssa_cnt++] = dt;
                        }
                    }
                } else if (inst_writes_dest_op(ins) && ins->dest.kind == OP_TEMP) {
                    int dt = ins->dest.as.temp_id;
                    SsaLat res = {.kind = LAT_BOTTOM};
                    SsaLat l1 = eval_op_lat(&ins->src1, tlat, tc);
                    SsaLat l2 = eval_op_lat(&ins->src2, tlat, tc);
                    if (ins->opcode == IR_MOV) {
                        if (ins->src1.kind != OP_VAR) res = l1;
                    } else if (ins->opcode == IR_CAST) {
                        if (l1.kind == LAT_TOP) res.kind = LAT_TOP;
                        else if (l1.kind == LAT_CONST_I64 &&
                                 is_int_like_ir(ins->src1.type) && is_int_like_ir(ins->dest.type)) {
                            res.kind = LAT_CONST_I64;
                            res.ty = ins->dest.type;
                            res.iv = normalize_const_width(l1.iv, ins->dest.type);
                        }
                    } else if (ins->opcode == IR_NEG || ins->opcode == IR_NOT || ins->opcode == IR_BIT_NOT) {
                        if (l1.kind == LAT_TOP) res.kind = LAT_TOP;
                        else if (l1.kind == LAT_CONST_I64) {
                            int64_t out = 0;
                            if (ins->opcode == IR_NEG) out = (l1.iv == INT64_MIN) ? l1.iv : -l1.iv;
                            else if (ins->opcode == IR_BIT_NOT) out = ~l1.iv;
                            else out = (l1.iv == 0) ? 1 : 0;
                            res.kind = LAT_CONST_I64;
                            res.ty = ins->dest.type;
                            res.iv = normalize_const_width(out, ins->dest.type);
                        }
                    } else if (ins->opcode == IR_FNEG) {
                        if (l1.kind == LAT_TOP) res.kind = LAT_TOP;
                        else if (l1.kind == LAT_CONST_F64) {
                            res.kind = LAT_CONST_F64;
                            res.ty = ins->dest.type;
                            res.fv = -l1.fv;
                        }
                    } else {
                        int64_t iv = 0;
                        double fv = 0.0;
                        bool is_cmp = false;
                        if (l1.kind == LAT_TOP || (ins->src2.kind != OP_NONE && l2.kind == LAT_TOP)) {
                            res.kind = LAT_TOP;
                        } else if (l1.kind == LAT_CONST_I64 && l2.kind == LAT_CONST_I64 &&
                                   eval_const_i64(ins->opcode, ins->dest.type, l1.iv, l2.iv, &iv)) {
                            res.kind = LAT_CONST_I64;
                            res.ty = ins->dest.type;
                            res.iv = iv;
                        } else if (l1.kind == LAT_CONST_F64 && l2.kind == LAT_CONST_F64 &&
                                   eval_const_f64(ins->opcode, ins->src1.type, l1.fv, l2.fv, &fv, &iv, &is_cmp)) {
                            if (is_cmp) {
                                res.kind = LAT_CONST_I64; res.ty = ins->dest.type; res.iv = iv;
                            } else {
                                res.kind = LAT_CONST_F64; res.ty = ins->dest.type; res.fv = fv;
                            }
                        }
                    }

                    SsaLat old = tlat[dt];
                    if (res.kind != old.kind ||
                        (res.kind == LAT_CONST_I64 && res.iv != old.iv) ||
                        (res.kind == LAT_CONST_F64 && res.fv != old.fv)) {
                        tlat[dt] = res;
                        if (!in_ssa_wl[dt]) {
                            in_ssa_wl[dt] = true;
                            ssa_wl[ssa_cnt++] = dt;
                        }
                    }
                } else if (ins->opcode == IR_JMP) {
                    if (bb->succ_count >= 1 && !edge_taken[b * 2]) {
                        edge_taken[b * 2] = true;
                        size_t t = bb->succs[0];
                        if (t < n) {
                            bb_exec[t] = true;
                            cfg_wl[cfg_cnt++] = t;
                        }
                    }
                } else if (ins->opcode == IR_BR) {
                    SsaLat cl = eval_op_lat(&ins->src1, tlat, tc);
                    if (cl.kind == LAT_TOP) continue;
                    bool take_true = (cl.kind == LAT_BOTTOM) || (cl.kind == LAT_CONST_I64 && cl.iv != 0);
                    bool take_false = (cl.kind == LAT_BOTTOM) || (cl.kind == LAT_CONST_I64 && cl.iv == 0);
                    if (take_true && bb->succ_count >= 1 && !edge_taken[b * 2]) {
                        edge_taken[b * 2] = true;
                        size_t t = bb->succs[0];
                        if (t < n) {
                            bb_exec[t] = true;
                            cfg_wl[cfg_cnt++] = t;
                        }
                    }
                    if (take_false && bb->succ_count >= 2 && !edge_taken[b * 2 + 1]) {
                        edge_taken[b * 2 + 1] = true;
                        size_t f = bb->succs[1];
                        if (f < n) {
                            bb_exec[f] = true;
                            cfg_wl[cfg_cnt++] = f;
                        }
                    }
                }
            }
        }

        while (ssa_cnt > 0) {
            int tid = ssa_wl[--ssa_cnt];
            in_ssa_wl[tid] = false;
            UseList *ul = &uses[tid];
            for (size_t ui = 0; ui < ul->count; ui++) {
                size_t ub = ul->items[ui].bb;
                if (!bb_exec[ub]) continue;
                /* Re-evaluate ub cleanly via cfg_wl */
                bool dup = false;
                for (size_t ci = 0; ci < cfg_cnt; ci++) {
                    if (cfg_wl[ci] == ub) { dup = true; break; }
                }
                if (!dup) cfg_wl[cfg_cnt++] = ub;
            }
        }
    }

    /* Materialize constants, trivial phis/copies, and constant branches */
    int *copy_of = (int *)ak_malloc((size_t)tc * sizeof(int));
    for (int i = 0; i < tc; i++) copy_of[i] = -1;
    for (size_t b = 0; b < n; b++) {
        if (!bb_exec[b]) continue;
        IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_MOV && ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_TEMP && ins->dest.type == ins->src1.type) {
                int dt = ins->dest.as.temp_id;
                int st = ins->src1.as.temp_id;
                if (dt >= 0 && dt < tc && st >= 0 && st < tc && dt != st) {
                    copy_of[dt] = st;
                }
            } else if (ins->opcode == IR_PHI && ins->dest.kind == OP_TEMP) {
                int dt = ins->dest.as.temp_id;
                int common_t = -2;
                for (size_t pi = 0; pi < ins->phi_count; pi++) {
                    const IROperand *pv = &ins->phi_args[pi].value;
                    if (pv->kind != OP_TEMP) { common_t = -1; break; }
                    if (pv->as.temp_id == dt) continue;
                    if (common_t == -2) common_t = pv->as.temp_id;
                    else if (common_t != pv->as.temp_id) { common_t = -1; break; }
                }
                if (common_t >= 0 && common_t < tc && common_t != dt) {
                    copy_of[dt] = common_t;
                }
            }
        }
    }
    /* Path-compress copy_of safely (max tc steps avoids any theoretical cycle) */
    for (int i = 0; i < tc; i++) {
        int cur = copy_of[i];
        int steps = 0;
        while (cur >= 0 && cur < tc && copy_of[cur] >= 0 && steps < tc) {
            cur = copy_of[cur];
            steps++;
        }
        if (steps < tc && cur != i) copy_of[i] = cur;
        else if (steps >= tc) copy_of[i] = -1;
    }

    bool cfg_changed = false;
    for (size_t b = 0; b < n; b++) {
        if (!bb_exec[b]) continue;
        IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_PHI) {
                for (size_t pi = 0; pi < ins->phi_count; pi++) {
                    IROperand *pv = &ins->phi_args[pi].value;
                    if (pv->kind == OP_TEMP && pv->as.temp_id >= 0 && pv->as.temp_id < tc) {
                        int tid = pv->as.temp_id;
                        if (tlat[tid].kind == LAT_CONST_I64 && is_int_like_ir(pv->type)) {
                            pv->kind = OP_IMM_I64;
                            pv->as.imm_i64 = tlat[tid].iv;
                        } else if (tlat[tid].kind == LAT_CONST_F64 &&
                                   (pv->type == IR_TY_F32 || pv->type == IR_TY_F64)) {
                            pv->kind = OP_IMM_F64;
                            pv->as.imm_f64 = tlat[tid].fv;
                        } else if (copy_of[tid] >= 0 && ins->dest.as.temp_id != copy_of[tid]) {
                            pv->as.temp_id = copy_of[tid];
                        }
                    }
                }
                continue;
            }

            IROperand *ops[2] = {&ins->src1, &ins->src2};
            for (int oi = 0; oi < 2; oi++) {
                IROperand *op = ops[oi];
                if (op->kind == OP_TEMP && op->as.temp_id >= 0 && op->as.temp_id < tc) {
                    int tid = op->as.temp_id;
                    if (tlat[tid].kind == LAT_CONST_I64 && is_int_like_ir(op->type)) {
                        op->kind = OP_IMM_I64;
                        op->as.imm_i64 = normalize_const_width(tlat[tid].iv, op->type);
                    } else if (tlat[tid].kind == LAT_CONST_F64 &&
                               (op->type == IR_TY_F32 || op->type == IR_TY_F64)) {
                        op->kind = OP_IMM_F64;
                        op->as.imm_f64 = tlat[tid].fv;
                    } else if (copy_of[tid] >= 0) {
                        op->as.temp_id = copy_of[tid];
                    }
                }
            }

            if (ins->opcode == IR_BR && ins->src1.kind == OP_IMM_I64) {
                size_t taken = (ins->src1.as.imm_i64 != 0) ? ins->target_bb : ins->false_bb;
                size_t untaken = (ins->src1.as.imm_i64 != 0) ? ins->false_bb : ins->target_bb;
                ins->opcode = IR_JMP;
                ins->src1.kind = OP_NONE;
                ins->target_bb = taken;
                ins->false_bb = 0;
                cfg_changed = true;
                if (fn->in_ssa && untaken < fn->block_count) {
                    for (size_t pk = 0; pk < fn->blocks[untaken].inst_count && fn->blocks[untaken].insts[pk].opcode == IR_PHI; pk++) {
                        IRInst *phi = &fn->blocks[untaken].insts[pk];
                        bool removed = false;
                        size_t pw = 0;
                        for (size_t pi = 0; pi < phi->phi_count; pi++) {
                            if (!removed && phi->phi_args[pi].pred_bb == b) {
                                removed = true;
                                free_operand_var(&phi->phi_args[pi].value);
                            } else {
                                phi->phi_args[pw++] = phi->phi_args[pi];
                            }
                        }
                        phi->phi_count = pw;
                        if (pw == 1) {
                            IROperand v = phi->phi_args[0].value;
                            phi->phi_args[0].value.kind = OP_NONE;
                            free(phi->phi_args);
                            phi->phi_args = NULL;
                            phi->phi_count = 0;
                            phi->opcode = IR_MOV;
                            phi->src1 = v;
                            phi->src2.kind = OP_NONE;
                        }
                    }
                }
            } else if (inst_writes_dest_op(ins) && ins->dest.kind == OP_TEMP &&
                       ins->opcode != IR_MOV && ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < tc) {
                int dt = ins->dest.as.temp_id;
                if (tlat[dt].kind == LAT_CONST_I64 && is_int_like_ir(ins->dest.type) &&
                    is_pure_instruction(ins->opcode)) {
                    ins->opcode = IR_MOV;
                    free_operand_var(&ins->src1);
                    free_operand_var(&ins->src2);
                    ins->src1.kind = OP_IMM_I64;
                    ins->src1.type = ins->dest.type;
                    ins->src1.as.imm_i64 = normalize_const_width(tlat[dt].iv, ins->dest.type);
                    ins->src2.kind = OP_NONE;
                } else if (tlat[dt].kind == LAT_CONST_F64 &&
                           (ins->dest.type == IR_TY_F32 || ins->dest.type == IR_TY_F64) &&
                           is_pure_instruction(ins->opcode)) {
                    ins->opcode = IR_MOV;
                    free_operand_var(&ins->src1);
                    free_operand_var(&ins->src2);
                    ins->src1.kind = OP_IMM_F64;
                    ins->src1.type = ins->dest.type;
                    ins->src1.as.imm_f64 = tlat[dt].fv;
                    ins->src2.kind = OP_NONE;
                }
            }
        }
    }

    for (int i = 0; i < tc; i++) free(uses[i].items);
    free(uses);
    free(tlat);
    free(copy_of);
    free(bb_exec);
    free(edge_taken);
    free(cfg_wl);
    free(ssa_wl);
    free(in_ssa_wl);

    if (cfg_changed) {
        ir_rebuild_cfg(fn);
        sync_block_phis_with_preds(fn);
        prune_unreachable_blocks_in_fn(fn);
    }
}

/* ==================== Dominator-Tree Scoped SSA GVN / CSE ==================== */

typedef struct {
    IROpcode op;
    IRType ty;
    IROperand a;
    IROperand b;
    int dest_temp;
} GvnEntry;

typedef struct {
    IRFunction *fn;
    const DomInfo *di;
    GvnEntry *entries;
    size_t count;
    size_t cap;
} GvnCtx;

static bool is_gvn_eligible(const IRInst *ins) {
    if (ins->dest.kind != OP_TEMP) return false;
    if (!is_pure_instruction(ins->opcode) || ins->opcode == IR_MOV ||
        ins->opcode == IR_PHI || ins->opcode == IR_FN_ADDR) {
        return false;
    }
    if (ins->src1.kind == OP_VAR || ins->src2.kind == OP_VAR) return false;
    return true;
}

static bool is_commutative_ir(IROpcode op) {
    return op == IR_ADD || op == IR_MUL || op == IR_FADD || op == IR_FMUL ||
           op == IR_BIT_AND || op == IR_BIT_OR || op == IR_BIT_XOR ||
           op == IR_EQ || op == IR_NEQ || op == IR_FEQ || op == IR_FNEQ;
}

static uint64_t op_sort_key(const IROperand *o) {
    switch (o->kind) {
        case OP_NONE:    return 0;
        case OP_IMM_I64: return (1ULL << 60) ^ (uint64_t)o->as.imm_i64;
        case OP_IMM_F64: {
            uint64_t bits = 0; memcpy(&bits, &o->as.imm_f64, 8);
            return (2ULL << 60) ^ bits;
        }
        case OP_IMM_STR: return (3ULL << 60) ^ (uint64_t)o->as.str_id;
        case OP_TEMP:    return (4ULL << 60) ^ (uint64_t)(uint32_t)o->as.temp_id;
        case OP_VAR:     return (5ULL << 60) ^ (uint64_t)(uint32_t)o->as.var.slot_id;
    }
    return 0;
}

static void gvn_walk_block(GvnCtx *ctx, size_t b) {
    size_t saved = ctx->count;
    IRBasicBlock *bb = &ctx->fn->blocks[b];
    for (size_t k = 0; k < bb->inst_count; k++) {
        IRInst *ins = &bb->insts[k];
        if (!is_gvn_eligible(ins)) continue;

        IROperand a = ins->src1;
        IROperand c = ins->src2;
        if (is_commutative_ir(ins->opcode) && op_sort_key(&c) < op_sort_key(&a)) {
            IROperand t = a; a = c; c = t;
        }

        int found_tid = -1;
        for (size_t ei = ctx->count; ei > 0; ei--) {
            const GvnEntry *e = &ctx->entries[ei - 1];
            if (e->op == ins->opcode && e->ty == ins->dest.type &&
                operand_same_pure(&e->a, &a) && operand_same_pure(&e->b, &c)) {
                found_tid = e->dest_temp;
                break;
            }
        }
        if (found_tid >= 0) {
            ins->opcode = IR_MOV;
            ins->src1.kind = OP_TEMP;
            ins->src1.type = ins->dest.type;
            ins->src1.as.temp_id = found_tid;
            ins->src2.kind = OP_NONE;
        } else {
            if (ctx->count == ctx->cap) {
                size_t nc = ctx->cap == 0 ? 32 : ctx->cap * 2;
                ctx->entries = (GvnEntry *)ak_realloc(ctx->entries, nc * sizeof(GvnEntry));
                ctx->cap = nc;
            }
            ctx->entries[ctx->count++] = (GvnEntry){
                .op = ins->opcode,
                .ty = ins->dest.type,
                .a = a,
                .b = c,
                .dest_temp = ins->dest.as.temp_id
            };
        }
    }

    for (size_t ci = 0; ci < ctx->di->dom_child_cnt[b]; ci++) {
        gvn_walk_block(ctx, ctx->di->dom_children[b][ci]);
    }
    ctx->count = saved;
}

static void gvn_ssa_in_fn(IRFunction *fn) {
    if (!fn || !fn->in_ssa || fn->block_count == 0) return;
    DomInfo di;
    build_dom_info(fn, &di);
    GvnCtx ctx = {0};
    ctx.fn = fn;
    ctx.di = &di;
    gvn_walk_block(&ctx, 0);
    free(ctx.entries);
    free_dom_info(&di);
}

/* ==================== SSA Dead Code Elimination (Worklist) ==================== */

static void dce_ssa_in_fn(IRFunction *fn) {
    if (!fn || !fn->in_ssa || fn->block_count == 0) return;
    int tc = fn->temp_count > 0 ? fn->temp_count : 1;
    size_t n = fn->block_count;

    InstLoc *def_loc = (InstLoc *)ak_malloc((size_t)tc * sizeof(InstLoc));
    bool *has_def = (bool *)ak_calloc((size_t)tc, sizeof(bool));
    bool **live = (bool **)ak_calloc(n, sizeof(bool *));
    size_t total_insts = 0;

    for (size_t b = 0; b < n; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        live[b] = (bool *)ak_calloc(bb->inst_count > 0 ? bb->inst_count : 1, sizeof(bool));
        total_insts += bb->inst_count;
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (inst_writes_dest_op(ins) && ins->dest.kind == OP_TEMP &&
                ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < tc) {
                has_def[ins->dest.as.temp_id] = true;
                def_loc[ins->dest.as.temp_id] = (InstLoc){b, k};
            }
        }
    }

    InstLoc *wl = (InstLoc *)ak_malloc((total_insts + 1) * sizeof(InstLoc));
    size_t wcnt = 0;

    for (size_t b = 0; b < n; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            bool side_effect = !is_pure_instruction(ins->opcode) ||
                               (inst_writes_dest_op(ins) && ins->dest.kind == OP_VAR);
            if (side_effect) {
                live[b][k] = true;
                wl[wcnt++] = (InstLoc){b, k};
            }
        }
    }

    while (wcnt > 0) {
        InstLoc loc = wl[--wcnt];
        const IRInst *ins = &fn->blocks[loc.bb].insts[loc.inst];
        if (ins->opcode == IR_PHI) {
            for (size_t pi = 0; pi < ins->phi_count; pi++) {
                const IROperand *pv = &ins->phi_args[pi].value;
                if (pv->kind == OP_TEMP && pv->as.temp_id >= 0 && pv->as.temp_id < tc &&
                    has_def[pv->as.temp_id]) {
                    InstLoc dl = def_loc[pv->as.temp_id];
                    if (!live[dl.bb][dl.inst]) {
                        live[dl.bb][dl.inst] = true;
                        wl[wcnt++] = dl;
                    }
                }
            }
        } else {
            const IROperand *reads[3] = {
                &ins->src1,
                &ins->src2,
                inst_reads_dest_op(ins->opcode) ? &ins->dest : NULL
            };
            for (int r = 0; r < 3; r++) {
                const IROperand *op = reads[r];
                if (op && op->kind == OP_TEMP && op->as.temp_id >= 0 && op->as.temp_id < tc &&
                    has_def[op->as.temp_id]) {
                    InstLoc dl = def_loc[op->as.temp_id];
                    if (!live[dl.bb][dl.inst]) {
                        live[dl.bb][dl.inst] = true;
                        wl[wcnt++] = dl;
                    }
                }
            }
        }
    }

    for (size_t b = 0; b < n; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        size_t w = 0;
        for (size_t k = 0; k < bb->inst_count; k++) {
            if (!live[b][k]) {
                free_inst_fields(&bb->insts[k]);
                continue;
            }
            bb->insts[w++] = bb->insts[k];
        }
        bb->inst_count = w;
        free(live[b]);
    }

    free(wl);
    free(live);
    free(has_def);
    free(def_loc);
}

/* ==================== Out-of-SSA Destruction (Critical-Edge Split + Copy Sequentialization) ==================== */

static size_t new_block_in_opt(IRFunction *fn, const char *prefix) {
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

static void insert_mov_before_terminator(IRBasicBlock *bb, IROperand dest, IROperand src) {
    if (bb->inst_count == 0) return;
    if (bb->inst_count == bb->inst_cap) {
        size_t nc = bb->inst_cap == 0 ? 16 : bb->inst_cap * 2;
        bb->insts = (IRInst *)ak_realloc(bb->insts, nc * sizeof(IRInst));
        bb->inst_cap = nc;
    }
    IRInst mv = {0};
    mv.opcode = IR_MOV;
    mv.dest = clone_operand_exact(&dest);
    mv.src1 = clone_operand_exact(&src);
    mv.line = bb->insts[bb->inst_count - 1].line;
    mv.column = bb->insts[bb->inst_count - 1].column;
    bb->insts[bb->inst_count] = bb->insts[bb->inst_count - 1];
    bb->insts[bb->inst_count - 1] = mv;
    bb->inst_count++;
}

static void destruct_ssa_in_fn(IRFunction *fn) {
    if (!fn || !fn->in_ssa || fn->block_count == 0) return;

    /* 1. Split all critical edges p -> b where p.succ_count > 1 and b contains IR_PHI */
    bool split_any = true;
    while (split_any) {
        split_any = false;
        for (size_t b = 0; b < fn->block_count && !split_any; b++) {
            IRBasicBlock *bb = &fn->blocks[b];
            if (!block_has_phi(bb)) continue;
            for (size_t pi = 0; pi < bb->pred_count; pi++) {
                size_t p = bb->preds[pi];
                if (p >= fn->block_count) continue;
                IRBasicBlock *pbb = &fn->blocks[p];
                if (pbb->succ_count <= 1) continue;

                /* Create trampoline block sb: IR_JMP b */
                size_t sb = new_block_in_opt(fn, "phi_split");
                IRBasicBlock *sbb = &fn->blocks[sb];
                sbb->insts = (IRInst *)ak_calloc(4, sizeof(IRInst));
                sbb->inst_cap = 4;
                sbb->inst_count = 1;
                sbb->insts[0].opcode = IR_JMP;
                sbb->insts[0].target_bb = b;
                sbb->terminated = true;

                /* Redirect ONE matching branch edge from p -> b to sb */
                pbb = &fn->blocks[p]; /* re-fetch after realloc */
                bb = &fn->blocks[b];
                IRInst *plast = &pbb->insts[pbb->inst_count - 1];
                if (plast->opcode == IR_BR) {
                    if (plast->target_bb == b) plast->target_bb = sb;
                    else if (plast->false_bb == b) plast->false_bb = sb;
                }

                /* Update one pred_bb == p entry in each IR_PHI of b to sb */
                for (size_t k = 0; k < bb->inst_count && bb->insts[k].opcode == IR_PHI; k++) {
                    IRInst *phi = &bb->insts[k];
                    for (size_t ai = 0; ai < phi->phi_count; ai++) {
                        if (phi->phi_args[ai].pred_bb == p) {
                            phi->phi_args[ai].pred_bb = sb;
                            break;
                        }
                    }
                }
                ir_rebuild_cfg(fn);
                split_any = true;
                break;
            }
        }
    }

    /* 2. Lower parallel phi copies into each predecessor block safely */
    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        size_t phi_cnt = 0;
        while (phi_cnt < bb->inst_count && bb->insts[phi_cnt].opcode == IR_PHI) phi_cnt++;
        if (phi_cnt == 0) continue;

        for (size_t pi = 0; pi < bb->pred_count; pi++) {
            size_t p = bb->preds[pi];
            if (p >= fn->block_count) continue;
            IRBasicBlock *pbb = &fn->blocks[p];

            typedef struct { IROperand dst; IROperand src; } PhiCopy;
            PhiCopy *copies = (PhiCopy *)ak_malloc(phi_cnt * sizeof(PhiCopy));
            size_t ccnt = 0;
            for (size_t k = 0; k < phi_cnt; k++) {
                const IRInst *phi = &bb->insts[k];
                for (size_t ai = 0; ai < phi->phi_count; ai++) {
                    if (phi->phi_args[ai].pred_bb == p) {
                        const IROperand *sv = &phi->phi_args[ai].value;
                        if (!(sv->kind == OP_TEMP && phi->dest.kind == OP_TEMP &&
                              sv->as.temp_id == phi->dest.as.temp_id)) {
                            copies[ccnt].dst = phi->dest;
                            copies[ccnt].src = *sv;
                            ccnt++;
                        }
                        break;
                    }
                }
            }

            if (ccnt > 0) {
                bool has_conflict = false;
                for (size_t i = 0; i < ccnt && !has_conflict; i++) {
                    if (copies[i].src.kind != OP_TEMP) continue;
                    for (size_t j = 0; j < ccnt; j++) {
                        if (i != j && copies[j].dst.kind == OP_TEMP &&
                            copies[i].src.as.temp_id == copies[j].dst.as.temp_id) {
                            has_conflict = true;
                            break;
                        }
                    }
                }
                if (!has_conflict) {
                    for (size_t i = 0; i < ccnt; i++) {
                        insert_mov_before_terminator(pbb, copies[i].dst, copies[i].src);
                    }
                } else {
                    int *snaps = (int *)ak_malloc(ccnt * sizeof(int));
                    for (size_t i = 0; i < ccnt; i++) {
                        snaps[i] = fn->temp_count++;
                        IROperand st = {.kind = OP_TEMP, .type = copies[i].dst.type, .as.temp_id = snaps[i]};
                        insert_mov_before_terminator(pbb, st, copies[i].src);
                    }
                    for (size_t i = 0; i < ccnt; i++) {
                        IROperand st = {.kind = OP_TEMP, .type = copies[i].dst.type, .as.temp_id = snaps[i]};
                        insert_mov_before_terminator(pbb, copies[i].dst, st);
                    }
                    free(snaps);
                }
            }
            free(copies);
        }

        /* Strip all IR_PHI instructions from bb */
        for (size_t k = 0; k < phi_cnt; k++) {
            free_inst_fields(&bb->insts[k]);
        }
        memmove(bb->insts, &bb->insts[phi_cnt], (bb->inst_count - phi_cnt) * sizeof(IRInst));
        bb->inst_count -= phi_cnt;
    }

    fn->in_ssa = false;
    ir_rebuild_cfg(fn);
}

/* ==================== Verification Guard & Pipeline Driver ==================== */

static void opt_verify_guard(const IRModule *mod, const char *stage) {
    DiagList d;
    diag_list_init(&d);
    if (!ir_verify(mod, &d)) {
        diag_print_all(&d, stage);
        diag_list_free(&d);
        abort();
    }
    diag_list_free(&d);
}

void ir_construct_ssa(IRModule *mod) {
    if (!mod) return;
    for (size_t f = 0; f < mod->function_count; f++) {
        construct_ssa_in_fn(&mod->functions[f]);
    }
    opt_verify_guard(mod, "ir_construct_ssa");
}

void ir_destruct_ssa(IRModule *mod) {
    if (!mod) return;
    for (size_t f = 0; f < mod->function_count; f++) {
        destruct_ssa_in_fn(&mod->functions[f]);
    }
    opt_verify_guard(mod, "ir_destruct_ssa");
}

void ir_optimize_ssa(IRModule *mod, int opt_level, bool opt_size, bool keep_ssa) {
    if (!mod) return;
    opt_verify_guard(mod, "ir_opt_pre");
    mod->opt_level = opt_level;
    mod->opt_size = opt_size;
    if (opt_level <= 0) {
        if (keep_ssa) {
            for (size_t f = 0; f < mod->function_count; f++) {
                prune_unreachable_blocks_in_fn(&mod->functions[f]);
                construct_ssa_in_fn(&mod->functions[f]);
            }
            opt_verify_guard(mod, "ir_opt_o0_ssa");
        }
        return;
    }

    if (opt_level == 1) {
        for (size_t f = 0; f < mod->function_count; f++) {
            prune_unreachable_blocks_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_o1_prune");

        for (size_t f = 0; f < mod->function_count; f++) {
            construct_ssa_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_o1_mem2reg");

        for (size_t f = 0; f < mod->function_count; f++) {
            sccp_ssa_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_o1_sccp");

        for (size_t f = 0; f < mod->function_count; f++) {
            fold_constants_and_copies_in_fn(&mod->functions[f], false);
        }
        opt_verify_guard(mod, "ir_o1_fold");

        for (size_t f = 0; f < mod->function_count; f++) {
            dce_ssa_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_o1_dce");

        for (size_t f = 0; f < mod->function_count; f++) {
            simplify_cfg_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_o1_cfg");

        if (!keep_ssa) {
            for (size_t f = 0; f < mod->function_count; f++) {
                destruct_ssa_in_fn(&mod->functions[f]);
            }
            opt_verify_guard(mod, "ir_o1_out_ssa");

            for (size_t f = 0; f < mod->function_count; f++) {
                eliminate_dead_temps_and_locals_in_fn(&mod->functions[f]);
            }
            opt_verify_guard(mod, "ir_o1_post_dce");
        }
        return;
    }

    /* -O2 / -O3 / -Os / -Oz */
    bool any_ssa = false;
    for (size_t f = 0; f < mod->function_count; f++) {
        prune_unreachable_blocks_in_fn(&mod->functions[f]);
        if (mod->functions[f].in_ssa) any_ssa = true;
    }
    opt_verify_guard(mod, "ir_opt_prune");

    if (!any_ssa) {
        size_t inline_thresh = opt_size ? (mod->size_opt_level >= 2 ? 0 : 4) : (opt_level >= 3 ? 28 : 14);
        inline_small_functions(mod, inline_thresh);
        opt_verify_guard(mod, "ir_opt_inline");

        for (size_t f = 0; f < mod->function_count; f++) {
            if (!mod->functions[f].in_ssa) tco_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_tco");

        if (opt_level >= 3 && !opt_size) {
            for (size_t f = 0; f < mod->function_count; f++) {
                if (!mod->functions[f].in_ssa) unroll_small_loops_in_fn(&mod->functions[f]);
            }
            opt_verify_guard(mod, "ir_opt_unroll");
        }
    }

    for (size_t f = 0; f < mod->function_count; f++) {
        construct_ssa_in_fn(&mod->functions[f]);
    }
    opt_verify_guard(mod, "ir_opt_mem2reg");

    int passes = (opt_level >= 3 && !opt_size) ? 3 : 2;
    for (int p = 0; p < passes; p++) {
        for (size_t f = 0; f < mod->function_count; f++) {
            sccp_ssa_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_sccp");

        for (size_t f = 0; f < mod->function_count; f++) {
            fold_constants_and_copies_in_fn(&mod->functions[f], true);
        }
        opt_verify_guard(mod, "ir_opt_fold");

        for (size_t f = 0; f < mod->function_count; f++) {
            simplify_cfg_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_cfg");

        for (size_t f = 0; f < mod->function_count; f++) {
            licm_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_licm");

        if (opt_level >= 2) {
            for (size_t f = 0; f < mod->function_count; f++) {
                gvn_ssa_in_fn(&mod->functions[f]);
            }
            opt_verify_guard(mod, "ir_opt_gvn");
        }

        for (size_t f = 0; f < mod->function_count; f++) {
            dce_ssa_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_dce");
    }

    if (!keep_ssa) {
        for (size_t f = 0; f < mod->function_count; f++) {
            destruct_ssa_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_out_ssa");

        for (size_t f = 0; f < mod->function_count; f++) {
            fold_constants_and_copies_in_fn(&mod->functions[f], true);
        }
        opt_verify_guard(mod, "ir_opt_post_fold");

        for (size_t f = 0; f < mod->function_count; f++) {
            eliminate_dead_temps_and_locals_in_fn(&mod->functions[f]);
            simplify_cfg_in_fn(&mod->functions[f]);
        }
        opt_verify_guard(mod, "ir_opt_post_cleanup");
    }
}

void ir_optimize_level(IRModule *mod, int opt_level, bool opt_size) {
    ir_optimize_ssa(mod, opt_level, opt_size, false);
}

void ir_optimize(IRModule *mod, bool constant_folding, bool dce) {
    if (!mod) return;
    opt_verify_guard(mod, "ir_opt_legacy_pre");
    if (!constant_folding && !dce) return;
    mod->opt_level = 1;
    mod->opt_size = false;
    for (size_t f = 0; f < mod->function_count; f++) {
        IRFunction *fn = &mod->functions[f];
        prune_unreachable_blocks_in_fn(fn);
        if (constant_folding) fold_constants_and_copies_in_fn(fn, false);
        if (dce) eliminate_dead_temps_and_locals_in_fn(fn);
        prune_unreachable_blocks_in_fn(fn);
    }
    opt_verify_guard(mod, "ir_opt_legacy_post");
}
