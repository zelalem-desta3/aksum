#include "ir.h"
#include "mem.h"
#include <stdlib.h>

static bool is_terminator(IROpcode op) {
    return op == IR_JMP || op == IR_BR || op == IR_RET;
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
                         role, op->as.str_id, fn->name, bb->label);
                return false;
            }
            return true;
        case OP_TEMP:
            if (op->as.temp_id < 0 || op->as.temp_id >= fn->temp_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: out-of-range %s temp t%d (temp_count=%d) in '%s:%s'",
                         role, op->as.temp_id, fn->temp_count, fn->name, bb->label);
                return false;
            }
            return true;
        case OP_VAR:
            if (op->as.var.slot_id < 0 || op->as.var.slot_id >= fn->local_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: out-of-range %s var slot %d (local_count=%d) in '%s:%s'",
                         role, op->as.var.slot_id, fn->local_count, fn->name, bb->label);
                return false;
            }
            return true;
    }
    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
             "IR verification failed: invalid operand kind %d in '%s:%s'",
             (int)op->kind, fn->name, bb->label);
    return false;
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

            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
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
                    if (ins->opcode == IR_BR &&
                        (ins->target_bb >= fn->block_count || ins->false_bb >= fn->block_count)) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: invalid BR target in '%s'", fn->name);
                        return false;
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
            }
        }

        /* BFS reachability sanity check from entry block 0 */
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
        free(visited);
    }
    return true;
}
