#define _POSIX_C_SOURCE 200809L
#include "codegen_elf64.h"
#include "elf64.h"
#include "linker.h"
#include "mem.h"
#include "rt_x86_64.h"
#include "toolchain.h"
#include "x86_64_enc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    size_t text_off;
    uint32_t line;
    uint32_t col;
    uint32_t fn_idx;
} RawDbgLine;

static const X64Reg arg_regs[6] = {X64_RDI, X64_RSI, X64_RDX, X64_RCX, X64_R8, X64_R9};

static int32_t op_rbp_off(const IRFunction *fn, const IROperand *op) {
    if (op->kind == OP_VAR) {
        return -8 * (op->as.var.slot_id + 1);
    }
    if (op->kind == OP_TEMP) {
        return -8 * (fn->local_count + op->as.temp_id + 1);
    }
    return 0;
}

static const X64Reg callee_regs[5] = {X64_RBX, X64_R12, X64_R13, X64_R14, X64_R15};

typedef struct {
    int local_count;
    int total_vregs;
    int *vreg_reg; /* -1 = spilled on stack, else X64Reg (RBX/R12..R15) */
    bool used_callee[5];
    int32_t callee_save_off[5];
} RegAllocPlan;

static int vreg_index_of(const IRFunction *fn, const IROperand *op) {
    if (!op) return -1;
    if (op->kind == OP_VAR && op->as.var.slot_id >= 0 && op->as.var.slot_id < fn->local_count) {
        return op->as.var.slot_id;
    }
    if (op->kind == OP_TEMP && op->as.temp_id >= 0 && op->as.temp_id < fn->temp_count) {
        return fn->local_count + op->as.temp_id;
    }
    return -1;
}

static int plan_op_reg(const IRFunction *fn, const RegAllocPlan *plan, const IROperand *op) {
    if (!plan || !plan->vreg_reg) return -1;
    int idx = vreg_index_of(fn, op);
    if (idx < 0 || idx >= plan->total_vregs) return -1;
    return plan->vreg_reg[idx];
}

typedef struct {
    int vreg;
    int start;
    int end;
    int uses;
    int reg_slot;
} LiveInterval;

static int cmp_interval_start(const void *a, const void *b) {
    const LiveInterval *ia = (const LiveInterval *)a;
    const LiveInterval *ib = (const LiveInterval *)b;
    if (ia->start != ib->start) return ia->start < ib->start ? -1 : 1;
    if (ia->end != ib->end) return ia->end < ib->end ? -1 : 1;
    return ia->vreg - ib->vreg;
}

static void build_regalloc_plan(const IRFunction *fn, bool enable_regalloc, RegAllocPlan *plan) {
    memset(plan, 0, sizeof(*plan));
    plan->local_count = fn->local_count;
    plan->total_vregs = fn->local_count + fn->temp_count;
    if (plan->total_vregs <= 0) return;

    plan->vreg_reg = (int *)ak_malloc((size_t)plan->total_vregs * sizeof(int));
    for (int i = 0; i < plan->total_vregs; i++) plan->vreg_reg[i] = -1;
    if (!enable_regalloc || fn->is_naked || fn->block_count == 0) return;

    bool *addr_taken = (bool *)ak_calloc((size_t)plan->total_vregs, sizeof(bool));
    int *start = (int *)ak_malloc((size_t)plan->total_vregs * sizeof(int));
    int *end = (int *)ak_malloc((size_t)plan->total_vregs * sizeof(int));
    int *uses = (int *)ak_calloc((size_t)plan->total_vregs, sizeof(int));
    int *defs = (int *)ak_calloc((size_t)plan->total_vregs, sizeof(int));
    for (int i = 0; i < plan->total_vregs; i++) {
        start[i] = INT32_MAX;
        end[i] = -1;
    }

    for (int p = 0; p < fn->param_count; p++) {
        int s = fn->param_slots[p];
        if (s >= 0 && s < fn->local_count) {
            start[s] = 0;
            end[s] = 0;
            defs[s]++;
        }
    }

    int *bb_first = (int *)ak_malloc(fn->block_count * sizeof(int));
    int *bb_last = (int *)ak_malloc(fn->block_count * sizeof(int));
    int pos = 0;
    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        bb_first[b] = pos;
        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            if (ins->opcode == IR_ADDR_OF) {
                int av = vreg_index_of(fn, &ins->src1);
                if (av >= 0 && av < plan->total_vregs) addr_taken[av] = true;
            }
            if (ins->opcode != IR_STORE && ins->opcode != IR_VSTORE &&
                ins->opcode != IR_GLOBAL_SET && ins->opcode != IR_ARRAY_SET &&
                ins->opcode != IR_STRUCT_SET && ins->opcode != IR_ARG &&
                ins->opcode != IR_PRINT_VAL && ins->opcode != IR_PRINT_SPACE &&
                ins->opcode != IR_PRINT_NL && ins->opcode != IR_JMP &&
                ins->opcode != IR_BR && ins->opcode != IR_RET &&
                !(ins->opcode == IR_HW_OP && ins->dest.kind == OP_NONE)) {
                int dv = vreg_index_of(fn, &ins->dest);
                if (dv >= 0 && dv < plan->total_vregs) defs[dv]++;
            }
            const IROperand *ops[3] = {&ins->dest, &ins->src1, &ins->src2};
            for (int oi = 0; oi < 3; oi++) {
                int v = vreg_index_of(fn, ops[oi]);
                if (v >= 0 && v < plan->total_vregs) {
                    if (pos < start[v]) start[v] = pos;
                    if (pos > end[v]) end[v] = pos;
                    uses[v]++;
                }
            }
            pos++;
        }
        bb_last[b] = pos > bb_first[b] ? pos - 1 : bb_first[b];
    }

    /* Extend live intervals across loop back-edges */
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            if (bb->inst_count == 0) continue;
            const IRInst *last = &bb->insts[bb->inst_count - 1];
            size_t targets[2] = {SIZE_MAX, SIZE_MAX};
            if (last->opcode == IR_JMP) {
                targets[0] = last->target_bb;
            } else if (last->opcode == IR_BR) {
                targets[0] = last->target_bb;
                targets[1] = last->false_bb;
            }
            for (int ti = 0; ti < 2; ti++) {
                size_t tb = targets[ti];
                if (tb > b || tb >= fn->block_count) continue;
                int lstart = bb_first[tb];
                int lend = bb_last[b];
                for (int v = 0; v < plan->total_vregs; v++) {
                    if (uses[v] == 0 || addr_taken[v]) continue;
                    if (start[v] <= lend && end[v] >= lstart) {
                        if (start[v] < lstart && end[v] < lend) {
                            end[v] = lend;
                            changed = true;
                        } else if ((v < fn->local_count || defs[v] > 1) && (start[v] > lstart || end[v] < lend)) {
                            /* Conservatively cover loop body for mutable locals & multi-def phi targets */
                            if (start[v] > lstart) { start[v] = lstart; changed = true; }
                            if (end[v] < lend) { end[v] = lend; changed = true; }
                        }
                    }
                }
            }
        }
    }

    LiveInterval *ivs = (LiveInterval *)ak_malloc((size_t)plan->total_vregs * sizeof(LiveInterval));
    int iv_cnt = 0;
    for (int v = 0; v < plan->total_vregs; v++) {
        if (addr_taken[v] || uses[v] == 0 || end[v] < start[v]) continue;
        ivs[iv_cnt].vreg = v;
        ivs[iv_cnt].start = start[v];
        ivs[iv_cnt].end = end[v];
        ivs[iv_cnt].uses = uses[v];
        ivs[iv_cnt].reg_slot = -1;
        iv_cnt++;
    }

    qsort(ivs, (size_t)iv_cnt, sizeof(LiveInterval), cmp_interval_start);

    /* Linear scan over 5 callee-saved registers */
    int active_idx[5];
    int active_cnt = 0;
    bool reg_free[5] = {true, true, true, true, true};

    for (int i = 0; i < iv_cnt; i++) {
        /* Expire intervals ending strictly before ivs[i].start */
        int nw = 0;
        for (int a = 0; a < active_cnt; a++) {
            int ai = active_idx[a];
            if (ivs[ai].end < ivs[i].start) {
                reg_free[ivs[ai].reg_slot] = true;
            } else {
                active_idx[nw++] = ai;
            }
        }
        active_cnt = nw;

        int chosen_slot = -1;
        for (int r = 0; r < 5; r++) {
            if (reg_free[r]) { chosen_slot = r; break; }
        }
        if (chosen_slot >= 0) {
            reg_free[chosen_slot] = false;
            ivs[i].reg_slot = chosen_slot;
            active_idx[active_cnt++] = i;
        } else {
            /* Spill heuristic: if an active interval ends further out (and has fewer uses or ends later), spill it */
            int best_spill = -1;
            int max_end = ivs[i].end;
            for (int a = 0; a < active_cnt; a++) {
                int ai = active_idx[a];
                if (ivs[ai].end > max_end) {
                    max_end = ivs[ai].end;
                    best_spill = a;
                }
            }
            if (best_spill >= 0) {
                int ai = active_idx[best_spill];
                int slot = ivs[ai].reg_slot;
                ivs[ai].reg_slot = -1;
                ivs[i].reg_slot = slot;
                active_idx[best_spill] = i;
            }
        }
    }

    for (int i = 0; i < iv_cnt; i++) {
        if (ivs[i].reg_slot >= 0) {
            plan->vreg_reg[ivs[i].vreg] = (int)callee_regs[ivs[i].reg_slot];
            plan->used_callee[ivs[i].reg_slot] = true;
        }
    }

    free(ivs);
    free(bb_first);
    free(bb_last);
    free(addr_taken);
    free(start);
    free(end);
    free(uses);
    free(defs);
}

static void emit_load_p(X64Buf *b, const IRFunction *fn, const RegAllocPlan *plan,
                        const IROperand *op, const uint32_t *str_ro_offs, X64Reg reg) {
    switch (op->kind) {
        case OP_NONE:
            x64_xor_rr32(b, reg, reg);
            break;
        case OP_IMM_I64:
            x64_mov_imm64(b, reg, op->as.imm_i64);
            break;
        case OP_IMM_F64: {
            if (op->type == IR_TY_F32) {
                float fv = (float)op->as.imm_f64;
                uint32_t bits32 = 0;
                memcpy(&bits32, &fv, sizeof(bits32));
                x64_mov_imm64(b, reg, (int64_t)(uint64_t)bits32);
            } else {
                uint64_t bits = 0;
                memcpy(&bits, &op->as.imm_f64, sizeof(bits));
                x64_mov_imm64(b, reg, (int64_t)bits);
            }
            break;
        }
        case OP_IMM_STR:
            x64_lea_rodata(b, reg, str_ro_offs[op->as.str_id]);
            break;
        case OP_VAR:
        case OP_TEMP: {
            int r = plan_op_reg(fn, plan, op);
            if (r >= 0) {
                if ((X64Reg)r != reg) x64_mov_rr(b, reg, (X64Reg)r);
            } else {
                x64_mov_rbp_load(b, reg, op_rbp_off(fn, op));
            }
            break;
        }
    }
}

static void emit_normalize_int_reg(X64Buf *b, X64Reg r, IRType ty) {
    switch (ty) {
        case IR_TY_I8:  x64_movsxb_rr(b, r, r); break;
        case IR_TY_U8:  x64_movzxb_rr(b, r, r); break;
        case IR_TY_I16: x64_movsxw_rr(b, r, r); break;
        case IR_TY_U16: x64_movzxw_rr(b, r, r); break;
        case IR_TY_I32: x64_movsxd_rr(b, r, r); break;
        case IR_TY_U32: x64_mov_rr32(b, r, r);  break;
        default: break;
    }
}

static void emit_store_p(X64Buf *b, const IRFunction *fn, const RegAllocPlan *plan,
                         const IROperand *dest, X64Reg reg) {
    if (dest->kind != OP_VAR && dest->kind != OP_TEMP) return;
    int r = plan_op_reg(fn, plan, dest);
    if (r >= 0) {
        if ((X64Reg)r != reg) x64_mov_rr(b, (X64Reg)r, reg);
    } else {
        x64_mov_rbp_store(b, op_rbp_off(fn, dest), reg);
    }
}

#define emit_load(b, fn, op, str_ro_offs, reg) emit_load_p((b), (fn), active_plan, (op), (str_ro_offs), (reg))
#define emit_store(b, fn, dest, reg) emit_store_p((b), (fn), active_plan, (dest), (reg))
#define emit_normalize_int_rax(b, ty) emit_normalize_int_reg((b), X64_RAX, (ty))

static void emit_rt_call(X64Buf *b, const RTLabels *inline_rt, uint32_t inline_lbl, const char *ext_sym) {
    if (inline_rt) {
        x64_call_lbl(b, inline_lbl);
    } else {
        x64_call_ext(b, ext_sym);
    }
}

static void emit_to_str_rax(X64Buf *b, const IRFunction *fn, const RegAllocPlan *active_plan,
                            const IROperand *op, const uint32_t *str_ro_offs, const RTLabels *rt) {
    switch (op->type) {
        case IR_TY_STR:
        case IR_TY_CHAR:
            emit_load(b, fn, op, str_ro_offs, X64_RAX);
            break;
        case IR_TY_F32:
            emit_load(b, fn, op, str_ro_offs, X64_RAX);
            x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
            x64_cvtss2sd(b, X64_XMM0, X64_XMM0);
            emit_rt_call(b, rt, rt ? rt->lbl_f64_to_str : 0, "aksum_rt_f64_to_str");
            break;
        case IR_TY_F64:
            emit_load(b, fn, op, str_ro_offs, X64_RAX);
            x64_movq_xmm_r(b, X64_XMM0, X64_RAX);
            emit_rt_call(b, rt, rt ? rt->lbl_f64_to_str : 0, "aksum_rt_f64_to_str");
            break;
        case IR_TY_U64:
            emit_load(b, fn, op, str_ro_offs, X64_RDI);
            emit_rt_call(b, rt, rt ? rt->lbl_u64_to_str : 0, "aksum_rt_u64_to_str");
            break;
        case IR_TY_BOOL:
            emit_load(b, fn, op, str_ro_offs, X64_RDI);
            emit_rt_call(b, rt, rt ? rt->lbl_bool_to_str : 0, "aksum_rt_bool_to_str");
            break;
        default:
            emit_load(b, fn, op, str_ro_offs, X64_RDI);
            emit_rt_call(b, rt, rt ? rt->lbl_i64_to_str : 0, "aksum_rt_i64_to_str");
            break;
    }
}

