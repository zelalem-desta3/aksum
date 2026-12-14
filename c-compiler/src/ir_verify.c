#include "ir.h"
#include "mem.h"
#include <stdlib.h>
#include <string.h>

static bool is_terminator(IROpcode op) {
    return op == IR_JMP || op == IR_BR || op == IR_RET;
}

static bool inst_writes_dest(const IRInst *ins) {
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

static bool inst_reads_dest(IROpcode op) {
    return op == IR_STORE || op == IR_VSTORE || op == IR_ARRAY_SET || op == IR_STRUCT_SET;
}

static bool is_int_or_cmp_ir_op(IROpcode op) {
    switch (op) {
        case IR_DIV: case IR_MOD: case IR_UDIV: case IR_UMOD:
        case IR_BIT_AND: case IR_BIT_OR: case IR_BIT_XOR:
        case IR_SHL: case IR_SHR: case IR_USHR:
        case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
        case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE:
            return true;
        default:
            return false;
    }
}

static bool is_float_ir_op(IROpcode op) {
    switch (op) {
        case IR_FADD:
        case IR_FSUB:
        case IR_FMUL:
        case IR_FDIV:
        case IR_FNEG:
        case IR_FEQ:
        case IR_FNEQ:
        case IR_FLT:
        case IR_FLTE:
        case IR_FGT:
        case IR_FGTE:
            return true;
        default:
            return false;
    }
}

static bool verify_operand(const IRModule *mod, const IRFunction *fn,
                           const IRBasicBlock *bb, const IROperand *op,
                           const char *role, DiagList *diags) {
    switch (op->kind) {
        case OP_NONE:
        case OP_IMM_I64:
        case OP_IMM_F64:
            return true;
        case OP_IMM_STR:
            if (op->as.str_id >= mod->string_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: out-of-range %s string ID %zu in '%s:%s'",
                         role, op->as.str_id, fn->name, bb->label ? bb->label : "<anon>");
                return false;
            }
            return true;
        case OP_TEMP:
            if (op->as.temp_id < 0 || op->as.temp_id >= fn->temp_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: out-of-range %s temp t%d (temp_count=%d) in '%s:%s'",
                         role, op->as.temp_id, fn->temp_count, fn->name, bb->label ? bb->label : "<anon>");
                return false;
            }
            return true;
        case OP_VAR:
            if (op->as.var.slot_id < 0 || op->as.var.slot_id >= fn->local_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: out-of-range %s var slot %d (local_count=%d) in '%s:%s'",
                         role, op->as.var.slot_id, fn->local_count, fn->name, bb->label ? bb->label : "<anon>");
                return false;
            }
            return true;
    }
    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
             "IR verification failed: invalid operand kind %d in '%s:%s'",
             (int)op->kind, fn->name, bb->label ? bb->label : "<anon>");
    return false;
}

