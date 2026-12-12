#include "ir.h"
#include "mem.h"
#include <stdlib.h>

static bool is_terminator(IROpcode op) {
    return op == IR_JMP || op == IR_BR || op == IR_RET;
}

static bool valid_ir_type(IRType type) {
    return type >= IR_TY_VOID && type <= IR_TY_PTR;
}

static bool verify_operand(const IRModule *mod, const IRFunction *fn,
                           const IRBasicBlock *bb, const IROperand *op,
                           const char *role, DiagList *diags) {
    if (!valid_ir_type(op->type)) {
        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                 "IR verification failed: invalid %s type %d in '%s:%s'",
                 role, (int)op->type, fn->name, bb->label);
        return false;
    }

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

static size_t edge_occurrences(const size_t *edges, size_t count, size_t target) {
    size_t found = 0;
    for (size_t i = 0; i < count; i++) {
        if (edges[i] == target) found++;
    }
    return found;
}

static bool verify_cfg(const IRFunction *fn, const char *fn_name, DiagList *diags) {
    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        if ((bb->pred_count && !bb->preds) || (bb->succ_count && !bb->succs)) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: missing CFG edge storage in '%s:%s'",
                     fn_name, bb->label ? bb->label : "<anon>");
            return false;
        }
        for (size_t i = 0; i < bb->succ_count; i++) {
            size_t target = bb->succs[i];
            if (target >= fn->block_count ||
                edge_occurrences(fn->blocks[target].preds,
                                 fn->blocks[target].pred_count, b) == 0) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: inconsistent CFG successor %zu in '%s:%s'",
                         target, fn_name, bb->label ? bb->label : "<anon>");
                return false;
            }
        }
        for (size_t i = 0; i < bb->pred_count; i++) {
            size_t source = bb->preds[i];
            if (source >= fn->block_count ||
                edge_occurrences(fn->blocks[source].succs,
                                 fn->blocks[source].succ_count, b) == 0) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: inconsistent CFG predecessor %zu in '%s:%s'",
                         source, fn_name, bb->label ? bb->label : "<anon>");
                return false;
            }
        }
    }
    return true;
}