static int find_fn_idx(const IRModule *mod, const char *asm_name) {
    if (!mod || !asm_name) return -1;
    for (size_t f = 0; f < mod->function_count; f++) {
        if (strcmp(mod->functions[f].asm_name, asm_name) == 0) {
            return (int)f;
        }
    }
    return -1;
}

static const IRExternFn *find_extern_fn(const IRModule *mod, const char *name) {
    if (!mod || !name) return NULL;
    for (size_t i = 0; i < mod->extern_fn_count; i++) {
        if (strcmp(mod->extern_fns[i].name, name) == 0) return &mod->extern_fns[i];
    }
    return NULL;
}

static bool emit_c_abi_call(X64Buf *code, const IRModule *mod, const IRFunction *fn,
                            const RegAllocPlan *active_plan,
                            const IRInst *ins, const IROperand *pending_args, int pending_count,
                            const uint32_t *str_ro_offs) {
    const IRExternFn *xfn = find_extern_fn(mod, ins->call_target);
    bool is_variadic = xfn ? xfn->is_variadic : false;
    int fixed_params = xfn ? xfn->param_count : pending_count;

    typedef enum { PLACE_GPR = 0, PLACE_XMM, PLACE_STACK } ArgPlaceKind;
    ArgPlaceKind *kinds = pending_count > 0 ? (ArgPlaceKind *)ak_malloc((size_t)pending_count * sizeof(ArgPlaceKind)) : NULL;
    int *regs = pending_count > 0 ? (int *)ak_malloc((size_t)pending_count * sizeof(int)) : NULL;

    int gpr_idx = 0, xmm_idx = 0, stack_args = 0;
    for (int i = 0; i < pending_count; i++) {
        bool is_flt = (pending_args[i].type == IR_TY_F32 || pending_args[i].type == IR_TY_F64);
        if (is_flt) {
            if (xmm_idx < 8) {
                kinds[i] = PLACE_XMM;
                regs[i] = xmm_idx++;
            } else {
                kinds[i] = PLACE_STACK;
                regs[i] = stack_args++;
            }
        } else {
            if (gpr_idx < 6) {
                kinds[i] = PLACE_GPR;
                regs[i] = gpr_idx++;
            } else {
                kinds[i] = PLACE_STACK;
                regs[i] = stack_args++;
            }
        }
    }

    int stack_pad = (stack_args & 1) ? 8 : 0;
    if (stack_pad > 0) x64_sub_ri32(code, X64_RSP, stack_pad);

    for (int i = pending_count - 1; i >= 0; i--) {
        if (kinds[i] != PLACE_STACK) continue;
        emit_load(code, fn, &pending_args[i], str_ro_offs, X64_RAX);
        if (is_variadic && i >= fixed_params && pending_args[i].type == IR_TY_F32) {
            x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
            x64_cvtss2sd(code, X64_XMM0, X64_XMM0);
            x64_movq_r_xmm(code, X64_RAX, X64_XMM0);
        }
        x64_push(code, X64_RAX);
    }

    for (int i = 0; i < pending_count; i++) {
        if (kinds[i] != PLACE_XMM) continue;
        emit_load(code, fn, &pending_args[i], str_ro_offs, X64_RAX);
        if (pending_args[i].type == IR_TY_F32) {
            x64_movd_xmm_r(code, (X64Xmm)regs[i], X64_RAX);
            if (is_variadic && i >= fixed_params) {
                x64_cvtss2sd(code, (X64Xmm)regs[i], (X64Xmm)regs[i]);
            }
        } else {
            x64_movq_xmm_r(code, (X64Xmm)regs[i], X64_RAX);
        }
    }

    for (int i = 0; i < pending_count; i++) {
        if (kinds[i] != PLACE_GPR) continue;
        emit_load(code, fn, &pending_args[i], str_ro_offs, arg_regs[regs[i]]);
    }

    x64_mov_imm32(code, X64_RAX, xmm_idx);
    x64_call_ext(code, ins->call_target);

    if (stack_args > 0 || stack_pad > 0) {
        x64_add_ri32(code, X64_RSP, stack_args * 8 + stack_pad);
    }

    if (ins->dest.type == IR_TY_F64) {
        x64_movq_r_xmm(code, X64_RAX, X64_XMM0);
    } else if (ins->dest.type == IR_TY_F32) {
        x64_movd_r_xmm(code, X64_RAX, X64_XMM0);
    }
    emit_store(code, fn, &ins->dest, X64_RAX);

    free(kinds);
    free(regs);
    return true;
}

static void emit_export_c_wrapper(X64Buf *code, const IRFunction *fn, uint32_t fn_lbl) {
    int32_t raw_bytes = (fn->param_count + 1) * 8;
    int32_t frame_size = ((raw_bytes + 15) / 16) * 16;
    if (frame_size < 16) frame_size = 16;

    x64_push(code, X64_RBP);
    x64_mov_rr(code, X64_RBP, X64_RSP);
    x64_sub_ri32(code, X64_RSP, frame_size);

    /* Read C-ABI parameters into stack slots [-8*(i+1)] */
    int gpr_idx = 0, xmm_idx = 0, in_stack_idx = 0;
    for (int i = 0; i < fn->param_count; i++) {
        int32_t slot_off = -8 * (i + 1);
        IRType pt = fn->param_types[i];
        bool is_flt = (pt == IR_TY_F32 || pt == IR_TY_F64);
        if (is_flt) {
            if (xmm_idx < 8) {
                if (pt == IR_TY_F32) x64_movd_r_xmm(code, X64_RAX, (X64Xmm)xmm_idx);
                else x64_movq_r_xmm(code, X64_RAX, (X64Xmm)xmm_idx);
                x64_mov_rbp_store(code, slot_off, X64_RAX);
                xmm_idx++;
            } else {
                x64_mov_rbp_load(code, X64_RAX, 16 + in_stack_idx * 8);
                x64_mov_rbp_store(code, slot_off, X64_RAX);
                in_stack_idx++;
            }
        } else {
            if (gpr_idx < 6) {
                x64_mov_rbp_store(code, slot_off, arg_regs[gpr_idx++]);
            } else {
                x64_mov_rbp_load(code, X64_RAX, 16 + in_stack_idx * 8);
                x64_mov_rbp_store(code, slot_off, X64_RAX);
                in_stack_idx++;
            }
        }
    }

    /* Forward all parameters using AKSUM ABI */
    int stack_args = fn->param_count > 6 ? fn->param_count - 6 : 0;
    int stack_pad = (stack_args & 1) ? 8 : 0;
    if (stack_pad > 0) x64_sub_ri32(code, X64_RSP, stack_pad);
    for (int i = fn->param_count - 1; i >= 6; i--) {
        x64_mov_rbp_load(code, X64_RAX, -8 * (i + 1));
        x64_push(code, X64_RAX);
    }
    int reg_args = fn->param_count < 6 ? fn->param_count : 6;
    for (int i = 0; i < reg_args; i++) {
        x64_mov_rbp_load(code, arg_regs[i], -8 * (i + 1));
    }
    x64_call_lbl(code, fn_lbl);
    if (stack_args > 0 || stack_pad > 0) {
        x64_add_ri32(code, X64_RSP, stack_args * 8 + stack_pad);
    }

    if (fn->return_type == IR_TY_F64) {
        x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
    } else if (fn->return_type == IR_TY_F32) {
        x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
    }
    x64_leave(code);
    x64_ret(code);
}

typedef struct {
    char *name;
    X64Buf buf;
    uint64_t max_align;
    uint16_t elf_sec_idx;
} CodeSecBuf;

static void emit_width_load(X64Buf *code, X64Reg base, int32_t disp, IRType ty) {
    switch (ty) {
        case IR_TY_I8:   x64_mov_mem8_load_s_disp(code, X64_RAX, base, disp); break;
        case IR_TY_U8:
        case IR_TY_BOOL: x64_mov_mem8_load_z_disp(code, X64_RAX, base, disp); break;
        case IR_TY_I16:  x64_mov_mem16_load_s(code, X64_RAX, base, disp); break;
        case IR_TY_U16:  x64_mov_mem16_load_z(code, X64_RAX, base, disp); break;
        case IR_TY_I32:  x64_mov_mem32_load_s(code, X64_RAX, base, disp); break;
        case IR_TY_U32:
        case IR_TY_F32:  x64_mov_mem32_load_z(code, X64_RAX, base, disp); break;
        default:         x64_mov_mem_load(code, X64_RAX, base, disp); break;
    }
}

static void emit_width_store(X64Buf *code, X64Reg base, int32_t disp, X64Reg val_reg, IRType ty) {
    switch (ty) {
        case IR_TY_I8:
        case IR_TY_U8:
        case IR_TY_BOOL: x64_mov_mem8_store_disp(code, base, disp, val_reg); break;
        case IR_TY_I16:
        case IR_TY_U16:  x64_mov_mem16_store(code, base, disp, val_reg); break;
        case IR_TY_I32:
        case IR_TY_U32:
        case IR_TY_F32:  x64_mov_mem32_store(code, base, disp, val_reg); break;
        default:         x64_mov_mem_store(code, base, disp, val_reg); break;
    }
}