static bool verify_cfg_edges(const IRFunction *fn, DiagList *diags) {
    size_t n = fn->block_count;
    size_t *pred_expected = (size_t *)ak_calloc(n, sizeof(size_t));
    size_t *pred_actual = (size_t *)ak_calloc(n, sizeof(size_t));
    bool ok = true;

    for (size_t b = 0; b < n && ok; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        const IRInst *last = &bb->insts[bb->inst_count - 1];
        size_t exp_succs[2] = {0, 0};
        size_t exp_cnt = 0;
        if (last->opcode == IR_JMP) {
            exp_succs[exp_cnt++] = last->target_bb;
        } else if (last->opcode == IR_BR) {
            exp_succs[exp_cnt++] = last->target_bb;
            exp_succs[exp_cnt++] = last->false_bb;
        }

        if (bb->succ_count != exp_cnt) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: CFG succ_count mismatch (%zu != %zu) in '%s:%s'",
                     bb->succ_count, exp_cnt, fn->name, bb->label ? bb->label : "<anon>");
            ok = false;
            break;
        }
        if (exp_cnt == 1) {
            if (bb->succs[0] != exp_succs[0]) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: CFG succ[0] mismatch (%zu != %zu) in '%s:%s'",
                         bb->succs[0], exp_succs[0], fn->name, bb->label ? bb->label : "<anon>");
                ok = false;
                break;
            }
            pred_expected[exp_succs[0]]++;
        } else if (exp_cnt == 2) {
            bool match = (bb->succs[0] == exp_succs[0] && bb->succs[1] == exp_succs[1]) ||
                         (bb->succs[0] == exp_succs[1] && bb->succs[1] == exp_succs[0]);
            if (!match) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: CFG BR succs mismatch in '%s:%s'",
                         fn->name, bb->label ? bb->label : "<anon>");
                ok = false;
                break;
            }
            pred_expected[exp_succs[0]]++;
            pred_expected[exp_succs[1]]++;
        }

        for (size_t pi = 0; pi < bb->pred_count; pi++) {
            size_t p = bb->preds[pi];
            if (p >= n) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: out-of-range CFG pred %zu in '%s:%s'",
                         p, fn->name, bb->label ? bb->label : "<anon>");
                ok = false;
                break;
            }
            /* Check edge p -> b exists in blocks[p].succs */
            const IRBasicBlock *pbb = &fn->blocks[p];
            size_t count_in_p = 0;
            for (size_t si = 0; si < pbb->succ_count; si++) {
                if (pbb->succs[si] == b) count_in_p++;
            }
            size_t count_in_b = 0;
            for (size_t pj = 0; pj < bb->pred_count; pj++) {
                if (bb->preds[pj] == p) count_in_b++;
            }
            if (count_in_p == 0 || count_in_p != count_in_b) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: CFG pred/succ edge asymmetry (%zu <-> %zu) in '%s'",
                         p, b, fn->name);
                ok = false;
                break;
            }
        }
        pred_actual[b] = bb->pred_count;
    }

    for (size_t b = 0; b < n && ok; b++) {
        if (pred_expected[b] != pred_actual[b]) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: CFG pred_count mismatch (%zu != %zu) for block %zu in '%s'",
                     pred_actual[b], pred_expected[b], b, fn->name);
            ok = false;
            break;
        }
    }

    free(pred_expected);
    free(pred_actual);
    return ok;
}

static bool bitset_test(const uint64_t *bits, size_t idx) {
    return (bits[idx >> 6] & (1ULL << (idx & 63u))) != 0ULL;
}

static void bitset_set(uint64_t *bits, size_t idx) {
    bits[idx >> 6] |= (1ULL << (idx & 63u));
}

