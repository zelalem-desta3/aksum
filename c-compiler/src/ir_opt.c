#include "ir.h"
#include "mem.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static bool is_pure_instruction(IROpcode op) {
    switch (op) {
        case IR_MOV:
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
    free(ins->call_target);
    ins->call_target = NULL;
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

            /* Local non-address-taken variable value forwarding */
            if (algebraic_and_copies && ins->opcode != IR_ADDR_OF &&
                ins->opcode != IR_ARRAY_SET && ins->opcode != IR_STRUCT_SET && ins->opcode != IR_STORE) {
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
                ins->opcode = IR_JMP;
                ins->src1.kind = OP_NONE;
                ins->target_bb = taken;
                ins->false_bb = 0;
                cfg_changed = true;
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
    }
}

static bool inst_writes_dest_temp(const IRInst *ins, int tid) {
    if (ins->opcode == IR_STORE || ins->opcode == IR_ARRAY_SET || ins->opcode == IR_STRUCT_SET ||
        ins->opcode == IR_ARG || ins->opcode == IR_PRINT_VAL || ins->opcode == IR_PRINT_SPACE ||
        ins->opcode == IR_PRINT_NL || ins->opcode == IR_JMP || ins->opcode == IR_BR || ins->opcode == IR_RET) {
        return false;
    }
    return ins->dest.kind == OP_TEMP && ins->dest.as.temp_id == tid;
}

static void local_cse_in_fn(IRFunction *fn) {
    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            IRInst *cur = &bb->insts[k];
            if (!is_pure_instruction(cur->opcode) || cur->opcode == IR_MOV || cur->opcode == IR_FN_ADDR) {
                continue;
            }
            if (cur->dest.kind != OP_TEMP) continue;
            if (cur->src1.kind == OP_VAR || cur->src2.kind == OP_VAR) continue;

            for (size_t j = 0; j < k; j++) {
                const IRInst *prev = &bb->insts[j];
                if (prev->opcode == cur->opcode &&
                    prev->dest.kind == OP_TEMP &&
                    prev->dest.type == cur->dest.type &&
                    operand_same_pure(&prev->src1, &cur->src1) &&
                    operand_same_pure(&prev->src2, &cur->src2)) {
                    bool redefined = false;
                    for (size_t m = j + 1; m < k; m++) {
                        if (inst_writes_dest_temp(&bb->insts[m], prev->dest.as.temp_id)) {
                            redefined = true;
                            break;
                        }
                        if (prev->src1.kind == OP_TEMP &&
                            inst_writes_dest_temp(&bb->insts[m], prev->src1.as.temp_id)) {
                            redefined = true;
                            break;
                        }
                        if (prev->src2.kind == OP_TEMP &&
                            inst_writes_dest_temp(&bb->insts[m], prev->src2.as.temp_id)) {
                            redefined = true;
                            break;
                        }
                    }
                    if (!redefined) {
                        cur->opcode = IR_MOV;
                        cur->src1 = prev->dest;
                        cur->src2.kind = OP_NONE;
                        break;
                    }
                }
            }
        }
    }
}