static bool emit_ir_module_code(const IRModule *mod, CodeSecBuf *code_secs, const size_t *fn_sec_idx,
                                const uint32_t *str_ro_offs,
                                const RTLabels *inline_rt, bool freestanding, bool bare_metal,
                                uint32_t local_syscall6_lbl,
                                const uint32_t *fn_labels,
                                size_t *fn_start_offs, size_t *fn_end_offs,
                                size_t *export_start_offs, size_t *export_end_offs,
                                RawDbgLine **out_raw_lines, size_t *out_raw_line_count,
                                Elf64DbgVar **out_dbg_vars, size_t *out_dbg_var_count,
                                DiagList *diags) {
    RawDbgLine *raw_lines = NULL;
    size_t raw_line_count = 0, raw_line_cap = 0;
    Elf64DbgVar *dbg_vars = NULL;
    size_t dbg_var_count = 0, dbg_var_cap = 0;

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        size_t cur_sec = fn_sec_idx ? fn_sec_idx[f] : 0;
        X64Buf *code = &code_secs[cur_sec].buf;

        if (fn->align_bytes > 1) {
            while ((code->len % fn->align_bytes) != 0) {
                x64_nop(code);
            }
            if (fn->align_bytes > code_secs[cur_sec].max_align) {
                code_secs[cur_sec].max_align = fn->align_bytes;
            }
        }

        fn_start_offs[f] = code->len;
        x64_bind_label(code, fn_labels[f]);

        RegAllocPlan plan;
        build_regalloc_plan(fn, mod->opt_level > 0, &plan);
        const RegAllocPlan *active_plan = &plan;

        int32_t scratch0_off = -8 * (fn->local_count + fn->temp_count + 1);
        int32_t scratch1_off = -8 * (fn->local_count + fn->temp_count + 2);
        int used_callee_cnt = 0;
        for (int c = 0; c < 5; c++) {
            if (plan.used_callee[c]) {
                plan.callee_save_off[c] = -8 * (fn->local_count + fn->temp_count + 3 + used_callee_cnt);
                used_callee_cnt++;
            }
        }

        size_t total_insts = 0;
        for (size_t b = 0; b < fn->block_count; b++) total_insts += fn->blocks[b].inst_count;
        int32_t *sa_rbp_offs = total_insts > 0 ? (int32_t *)ak_calloc(total_insts, sizeof(int32_t)) : NULL;
        uint64_t cur_bytes = (uint64_t)(fn->local_count + fn->temp_count + 2 + used_callee_cnt) * 8ULL;
        size_t inst_seq = 0;
        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            for (size_t k = 0; k < bb->inst_count; k++, inst_seq++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->opcode == IR_STACK_ALLOC) {
                    uint64_t sz = (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 > 0)
                                      ? (uint64_t)ins->src1.as.imm_i64 : 8ULL;
                    uint64_t al = (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 > 0)
                                      ? (uint64_t)ins->src2.as.imm_i64 : 8ULL;
                    if (al < 8ULL) al = 8ULL;
                    cur_bytes = ((cur_bytes + sz + al - 1ULL) / al) * al;
                    sa_rbp_offs[inst_seq] = -(int32_t)cur_bytes;
                }
            }
        }
        int32_t frame_size = (int32_t)(((cur_bytes + 15ULL) / 16ULL) * 16ULL);
        if (frame_size < 16) frame_size = 16;

        if (!fn->is_naked) {
            x64_push(code, X64_RBP);
            x64_mov_rr(code, X64_RBP, X64_RSP);
            x64_sub_ri32(code, X64_RSP, frame_size);

            for (int c = 0; c < 5; c++) {
                if (plan.used_callee[c]) {
                    x64_mov_rbp_store(code, plan.callee_save_off[c], callee_regs[c]);
                }
            }

            for (int i = 0; i < fn->param_count; i++) {
                int slot_id = fn->param_slots[i];
                int preg = (slot_id >= 0 && slot_id < plan.total_vregs) ? plan.vreg_reg[slot_id] : -1;
                int32_t slot_off = -8 * (slot_id + 1);
                if (i < 6) {
                    if (preg >= 0) x64_mov_rr(code, (X64Reg)preg, arg_regs[i]);
                    else x64_mov_rbp_store(code, slot_off, arg_regs[i]);
                } else {
                    int32_t stack_off = 16 + (i - 6) * 8;
                    if (preg >= 0) {
                        x64_mov_rbp_load(code, (X64Reg)preg, stack_off);
                    } else {
                        x64_mov_rbp_load(code, X64_RAX, stack_off);
                        x64_mov_rbp_store(code, slot_off, X64_RAX);
                    }
                }
            }
        }

        for (int l = 0; l < fn->local_count; l++) {
            if (dbg_var_count == dbg_var_cap) {
                dbg_var_cap = dbg_var_cap == 0 ? 32 : dbg_var_cap * 2;
                dbg_vars = (Elf64DbgVar *)ak_realloc(dbg_vars, dbg_var_cap * sizeof(Elf64DbgVar));
            }
            bool is_param = false;
            IRType vt = IR_TY_I64;
            for (int p = 0; p < fn->param_count; p++) {
                if (fn->param_slots && fn->param_slots[p] == l) {
                    is_param = true;
                    if (fn->param_types && fn->param_types[p] != IR_TY_VOID) {
                        vt = fn->param_types[p];
                    }
                    break;
                }
            }
            if (!is_param) {
                bool found_ty = false;
                for (size_t b = 0; b < fn->block_count && !found_ty; b++) {
                    const IRBasicBlock *bb = &fn->blocks[b];
                    for (size_t k = 0; k < bb->inst_count; k++) {
                        const IRInst *ins = &bb->insts[k];
                        if (ins->dest.kind == OP_VAR && ins->dest.as.var.slot_id == l &&
                            ins->dest.type != IR_TY_VOID) {
                            vt = ins->dest.type;
                            found_ty = true;
                            break;
                        }
                        if (ins->src1.kind == OP_VAR && ins->src1.as.var.slot_id == l &&
                            ins->src1.type != IR_TY_VOID) {
                            vt = ins->src1.type;
                            found_ty = true;
                            break;
                        }
                    }
                }
            }
            int preg = (plan.vreg_reg && l < plan.total_vregs) ? plan.vreg_reg[l] : -1;
            dbg_vars[dbg_var_count].name = (fn->local_names && fn->local_names[l]) ? fn->local_names[l] : "";
            dbg_vars[dbg_var_count].rbp_offset = -8 * (l + 1);
            dbg_vars[dbg_var_count].fn_index = (uint32_t)f;
            dbg_vars[dbg_var_count].ir_type = (uint8_t)vt;
            dbg_vars[dbg_var_count].is_param = is_param;
            dbg_vars[dbg_var_count].type_id =
                (((uint32_t)vt & 0xFFu) << 16) | ((preg >= 0) ? (0x100u | (uint32_t)preg) : 0u);
            dbg_var_count++;
        }

        uint32_t *bb_labels = (uint32_t *)ak_malloc(fn->block_count * sizeof(uint32_t));
        for (size_t b = 0; b < fn->block_count; b++) {
            bb_labels[b] = x64_new_label(code);
        }
        uint32_t lbl_ret = x64_new_label(code);

        IROperand *pending_args = NULL;
        int pending_count = 0, pending_cap = 0;
        inst_seq = 0;

        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            x64_bind_label(code, bb_labels[b]);

            for (size_t k = 0; k < bb->inst_count; k++, inst_seq++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->line > 0 && cur_sec == 0) {
                    if (raw_line_count == raw_line_cap) {
                        raw_line_cap = raw_line_cap == 0 ? 64 : raw_line_cap * 2;
                        raw_lines = (RawDbgLine *)ak_realloc(raw_lines, raw_line_cap * sizeof(RawDbgLine));
                    }
                    raw_lines[raw_line_count].text_off = code->len;
                    raw_lines[raw_line_count].line = (uint32_t)ins->line;
                    raw_lines[raw_line_count].col = (uint32_t)ins->column;
                    raw_lines[raw_line_count].fn_idx = (uint32_t)f;
                    raw_line_count++;
                }

                switch (ins->opcode) {
                    case IR_MOV: {
                        int rd = plan_op_reg(fn, active_plan, &ins->dest);
                        if (rd >= 0) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, (X64Reg)rd);
                        } else {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        }
                        break;
                    }

                    case IR_ADD: {
                        int rd = plan_op_reg(fn, active_plan, &ins->dest);
                        int rs2 = plan_op_reg(fn, active_plan, &ins->src2);
                        if (rd >= 0 && rs2 != rd &&
                            (ins->dest.type == IR_TY_I64 || ins->dest.type == IR_TY_U64)) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, (X64Reg)rd);
                            if (rs2 >= 0) {
                                x64_add_rr(code, (X64Reg)rd, (X64Reg)rs2);
                            } else {
                                emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                                x64_add_rr(code, (X64Reg)rd, X64_RCX);
                            }
                        } else {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                            x64_add_rr(code, X64_RAX, X64_RCX);
                            emit_normalize_int_rax(code, ins->dest.type);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        }
                        break;
                    }

                    case IR_SUB: {
                        int rd = plan_op_reg(fn, active_plan, &ins->dest);
                        int rs2 = plan_op_reg(fn, active_plan, &ins->src2);
                        if (rd >= 0 && rs2 != rd &&
                            (ins->dest.type == IR_TY_I64 || ins->dest.type == IR_TY_U64)) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, (X64Reg)rd);
                            if (rs2 >= 0) {
                                x64_sub_rr(code, (X64Reg)rd, (X64Reg)rs2);
                            } else {
                                emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                                x64_sub_rr(code, (X64Reg)rd, X64_RCX);
                            }
                        } else {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                            x64_sub_rr(code, X64_RAX, X64_RCX);
                            emit_normalize_int_rax(code, ins->dest.type);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        }
                        break;
                    }

                    case IR_MUL: {
                        int rd = plan_op_reg(fn, active_plan, &ins->dest);
                        int rs2 = plan_op_reg(fn, active_plan, &ins->src2);
                        if (rd >= 0 && rs2 != rd &&
                            (ins->dest.type == IR_TY_I64 || ins->dest.type == IR_TY_U64)) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, (X64Reg)rd);
                            if (rs2 >= 0) {
                                x64_imul_rr(code, (X64Reg)rd, (X64Reg)rs2);
                            } else {
                                emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                                x64_imul_rr(code, (X64Reg)rd, X64_RCX);
                            }
                        } else {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                            x64_imul_rr(code, X64_RAX, X64_RCX);
                            emit_normalize_int_rax(code, ins->dest.type);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        }
                        break;
                    }

                    case IR_DIV:
                    case IR_MOD:
                        if (!freestanding) {
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RDI);
                            x64_mov_imm64(code, X64_RSI, (int64_t)ins->line);
                            x64_mov_imm64(code, X64_RDX, (int64_t)ins->column);
                            emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_div_check : 0, "aksum_rt_div_check");
                        }
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_cqo(code);
                        x64_idiv_r(code, X64_RCX);
                        if (ins->opcode == IR_MOD) x64_mov_rr(code, X64_RAX, X64_RDX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_UDIV:
                    case IR_UMOD:
                        if (!freestanding) {
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RDI);
                            x64_mov_imm64(code, X64_RSI, (int64_t)ins->line);
                            x64_mov_imm64(code, X64_RDX, (int64_t)ins->column);
                            emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_div_check : 0, "aksum_rt_div_check");
                        }
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_xor_rr32(code, X64_RDX, X64_RDX);
                        x64_div_r(code, X64_RCX);
                        if (ins->opcode == IR_UMOD) x64_mov_rr(code, X64_RAX, X64_RDX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_FADD:
                    case IR_FSUB:
                    case IR_FMUL:
                    case IR_FDIV: {
                        bool is_f32 = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32);
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (is_f32) x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
                        else x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        if (is_f32) {
                            x64_movd_xmm_r(code, X64_XMM1, X64_RCX);
                            if (ins->opcode == IR_FADD) x64_addss(code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FSUB) x64_subss(code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FMUL) x64_mulss(code, X64_XMM0, X64_XMM1);
                            else x64_divss(code, X64_XMM0, X64_XMM1);
                            x64_movd_r_xmm(code, X64_RAX, X64_XMM0);
                        } else {
                            x64_movq_xmm_r(code, X64_XMM1, X64_RCX);
                            if (ins->opcode == IR_FADD) x64_addsd(code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FSUB) x64_subsd(code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FMUL) x64_mulsd(code, X64_XMM0, X64_XMM1);
                            else x64_divsd(code, X64_XMM0, X64_XMM1);
                            x64_movq_r_xmm(code, X64_RAX, X64_XMM0);
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_BIT_AND:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_and_rr(code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_BIT_OR:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_or_rr(code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_BIT_XOR:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_xor_rr(code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_SHL:
                    case IR_SHR:
                    case IR_USHR:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        if (ins->opcode == IR_SHL) x64_shl_cl(code, X64_RAX);
                        else if (ins->opcode == IR_USHR) x64_shr_cl(code, X64_RAX);
                        else x64_sar_cl(code, X64_RAX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_EQ:
                    case IR_NEQ:
                        if (ins->src1.type == IR_TY_STR || ins->src2.type == IR_TY_STR ||
                            ins->src1.type == IR_TY_CHAR || ins->src2.type == IR_TY_CHAR) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RSI);
                            emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_str_eq : 0, "aksum_rt_str_eq");
                            if (ins->opcode == IR_NEQ) {
                                x64_mov_imm32(code, X64_RCX, 1);
                                x64_xor_rr(code, X64_RAX, X64_RCX);
                            }
                            emit_store(code, fn, &ins->dest, X64_RAX);
                            break;
                        }
                        /* fallthrough */
                    case IR_LT:
                    case IR_LTE:
                    case IR_GT:
                    case IR_GTE:
                    case IR_ULT:
                    case IR_ULTE:
                    case IR_UGT:
                    case IR_UGTE: {
                        X64CC cc = X64_CC_E;
                        if (ins->opcode == IR_NEQ) cc = X64_CC_NE;
                        else if (ins->opcode == IR_LT) cc = X64_CC_L;
                        else if (ins->opcode == IR_LTE) cc = X64_CC_LE;
                        else if (ins->opcode == IR_GT) cc = X64_CC_G;
                        else if (ins->opcode == IR_GTE) cc = X64_CC_GE;
                        else if (ins->opcode == IR_ULT) cc = X64_CC_B;
                        else if (ins->opcode == IR_ULTE) cc = X64_CC_BE;
                        else if (ins->opcode == IR_UGT) cc = X64_CC_A;
                        else if (ins->opcode == IR_UGTE) cc = X64_CC_AE;
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_cmp_rr(code, X64_RAX, X64_RCX);
                        x64_setcc_al(code, cc);
                        x64_movzbq_r_al(code, X64_RAX);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_FEQ:
                    case IR_FNEQ:
                    case IR_FLT:
                    case IR_FLTE:
                    case IR_FGT:
                    case IR_FGTE: {
                        bool is_f32 = (ins->src1.type == IR_TY_F32 || ins->src2.type == IR_TY_F32);
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (is_f32) x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
                        else x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        if (is_f32) x64_movd_xmm_r(code, X64_XMM1, X64_RCX);
                        else x64_movq_xmm_r(code, X64_XMM1, X64_RCX);
                        if (ins->opcode == IR_FLT || ins->opcode == IR_FLTE) {
                            if (is_f32) x64_ucomiss(code, X64_XMM1, X64_XMM0);
                            else x64_ucomisd(code, X64_XMM1, X64_XMM0);
                            x64_setcc_al(code, ins->opcode == IR_FLT ? X64_CC_A : X64_CC_AE);
                        } else if (ins->opcode == IR_FGT || ins->opcode == IR_FGTE) {
                            if (is_f32) x64_ucomiss(code, X64_XMM0, X64_XMM1);
                            else x64_ucomisd(code, X64_XMM0, X64_XMM1);
                            x64_setcc_al(code, ins->opcode == IR_FGT ? X64_CC_A : X64_CC_AE);
                        } else if (ins->opcode == IR_FEQ) {
                            if (is_f32) x64_ucomiss(code, X64_XMM0, X64_XMM1);
                            else x64_ucomisd(code, X64_XMM0, X64_XMM1);
                            x64_setcc_al(code, X64_CC_E);
                            x64_setcc_cl(code, X64_CC_NP);
                            x64_andb_al_cl(code);
                        } else {
                            if (is_f32) x64_ucomiss(code, X64_XMM0, X64_XMM1);
                            else x64_ucomisd(code, X64_XMM0, X64_XMM1);
                            x64_setcc_al(code, X64_CC_NE);
                            x64_setcc_cl(code, X64_CC_P);
                            x64_orb_al_cl(code);
                        }
                        x64_movzbq_r_al(code, X64_RAX);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_NEG:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_neg(code, X64_RAX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_FNEG:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) {
                            x64_mov_imm64(code, X64_RCX, 0x80000000LL);
                            x64_xor_rr(code, X64_RAX, X64_RCX);
                            x64_mov_rr32(code, X64_RAX, X64_RAX);
                        } else {
                            x64_mov_imm64(code, X64_RCX, (int64_t)0x8000000000000000ULL);
                            x64_xor_rr(code, X64_RAX, X64_RCX);
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_NOT:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_cmp_ri32(code, X64_RAX, 0);
                        x64_setcc_al(code, X64_CC_E);
                        x64_movzbq_r_al(code, X64_RAX);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_BIT_NOT:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_not(code, X64_RAX);
                        emit_normalize_int_rax(code, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_CAST: {
                        IRType st = ins->src1.type;
                        IRType dt = ins->dest.type;
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (st != dt) {
                            if (dt == IR_TY_BOOL) {
                                if (st == IR_TY_F32) {
                                    x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
                                    x64_xor_rr32(code, X64_RCX, X64_RCX);
                                    x64_movd_xmm_r(code, X64_XMM1, X64_RCX);
                                    x64_ucomiss(code, X64_XMM0, X64_XMM1);
                                    x64_setcc_al(code, X64_CC_NE);
                                    x64_setcc_cl(code, X64_CC_P);
                                    x64_orb_al_cl(code);
                                } else if (st == IR_TY_F64) {
                                    x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
                                    x64_xor_rr32(code, X64_RCX, X64_RCX);
                                    x64_movq_xmm_r(code, X64_XMM1, X64_RCX);
                                    x64_ucomisd(code, X64_XMM0, X64_XMM1);
                                    x64_setcc_al(code, X64_CC_NE);
                                    x64_setcc_cl(code, X64_CC_P);
                                    x64_orb_al_cl(code);
                                } else {
                                    x64_cmp_ri32(code, X64_RAX, 0);
                                    x64_setcc_al(code, X64_CC_NE);
                                }
                                x64_movzbq_r_al(code, X64_RAX);
                            } else if (dt == IR_TY_F32 || dt == IR_TY_F64) {
                                if (st == IR_TY_F32 && dt == IR_TY_F64) {
                                    x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
                                    x64_cvtss2sd(code, X64_XMM0, X64_XMM0);
                                    x64_movq_r_xmm(code, X64_RAX, X64_XMM0);
                                } else if (st == IR_TY_F64 && dt == IR_TY_F32) {
                                    x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
                                    x64_cvtsd2ss(code, X64_XMM0, X64_XMM0);
                                    x64_movd_r_xmm(code, X64_RAX, X64_XMM0);
                                } else if (st == IR_TY_U64) {
                                    uint32_t l_big = x64_new_label(code);
                                    uint32_t l_done = x64_new_label(code);
                                    x64_test_rr(code, X64_RAX, X64_RAX);
                                    x64_jcc_lbl(code, X64_CC_S, l_big);
                                    if (dt == IR_TY_F32) x64_cvtsi2ss(code, X64_XMM0, X64_RAX);
                                    else x64_cvtsi2sd(code, X64_XMM0, X64_RAX);
                                    x64_jmp_lbl(code, l_done);
                                    x64_bind_label(code, l_big);
                                    x64_mov_rr(code, X64_RDX, X64_RAX);
                                    x64_mov_imm32(code, X64_RCX, 1);
                                    x64_shr_cl(code, X64_RAX);
                                    x64_and_ri32(code, X64_RDX, 1);
                                    x64_or_rr(code, X64_RAX, X64_RDX);
                                    if (dt == IR_TY_F32) {
                                        x64_cvtsi2ss(code, X64_XMM0, X64_RAX);
                                        x64_addss(code, X64_XMM0, X64_XMM0);
                                    } else {
                                        x64_cvtsi2sd(code, X64_XMM0, X64_RAX);
                                        x64_addsd(code, X64_XMM0, X64_XMM0);
                                    }
                                    x64_bind_label(code, l_done);
                                    if (dt == IR_TY_F32) x64_movd_r_xmm(code, X64_RAX, X64_XMM0);
                                    else x64_movq_r_xmm(code, X64_RAX, X64_XMM0);
                                } else {
                                    if (dt == IR_TY_F32) {
                                        x64_cvtsi2ss(code, X64_XMM0, X64_RAX);
                                        x64_movd_r_xmm(code, X64_RAX, X64_XMM0);
                                    } else {
                                        x64_cvtsi2sd(code, X64_XMM0, X64_RAX);
                                        x64_movq_r_xmm(code, X64_RAX, X64_XMM0);
                                    }
                                }
                            } else {
                                if (st == IR_TY_F32) {
                                    x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
                                    x64_cvttss2si(code, X64_RAX, X64_XMM0);
                                } else if (st == IR_TY_F64) {
                                    x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
                                    x64_cvttsd2si(code, X64_RAX, X64_XMM0);
                                }
                                emit_normalize_int_rax(code, dt);
                            }
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_STR_CONCAT:
                        emit_to_str_rax(code, fn, active_plan, &ins->src1, str_ro_offs, inline_rt);
                        x64_mov_rbp_store(code, scratch0_off, X64_RAX);
                        emit_to_str_rax(code, fn, active_plan, &ins->src2, str_ro_offs, inline_rt);
                        x64_mov_rbp_store(code, scratch1_off, X64_RAX);
                        x64_mov_rbp_load(code, X64_RDI, scratch0_off);
                        x64_mov_rbp_load(code, X64_RSI, scratch1_off);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_str_concat : 0, "aksum_rt_str_concat");
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ARRAY_NEW:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_array_new : 0, "aksum_rt_array_new");
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ARRAY_PUSH:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_array_push : 0, "aksum_rt_array_push");
                        break;

                    case IR_ARRAY_GET:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        x64_mov_imm64(code, X64_RDX, (int64_t)ins->line);
                        x64_mov_imm64(code, X64_RCX, (int64_t)ins->column);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_array_get : 0, "aksum_rt_array_get");
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ARRAY_SET:
                        emit_load(code, fn, &ins->dest, str_ro_offs, X64_RDI);
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RSI);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RDX);
                        x64_mov_imm64(code, X64_RCX, (int64_t)ins->line);
                        x64_mov_imm64(code, X64_R8, (int64_t)ins->column);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_array_set : 0, "aksum_rt_array_set");
                        break;

                    case IR_STRUCT_NEW:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_struct_new : 0, "aksum_rt_struct_new");
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_STRUCT_GET:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_struct_get : 0, "aksum_rt_struct_get");
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_STRUCT_SET:
                        emit_load(code, fn, &ins->dest, str_ro_offs, X64_RDI);
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RSI);
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RDX);
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_struct_set : 0, "aksum_rt_struct_set");
                        break;

                    case IR_ADDR_OF:
                        x64_lea_rbp(code, X64_RAX, op_rbp_off(fn, &ins->src1));
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_LOAD: {
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        int32_t disp = 0;
                        if (ins->src2.kind == OP_IMM_I64 &&
                            ins->src2.as.imm_i64 >= INT32_MIN && ins->src2.as.imm_i64 <= INT32_MAX) {
                            disp = (int32_t)ins->src2.as.imm_i64;
                        } else if (ins->src2.kind != OP_NONE) {
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                            x64_add_rr(code, X64_RAX, X64_RCX);
                        }
                        switch (ins->dest.type) {
                            case IR_TY_I8:  x64_mov_mem8_load_s_disp(code, X64_RAX, X64_RAX, disp); break;
                            case IR_TY_U8:
                            case IR_TY_BOOL: x64_mov_mem8_load_z_disp(code, X64_RAX, X64_RAX, disp); break;
                            case IR_TY_I16: x64_mov_mem16_load_s(code, X64_RAX, X64_RAX, disp); break;
                            case IR_TY_U16: x64_mov_mem16_load_z(code, X64_RAX, X64_RAX, disp); break;
                            case IR_TY_I32: x64_mov_mem32_load_s(code, X64_RAX, X64_RAX, disp); break;
                            case IR_TY_U32:
                            case IR_TY_F32: x64_mov_mem32_load_z(code, X64_RAX, X64_RAX, disp); break;
                            default:        x64_mov_mem_load(code, X64_RAX, X64_RAX, disp); break;
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_STORE: {
                        emit_load(code, fn, &ins->dest, str_ro_offs, X64_RDX);
                        int32_t disp = 0;
                        if (ins->src1.kind == OP_IMM_I64 &&
                            ins->src1.as.imm_i64 >= INT32_MIN && ins->src1.as.imm_i64 <= INT32_MAX) {
                            disp = (int32_t)ins->src1.as.imm_i64;
                        } else if (ins->src1.kind != OP_NONE) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RCX);
                            x64_add_rr(code, X64_RDX, X64_RCX);
                        }
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RAX);
                        switch (ins->src2.type) {
                            case IR_TY_I8:
                            case IR_TY_U8:
                            case IR_TY_BOOL: x64_mov_mem8_store_disp(code, X64_RDX, disp, X64_RAX); break;
                            case IR_TY_I16:
                            case IR_TY_U16:  x64_mov_mem16_store(code, X64_RDX, disp, X64_RAX); break;
                            case IR_TY_I32:
                            case IR_TY_U32:
                            case IR_TY_F32:  x64_mov_mem32_store(code, X64_RDX, disp, X64_RAX); break;
                            default:         x64_mov_mem_store(code, X64_RDX, disp, X64_RAX); break;
                        }
                        break;
                    }

                    case IR_STACK_ALLOC:
                        x64_lea_rbp(code, X64_RAX, sa_rbp_offs[inst_seq]);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_GLOBAL_ADDR: {
                        size_t gid = (size_t)ins->src1.as.imm_i64;
                        if (gid < mod->global_count && mod->globals[gid].is_static_data &&
                            mod->globals[gid].asm_name) {
                            x64_lea_ext_pc32(code, X64_RAX, mod->globals[gid].asm_name);
                        } else {
                            uint32_t bss_off = (inline_rt ? (uint32_t)inline_rt->bss_size : 0u) +
                                               (uint32_t)gid * 8u;
                            x64_lea_data(code, X64_RAX, bss_off);
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_GLOBAL_GET: {
                        size_t gid = (size_t)ins->src1.as.imm_i64;
                        if (gid < mod->global_count && mod->globals[gid].is_static_data &&
                            mod->globals[gid].asm_name) {
                            IRType lty = ins->dest.type != IR_TY_VOID ? ins->dest.type : mod->globals[gid].type;
                            x64_lea_ext_pc32(code, X64_RCX, mod->globals[gid].asm_name);
                            emit_width_load(code, X64_RCX, 0, lty);
                        } else {
                            uint32_t bss_off = (inline_rt ? (uint32_t)inline_rt->bss_size : 0u) +
                                               (uint32_t)gid * 8u;
                            x64_lea_data(code, X64_RCX, bss_off);
                            x64_mov_mem_load(code, X64_RAX, X64_RCX, 0);
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_GLOBAL_SET: {
                        size_t gid = (size_t)ins->src1.as.imm_i64;
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RAX);
                        if (gid < mod->global_count && mod->globals[gid].is_static_data &&
                            mod->globals[gid].asm_name) {
                            IRType sty = mod->globals[gid].type != IR_TY_VOID ? mod->globals[gid].type : ins->src2.type;
                            x64_lea_ext_pc32(code, X64_RCX, mod->globals[gid].asm_name);
                            emit_width_store(code, X64_RCX, 0, X64_RAX, sty);
                        } else {
                            uint32_t bss_off = (inline_rt ? (uint32_t)inline_rt->bss_size : 0u) +
                                               (uint32_t)gid * 8u;
                            x64_lea_data(code, X64_RCX, bss_off);
                            x64_mov_mem_store(code, X64_RCX, 0, X64_RAX);
                        }
                        break;
                    }

                    case IR_VLOAD: {
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        int32_t disp = 0;
                        if (ins->src2.kind == OP_IMM_I64 &&
                            ins->src2.as.imm_i64 >= INT32_MIN && ins->src2.as.imm_i64 <= INT32_MAX) {
                            disp = (int32_t)ins->src2.as.imm_i64;
                        } else if (ins->src2.kind != OP_NONE) {
                            emit_load(code, fn, &ins->src2, str_ro_offs, X64_RCX);
                            x64_add_rr(code, X64_RAX, X64_RCX);
                        }
                        emit_width_load(code, X64_RAX, disp, ins->dest.type);
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_VSTORE: {
                        emit_load(code, fn, &ins->dest, str_ro_offs, X64_RDX);
                        int32_t disp = 0;
                        if (ins->src1.kind == OP_IMM_I64 &&
                            ins->src1.as.imm_i64 >= INT32_MIN && ins->src1.as.imm_i64 <= INT32_MAX) {
                            disp = (int32_t)ins->src1.as.imm_i64;
                        } else if (ins->src1.kind != OP_NONE) {
                            emit_load(code, fn, &ins->src1, str_ro_offs, X64_RCX);
                            x64_add_rr(code, X64_RDX, X64_RCX);
                        }
                        emit_load(code, fn, &ins->src2, str_ro_offs, X64_RAX);
                        emit_width_store(code, X64_RDX, disp, X64_RAX, ins->src2.type);
                        break;
                    }

                    case IR_HW_OP: {
                        int use_argc = ins->call_argc < pending_count ? ins->call_argc : pending_count;
                        int start = pending_count - use_argc;
                        const IROperand *hw_args = use_argc > 0 ? &pending_args[start] : NULL;
                        const char *op = ins->call_target ? ins->call_target : "";
                        if (strcmp(op, "cli") == 0) { x64_cli(code); }
                        else if (strcmp(op, "sti") == 0) { x64_sti(code); }
                        else if (strcmp(op, "hlt") == 0) { x64_hlt(code); }
                        else if (strcmp(op, "pause") == 0) { x64_pause(code); }
                        else if (strcmp(op, "nop") == 0) { x64_nop(code); }
                        else if (strcmp(op, "mfence") == 0) { x64_mfence(code); }
                        else if (strcmp(op, "lfence") == 0) { x64_lfence(code); }
                        else if (strcmp(op, "sfence") == 0) { x64_sfence(code); }
                        else if (strcmp(op, "wbinvd") == 0) { x64_wbinvd(code); }
                        else if (strcmp(op, "swapgs") == 0) { x64_swapgs(code); }
                        else if (strcmp(op, "int3") == 0) { x64_int3(code); }
                        else if (strcmp(op, "ud2") == 0) { x64_ud2(code); }
                        else if (strcmp(op, "iretq") == 0) { x64_iretq(code); }
                        else if (strcmp(op, "ret") == 0) { x64_ret(code); }
                        else if (strcmp(op, "int") == 0) {
                            if (use_argc >= 1 && hw_args[0].kind == OP_IMM_I64) {
                                x64_int_imm8(code, (uint8_t)(hw_args[0].as.imm_i64 & 0xFF));
                            } else {
                                x64_int3(code);
                            }
                        } else if (strcmp(op, "inb") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            x64_xor_rr32(code, X64_RAX, X64_RAX);
                            x64_in_al_dx(code);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "inw") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            x64_xor_rr32(code, X64_RAX, X64_RAX);
                            x64_in_ax_dx(code);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "inl") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            x64_xor_rr32(code, X64_RAX, X64_RAX);
                            x64_in_eax_dx(code);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "outb") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_out_dx_al(code);
                        } else if (strcmp(op, "outw") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_out_dx_ax(code);
                        } else if (strcmp(op, "outl") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_out_dx_eax(code);
                        } else if (strcmp(op, "rdmsr") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RCX);
                            x64_rdmsr(code);
                            x64_mov_imm32(code, X64_RCX, 32);
                            x64_shl_cl(code, X64_RDX);
                            x64_mov_rr32(code, X64_RAX, X64_RAX);
                            x64_or_rr(code, X64_RAX, X64_RDX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "wrmsr") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RCX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_mov_rr(code, X64_RDX, X64_RAX);
                            x64_mov_rr(code, X64_R8, X64_RCX);
                            x64_mov_imm32(code, X64_RCX, 32);
                            x64_shr_cl(code, X64_RDX);
                            x64_mov_rr(code, X64_RCX, X64_R8);
                            x64_wrmsr(code);
                        } else if (strcmp(op, "read_cr0") == 0) {
                            x64_mov_r_cr(code, X64_RAX, 0); emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "read_cr2") == 0) {
                            x64_mov_r_cr(code, X64_RAX, 2); emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "read_cr3") == 0) {
                            x64_mov_r_cr(code, X64_RAX, 3); emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "read_cr4") == 0) {
                            x64_mov_r_cr(code, X64_RAX, 4); emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "write_cr0") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_mov_cr_r(code, 0, X64_RAX);
                        } else if (strcmp(op, "write_cr3") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_mov_cr_r(code, 3, X64_RAX);
                        } else if (strcmp(op, "write_cr4") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_mov_cr_r(code, 4, X64_RAX);
                        } else if (strcmp(op, "invlpg") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_invlpg_r(code, X64_RAX);
                        } else if (strcmp(op, "lgdt") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_lgdt_r(code, X64_RAX);
                        } else if (strcmp(op, "lidt") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_lidt_r(code, X64_RAX);
                        } else if (strcmp(op, "sgdt") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_sgdt_r(code, X64_RAX);
                        } else if (strcmp(op, "sidt") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_sidt_r(code, X64_RAX);
                        } else if (strcmp(op, "ltr") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX); x64_ltr_r(code, X64_RAX);
                        } else if (strncmp(op, "cpuid_", 6) == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RAX);
                            if (use_argc >= 2) emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RCX);
                            else x64_xor_rr32(code, X64_RCX, X64_RCX);
                            x64_push(code, X64_RBX);
                            x64_cpuid(code);
                            if (strcmp(op, "cpuid_ebx") == 0) x64_mov_rr32(code, X64_RAX, X64_RBX);
                            else if (strcmp(op, "cpuid_ecx") == 0) x64_mov_rr32(code, X64_RAX, X64_RCX);
                            else if (strcmp(op, "cpuid_edx") == 0) x64_mov_rr32(code, X64_RAX, X64_RDX);
                            else x64_mov_rr32(code, X64_RAX, X64_RAX);
                            x64_pop(code, X64_RBX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "rdtsc") == 0) {
                            x64_rdtsc(code);
                            x64_mov_imm32(code, X64_RCX, 32);
                            x64_shl_cl(code, X64_RDX);
                            x64_mov_rr32(code, X64_RAX, X64_RAX);
                            x64_or_rr(code, X64_RAX, X64_RDX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "rflags_read") == 0) {
                            x64_pushfq(code);
                            x64_pop(code, X64_RAX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "atomic_load64") == 0 && use_argc >= 1) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RCX);
                            x64_mov_mem_load(code, X64_RAX, X64_RCX, 0);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "atomic_store64") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RCX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_lock_xchg(code, X64_RCX, X64_RAX);
                        } else if (strcmp(op, "atomic_add64") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RCX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_lock_xadd(code, X64_RCX, X64_RAX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "atomic_xchg64") == 0 && use_argc >= 2) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RCX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            x64_lock_xchg(code, X64_RCX, X64_RAX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        } else if (strcmp(op, "atomic_cas64") == 0 && use_argc >= 3) {
                            emit_load(code, fn, &hw_args[0], str_ro_offs, X64_RDX);
                            emit_load(code, fn, &hw_args[1], str_ro_offs, X64_RAX);
                            emit_load(code, fn, &hw_args[2], str_ro_offs, X64_RCX);
                            x64_lock_cmpxchg(code, X64_RDX, X64_RCX);
                            emit_store(code, fn, &ins->dest, X64_RAX);
                        }
                        pending_count = start;
                        break;
                    }

                    case IR_ARG:
                        if (pending_count == pending_cap) {
                            pending_cap = pending_cap == 0 ? 8 : pending_cap * 2;
                            pending_args = (IROperand *)ak_realloc(pending_args, (size_t)pending_cap * sizeof(IROperand));
                        }
                        pending_args[pending_count++] = ins->src1;
                        break;

                    case IR_CALL: {
                        if (ins->is_c_abi) {
                            emit_c_abi_call(code, mod, fn, active_plan, ins, pending_args, pending_count, str_ro_offs);
                            pending_count = 0;
                            break;
                        }

                        uint32_t target_lbl = inline_rt ? rt_x86_64_lookup(inline_rt, ins->call_target) : UINT32_MAX;
                        const char *ext_sym = ins->call_target;
                        if (target_lbl == UINT32_MAX && freestanding &&
                            local_syscall6_lbl != UINT32_MAX &&
                            strcmp(ins->call_target, "aksum_rt_syscall6") == 0) {
                            if (cur_sec == 0) target_lbl = local_syscall6_lbl;
                            else ext_sym = "__ak_local_syscall6";
                        }
                        if (target_lbl == UINT32_MAX) {
                            int cfi = find_fn_idx(mod, ins->call_target);
                            if (cfi >= 0) {
                                size_t csec = fn_sec_idx ? fn_sec_idx[cfi] : 0;
                                if (csec == cur_sec) target_lbl = fn_labels[cfi];
                                else ext_sym = mod->functions[cfi].asm_name;
                            } else if (inline_rt) {
                                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                         "Undefined symbol '%s' during ELF64 codegen", ins->call_target);
                                free(sa_rbp_offs);
                                free(plan.vreg_reg);
                                free(pending_args); free(bb_labels);
                                free(raw_lines); free(dbg_vars);
                                return false;
                            }
                        }

                        int stack_args = pending_count > 6 ? pending_count - 6 : 0;
                        int stack_pad = (stack_args & 1) ? 8 : 0;
                        if (stack_pad > 0) x64_sub_ri32(code, X64_RSP, stack_pad);
                        for (int i = pending_count - 1; i >= 6; i--) {
                            emit_load(code, fn, &pending_args[i], str_ro_offs, X64_RAX);
                            x64_push(code, X64_RAX);
                        }
                        int reg_args = pending_count < 6 ? pending_count : 6;
                        for (int i = 0; i < reg_args; i++) {
                            emit_load(code, fn, &pending_args[i], str_ro_offs, arg_regs[i]);
                        }
                        if (target_lbl != UINT32_MAX) {
                            x64_call_lbl(code, target_lbl);
                        } else {
                            x64_call_ext(code, ext_sym);
                        }
                        if (stack_args > 0 || stack_pad > 0) {
                            x64_add_ri32(code, X64_RSP, stack_args * 8 + stack_pad);
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        pending_count = 0;
                        break;
                    }

                    case IR_CALL_INDIRECT: {
                        int stack_args = pending_count > 6 ? pending_count - 6 : 0;
                        int stack_pad = (stack_args & 1) ? 8 : 0;
                        if (stack_pad > 0) x64_sub_ri32(code, X64_RSP, stack_pad);
                        for (int i = pending_count - 1; i >= 6; i--) {
                            emit_load(code, fn, &pending_args[i], str_ro_offs, X64_RAX);
                            x64_push(code, X64_RAX);
                        }
                        int reg_args = pending_count < 6 ? pending_count : 6;
                        for (int i = 0; i < reg_args; i++) {
                            emit_load(code, fn, &pending_args[i], str_ro_offs, arg_regs[i]);
                        }
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_R11);
                        x64_call_reg(code, X64_R11);
                        if (stack_args > 0 || stack_pad > 0) {
                            x64_add_ri32(code, X64_RSP, stack_args * 8 + stack_pad);
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        pending_count = 0;
                        break;
                    }

                    case IR_FN_ADDR: {
                        int cfi = find_fn_idx(mod, ins->call_target);
                        if (cfi >= 0) {
                            size_t csec = fn_sec_idx ? fn_sec_idx[cfi] : 0;
                            if (csec == cur_sec) {
                                x64_lea_lbl(code, X64_RAX, fn_labels[cfi]);
                            } else {
                                x64_lea_ext_pc32(code, X64_RAX, mod->functions[cfi].asm_name);
                            }
                        } else {
                            uint32_t target_lbl = inline_rt ? rt_x86_64_lookup(inline_rt, ins->call_target) : UINT32_MAX;
                            if (target_lbl != UINT32_MAX && cur_sec == 0) {
                                x64_lea_lbl(code, X64_RAX, target_lbl);
                            } else if (!inline_rt) {
                                if (bare_metal || freestanding) {
                                    x64_lea_ext_pc32(code, X64_RAX, ins->call_target);
                                } else {
                                    x64_mov_ext_got(code, X64_RAX, ins->call_target);
                                }
                            } else {
                                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                         "Undefined function '%s' in address-of expression", ins->call_target);
                                free(sa_rbp_offs);
                                free(plan.vreg_reg);
                                free(pending_args); free(bb_labels);
                                free(raw_lines); free(dbg_vars);
                                return false;
                            }
                        }
                        emit_store(code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_PRINT_VAL:
                        switch (ins->src1.type) {
                            case IR_TY_F32:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                                x64_movd_xmm_r(code, X64_XMM0, X64_RAX);
                                x64_cvtss2sd(code, X64_XMM0, X64_XMM0);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_f64 : 0, "aksum_rt_print_f64");
                                break;
                            case IR_TY_F64:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                                x64_movq_xmm_r(code, X64_XMM0, X64_RAX);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_f64 : 0, "aksum_rt_print_f64");
                                break;
                            case IR_TY_U64:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_u64 : 0, "aksum_rt_print_u64");
                                break;
                            case IR_TY_BOOL:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_bool : 0, "aksum_rt_print_bool");
                                break;
                            case IR_TY_STR:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_str : 0, "aksum_rt_print_str");
                                break;
                            case IR_TY_CHAR:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_char : 0, "aksum_rt_print_char");
                                break;
                            case IR_TY_ARRAY:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_array : 0, "aksum_rt_print_array");
                                break;
                            default:
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_i64 : 0, "aksum_rt_print_i64");
                                break;
                        }
                        break;

                    case IR_PRINT_SPACE:
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_space : 0, "aksum_rt_print_space");
                        break;

                    case IR_PRINT_NL:
                        emit_rt_call(code, inline_rt, inline_rt ? inline_rt->lbl_print_nl : 0, "aksum_rt_print_nl");
                        break;

                    case IR_JMP:
                        x64_jmp_lbl(code, bb_labels[ins->target_bb]);
                        break;

                    case IR_BR:
                        emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_cmp_ri32(code, X64_RAX, 0);
                        x64_jcc_lbl(code, X64_CC_NE, bb_labels[ins->target_bb]);
                        x64_jmp_lbl(code, bb_labels[ins->false_bb]);
                        break;

                    case IR_RET:
                        if (!fn->is_naked) {
                            if (ins->src1.kind != OP_NONE) {
                                emit_load(code, fn, &ins->src1, str_ro_offs, X64_RAX);
                            } else {
                                x64_xor_rr32(code, X64_RAX, X64_RAX);
                            }
                            x64_jmp_lbl(code, lbl_ret);
                        }
                        break;

                    case IR_PHI:
                        break;
                }
            }
        }

        free(sa_rbp_offs);
        free(pending_args);
        free(bb_labels);

        x64_bind_label(code, lbl_ret);
        if (!fn->is_naked) {
            for (int c = 4; c >= 0; c--) {
                if (plan.used_callee[c]) {
                    x64_mov_rbp_load(code, callee_regs[c], plan.callee_save_off[c]);
                }
            }
            x64_leave(code);
            x64_ret(code);
        }
        free(plan.vreg_reg);
        fn_end_offs[f] = code->len;

        if (export_start_offs && export_end_offs && fn->export_name && fn->export_name[0]) {
            export_start_offs[f] = code->len;
            emit_export_c_wrapper(code, fn, fn_labels[f]);
            export_end_offs[f] = code->len;
        }
    }

    if (out_raw_lines) *out_raw_lines = raw_lines;
    else free(raw_lines);
    if (out_raw_line_count) *out_raw_line_count = raw_line_count;
    if (out_dbg_vars) *out_dbg_vars = dbg_vars;
    else free(dbg_vars);
    if (out_dbg_var_count) *out_dbg_var_count = dbg_var_count;
    return true;
}