bool ir_verify(const IRModule *mod, DiagList *diags) {
    if (!mod) {
        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0, "IR verification failed: NULL module");
        return false;
    }
    if ((mod->function_count && !mod->functions) ||
        (mod->string_count && !mod->strings) ||
        (mod->extern_fn_count && !mod->extern_fns)) {
        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                 "IR verification failed: module contains missing storage");
        return false;
    }
    for (size_t i = 0; i < mod->string_count; i++) {
        if (!mod->strings[i]) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: NULL string constant at index %zu", i);
            return false;
        }
    }

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        if (!fn->name || fn->block_count == 0 || !fn->blocks) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: function '%s' has no basic blocks",
                     fn->name ? fn->name : "<null>");
            return false;
        }
        if (fn->param_count < 0 || fn->local_count < 0 || fn->temp_count < 0 ||
            fn->param_count > fn->local_count ||
            (fn->param_count && (!fn->param_slots || !fn->param_types))) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: invalid slot counts or parameter storage in '%s'",
                     fn->name);
            return false;
        }
        for (int p = 0; p < fn->param_count; p++) {
            if (!valid_ir_type(fn->param_types[p]) || fn->param_types[p] == IR_TY_VOID ||
                fn->param_slots[p] < 0 || fn->param_slots[p] >= fn->local_count) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: invalid parameter %d in '%s'", p, fn->name);
                return false;
            }
            for (int q = 0; q < p; q++) {
                if (fn->param_slots[p] == fn->param_slots[q]) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: duplicate parameter slot %d in '%s'",
                             fn->param_slots[p], fn->name);
                    return false;
                }
            }
        }
        if (!valid_ir_type(fn->return_type)) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: invalid return type in '%s'", fn->name);
            return false;
        }

        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->id != b || !bb->label || bb->inst_count == 0 || !bb->insts ||
                bb->inst_count > bb->inst_cap) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: malformed basic block %zu in '%s'",
                         b, fn->name);
                return false;
            }

            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                bool is_last = (k + 1 == bb->inst_count);
                if (ins->opcode < IR_MOV || ins->opcode > IR_RET) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: invalid opcode %d in '%s:%s'",
                             (int)ins->opcode, fn->name, bb->label);
                    return false;
                }
                if (is_terminator(ins->opcode) && !is_last) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: terminator before end of block '%s' in '%s'",
                             bb->label, fn->name);
                    return false;
                }
                if (is_last && !is_terminator(ins->opcode)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: block '%s' in '%s' missing terminator",
                             bb->label, fn->name);
                    return false;
                }
                if (!verify_operand(mod, fn, bb, &ins->dest, "dest", diags) ||
                    !verify_operand(mod, fn, bb, &ins->src1, "src1", diags) ||
                    !verify_operand(mod, fn, bb, &ins->src2, "src2", diags)) {
                    return false;
                }

                if (ins->opcode == IR_JMP && ins->target_bb >= fn->block_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: invalid JMP target %zu in '%s'",
                             ins->target_bb, fn->name);
                    return false;
                }
                if (ins->opcode == IR_BR) {
                    if (ins->src1.kind == OP_NONE ||
                        ins->target_bb >= fn->block_count ||
                        ins->false_bb >= fn->block_count) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                                 "IR verification failed: malformed BR in '%s:%s'",
                                 fn->name, bb->label);
                        return false;
                    }
                }
                if (ins->opcode == IR_CALL &&
                    (!ins->call_target || ins->call_target[0] == '\0' || ins->call_argc < 0)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: malformed IR_CALL in '%s:%s'",
                             fn->name, bb->label);
                    return false;
                }
                if (ins->opcode == IR_CALL_INDIRECT &&
                    (ins->src1.kind == OP_NONE || ins->call_argc < 0)) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: malformed IR_CALL_INDIRECT in '%s:%s'",
                             fn->name, bb->label);
                    return false;
                }
                if (ins->opcode == IR_ARG && ins->src1.kind == OP_NONE) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: IR_ARG with OP_NONE in '%s:%s'",
                             fn->name, bb->label);
                    return false;
                }
                if (ins->opcode == IR_ADDR_OF &&
                    ins->src1.kind != OP_VAR && ins->src1.kind != OP_TEMP) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, ins->line, ins->column,
                             "IR verification failed: IR_ADDR_OF invalid operand in '%s:%s'",
                             fn->name, bb->label);
                    return false;
                }
            }
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            if (bb->terminated != is_terminator(last->opcode)) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, last->line, last->column,
                         "IR verification failed: terminated flag mismatch in '%s:%s'",
                         fn->name, bb->label);
                return false;
            }
        }

        if (!verify_cfg(fn, fn->name, diags)) return false;

        /* Verify reachability from the entry block. Unreachable blocks are rejected. */
        bool *visited = (bool *)ak_calloc(fn->block_count, sizeof(bool));
        size_t *queue = (size_t *)ak_malloc(fn->block_count * sizeof(size_t));
        if (!visited || !queue) {
            free(visited);
            free(queue);
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: unable to allocate CFG traversal state in '%s'",
                     fn->name);
            return false;
        }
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
        for (size_t b = 0; b < fn->block_count; b++) {
            if (!visited[b]) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: unreachable block '%s' in '%s'",
                         fn->blocks[b].label, fn->name);
                free(queue);
                free(visited);
                return false;
            }
        }
        free(queue);
        free(visited);
    }

    for (size_t i = 0; i < mod->extern_fn_count; i++) {
        const IRExternFn *ext = &mod->extern_fns[i];
        if (!ext->name || ext->name[0] == '\0' || ext->param_count < 0 ||
            (ext->param_count && !ext->param_types)) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: malformed external function at index %zu", i);
            return false;
        }
        if (!valid_ir_type(ext->return_type)) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: invalid external return type for '%s'", ext->name);
            return false;
        }
        for (int p = 0; p < ext->param_count; p++) {
            if (!valid_ir_type(ext->param_types[p]) || ext->param_types[p] == IR_TY_VOID) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: invalid external parameter %d for '%s'",
                         p, ext->name);
                return false;
            }
        }
    }
    return true;
}