static void prune_unreachable_blocks_in_fn(IRFunction *fn) {
    if (fn->block_count <= 1) return;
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

    size_t *remap = (size_t *)ak_malloc(fn->block_count * sizeof(size_t));
    size_t new_cnt = 0;
    for (size_t b = 0; b < fn->block_count; b++) {
        remap[b] = reach[b] ? new_cnt++ : SIZE_MAX;
    }

    if (new_cnt < fn->block_count) {
        size_t w = 0;
        for (size_t b = 0; b < fn->block_count; b++) {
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

static size_t resolve_jump_trampoline(const IRFunction *fn, size_t b) {
    for (size_t step = 0; step < fn->block_count && b < fn->block_count; step++) {
        const IRBasicBlock *tb = &fn->blocks[b];
        if (tb->inst_count == 1 && tb->insts[0].opcode == IR_JMP && tb->insts[0].target_bb != b) {
            b = tb->insts[0].target_bb;
        } else {
            break;
        }
    }
    return b;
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
            size_t nt = resolve_jump_trampoline(fn, last->target_bb);
            size_t nf = resolve_jump_trampoline(fn, last->false_bb);
            if (nt != last->target_bb || nf != last->false_bb) cfg_changed = true;
            last->target_bb = nt;
            last->false_bb = nf;
            if (last->target_bb == last->false_bb) {
                last->opcode = IR_JMP;
                free_operand_var(&last->src1);
                last->src1.kind = OP_NONE;
                last->false_bb = 0;
                cfg_changed = true;
            }
        } else if (last->opcode == IR_JMP) {
            size_t nt = resolve_jump_trampoline(fn, last->target_bb);
            if (nt != last->target_bb) cfg_changed = true;
            last->target_bb = nt;
        }
    }
    if (cfg_changed) {
        ir_rebuild_cfg(fn);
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
            /* Ownership of tb->insts internals transferred to bb */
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
            if ((ins->opcode == IR_ARRAY_SET || ins->opcode == IR_STRUCT_SET || ins->opcode == IR_STORE)) {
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
    if (!fn->asm_name || strcmp(fn->name, "_start") == 0) return;
    bool cfg_changed = false;

    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        if (bb->inst_count < 2) continue;

        size_t ret_idx = bb->inst_count - 1;
        IRInst *ret = &bb->insts[ret_idx];
        if (ret->opcode != IR_RET) continue;

        /* Allow optional IR_MOV tmp, call_dest immediately before IR_RET */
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

        /* Collect the contiguous preceding IR_ARG instructions */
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

        /* Rewrite [first_arg .. ret_idx] into param temp copies + param_slot stores + IR_JMP 0 */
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
            bb->insts[first_arg + (size_t)p].src1.kind = OP_NONE; /* transfer ownership */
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
    if (fn->export_name && fn->export_name[0]) return false;
    if (strcmp(fn->asm_name, "aksum_entry") == 0 || strcmp(fn->name, "_start") == 0) return false;
    const IRBasicBlock *bb = &fn->blocks[0];
    if (bb->inst_count == 0 || bb->inst_count > max_insts) return false;
    if (bb->insts[bb->inst_count - 1].opcode != IR_RET) return false;
    for (size_t k = 0; k < bb->inst_count; k++) {
        if (bb->insts[k].opcode == IR_ADDR_OF) return false;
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

                /* Ensure caller local_names covers added slots for debug/verification safety */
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
                size_t body_len = cbb->inst_count - 1; /* exclude IR_RET */
                size_t repl_len = (size_t)callee->param_count + body_len + (call->dest.kind != OP_NONE ? 1 : 0);
                size_t old_span = (size_t)callee->param_count + 1; /* IR_ARGs + IR_CALL */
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

/* Loop-Invariant Code Motion (LICM) for natural 2-block/3-block loops with preheader */
static void licm_in_fn(IRFunction *fn) {
    if (fn->block_count < 3) return;
    int tc = fn->temp_count > 0 ? fn->temp_count : 1;
    int lc = fn->local_count > 0 ? fn->local_count : 1;

    bool *addr_taken = (bool *)ak_calloc((size_t)lc, sizeof(bool));
    mark_addr_taken_locals(fn, addr_taken);

    for (size_t h = 1; h < fn->block_count; h++) {
        /* Find unique preheader p < h jumping to h, and single back-edge tail t >= h jumping to h */
        size_t pre = SIZE_MAX, back_tail = SIZE_MAX;
        int pre_cnt = 0, back_cnt = 0;
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) continue;
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            bool goes_h = (last->opcode == IR_JMP && last->target_bb == h) ||
                          (last->opcode == IR_BR && (last->target_bb == h || last->false_bb == h));
            if (!goes_h) continue;
            if (b < h) {
                pre = b;
                pre_cnt++;
            } else {
                back_tail = b;
                back_cnt++;
            }
        }
        if (pre_cnt != 1 || back_cnt != 1) continue;
        IRBasicBlock *pre_bb = &fn->blocks[pre];
        if (pre_bb->inst_count == 0 || pre_bb->insts[pre_bb->inst_count - 1].opcode != IR_JMP) continue;

        /* Collect loop block set [h .. back_tail] if closed under branches except exit */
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

        /* Restrict to simple single-body loop h -> body -> h */
        if (body_bb_idx != back_tail) continue;
        IRBasicBlock *body_bb = &fn->blocks[body_bb_idx];
        if (body_bb->inst_count == 0 || body_bb->insts[body_bb->inst_count - 1].opcode != IR_JMP ||
            body_bb->insts[body_bb->inst_count - 1].target_bb != h) {
            continue;
        }

        /* Collect locals & temps modified inside loop (blocks h and body_bb) */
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

        /* Hoist invariant pure instructions from body_bb into pre_bb before JMP */
        bool hoisted_any = true;
        while (hoisted_any) {
            hoisted_any = false;
            for (size_t k = 0; k + 1 < body_bb->inst_count; k++) {
                IRInst *ins = &body_bb->insts[k];
                if (!is_pure_instruction(ins->opcode) || ins->opcode == IR_MOV) continue;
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

                /* Insert before terminator of pre_bb */
                if (pre_bb->inst_count == pre_bb->inst_cap) {
                    size_t nc = pre_bb->inst_cap == 0 ? 16 : pre_bb->inst_cap * 2;
                    pre_bb->insts = (IRInst *)ak_realloc(pre_bb->insts, nc * sizeof(IRInst));
                    pre_bb->inst_cap = nc;
                }
                IRInst moved = *ins;
                pre_bb->insts[pre_bb->inst_count] = pre_bb->insts[pre_bb->inst_count - 1];
                pre_bb->insts[pre_bb->inst_count - 1] = moved;
                pre_bb->inst_count++;

                temp_loop_defs[moved.dest.as.temp_id] = 0; /* now defined outside loop */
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

        /* Header pattern: [t_cmp = IR_LT(var i, IMM N); IR_BR(t_cmp, body, exit)] */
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

        /* Find init of iv_slot at end of pre_bb */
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

        /* Ensure body increments iv_slot by constant +1 once, and has no other writes/calls touching iv_slot */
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

        /* Identify temps defined inside b_bb and ensure:
           1) no body temp is read outside b_bb
           2) every body-defined temp read in b_bb is defined earlier in b_bb
           Temps defined outside b_bb (e.g. hoisted by LICM) stay un-remapped. */
        int orig_tc = fn->temp_count > 0 ? fn->temp_count : 1;
        bool *def_in_body = (bool *)ak_calloc((size_t)orig_tc, sizeof(bool));
        bool *seen_in_body = (bool *)ak_calloc((size_t)orig_tc, sizeof(bool));
        size_t body_len = b_bb->inst_count - 1;
        bool temps_safe = true;
        for (size_t ci = 0; ci < body_len; ci++) {
            const IRInst *bi = &b_bb->insts[ci];
            if (bi->dest.kind == OP_TEMP && bi->dest.as.temp_id >= 0 && bi->dest.as.temp_id < orig_tc &&
                bi->opcode != IR_STORE && bi->opcode != IR_ARRAY_SET && bi->opcode != IR_STRUCT_SET &&
                bi->opcode != IR_ARG && bi->opcode != IR_PRINT_VAL) {
                def_in_body[bi->dest.as.temp_id] = true;
            }
        }
        for (size_t ci = 0; ci < body_len && temps_safe; ci++) {
            const IRInst *bi = &b_bb->insts[ci];
            const IROperand *reads[3] = {
                &bi->src1,
                &bi->src2,
                (bi->opcode == IR_STORE || bi->opcode == IR_ARRAY_SET || bi->opcode == IR_STRUCT_SET) ? &bi->dest : NULL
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
                bi->opcode != IR_STORE && bi->opcode != IR_ARRAY_SET && bi->opcode != IR_STRUCT_SET &&
                bi->opcode != IR_ARG && bi->opcode != IR_PRINT_VAL) {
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
                if ((ins->opcode == IR_STORE || ins->opcode == IR_ARRAY_SET || ins->opcode == IR_STRUCT_SET) &&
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

        /* Unroll `trips` copies directly into h_bb and jump to br->false_bb */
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

void ir_optimize_level(IRModule *mod, int opt_level, bool opt_size) {
    if (!mod) return;
    opt_verify_guard(mod, "ir_opt_pre");
    mod->opt_level = opt_level;
    mod->opt_size = opt_size;
    if (opt_level <= 0) return;

    if (opt_level == 1) {
        for (size_t f = 0; f < mod->function_count; f++) {
            IRFunction *fn = &mod->functions[f];
            fold_constants_and_copies_in_fn(fn, false);
            eliminate_dead_temps_and_locals_in_fn(fn);
            prune_unreachable_blocks_in_fn(fn);
        }
        opt_verify_guard(mod, "ir_opt_o1");
        return;
    }

    /* -O2 / -O3 / -Os / -Oz */
    for (size_t f = 0; f < mod->function_count; f++) {
        prune_unreachable_blocks_in_fn(&mod->functions[f]);
    }
    size_t inline_thresh = opt_size ? 4 : (opt_level >= 3 ? 28 : 14);
    inline_small_functions(mod, inline_thresh);
    opt_verify_guard(mod, "ir_opt_inline");

    int passes = (opt_level >= 3 && !opt_size) ? 3 : 2;
    for (int p = 0; p < passes; p++) {
        for (size_t f = 0; f < mod->function_count; f++) {
            IRFunction *fn = &mod->functions[f];
            tco_in_fn(fn);
            fold_constants_and_copies_in_fn(fn, true);
            simplify_cfg_in_fn(fn);
            licm_in_fn(fn);
            if (opt_level >= 3 && !opt_size && p == 0) {
                unroll_small_loops_in_fn(fn);
                fold_constants_and_copies_in_fn(fn, true);
                simplify_cfg_in_fn(fn);
            }
            if (opt_level >= 3) {
                local_cse_in_fn(fn);
            }
            eliminate_dead_temps_and_locals_in_fn(fn);
            simplify_cfg_in_fn(fn);
        }
        opt_verify_guard(mod, "ir_opt_pass");
    }
}

void ir_optimize(IRModule *mod, bool constant_folding, bool dce) {
    if (!mod) return;
    opt_verify_guard(mod, "ir_opt_legacy_pre");
    if (!constant_folding && !dce) return;
    mod->opt_level = 1;
    mod->opt_size = false;
    for (size_t f = 0; f < mod->function_count; f++) {
        IRFunction *fn = &mod->functions[f];
        if (constant_folding) fold_constants_and_copies_in_fn(fn, false);
        if (dce) eliminate_dead_temps_and_locals_in_fn(fn);
        prune_unreachable_blocks_in_fn(fn);
    }
    opt_verify_guard(mod, "ir_opt_legacy_post");
}