static uint32_t obj_get_or_add_undef_sym(ElfObj *obj, const char *name, uint8_t type) {
    int idx = elf_obj_find_sym(obj, name);
    if (idx >= 0) return (uint32_t)idx;
    return elf_obj_add_sym(obj, name, AK_STB_GLOBAL, type, AK_SHN_UNDEF, 0, 0);
}

static uint32_t obj_define_sym(ElfObj *obj, const char *name, uint8_t bind, uint8_t type,
                               uint16_t sec_index, uint64_t value, uint64_t size) {
    int idx = elf_obj_find_sym(obj, name);
    if (idx > 0 && obj->syms[idx].sec_index == AK_SHN_UNDEF) {
        obj->syms[idx].bind = bind;
        obj->syms[idx].type = type;
        obj->syms[idx].sec_index = sec_index;
        obj->syms[idx].value = value;
        obj->syms[idx].size = size;
        return (uint32_t)idx;
    }
    return elf_obj_add_sym(obj, name, bind, type, sec_index, value, size);
}

static bool emit_x64_fixups_for_sec(ElfObj *obj, uint16_t sec_idx, X64Buf *code,
                                    uint32_t sym_ro, uint32_t sym_bss, DiagList *diags) {
    for (size_t i = 0; i < code->fixup_count; i++) {
        const X64Fixup *fx = &code->fixups[i];
        switch (fx->kind) {
            case X64_FIXUP_LABEL_REL32:
                break;
            case X64_FIXUP_RODATA_REL32:
                if (sym_ro == 0) {
                    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Internal error: missing .rodata section");
                    return false;
                }
                elf_obj_add_rela(obj, sec_idx, fx->patch_offset, sym_ro,
                                 AK_R_X86_64_PC32, (int64_t)fx->target - 4);
                break;
            case X64_FIXUP_DATA_REL32:
                if (sym_bss == 0) {
                    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Internal error: missing .bss section");
                    return false;
                }
                elf_obj_add_rela(obj, sec_idx, fx->patch_offset, sym_bss,
                                 AK_R_X86_64_PC32, (int64_t)fx->target - 4);
                break;
            case X64_FIXUP_EXT_PLT32: {
                uint32_t s = obj_get_or_add_undef_sym(obj, fx->sym_name, AK_STT_FUNC);
                elf_obj_add_rela(obj, sec_idx, fx->patch_offset, s, AK_R_X86_64_PLT32, -4);
                break;
            }
            case X64_FIXUP_EXT_PC32: {
                uint32_t s = obj_get_or_add_undef_sym(obj, fx->sym_name, AK_STT_NOTYPE);
                elf_obj_add_rela(obj, sec_idx, fx->patch_offset, s, AK_R_X86_64_PC32, -4);
                break;
            }
            case X64_FIXUP_EXT_GOTPCREL: {
                uint32_t s = obj_get_or_add_undef_sym(obj, fx->sym_name, AK_STT_FUNC);
                elf_obj_add_rela(obj, sec_idx, fx->patch_offset, s, AK_R_X86_64_GOTPCREL, -4);
                break;
            }
        }
    }
    return true;
}

