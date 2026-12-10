#include "ir.h"
#include "mem.h"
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
            /* Never eliminate DIV/UDIV/MOD/UMOD, CALL, CALL_INDIRECT, PRINT_*, ARRAY_*, STRUCT_* */
            return false;
    }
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

static void free_operand_var(IROperand *o) {
    if (o && o->kind == OP_VAR) {
        free(o->as.var.name);
        o->as.var.name = NULL;
    }
}

static bool simplify_algebraic_inst(IRInst *ins) {
    if (ins->dest.kind != OP_TEMP) return false;
    if (ins->dest.type != IR_TY_I64 && ins->dest.type != IR_TY_U64) return false;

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
    } else if ((ins->opcode == IR_BIT_OR || ins->opcode == IR_BIT_XOR ||
                ins->opcode == IR_SHL || ins->opcode == IR_SHR || ins->opcode == IR_USHR) &&
               ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 == 0) {
        ins->opcode = IR_MOV;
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

static void fold_constants_and_copies_in_fn(IRFunction *fn, bool algebraic_and_copies) {
    if (fn->temp_count <= 0) return;
    bool *has_const = (bool *)ak_calloc((size_t)fn->temp_count, sizeof(bool));
    int64_t *const_vals = (int64_t *)ak_calloc((size_t)fn->temp_count, sizeof(int64_t));
    int *copy_of = (int *)ak_malloc((size_t)fn->temp_count * sizeof(int));

    for (size_t b = 0; b < fn->block_count; b++) {
        IRBasicBlock *bb = &fn->blocks[b];
        memset(has_const, 0, (size_t)fn->temp_count * sizeof(bool));
        for (int i = 0; i < fn->temp_count; i++) copy_of[i] = -1;

        for (size_t k = 0; k < bb->inst_count; k++) {
            IRInst *ins = &bb->insts[k];

            /* Invalidate prior copy aliases if dest is redefined */
            if (algebraic_and_copies && ins->dest.kind == OP_TEMP && ins->dest.as.temp_id < fn->temp_count) {
                int dt = ins->dest.as.temp_id;
                for (int i = 0; i < fn->temp_count; i++) {
                    if (copy_of[i] == dt) copy_of[i] = -1;
                }
            }

            /* Copy propagation on local temps */
            if (algebraic_and_copies) {
                if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id < fn->temp_count &&
                    copy_of[ins->src1.as.temp_id] >= 0) {
                    ins->src1.as.temp_id = copy_of[ins->src1.as.temp_id];
                }
                if (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id < fn->temp_count &&
                    copy_of[ins->src2.as.temp_id] >= 0) {
                    ins->src2.as.temp_id = copy_of[ins->src2.as.temp_id];
                }
            }

            /* Substitute known temp constants in operands */
            if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id < fn->temp_count &&
                has_const[ins->src1.as.temp_id]) {
                IRType ty = ins->src1.type;
                ins->src1.kind = OP_IMM_I64;
                ins->src1.type = ty;
                ins->src1.as.imm_i64 = const_vals[ins->src1.as.temp_id];
            }
            if (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id < fn->temp_count &&
                has_const[ins->src2.as.temp_id]) {
                IRType ty = ins->src2.type;
                ins->src2.kind = OP_IMM_I64;
                ins->src2.type = ty;
                ins->src2.as.imm_i64 = const_vals[ins->src2.as.temp_id];
            }

            /* Fold constant conditional branch */
            if (algebraic_and_copies && ins->opcode == IR_BR && ins->src1.kind == OP_IMM_I64) {
                size_t taken = (ins->src1.as.imm_i64 != 0) ? ins->target_bb : ins->false_bb;
                ins->opcode = IR_JMP;
                ins->src1.kind = OP_NONE;
                ins->target_bb = taken;
                ins->false_bb = 0;
                continue;
            }

            if (ins->opcode == IR_MOV && ins->dest.kind == OP_TEMP &&
                ins->src1.kind == OP_IMM_I64 && ins->dest.as.temp_id < fn->temp_count &&
                is_int_like_ir(ins->dest.type)) {
                int64_t nv = normalize_const_width(ins->src1.as.imm_i64, ins->dest.type);
                ins->src1.as.imm_i64 = nv;
                has_const[ins->dest.as.temp_id] = true;
                const_vals[ins->dest.as.temp_id] = nv;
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
                if (ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    const_vals[ins->dest.as.temp_id] = nv;
                    copy_of[ins->dest.as.temp_id] = -1;
                }
                continue;
            }

            if (algebraic_and_copies && ins->opcode == IR_MOV &&
                ins->dest.kind == OP_TEMP && ins->src1.kind == OP_TEMP &&
                ins->dest.as.temp_id < fn->temp_count &&
                ins->src1.as.temp_id < fn->temp_count &&
                ins->dest.type == ins->src1.type) {
                has_const[ins->dest.as.temp_id] = false;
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
                if (ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    const_vals[ins->dest.as.temp_id] = out;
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
                if (ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    const_vals[ins->dest.as.temp_id] = res;
                    copy_of[ins->dest.as.temp_id] = -1;
                }
                continue;
            }

            if (algebraic_and_copies && simplify_algebraic_inst(ins)) {
                if (ins->opcode == IR_MOV && ins->src1.kind == OP_IMM_I64 &&
                    ins->dest.as.temp_id < fn->temp_count) {
                    has_const[ins->dest.as.temp_id] = true;
                    const_vals[ins->dest.as.temp_id] = ins->src1.as.imm_i64;
                } else if (ins->opcode == IR_MOV && ins->src1.kind == OP_TEMP &&
                           ins->dest.as.temp_id < fn->temp_count &&
                           ins->src1.as.temp_id < fn->temp_count &&
                           ins->dest.type == ins->src1.type) {
                    copy_of[ins->dest.as.temp_id] = ins->src1.as.temp_id;
                }
                continue;
            }

            if (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id < fn->temp_count) {
                has_const[ins->dest.as.temp_id] = false;
                copy_of[ins->dest.as.temp_id] = -1;
            }
        }
    }

    free(has_const);
    free(const_vals);
    free(copy_of);
}

