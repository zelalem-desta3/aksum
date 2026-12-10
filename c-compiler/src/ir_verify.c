#include "ir.h"

static bool is_terminator(IROpcode op) {
    return op == IR_JMP || op == IR_BR || op == IR_RET;
}

bool ir_verify(const IRModule *mod, DiagList *diags) {
    if (!mod) {
        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0, "IR verification failed: NULL module");
        return false;
    }

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        if (fn->block_count == 0) {
            diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                     "IR verification failed: function '%s' has no basic blocks", fn->name);
            return false;
        }

        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) {
                diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                         "IR verification failed: block '%s' in '%s' is empty", bb->label, fn->name);
                return false;
            }

            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                bool is_last = (k + 1 == bb->inst_count);
                if (is_terminator(ins->opcode)) {
                    if (!is_last) {
                        diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                                 "IR verification failed: terminator before end of block '%s'", bb->label);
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
                             bb->label, fn->name);
                    return false;
                }

                if (ins->src1.kind == OP_IMM_STR && ins->src1.as.str_id >= mod->string_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: out-of-range string ID %zu", ins->src1.as.str_id);
                    return false;
                }
                if (ins->src2.kind == OP_IMM_STR && ins->src2.as.str_id >= mod->string_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_IR, 0, 0,
                             "IR verification failed: out-of-range string ID %zu", ins->src2.as.str_id);
                    return false;
                }
            }
        }
    }
    return true;
}