static bool finalize_x64buf_to_elfobj(ElfObj *obj, X64Buf *code, const RodataBuf *ro,
                                      size_t bss_size, uint16_t *out_sec_text,
                                      DiagList *diags) {
    if (!x64_patch_local_labels(code)) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed to resolve local x86-64 branch labels");
        return false;
    }

    uint16_t sec_text = elf_obj_add_section(obj, ".text", AK_SHT_PROGBITS,
                                            AK_SHF_ALLOC | AK_SHF_EXECINSTR, 16,
                                            code->code, code->len);
    uint16_t sec_ro = 0;
    uint32_t sym_ro = 0;
    if (ro && ro->len > 0) {
        sec_ro = elf_obj_add_section(obj, ".rodata", AK_SHT_PROGBITS,
                                     AK_SHF_ALLOC, 16, ro->buf, ro->len);
        sym_ro = elf_obj_add_sym(obj, ".rodata", AK_STB_LOCAL, AK_STT_SECTION, sec_ro, 0, 0);
    }

    uint16_t sec_bss = 0;
    uint32_t sym_bss = 0;
    if (bss_size > 0) {
        sec_bss = elf_obj_add_section(obj, ".bss", AK_SHT_NOBITS,
                                      AK_SHF_ALLOC | AK_SHF_WRITE, 16, NULL, bss_size);
        sym_bss = elf_obj_add_sym(obj, ".bss", AK_STB_LOCAL, AK_STT_SECTION, sec_bss, 0, 0);
    }

    if (!emit_x64_fixups_for_sec(obj, sec_text, code, sym_ro, sym_bss, diags)) return false;
    if (out_sec_text) *out_sec_text = sec_text;
    return true;
}