static bool operand_same_pure(const IROperand *a, const IROperand *b) {
    if (a->kind != b->kind || a->type != b->type) return false;
    switch (a->kind) {
        case OP_NONE: return true;
        case OP_IMM_I64: return a->as.imm_i64 == b->as.imm_i64;
        case OP_IMM_F64: return a->as.imm_f64 == b->as.imm_f64;
        case OP_IMM_STR: return a->as.str_id == b->as.str_id;
        case OP_TEMP: return a->as.temp_id == b->as.temp_id;
        case OP_VAR: return false;
    }
    return false;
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
                        if (bb->insts[m].dest.kind == OP_TEMP &&
                            bb->insts[m].dest.as.temp_id == prev->dest.as.temp_id) {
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
                    free_operand_var(&bb->insts[k].dest);
                    free_operand_var(&bb->insts[k].src1);
                    free_operand_var(&bb->insts[k].src2);
                    free(bb->insts[k].call_target);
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
    }

    free(remap);
    free(queue);
    free(reach);
}

static void eliminate_dead_temps_in_fn(IRFunction *fn) {
    if (fn->temp_count <= 0) return;
    bool *used = (bool *)ak_calloc((size_t)fn->temp_count, sizeof(bool));

    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id < fn->temp_count) {
                used[ins->src1.as.temp_id] = true;
            }
            if (ins->src2.kind == OP_TEMP && ins->src2.as.temp_id < fn->temp_count) {
                used[ins->src2.as.temp_id] = true;
            }
            if ((ins->opcode == IR_ARRAY_SET || ins->opcode == IR_STRUCT_SET ||
                 ins->opcode == IR_STORE) &&
                ins->dest.kind == OP_TEMP && ins->dest.as.temp_id < fn->temp_count) {
                used[ins->dest.as.temp_id] = true;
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
                ins->dest.as.temp_id < fn->temp_count &&
                !used[ins->dest.as.temp_id]) {
                free_operand_var(&ins->src1);
                free_operand_var(&ins->src2);
                free(ins->call_target);
                continue;
            }
            bb->insts[w++] = bb->insts[k];
        }
        bb->inst_count = w;
    }

    free(used);
}

void ir_optimize_level(IRModule *mod, int opt_level, bool opt_size) {
    if (!mod || opt_level <= 0) return;
    (void)opt_size;

    for (size_t f = 0; f < mod->function_count; f++) {
        IRFunction *fn = &mod->functions[f];
        if (opt_level == 1) {
            fold_constants_and_copies_in_fn(fn, false);
            eliminate_dead_temps_in_fn(fn);
            prune_unreachable_blocks_in_fn(fn);
        } else if (opt_level == 2) {
            fold_constants_and_copies_in_fn(fn, true);
            prune_unreachable_blocks_in_fn(fn);
            eliminate_dead_temps_in_fn(fn);
            eliminate_dead_temps_in_fn(fn);
        } else {
            for (int pass = 0; pass < 2; pass++) {
                fold_constants_and_copies_in_fn(fn, true);
                local_cse_in_fn(fn);
                prune_unreachable_blocks_in_fn(fn);
                eliminate_dead_temps_in_fn(fn);
            }
        }
    }
}

void ir_optimize(IRModule *mod, bool constant_folding, bool dce) {
    if (!mod) return;
    if (!constant_folding && !dce) return;
    for (size_t f = 0; f < mod->function_count; f++) {
        if (constant_folding) fold_constants_and_copies_in_fn(&mod->functions[f], false);
        if (dce) eliminate_dead_temps_in_fn(&mod->functions[f]);
    }
}