static bool verify_dominance_and_def_use(const IRFunction *fn, const bool *visited,
                                         DiagList *diags) {
    size_t n = fn->block_count;
    if (fn->in_ssa && n > 0 && fn->blocks[0].pred_count > 0) {
        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                 "IR verification failed: SSA entry block 0 has %zu predecessors in '%s'",
                 fn->blocks[0].pred_count, fn->name);
        return false;
    }
    size_t words = (n + 63u) / 64u;
    if (words == 0) words = 1;

    uint64_t *dom = (uint64_t *)ak_calloc(n * words, sizeof(uint64_t));
    uint64_t *tmp = (uint64_t *)ak_calloc(words, sizeof(uint64_t));

    /* Entry block 0: dom[0] = {0}. Other reachable blocks start with all reachable blocks. */
    bitset_set(&dom[0], 0);
    for (size_t b = 1; b < n; b++) {
        if (!visited[b]) continue;
        for (size_t r = 0; r < n; r++) {
            if (visited[r]) bitset_set(&dom[b * words], r);
        }
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t b = 1; b < n; b++) {
            if (!visited[b]) continue;
            const IRBasicBlock *bb = &fn->blocks[b];
            bool first_pred = true;
            for (size_t w = 0; w < words; w++) tmp[w] = 0ULL;

            for (size_t pi = 0; pi < bb->pred_count; pi++) {
                size_t p = bb->preds[pi];
                if (!visited[p]) continue;
                if (first_pred) {
                    memcpy(tmp, &dom[p * words], words * sizeof(uint64_t));
                    first_pred = false;
                } else {
                    for (size_t w = 0; w < words; w++) {
                        tmp[w] &= dom[p * words + w];
                    }
                }
            }
            bitset_set(tmp, b);
            if (memcmp(tmp, &dom[b * words], words * sizeof(uint64_t)) != 0) {
                memcpy(&dom[b * words], tmp, words * sizeof(uint64_t));
                changed = true;
            }
        }
    }

    bool ok = true;
    if (fn->temp_count > 0) {
        size_t tc = (size_t)fn->temp_count;
        int *def_count = (int *)ak_calloc(tc, sizeof(int));
        size_t *def_bb = (size_t *)ak_calloc(tc, sizeof(size_t));
        size_t *def_idx = (size_t *)ak_calloc(tc, sizeof(size_t));

        for (size_t b = 0; b < n; b++) {
            if (!visited[b]) continue;
            const IRBasicBlock *bb = &fn->blocks[b];
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if (inst_writes_dest(ins) && ins->dest.kind == OP_TEMP) {
                    int tid = ins->dest.as.temp_id;
                    if (def_count[tid] == 0) {
                        def_bb[tid] = b;
                        def_idx[tid] = k;
                    }
                    def_count[tid]++;
                }
            }
        }

        if (fn->in_ssa) {
            for (size_t tid = 0; tid < tc; tid++) {
                if (def_count[tid] > 1) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: SSA temp t%zu defined %d times in '%s'",
                             tid, def_count[tid], fn->name);
                    ok = false;
                    break;
                }
            }
        }

        for (size_t b = 0; b < n && ok; b++) {
            if (!visited[b]) continue;
            const IRBasicBlock *bb = &fn->blocks[b];
            for (size_t k = 0; k < bb->inst_count && ok; k++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->opcode == IR_PHI) {
                    for (size_t pi = 0; pi < ins->phi_count && ok; pi++) {
                        const IROperand *pv = &ins->phi_args[pi].value;
                        size_t pbb = ins->phi_args[pi].pred_bb;
                        if (pv->kind != OP_TEMP) continue;
                        int tid = pv->as.temp_id;
                        if (def_count[tid] == 0) {
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: IR_PHI uses undefined temp t%d in '%s:%s'",
                                     tid, fn->name, bb->label ? bb->label : "<anon>");
                            ok = false;
                            break;
                        }
                        if ((fn->in_ssa || def_count[tid] == 1) && pbb < n && visited[pbb]) {
                            size_t dbb = def_bb[tid];
                            if (!bitset_test(&dom[pbb * words], dbb)) {
                                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                         "IR verification failed: phi arg t%d def in block %zu does not dominate pred block %zu in '%s'",
                                         tid, dbb, pbb, fn->name);
                                ok = false;
                                break;
                            }
                        }
                    }
                    continue;
                }
                const IROperand *reads[3] = {
                    &ins->src1,
                    &ins->src2,
                    inst_reads_dest(ins->opcode) ? &ins->dest : NULL
                };
                for (int r = 0; r < 3; r++) {
                    if (!reads[r] || reads[r]->kind != OP_TEMP) continue;
                    int tid = reads[r]->as.temp_id;
                    if (def_count[tid] == 0) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: use of undefined temp t%d in '%s:%s'",
                                 tid, fn->name, bb->label ? bb->label : "<anon>");
                        ok = false;
                        break;
                    }
                    if (fn->in_ssa || def_count[tid] == 1) {
                        size_t dbb = def_bb[tid];
                        if (dbb == b) {
                            if (k <= def_idx[tid]) {
                                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                         "IR verification failed: temp t%d used before definition in '%s:%s'",
                                         tid, fn->name, bb->label ? bb->label : "<anon>");
                                ok = false;
                                break;
                            }
                        } else if (!bitset_test(&dom[b * words], dbb)) {
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: def of temp t%d in block %zu does not dominate use in block %zu of '%s'",
                                     tid, dbb, b, fn->name);
                            ok = false;
                            break;
                        }
                    }
                }
            }
        }

        free(def_count);
        free(def_bb);
        free(def_idx);
    }

    free(tmp);
    free(dom);
    return ok;
}