static size_t find_or_add_code_sec(CodeSecBuf **secs, size_t *cnt, size_t *cap, const char *name) {
    const char *eff = (name && name[0]) ? name : ".text";
    for (size_t i = 0; i < *cnt; i++) {
        if (strcmp((*secs)[i].name, eff) == 0) return i;
    }
    if (*cnt == *cap) {
        *cap = (*cap == 0) ? 4 : (*cap * 2);
        *secs = (CodeSecBuf *)ak_realloc(*secs, *cap * sizeof(CodeSecBuf));
    }
    size_t idx = (*cnt)++;
    (*secs)[idx].name = ak_strdup(eff);
    x64_buf_init(&(*secs)[idx].buf);
    (*secs)[idx].max_align = 16;
    (*secs)[idx].elf_sec_idx = 0;
    return idx;
}

typedef struct {
    char *name;
    uint8_t *buf;
    size_t len;
    size_t cap;
    uint64_t max_align;
    bool all_nobits;
    bool is_ro;
    uint16_t elf_sec_idx;
} DataSecBuf;

static size_t find_or_add_data_sec(DataSecBuf **secs, size_t *cnt, size_t *cap, const char *name) {
    for (size_t i = 0; i < *cnt; i++) {
        if (strcmp((*secs)[i].name, name) == 0) return i;
    }
    if (*cnt == *cap) {
        *cap = (*cap == 0) ? 4 : (*cap * 2);
        *secs = (DataSecBuf *)ak_realloc(*secs, *cap * sizeof(DataSecBuf));
    }
    size_t idx = (*cnt)++;
    memset(&(*secs)[idx], 0, sizeof(DataSecBuf));
    (*secs)[idx].name = ak_strdup(name);
    (*secs)[idx].max_align = 8;
    (*secs)[idx].all_nobits = (strcmp(name, ".bss") == 0 || strncmp(name, ".bss.", 5) == 0);
    (*secs)[idx].is_ro = (strncmp(name, ".rodata", 7) == 0);
    return idx;
}

static size_t data_sec_append(DataSecBuf *ds, const uint8_t *bytes, size_t sz, uint64_t align) {
    if (align < 1) align = 1;
    if (align > ds->max_align) ds->max_align = align;
    size_t rem = ds->len % align;
    size_t off = rem == 0 ? ds->len : ds->len + (align - rem);
    size_t need = off + (sz > 0 ? sz : 1);
    if (!ds->all_nobits) {
        if (need > ds->cap) {
            size_t nc = ds->cap == 0 ? 64 : ds->cap * 2;
            while (nc < need) nc *= 2;
            ds->buf = (uint8_t *)ak_realloc(ds->buf, nc);
            ds->cap = nc;
        }
        if (off > ds->len) memset(ds->buf + ds->len, 0, off - ds->len);
        if (bytes && sz > 0) memcpy(ds->buf + off, bytes, sz);
        else if (sz > 0) memset(ds->buf + off, 0, sz);
        if (sz == 0) memset(ds->buf + off, 0, 1);
    }
    ds->len = off + sz;
    return off;
}

static uint32_t rodata_add_aligned(RodataBuf *ro, const uint8_t *bytes, size_t sz, uint64_t align) {
    if (align < 1) align = 1;
    size_t rem = ro->len % align;
    size_t off = rem == 0 ? ro->len : ro->len + (align - rem);
    size_t need = off + (sz > 0 ? sz : 1);
    if (need > ro->cap) {
        size_t nc = ro->cap == 0 ? 256 : ro->cap * 2;
        while (nc < need) nc *= 2;
        ro->buf = (uint8_t *)ak_realloc(ro->buf, nc);
        ro->cap = nc;
    }
    if (off > ro->len) memset(ro->buf + ro->len, 0, off - ro->len);
    if (bytes && sz > 0) memcpy(ro->buf + off, bytes, sz);
    else if (sz > 0) memset(ro->buf + off, 0, sz);
    ro->len = off + sz;
    return (uint32_t)off;
}

static bool codegen_elf64_build_module_obj_ex(const IRModule *mod, ElfObj *out_obj,
                                              bool freestanding, bool bare_metal,
                                              RawDbgLine **out_raw_lines, size_t *out_raw_line_count,
                                              Elf64DbgVar **out_dbg_vars, size_t *out_dbg_var_count,
                                              DiagList *diags) {
    if (!mod || !out_obj) return false;
    elf_obj_init(out_obj, "aksum_module");

    CodeSecBuf *code_secs = NULL;
    size_t code_sec_count = 0, code_sec_cap = 0;
    find_or_add_code_sec(&code_secs, &code_sec_count, &code_sec_cap, ".text");

    RodataBuf ro = {0};

    uint32_t *str_ro_offs = mod->string_count > 0
                                ? (uint32_t *)ak_malloc(mod->string_count * sizeof(uint32_t))
                                : NULL;
    for (size_t i = 0; i < mod->string_count; i++) {
        str_ro_offs[i] = rodata_add_cstr(&ro, mod->strings[i]);
    }

    size_t *fn_sec_idx = mod->function_count > 0
                             ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t))
                             : NULL;
    uint32_t *fn_labels = mod->function_count > 0
                              ? (uint32_t *)ak_malloc(mod->function_count * sizeof(uint32_t))
                              : NULL;
    uint32_t entry_fn_lbl = UINT32_MAX;
    size_t entry_fn_sec = 0;
    bool has_user_start = false;
    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        size_t sidx = find_or_add_code_sec(&code_secs, &code_sec_count, &code_sec_cap, fn->section_name);
        fn_sec_idx[f] = sidx;
        fn_labels[f] = x64_new_label(&code_secs[sidx].buf);
        if (strcmp(fn->asm_name, "aksum_entry") == 0) {
            entry_fn_lbl = fn_labels[f];
            entry_fn_sec = sidx;
        }
        if (strcmp(fn->name, "_start") == 0 || strcmp(fn->asm_name, "_start") == 0) {
            has_user_start = true;
        }
    }

    uint32_t local_syscall6_lbl = UINT32_MAX;
    size_t local_syscall6_off = 0, local_syscall6_end = 0;
    if (freestanding && !bare_metal) {
        X64Buf *tbuf = &code_secs[0].buf;
        local_syscall6_lbl = x64_new_label(tbuf);
        local_syscall6_off = tbuf->len;
        x64_bind_label(tbuf, local_syscall6_lbl);
        x64_mov_rr(tbuf, X64_RAX, X64_RDI);
        x64_mov_rr(tbuf, X64_RDI, X64_RSI);
        x64_mov_rr(tbuf, X64_RSI, X64_RDX);
        x64_mov_rr(tbuf, X64_RDX, X64_RCX);
        x64_mov_rr(tbuf, X64_R10, X64_R8);
        x64_mov_rr(tbuf, X64_R8, X64_R9);
        x64_mov_mem_load(tbuf, X64_R9, X64_RSP, 8);
        x64_syscall(tbuf);
        x64_ret(tbuf);
        local_syscall6_end = tbuf->len;
    }

    size_t fs_start_off = 0, fs_start_end = 0;
    bool emit_fs_start = (freestanding && !bare_metal && !has_user_start &&
                          entry_fn_lbl != UINT32_MAX && entry_fn_sec == 0);
    if (emit_fs_start) {
        X64Buf *tbuf = &code_secs[0].buf;
        fs_start_off = tbuf->len;
        x64_xor_rr32(tbuf, X64_RBP, X64_RBP);
        x64_and_ri32(tbuf, X64_RSP, -16);
        x64_call_lbl(tbuf, entry_fn_lbl);
        x64_mov_rr(tbuf, X64_RDI, X64_RAX);
        x64_mov_imm32(tbuf, X64_RAX, 231); /* sys_exit_group */
        x64_syscall(tbuf);
        fs_start_end = tbuf->len;
    }

    size_t *fn_start_offs = mod->function_count > 0 ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t)) : NULL;
    size_t *fn_end_offs = mod->function_count > 0 ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t)) : NULL;
    size_t *exp_start_offs = mod->function_count > 0 ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t)) : NULL;
    size_t *exp_end_offs = mod->function_count > 0 ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t)) : NULL;

    bool ok = emit_ir_module_code(mod, code_secs, fn_sec_idx, str_ro_offs, NULL, freestanding, bare_metal,
                                  local_syscall6_lbl, fn_labels, fn_start_offs, fn_end_offs,
                                  exp_start_offs, exp_end_offs, out_raw_lines, out_raw_line_count,
                                  out_dbg_vars, out_dbg_var_count, diags);

    DataSecBuf *data_secs = NULL;
    size_t data_sec_count = 0, data_sec_cap = 0;
    typedef struct {
        bool in_ro;
        bool in_bss;
        size_t dsec_idx;
        size_t offset;
        uint16_t elf_sec;
    } GlobalPlace;
    GlobalPlace *gplace = mod->global_count > 0
                              ? (GlobalPlace *)ak_calloc(mod->global_count, sizeof(GlobalPlace))
                              : NULL;

    size_t legacy_bss_count = 0;
    for (size_t g = 0; g < mod->global_count; g++) {
        if (!mod->globals[g].is_static_data) legacy_bss_count = g + 1;
    }
    size_t bss_size = legacy_bss_count * 8u;

    for (size_t g = 0; g < mod->global_count; g++) {
        const IRGlobal *gv = &mod->globals[g];
        if (!gv->is_static_data) continue;
        size_t sz = gv->byte_size > 0 ? gv->byte_size : 8u;
        size_t copy_sz = gv->byte_size;
        uint64_t al = gv->align_bytes > 0 ? gv->align_bytes : 8ULL;
        const char *sname = gv->section_name;
        if (!sname || !sname[0]) {
            if (gv->init_bytes) sname = gv->is_const ? ".rodata" : ".data";
            else sname = ".bss";
        }
        if (strcmp(sname, ".rodata") == 0) {
            gplace[g].in_ro = true;
            gplace[g].offset = rodata_add_aligned(&ro, gv->init_bytes, gv->init_bytes ? copy_sz : sz, al);
        } else if (strcmp(sname, ".bss") == 0 && !gv->init_bytes) {
            gplace[g].in_bss = true;
            size_t rem = bss_size % al;
            if (rem != 0) bss_size += (al - rem);
            gplace[g].offset = bss_size;
            bss_size += sz;
        } else {
            size_t di = find_or_add_data_sec(&data_secs, &data_sec_count, &data_sec_cap, sname);
            if (gv->init_bytes) data_secs[di].all_nobits = false;
            gplace[g].dsec_idx = di;
            gplace[g].offset = data_sec_append(&data_secs[di], gv->init_bytes, gv->init_bytes ? copy_sz : sz, al);
        }
    }

    if (ok) {
        for (size_t c = 0; c < code_sec_count; c++) {
            if (!x64_patch_local_labels(&code_secs[c].buf)) {
                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                         "Failed to resolve local x86-64 branch labels in '%s'", code_secs[c].name);
                ok = false;
                break;
            }
            code_secs[c].elf_sec_idx = elf_obj_add_section(out_obj, code_secs[c].name, AK_SHT_PROGBITS,
                                                           AK_SHF_ALLOC | AK_SHF_EXECINSTR,
                                                           code_secs[c].max_align,
                                                           code_secs[c].buf.code, code_secs[c].buf.len);
        }
    }

    uint16_t sec_ro = 0;
    uint32_t sym_ro = 0;
    if (ok && ro.len > 0) {
        sec_ro = elf_obj_add_section(out_obj, ".rodata", AK_SHT_PROGBITS,
                                     AK_SHF_ALLOC, 16, ro.buf, ro.len);
        sym_ro = elf_obj_add_sym(out_obj, ".rodata", AK_STB_LOCAL, AK_STT_SECTION, sec_ro, 0, 0);
    }

    uint16_t sec_bss = 0;
    uint32_t sym_bss = 0;
    if (ok && bss_size > 0) {
        sec_bss = elf_obj_add_section(out_obj, ".bss", AK_SHT_NOBITS,
                                      AK_SHF_ALLOC | AK_SHF_WRITE, 16, NULL, bss_size);
        sym_bss = elf_obj_add_sym(out_obj, ".bss", AK_STB_LOCAL, AK_STT_SECTION, sec_bss, 0, 0);
    }

    if (ok) {
        for (size_t di = 0; di < data_sec_count; di++) {
            DataSecBuf *ds = &data_secs[di];
            uint32_t stype = ds->all_nobits ? AK_SHT_NOBITS : AK_SHT_PROGBITS;
            uint64_t sflags = ds->is_ro ? AK_SHF_ALLOC : (AK_SHF_ALLOC | AK_SHF_WRITE);
            ds->elf_sec_idx = elf_obj_add_section(out_obj, ds->name, stype, sflags, ds->max_align,
                                                  ds->all_nobits ? NULL : ds->buf, ds->len);
        }

        if (emit_fs_start) {
            obj_define_sym(out_obj, "_start", AK_STB_GLOBAL, AK_STT_FUNC,
                           code_secs[0].elf_sec_idx, fs_start_off, fs_start_end - fs_start_off);
        }
        if (local_syscall6_lbl != UINT32_MAX && local_syscall6_end > local_syscall6_off) {
            obj_define_sym(out_obj, "__ak_local_syscall6", AK_STB_LOCAL, AK_STT_FUNC,
                           code_secs[0].elf_sec_idx, local_syscall6_off,
                           local_syscall6_end - local_syscall6_off);
        }
        for (size_t f = 0; f < mod->function_count; f++) {
            const IRFunction *fn = &mod->functions[f];
            uint16_t fsec = code_secs[fn_sec_idx[f]].elf_sec_idx;
            obj_define_sym(out_obj, fn->asm_name, AK_STB_GLOBAL, AK_STT_FUNC,
                           fsec, fn_start_offs[f], fn_end_offs[f] - fn_start_offs[f]);
            if (strcmp(fn->name, "_start") == 0 && strcmp(fn->asm_name, "_start") != 0) {
                obj_define_sym(out_obj, "_start", AK_STB_GLOBAL, AK_STT_FUNC,
                               fsec, fn_start_offs[f], fn_end_offs[f] - fn_start_offs[f]);
            }
            if (fn->export_name && fn->export_name[0] &&
                strcmp(fn->export_name, fn->asm_name) != 0) {
                obj_define_sym(out_obj, fn->export_name, AK_STB_GLOBAL, AK_STT_FUNC,
                               fsec, exp_start_offs[f], exp_end_offs[f] - exp_start_offs[f]);
            }
        }
        for (size_t g = 0; g < mod->global_count; g++) {
            const IRGlobal *gv = &mod->globals[g];
            if (!gv->is_static_data || !gv->asm_name) continue;
            uint16_t gsec = gplace[g].in_ro ? sec_ro :
                            (gplace[g].in_bss ? sec_bss : data_secs[gplace[g].dsec_idx].elf_sec_idx);
            gplace[g].elf_sec = gsec;
            obj_define_sym(out_obj, gv->asm_name, AK_STB_GLOBAL, AK_STT_OBJECT,
                           gsec, gplace[g].offset, gv->byte_size);
        }

        for (size_t c = 0; c < code_sec_count && ok; c++) {
            ok = emit_x64_fixups_for_sec(out_obj, code_secs[c].elf_sec_idx, &code_secs[c].buf,
                                         sym_ro, sym_bss, diags);
        }
        for (size_t g = 0; g < mod->global_count && ok; g++) {
            const IRGlobal *gv = &mod->globals[g];
            if (!gv->is_static_data || gv->reloc_count == 0) continue;
            for (size_t ri = 0; ri < gv->reloc_count; ri++) {
                const IRGlobalReloc *rel = &gv->relocs[ri];
                if (!rel->sym_name) continue;
                if (strncmp(rel->sym_name, "__ak_str_", 9) == 0) {
                    size_t sid = (size_t)strtoul(rel->sym_name + 9, NULL, 10);
                    if (sid >= mod->string_count || sym_ro == 0) {
                        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                                 "Invalid string literal relocation '%s' in static global", rel->sym_name);
                        ok = false;
                        break;
                    }
                    elf_obj_add_rela(out_obj, gplace[g].elf_sec, gplace[g].offset + rel->byte_offset,
                                     sym_ro, AK_R_X86_64_64, (int64_t)str_ro_offs[sid] + rel->addend);
                } else {
                    uint32_t tsym = obj_get_or_add_undef_sym(out_obj, rel->sym_name, AK_STT_NOTYPE);
                    elf_obj_add_rela(out_obj, gplace[g].elf_sec, gplace[g].offset + rel->byte_offset,
                                     tsym, AK_R_X86_64_64, rel->addend);
                }
            }
        }
    }

    for (size_t c = 0; c < code_sec_count; c++) {
        free(code_secs[c].name);
        x64_buf_free(&code_secs[c].buf);
    }
    free(code_secs);
    for (size_t di = 0; di < data_sec_count; di++) {
        free(data_secs[di].name);
        free(data_secs[di].buf);
    }
    free(data_secs);
    free(gplace);
    free(fn_sec_idx);
    free(fn_start_offs);
    free(fn_end_offs);
    free(exp_start_offs);
    free(exp_end_offs);
    free(fn_labels);
    free(str_ro_offs);
    rodata_free(&ro);
    if (!ok) {
        elf_obj_free(out_obj);
        if (out_raw_lines) { free(*out_raw_lines); *out_raw_lines = NULL; }
        if (out_raw_line_count) *out_raw_line_count = 0;
        if (out_dbg_vars) { free(*out_dbg_vars); *out_dbg_vars = NULL; }
        if (out_dbg_var_count) *out_dbg_var_count = 0;
    }
    return ok;
}

bool codegen_elf64_build_module_obj(const IRModule *mod, ElfObj *out_obj,
                                    bool freestanding, DiagList *diags) {
    return codegen_elf64_build_module_obj_ex(mod, out_obj, freestanding, false,
                                             NULL, NULL, NULL, NULL, diags);
}

bool codegen_elf64_build_module_obj_with_opts(const IRModule *mod, ElfObj *out_obj,
                                              bool freestanding, bool bare_metal, DiagList *diags) {
    return codegen_elf64_build_module_obj_ex(mod, out_obj, freestanding, bare_metal,
                                             NULL, NULL, NULL, NULL, diags);
}

bool codegen_elf64_build_runtime_obj(ElfObj *out_obj, bool include_start, DiagList *diags) {
    if (!out_obj) return false;
    elf_obj_init(out_obj, "aksum_runtime");

    X64Buf code;
    x64_buf_init(&code);
    RodataBuf ro = {0};
    RTLabels rt;
    rt_x86_64_emit_ex(&code, &ro, &rt, UINT32_MAX, true, include_start, true);

    uint16_t sec_text = 0;
    bool ok = finalize_x64buf_to_elfobj(out_obj, &code, &ro, rt.bss_size, &sec_text, diags);
    if (ok) {
        if (include_start) {
            elf_obj_add_sym(out_obj, "_start", AK_STB_GLOBAL, AK_STT_FUNC,
                            sec_text, code.label_offsets[rt.lbl_start], 0);
        }
        size_t n = rt_x86_64_export_count();
        for (size_t i = 0; i < n; i++) {
            uint32_t lbl = 0;
            const char *name = rt_x86_64_export_at(&rt, i, &lbl);
            if (name && lbl < code.label_count && code.label_bound[lbl]) {
                elf_obj_add_sym(out_obj, name, AK_STB_GLOBAL, AK_STT_FUNC,
                                sec_text, code.label_offsets[lbl], 0);
            }
        }
    }

    rodata_free(&ro);
    x64_buf_free(&code);
    if (!ok) elf_obj_free(out_obj);
    return ok;
}

static bool obj_has_undef_prefix(const ElfObj *obj, const char *prefix) {
    size_t plen = strlen(prefix);
    for (size_t i = 1; i < obj->sym_count; i++) {
        const ElfObjSym *s = &obj->syms[i];
        if (s->sec_index == AK_SHN_UNDEF && strncmp(s->name, prefix, plen) == 0) {
            return true;
        }
    }
    return false;
}

static bool obj_defines_sym(const ElfObj *obj, const char *name) {
    for (size_t i = 1; i < obj->sym_count; i++) {
        const ElfObjSym *s = &obj->syms[i];
        if (s->sec_index != AK_SHN_UNDEF && s->bind != AK_STB_LOCAL && strcmp(s->name, name) == 0) {
            return true;
        }
    }
    return false;
}

static bool codegen_build_direct_static_exe(const IRModule *mod, const char *exe_path, DiagList *diags) {
    CodeSecBuf cs = {0};
    cs.name = (char *)(uintptr_t)".text";
    x64_buf_init(&cs.buf);
    cs.max_align = 16;
    X64Buf *code_ptr = &cs.buf;
    RodataBuf ro = {0};

    uint32_t *str_ro_offs = mod->string_count > 0
                                ? (uint32_t *)ak_malloc(mod->string_count * sizeof(uint32_t))
                                : NULL;
    for (size_t i = 0; i < mod->string_count; i++) {
        str_ro_offs[i] = rodata_add_cstr(&ro, mod->strings[i]);
    }

    uint32_t *fn_labels = mod->function_count > 0
                              ? (uint32_t *)ak_malloc(mod->function_count * sizeof(uint32_t))
                              : NULL;
    uint32_t entry_fn_lbl = UINT32_MAX;
    bool has_entry = false;
    for (size_t f = 0; f < mod->function_count; f++) {
        fn_labels[f] = x64_new_label(code_ptr);
        if (strcmp(mod->functions[f].asm_name, "aksum_entry") == 0) {
            entry_fn_lbl = fn_labels[f];
            has_entry = true;
        }
    }

    RTLabels rt;
    rt_x86_64_emit(code_ptr, &ro, &rt, entry_fn_lbl, has_entry);

    size_t *fn_start_offs = mod->function_count > 0 ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t)) : NULL;
    size_t *fn_end_offs = mod->function_count > 0 ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t)) : NULL;
    RawDbgLine *raw_lines = NULL;
    size_t raw_line_count = 0;
    Elf64DbgVar *dbg_vars = NULL;
    size_t dbg_var_count = 0;

    bool ok = emit_ir_module_code(mod, &cs, NULL, str_ro_offs, &rt, false, false, UINT32_MAX,
                                  fn_labels, fn_start_offs, fn_end_offs, NULL, NULL,
                                  &raw_lines, &raw_line_count, &dbg_vars, &dbg_var_count, diags);
    X64Buf code = cs.buf;
    if (!ok) goto cleanup;

    uint64_t text_vaddr = 0, rodata_vaddr = 0, data_vaddr = 0;
    elf64_compute_layout(code.len, ro.len, 0, &text_vaddr, &rodata_vaddr, &data_vaddr);

    if (!x64_patch_fixups(&code, text_vaddr, rodata_vaddr, data_vaddr)) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed to resolve x86-64 branch/data relocations");
        ok = false;
        goto cleanup;
    }

    Elf64SymEntry *syms = (Elf64SymEntry *)ak_calloc(mod->function_count + 1, sizeof(Elf64SymEntry));
    size_t sym_count = 0;
    syms[sym_count].name = "_start";
    syms[sym_count].vaddr = text_vaddr + code.label_offsets[rt.lbl_start];
    syms[sym_count].size = 0;
    syms[sym_count].is_func = true;
    sym_count++;

    for (size_t f = 0; f < mod->function_count; f++) {
        syms[sym_count].name = mod->functions[f].asm_name;
        syms[sym_count].vaddr = text_vaddr + fn_start_offs[f];
        syms[sym_count].size = fn_end_offs[f] - fn_start_offs[f];
        syms[sym_count].is_func = true;
        sym_count++;
    }

    Elf64DbgLine *dbg_lines = raw_line_count > 0
                                  ? (Elf64DbgLine *)ak_malloc(raw_line_count * sizeof(Elf64DbgLine))
                                  : NULL;
    for (size_t i = 0; i < raw_line_count; i++) {
        dbg_lines[i].vaddr = text_vaddr + raw_lines[i].text_off;
        dbg_lines[i].line = raw_lines[i].line;
        dbg_lines[i].column = raw_lines[i].col;
        dbg_lines[i].fn_index = raw_lines[i].fn_idx;
    }

    const char **fn_files = mod->function_count > 0
                                ? (const char **)ak_malloc(mod->function_count * sizeof(const char *))
                                : NULL;
    for (size_t f = 0; f < mod->function_count; f++) {
        fn_files[f] = mod->functions[f].source_file ? mod->functions[f].source_file : mod->source_file;
    }

    Elf64ImageSpec spec = {0};
    spec.text = code.code;
    spec.text_size = code.len;
    spec.rodata = ro.buf;
    spec.rodata_size = ro.len;
    spec.bss_size = rt.bss_size + mod->global_count * 8u;
    spec.text_vaddr = text_vaddr;
    spec.rodata_vaddr = rodata_vaddr;
    spec.data_vaddr = data_vaddr;
    spec.entry_vaddr = text_vaddr + code.label_offsets[rt.lbl_start];
    spec.syms = syms;
    spec.sym_count = sym_count;
    spec.dbg_lines = dbg_lines;
    spec.dbg_line_count = raw_line_count;
    spec.dbg_vars = dbg_vars;
    spec.dbg_var_count = dbg_var_count;
    spec.dbg_fn_files = fn_files;
    spec.dbg_fn_count = mod->function_count;
    spec.source_file = mod->source_file;

    ok = elf64_write_executable(exe_path, &spec, diags);
    free(fn_files);
    free(dbg_lines);
    free(syms);