bool ir_verify(const IRModule *mod, DiagList *diags) {
    if (!mod) {
        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0, "IR verification failed: NULL module");
        return false;
    }

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        if (!fn->name || fn->block_count == 0) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: function '%s' has no basic blocks",
                     fn->name ? fn->name : "<null>");
            return false;
        }
        if (fn->param_count < 0 || fn->local_count < 0 || fn->temp_count < 0 ||
            fn->param_count > fn->local_count) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: invalid slot counts (params=%d locals=%d temps=%d) in '%s'",
                     fn->param_count, fn->local_count, fn->temp_count, fn->name);
            return false;
        }
        if (fn->local_count > 0 && !fn->local_names) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: missing local_names table in '%s'", fn->name);
            return false;
        }
        for (int l = 0; l < fn->local_count; l++) {
            if (!fn->local_names[l]) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: NULL local_names[%d] in '%s'", l, fn->name);
                return false;
            }
        }
        for (int p = 0; p < fn->param_count; p++) {
            if (!fn->param_slots || fn->param_slots[p] < 0 || fn->param_slots[p] >= fn->local_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: invalid param slot %d in '%s'",
                         fn->param_slots ? fn->param_slots[p] : -1, fn->name);
                return false;
            }
        }

        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: block '%s' in '%s' is empty",
                         bb->label ? bb->label : "<anon>", fn->name);
                return false;
            }

            bool seen_non_phi = false;
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->opcode != IR_PHI && fn->in_ssa) {
                    seen_non_phi = true;
                }
                if (ins->opcode == IR_PHI) {
                    if (seen_non_phi) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: IR_PHI after non-phi instruction in '%s:%s'",
                                 fn->name, bb->label ? bb->label : "<anon>");
                        return false;
                    }
                    if (ins->dest.kind != OP_TEMP) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: IR_PHI dest must be OP_TEMP in '%s:%s'",
                                 fn->name, bb->label ? bb->label : "<anon>");
                        return false;
                    }
                    if (ins->phi_count != bb->pred_count) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: IR_PHI incoming count %zu != pred_count %zu in '%s:%s'",
                                 ins->phi_count, bb->pred_count, fn->name, bb->label ? bb->label : "<anon>");
                        return false;
                    }
                    bool *pred_matched = bb->pred_count > 0 ? (bool *)ak_calloc(bb->pred_count, sizeof(bool)) : NULL;
                    for (size_t pi = 0; pi < ins->phi_count; pi++) {
                        size_t pbb = ins->phi_args[pi].pred_bb;
                        if (pbb >= fn->block_count ||
                            !verify_operand(mod, fn, bb, &ins->phi_args[pi].value, "phi_arg", diags) ||
                            ins->phi_args[pi].value.kind == OP_NONE) {
                            free(pred_matched);
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: malformed IR_PHI incoming operand in '%s:%s'",
                                     fn->name, bb->label ? bb->label : "<anon>");
                            return false;
                        }
                        if (ins->phi_args[pi].value.type != ins->dest.type) {
                            free(pred_matched);
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: IR_PHI incoming type mismatch in '%s:%s'",
                                     fn->name, bb->label ? bb->label : "<anon>");
                            return false;
                        }
                        bool found_p = false;
                        for (size_t pk = 0; pk < bb->pred_count; pk++) {
                            if (!pred_matched[pk] && bb->preds[pk] == pbb) {
                                pred_matched[pk] = true;
                                found_p = true;
                                break;
                            }
                        }
                        if (!found_p) {
                            free(pred_matched);
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: IR_PHI pred bb_%zu does not match CFG predecessors in '%s:%s'",
                                     pbb, fn->name, bb->label ? bb->label : "<anon>");
                            return false;
                        }
                    }
                    free(pred_matched);
                } else if (ins->phi_count > 0) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: non-phi instruction has phi_args in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode != IR_PHI && seen_non_phi == false) seen_non_phi = true;
                bool is_last = (k + 1 == bb->inst_count);
                if (is_terminator(ins->opcode)) {
                    if (!is_last) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: terminator before end of block '%s' in '%s'",
                                 bb->label ? bb->label : "<anon>", fn->name);
                        return false;
                    }
                    if (ins->opcode == IR_JMP && ins->target_bb >= fn->block_count) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: invalid JMP target %zu in '%s'",
                                 ins->target_bb, fn->name);
                        return false;
                    }
                    if (ins->opcode == IR_BR) {
                        if (ins->target_bb >= fn->block_count || ins->false_bb >= fn->block_count) {
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: invalid BR target in '%s'", fn->name);
                            return false;
                        }
                        if (ins->src1.kind == OP_NONE) {
                            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                     "IR verification failed: IR_BR missing condition in '%s:%s'",
                                     fn->name, bb->label ? bb->label : "<anon>");
                            return false;
                        }
                    }
                } else if (is_last) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: block '%s' in '%s' missing terminator",
                             bb->label ? bb->label : "<anon>", fn->name);
                    return false;
                }

                if (!verify_operand(mod, fn, bb, &ins->dest, "dest", diags) ||
                    !verify_operand(mod, fn, bb, &ins->src1, "src1", diags) ||
                    !verify_operand(mod, fn, bb, &ins->src2, "src2", diags)) {
                    return false;
                }

                if (ins->opcode == IR_CALL && (!ins->call_target || ins->call_argc < 0)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_CALL in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_FN_ADDR &&
                    (!ins->call_target || (ins->dest.kind != OP_TEMP && ins->dest.kind != OP_VAR))) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_FN_ADDR in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_GLOBAL_GET &&
                    (ins->src1.kind != OP_IMM_I64 || ins->src1.as.imm_i64 < 0 ||
                     (size_t)ins->src1.as.imm_i64 >= mod->global_count ||
                     (ins->dest.kind != OP_TEMP && ins->dest.kind != OP_VAR))) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_GLOBAL_GET in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_GLOBAL_SET &&
                    (ins->src1.kind != OP_IMM_I64 || ins->src1.as.imm_i64 < 0 ||
                     (size_t)ins->src1.as.imm_i64 >= mod->global_count ||
                     ins->src2.kind == OP_NONE)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_GLOBAL_SET in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_CALL_INDIRECT &&
                    (ins->src1.kind == OP_NONE || ins->call_argc < 0)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_CALL_INDIRECT in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_ARG && ins->src1.kind == OP_NONE) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: IR_ARG with OP_NONE in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_ADDR_OF &&
                    ins->src1.kind != OP_VAR && ins->src1.kind != OP_TEMP) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: IR_ADDR_OF invalid operand in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if ((ins->opcode == IR_LOAD || ins->opcode == IR_VLOAD) &&
                    (ins->src1.kind == OP_NONE || (ins->dest.kind != OP_TEMP && ins->dest.kind != OP_VAR))) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed %s in '%s:%s'",
                             ins->opcode == IR_VLOAD ? "IR_VLOAD" : "IR_LOAD",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if ((ins->opcode == IR_STORE || ins->opcode == IR_VSTORE) &&
                    (ins->dest.kind == OP_NONE || ins->src2.kind == OP_NONE)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed %s in '%s:%s'",
                             ins->opcode == IR_VSTORE ? "IR_VSTORE" : "IR_STORE",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_STACK_ALLOC &&
                    (ins->src1.kind != OP_IMM_I64 || ins->src1.as.imm_i64 <= 0 ||
                     (ins->dest.kind != OP_TEMP && ins->dest.kind != OP_VAR))) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_STACK_ALLOC in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_GLOBAL_ADDR &&
                    (ins->src1.kind != OP_IMM_I64 || ins->src1.as.imm_i64 < 0 ||
                     (size_t)ins->src1.as.imm_i64 >= mod->global_count ||
                     (ins->dest.kind != OP_TEMP && ins->dest.kind != OP_VAR))) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_GLOBAL_ADDR in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (ins->opcode == IR_HW_OP && !ins->call_target) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed IR_HW_OP in '%s:%s'",
                             fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if ((ins->opcode == IR_ADD || ins->opcode == IR_SUB || ins->opcode == IR_MUL ||
                     is_int_or_cmp_ir_op(ins->opcode)) &&
                    (ins->src1.kind == OP_NONE || ins->src2.kind == OP_NONE ||
                     (ins->dest.kind != OP_TEMP && ins->dest.kind != OP_VAR))) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: malformed binary op %d in '%s:%s'",
                             (int)ins->opcode, fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (is_int_or_cmp_ir_op(ins->opcode) &&
                    (ins->src1.type == IR_TY_F32 || ins->src1.type == IR_TY_F64 ||
                     ins->src2.type == IR_TY_F32 || ins->src2.type == IR_TY_F64)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: integer op %d given float operand in '%s:%s'",
                             (int)ins->opcode, fn->name, bb->label ? bb->label : "<anon>");
                    return false;
                }
                if (is_float_ir_op(ins->opcode)) {
                    if (ins->src1.kind == OP_NONE || ins->src1.kind == OP_IMM_STR ||
                        (ins->opcode != IR_FNEG &&
                         (ins->src2.kind == OP_NONE || ins->src2.kind == OP_IMM_STR))) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: invalid float op operand in '%s:%s'",
                                 fn->name, bb->label ? bb->label : "<anon>");
                        return false;
                    }
                }
            }
        }

        if (!verify_cfg_edges(fn, diags)) {
            return false;
        }

        /* BFS reachability from entry block 0 */
        bool *visited = (bool *)ak_calloc(fn->block_count, sizeof(bool));
        size_t *queue = (size_t *)ak_malloc(fn->block_count * sizeof(size_t));
        size_t qh = 0, qt = 0;
        visited[0] = true;
        queue[qt++] = 0;
        while (qh < qt) {
            size_t bi = queue[qh++];
            const IRBasicBlock *bb = &fn->blocks[bi];
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            if (last->opcode == IR_JMP) {
                if (!visited[last->target_bb]) {
                    visited[last->target_bb] = true;
                    queue[qt++] = last->target_bb;
                }
            } else if (last->opcode == IR_BR) {
                if (!visited[last->target_bb]) {
                    visited[last->target_bb] = true;
                    queue[qt++] = last->target_bb;
                }
                if (!visited[last->false_bb]) {
                    visited[last->false_bb] = true;
                    queue[qt++] = last->false_bb;
                }
            }
        }
        free(queue);

        if (mod->opt_level > 0) {
            for (size_t b = 0; b < fn->block_count; b++) {
                if (!visited[b]) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: unreachable block %zu ('%s') in optimized function '%s'",
                             b, fn->blocks[b].label ? fn->blocks[b].label : "<anon>", fn->name);
                    free(visited);
                    return false;
                }
            }
        }

        if (!verify_dominance_and_def_use(fn, visited, diags)) {
            free(visited);
            return false;
        }

        free(visited);
    }
    return true;
}