cleanup:
    free(raw_lines);
    free(dbg_vars);
    free(fn_start_offs);
    free(fn_end_offs);
    free(fn_labels);
    free(str_ro_offs);
    rodata_free(&ro);
    x64_buf_free(&code);
    return ok;
}

static bool mod_needs_general_elf_path(const IRModule *mod) {
    if (!mod) return false;
    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        if (fn->is_entry || fn->is_naked || fn->section_name || fn->align_bytes > 16) {
            return true;
        }
        for (size_t b = 0; b < fn->block_count; b++) {
            for (size_t k = 0; k < fn->blocks[b].inst_count; k++) {
                IROpcode op = fn->blocks[b].insts[k].opcode;
                if (op == IR_STACK_ALLOC || op == IR_GLOBAL_ADDR ||
                    op == IR_VLOAD || op == IR_VSTORE || op == IR_HW_OP) {
                    return true;
                }
            }
        }
    }
    for (size_t g = 0; g < mod->global_count; g++) {
        if (mod->globals[g].is_static_data) return true;
    }
    return false;
}

bool codegen_elf64_build_with_opts(const IRModule *mod, const char *out_path,
                                   const CodegenBuildOpts *opts, DiagList *diags) {
    if (!mod || !out_path) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid ELF64 build arguments");
        return false;
    }

    CodegenBuildOpts dflt = {0};
    if (!opts) opts = &dflt;

    if (!opts->emit_obj && !opts->emit_shared && !opts->emit_static_lib &&
        !opts->freestanding && !opts->bare_metal && opts->extra_input_count == 0 &&
        opts->shared_lib_count == 0 && mod->extern_fn_count == 0 &&
        !opts->linker_script && !opts->entry_symbol && opts->stack_size == 0 &&
        !mod_needs_general_elf_path(mod)) {
        return codegen_build_direct_static_exe(mod, out_path, diags);
    }

    ElfObj mod_obj;
    RawDbgLine *raw_lines = NULL;
    size_t raw_line_count = 0;
    Elf64DbgVar *dbg_vars = NULL;
    size_t dbg_var_count = 0;
    bool eff_freestanding = opts->freestanding || opts->bare_metal;
    if (!codegen_elf64_build_module_obj_ex(mod, &mod_obj, eff_freestanding, opts->bare_metal,
                                           &raw_lines, &raw_line_count,
                                           &dbg_vars, &dbg_var_count, diags)) {
        return false;
    }

    if (opts->emit_obj) {
        bool ok = elf_obj_write_rel(out_path, &mod_obj, diags);
        free(raw_lines);
        free(dbg_vars);
        elf_obj_free(&mod_obj);
        return ok;
    }

    if (opts->emit_static_lib) {
        char tmp_dir[256] = {0};
        if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), diags)) {
            free(raw_lines);
            free(dbg_vars);
            elf_obj_free(&mod_obj);
            return false;
        }
        char tmp_o[300];
        snprintf(tmp_o, sizeof(tmp_o), "%s/module.o", tmp_dir);
        bool ok = elf_obj_write_rel(tmp_o, &mod_obj, diags);
        if (ok) {
            const char *paths[1] = {tmp_o};
            ok = elf_ar_write(out_path, paths, 1, diags);
        }
        const char *cleanup[1] = {tmp_o};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
        free(raw_lines);
        free(dbg_vars);
        elf_obj_free(&mod_obj);
        return ok;
    }

    bool need_rt = false;
    bool include_start = false;
    if (!eff_freestanding) {
        if (opts->emit_shared) {
            need_rt = obj_has_undef_prefix(&mod_obj, "aksum_rt_");
            include_start = false;
        } else {
            include_start = !obj_defines_sym(&mod_obj, "_start");
            need_rt = include_start || obj_has_undef_prefix(&mod_obj, "aksum_rt_");
        }
    } else if (!opts->bare_metal) {
        need_rt = obj_has_undef_prefix(&mod_obj, "aksum_rt_");
        include_start = false;
    }

    ElfObj rt_obj;
    bool has_rt_obj = false;
    if (need_rt) {
        if (!codegen_elf64_build_runtime_obj(&rt_obj, include_start, diags)) {
            free(raw_lines);
            free(dbg_vars);
            elf_obj_free(&mod_obj);
            return false;
        }
        has_rt_obj = true;
    }

    const ElfObj *mem_objs[2];
    size_t mem_cnt = 0;
    mem_objs[mem_cnt++] = &mod_obj;
    if (has_rt_obj) mem_objs[mem_cnt++] = &rt_obj;

    const char *auto_libs[4];
    size_t auto_lib_cnt = 0;
    const char *const *libs = opts->shared_libs;
    size_t lib_cnt = opts->shared_lib_count;
    bool auto_dyn_c = (mod->extern_fn_count > 0 && opts->extra_input_count == 0 &&
                       opts->shared_lib_count == 0 && !eff_freestanding);
    bool use_dynamic = (opts->shared_lib_count > 0 || auto_dyn_c);
    if (auto_dyn_c) {
        auto_libs[auto_lib_cnt++] = "c";
        auto_libs[auto_lib_cnt++] = "m";
        libs = auto_libs;
        lib_cnt = auto_lib_cnt;
    }

    Elf64DbgLine *rel_lines = raw_line_count > 0
                                  ? (Elf64DbgLine *)ak_malloc(raw_line_count * sizeof(Elf64DbgLine))
                                  : NULL;
    for (size_t i = 0; i < raw_line_count; i++) {
        rel_lines[i].vaddr = (uint64_t)raw_lines[i].text_off;
        rel_lines[i].line = raw_lines[i].line;
        rel_lines[i].column = raw_lines[i].col;
        rel_lines[i].fn_index = raw_lines[i].fn_idx;
    }
    const char **fn_names = mod->function_count > 0
                                ? (const char **)ak_malloc(mod->function_count * sizeof(const char *))
                                : NULL;
    const char **fn_files = mod->function_count > 0
                                ? (const char **)ak_malloc(mod->function_count * sizeof(const char *))
                                : NULL;
    for (size_t f = 0; f < mod->function_count; f++) {
        fn_names[f] = mod->functions[f].asm_name;
        fn_files[f] = mod->functions[f].source_file ? mod->functions[f].source_file : mod->source_file;
    }

    const char *entry_sym = (opts->entry_symbol && opts->entry_symbol[0]) ? opts->entry_symbol : NULL;
    if (!entry_sym) {
        for (size_t f = 0; f < mod->function_count; f++) {
            if (mod->functions[f].is_entry && mod->functions[f].asm_name) {
                entry_sym = mod->functions[f].asm_name;
                break;
            }
        }
    }
    if (!entry_sym) entry_sym = "_start";

    LinkConfig lcfg = {0};
    lcfg.mem_objs = mem_objs;
    lcfg.mem_obj_count = mem_cnt;
    lcfg.input_paths = opts->extra_inputs;
    lcfg.input_path_count = opts->extra_input_count;
    lcfg.shared_libs = libs;
    lcfg.shared_lib_count = lib_cnt;
    lcfg.lib_dirs = opts->lib_dirs;
    lcfg.lib_dir_count = opts->lib_dir_count;
    lcfg.output_path = out_path;
    lcfg.entry_symbol = entry_sym;
    lcfg.linker_script = opts->linker_script;
    lcfg.stack_size = opts->stack_size;
    lcfg.soname = opts->soname;
    lcfg.kind = opts->emit_shared ? LINK_SHARED_LIB
                : (use_dynamic ? LINK_EXEC_DYNAMIC : LINK_EXEC_STATIC);
    lcfg.dbg_lines = rel_lines;
    lcfg.dbg_line_count = raw_line_count;
    lcfg.dbg_vars = dbg_vars;
    lcfg.dbg_var_count = dbg_var_count;
    lcfg.dbg_fn_names = fn_names;
    lcfg.dbg_fn_files = fn_files;
    lcfg.dbg_fn_count = mod->function_count;
    lcfg.dbg_source_file = mod->source_file;

    bool ok = aksum_link(&lcfg, diags);
    free(fn_files);
    free(fn_names);
    free(rel_lines);
    free(raw_lines);
    free(dbg_vars);
    if (has_rt_obj) elf_obj_free(&rt_obj);
    elf_obj_free(&mod_obj);
    return ok;
}

bool codegen_elf64_build_executable(const IRModule *mod, const char *exe_path, DiagList *diags) {
    return codegen_elf64_build_with_opts(mod, exe_path, NULL, diags);
}

static void write_c_type(FILE *f, const TypeDesc *td, DataType fallback, const char *sname) {
    DataType k = td ? td->kind : fallback;
    switch (k) {
        case TYPE_VOID: fputs("void", f); break;
        case TYPE_I8:   fputs("int8_t", f); break;
        case TYPE_I16:  fputs("int16_t", f); break;
        case TYPE_I32:  fputs("int32_t", f); break;
        case TYPE_I64:  fputs("int64_t", f); break;
        case TYPE_U8:   fputs("uint8_t", f); break;
        case TYPE_U16:  fputs("uint16_t", f); break;
        case TYPE_U32:  fputs("uint32_t", f); break;
        case TYPE_U64:  fputs("uint64_t", f); break;
        case TYPE_USIZE: fputs("size_t", f); break;
        case TYPE_F32:  fputs("float", f); break;
        case TYPE_F64:  fputs("double", f); break;
        case TYPE_BOOL: fputs("bool", f); break;
        case TYPE_CHAR: fputs("uint32_t", f); break;
        case TYPE_STRING: fputs("const char *", f); break;
        case TYPE_PTR:
        case TYPE_REF:
            if (td && td->inner) {
                if (!td->is_mut) fputs("const ", f);
                write_c_type(f, td->inner, td->inner->kind, td->inner->name);
                fputs(" *", f);
            } else {
                fputs("void *", f);
            }
            break;
        case TYPE_STRUCT:
            fputs(td && td->name ? td->name : (sname ? sname : "void *"), f);
            break;
        default:
            fputs("int64_t", f);
            break;
    }
}

bool codegen_emit_c_header(const ASTNode *program, const char *header_path, DiagList *diags) {
    if (!program || program->kind != AST_PROGRAM || !header_path) return false;
    FILE *f = fopen(header_path, "wb");
    if (!f) {
        if (diags) {
            diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                     "Cannot write C header '%s': %s", header_path, strerror(errno));
        }
        return false;
    }

    fprintf(f, "#ifndef AKSUM_EXPORTS_H\n");
    fprintf(f, "#define AKSUM_EXPORTS_H\n\n");
    fprintf(f, "#include <stdbool.h>\n");
    fprintf(f, "#include <stddef.h>\n");
    fprintf(f, "#include <stdint.h>\n\n");
    fprintf(f, "#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n");

    for (size_t i = 0; i < program->as.program.struct_count; i++) {
        const ASTNode *st = program->as.program.structs[i];
        if (!st->as.struct_decl.is_repr_c && !st->as.struct_decl.is_packed) continue;
        if (st->as.struct_decl.is_packed) {
            fprintf(f, "typedef struct __attribute__((packed)) %s {\n", st->as.struct_decl.name);
        } else {
            fprintf(f, "typedef struct %s {\n", st->as.struct_decl.name);
        }
        for (size_t fld = 0; fld < st->as.struct_decl.field_count; fld++) {
            const ASTStructField *sf = &st->as.struct_decl.fields[fld];
            fputs("    ", f);
            write_c_type(f, sf->type_desc, sf->type, sf->struct_name);
            fprintf(f, " %s;\n", sf->name);
        }
        fprintf(f, "} %s;\n\n", st->as.struct_decl.name);
    }

    for (size_t i = 0; i < program->as.program.function_count; i++) {
        const ASTNode *fn = program->as.program.functions[i];
        if (!fn->as.func.export_name || !fn->as.func.export_name[0]) continue;
        write_c_type(f, fn->as.func.return_type_desc, fn->as.func.return_type, fn->as.func.return_struct_name);
        fprintf(f, " %s(", fn->as.func.export_name);
        if (fn->as.func.param_count == 0) {
            fputs("void", f);
        } else {
            for (size_t p = 0; p < fn->as.func.param_count; p++) {
                if (p > 0) fputs(", ", f);
                const ASTParam *pm = &fn->as.func.params[p];
                write_c_type(f, pm->type_desc, pm->type, pm->struct_name);
                fprintf(f, " %s", pm->name);
            }
        }
        fputs(");\n", f);
    }

    fprintf(f, "\n#ifdef __cplusplus\n}\n#endif\n\n");
    fprintf(f, "#endif /* AKSUM_EXPORTS_H */\n");
    fclose(f);
    return true;
}
