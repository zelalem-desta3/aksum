#include "codegen_elf64.h"
#include "elf64.h"
#include "mem.h"
#include "rt_x86_64.h"
#include "x86_64_enc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int32_t op_rbp_off(const IRFunction *fn, const IROperand *op) {
    if (op->kind == OP_VAR) {
        return -8 * (op->as.var.slot_id + 1);
    }
    if (op->kind == OP_TEMP) {
        return -8 * (fn->local_count + op->as.temp_id + 1);
    }
    return 0;
}

static void emit_load(X64Buf *b, const IRFunction *fn, const IROperand *op,
                      const uint32_t *str_ro_offs, X64Reg reg) {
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
        case OP_TEMP:
            x64_mov_rbp_load(b, reg, op_rbp_off(fn, op));
            break;
    }
}

static void emit_normalize_int_rax(X64Buf *b, IRType ty) {
    switch (ty) {
        case IR_TY_I8:  x64_movsxb_rr(b, X64_RAX, X64_RAX); break;
        case IR_TY_U8:  x64_movzxb_rr(b, X64_RAX, X64_RAX); break;
        case IR_TY_I16: x64_movsxw_rr(b, X64_RAX, X64_RAX); break;
        case IR_TY_U16: x64_movzxw_rr(b, X64_RAX, X64_RAX); break;
        case IR_TY_I32: x64_movsxd_rr(b, X64_RAX, X64_RAX); break;
        case IR_TY_U32: x64_mov_rr32(b, X64_RAX, X64_RAX);  break;
        default: break;
    }
}

static void emit_store(X64Buf *b, const IRFunction *fn, const IROperand *dest, X64Reg reg) {
    if (dest->kind != OP_VAR && dest->kind != OP_TEMP) return;
    x64_mov_rbp_store(b, op_rbp_off(fn, dest), reg);
}

static void emit_to_str_rax(X64Buf *b, const IRFunction *fn, const IROperand *op,
                            const uint32_t *str_ro_offs, const RTLabels *rt) {
    switch (op->type) {
        case IR_TY_STR:
        case IR_TY_CHAR:
            emit_load(b, fn, op, str_ro_offs, X64_RAX);
            break;
        case IR_TY_F32:
            emit_load(b, fn, op, str_ro_offs, X64_RAX);
            x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
            x64_cvtss2sd(b, X64_XMM0, X64_XMM0);
            x64_call_lbl(b, rt->lbl_f64_to_str);
            break;
        case IR_TY_F64:
            emit_load(b, fn, op, str_ro_offs, X64_RAX);
            x64_movq_xmm_r(b, X64_XMM0, X64_RAX);
            x64_call_lbl(b, rt->lbl_f64_to_str);
            break;
        case IR_TY_U64:
            emit_load(b, fn, op, str_ro_offs, X64_RDI);
            x64_call_lbl(b, rt->lbl_u64_to_str);
            break;
        case IR_TY_BOOL:
            emit_load(b, fn, op, str_ro_offs, X64_RDI);
            x64_call_lbl(b, rt->lbl_bool_to_str);
            break;
        default:
            emit_load(b, fn, op, str_ro_offs, X64_RDI);
            x64_call_lbl(b, rt->lbl_i64_to_str);
            break;
    }
}

static uint32_t find_fn_label(const IRModule *mod, const uint32_t *fn_labels, const char *asm_name) {
    for (size_t f = 0; f < mod->function_count; f++) {
        if (strcmp(mod->functions[f].asm_name, asm_name) == 0) {
            return fn_labels[f];
        }
    }
    return UINT32_MAX;
}

static const X64Reg arg_regs[6] = {X64_RDI, X64_RSI, X64_RDX, X64_RCX, X64_R8, X64_R9};

bool codegen_elf64_build_executable(const IRModule *mod, const char *exe_path, DiagList *diags) {
    if (!mod || !exe_path) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid ELF64 build arguments");
        return false;
    }

    X64Buf code;
    x64_buf_init(&code);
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
        fn_labels[f] = x64_new_label(&code);
        if (strcmp(mod->functions[f].asm_name, "aksum_entry") == 0) {
            entry_fn_lbl = fn_labels[f];
            has_entry = true;
        }
    }

    /* Emit standalone runtime & _start first */
    RTLabels rt;
    rt_x86_64_emit(&code, &ro, &rt, entry_fn_lbl, has_entry);

    /* Debug metadata arrays */
    Elf64SymEntry *syms = (Elf64SymEntry *)ak_calloc(mod->function_count + 1, sizeof(Elf64SymEntry));
    size_t sym_count = 0;
    size_t *fn_start_offs = mod->function_count > 0
                                ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t))
                                : NULL;
    size_t *fn_end_offs = mod->function_count > 0
                              ? (size_t *)ak_calloc(mod->function_count, sizeof(size_t))
                              : NULL;

    typedef struct {
        size_t text_off;
        uint32_t line;
        uint32_t col;
        uint32_t fn_idx;
    } RawDbgLine;
    RawDbgLine *raw_lines = NULL;
    size_t raw_line_count = 0, raw_line_cap = 0;

    Elf64DbgVar *dbg_vars = NULL;
    size_t dbg_var_count = 0, dbg_var_cap = 0;

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        fn_start_offs[f] = code.len;
        x64_bind_label(&code, fn_labels[f]);

        int32_t scratch0_off = -8 * (fn->local_count + fn->temp_count + 1);
        int32_t scratch1_off = -8 * (fn->local_count + fn->temp_count + 2);
        int32_t raw_bytes = (fn->local_count + fn->temp_count + 2) * 8;
        int32_t frame_size = ((raw_bytes + 15) / 16) * 16;
        if (frame_size < 16) frame_size = 16;

        x64_push(&code, X64_RBP);
        x64_mov_rr(&code, X64_RBP, X64_RSP);
        x64_sub_ri32(&code, X64_RSP, frame_size);

        for (int i = 0; i < fn->param_count; i++) {
            int32_t slot_off = -8 * (fn->param_slots[i] + 1);
            if (i < 6) {
                x64_mov_rbp_store(&code, slot_off, arg_regs[i]);
            } else {
                int32_t stack_off = 16 + (i - 6) * 8;
                x64_mov_rbp_load(&code, X64_RAX, stack_off);
                x64_mov_rbp_store(&code, slot_off, X64_RAX);
            }
        }

        /* Record variable debug info */
        for (int l = 0; l < fn->local_count; l++) {
            if (dbg_var_count == dbg_var_cap) {
                dbg_var_cap = dbg_var_cap == 0 ? 32 : dbg_var_cap * 2;
                dbg_vars = (Elf64DbgVar *)ak_realloc(dbg_vars, dbg_var_cap * sizeof(Elf64DbgVar));
            }
            dbg_vars[dbg_var_count].name = fn->local_names[l];
            dbg_vars[dbg_var_count].rbp_offset = -8 * (l + 1);
            dbg_vars[dbg_var_count].fn_index = (uint32_t)f;
            dbg_vars[dbg_var_count].type_id = 0;
            dbg_var_count++;
        }

        uint32_t *bb_labels = (uint32_t *)ak_malloc(fn->block_count * sizeof(uint32_t));
        for (size_t b = 0; b < fn->block_count; b++) {
            bb_labels[b] = x64_new_label(&code);
        }
        uint32_t lbl_ret = x64_new_label(&code);

        IROperand *pending_args = NULL;
        int pending_count = 0, pending_cap = 0;

        for (size_t b = 0; b < fn->block_count; b++) {
            const IRBasicBlock *bb = &fn->blocks[b];
            x64_bind_label(&code, bb_labels[b]);

            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->line > 0) {
                    if (raw_line_count == raw_line_cap) {
                        raw_line_cap = raw_line_cap == 0 ? 64 : raw_line_cap * 2;
                        raw_lines = (RawDbgLine *)ak_realloc(raw_lines, raw_line_cap * sizeof(RawDbgLine));
                    }
                    raw_lines[raw_line_count].text_off = code.len;
                    raw_lines[raw_line_count].line = (uint32_t)ins->line;
                    raw_lines[raw_line_count].col = (uint32_t)ins->column;
                    raw_lines[raw_line_count].fn_idx = (uint32_t)f;
                    raw_line_count++;
                }

                switch (ins->opcode) {
                    case IR_MOV:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ADD:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_add_rr(&code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_SUB:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_sub_rr(&code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_MUL:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_imul_rr(&code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_DIV:
                    case IR_MOD:
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RDI);
                        x64_mov_imm64(&code, X64_RSI, (int64_t)ins->line);
                        x64_mov_imm64(&code, X64_RDX, (int64_t)ins->column);
                        x64_call_lbl(&code, rt.lbl_div_check);
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_cqo(&code);
                        x64_idiv_r(&code, X64_RCX);
                        if (ins->opcode == IR_MOD) x64_mov_rr(&code, X64_RAX, X64_RDX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_UDIV:
                    case IR_UMOD:
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RDI);
                        x64_mov_imm64(&code, X64_RSI, (int64_t)ins->line);
                        x64_mov_imm64(&code, X64_RDX, (int64_t)ins->column);
                        x64_call_lbl(&code, rt.lbl_div_check);
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_xor_rr32(&code, X64_RDX, X64_RDX);
                        x64_div_r(&code, X64_RCX);
                        if (ins->opcode == IR_UMOD) x64_mov_rr(&code, X64_RAX, X64_RDX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_FADD:
                    case IR_FSUB:
                    case IR_FMUL:
                    case IR_FDIV: {
                        bool is_f32 = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32);
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (is_f32) x64_movd_xmm_r(&code, X64_XMM0, X64_RAX);
                        else x64_movq_xmm_r(&code, X64_XMM0, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        if (is_f32) {
                            x64_movd_xmm_r(&code, X64_XMM1, X64_RCX);
                            if (ins->opcode == IR_FADD) x64_addss(&code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FSUB) x64_subss(&code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FMUL) x64_mulss(&code, X64_XMM0, X64_XMM1);
                            else x64_divss(&code, X64_XMM0, X64_XMM1);
                            x64_movd_r_xmm(&code, X64_RAX, X64_XMM0);
                        } else {
                            x64_movq_xmm_r(&code, X64_XMM1, X64_RCX);
                            if (ins->opcode == IR_FADD) x64_addsd(&code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FSUB) x64_subsd(&code, X64_XMM0, X64_XMM1);
                            else if (ins->opcode == IR_FMUL) x64_mulsd(&code, X64_XMM0, X64_XMM1);
                            else x64_divsd(&code, X64_XMM0, X64_XMM1);
                            x64_movq_r_xmm(&code, X64_RAX, X64_XMM0);
                        }
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_BIT_AND:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_and_rr(&code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_BIT_OR:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_or_rr(&code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_BIT_XOR:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_xor_rr(&code, X64_RAX, X64_RCX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_SHL:
                    case IR_SHR:
                    case IR_USHR:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        if (ins->opcode == IR_SHL) x64_shl_cl(&code, X64_RAX);
                        else if (ins->opcode == IR_USHR) x64_shr_cl(&code, X64_RAX);
                        else x64_sar_cl(&code, X64_RAX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_EQ:
                    case IR_NEQ:
                        if (ins->src1.type == IR_TY_STR || ins->src2.type == IR_TY_STR ||
                            ins->src1.type == IR_TY_CHAR || ins->src2.type == IR_TY_CHAR) {
                            emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                            emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RSI);
                            x64_call_lbl(&code, rt.lbl_str_eq);
                            if (ins->opcode == IR_NEQ) {
                                x64_mov_imm32(&code, X64_RCX, 1);
                                x64_xor_rr(&code, X64_RAX, X64_RCX);
                            }
                            emit_store(&code, fn, &ins->dest, X64_RAX);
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
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        x64_cmp_rr(&code, X64_RAX, X64_RCX);
                        x64_setcc_al(&code, cc);
                        x64_movzbq_r_al(&code, X64_RAX);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_FEQ:
                    case IR_FNEQ:
                    case IR_FLT:
                    case IR_FLTE:
                    case IR_FGT:
                    case IR_FGTE: {
                        bool is_f32 = (ins->src1.type == IR_TY_F32 || ins->src2.type == IR_TY_F32);
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (is_f32) x64_movd_xmm_r(&code, X64_XMM0, X64_RAX);
                        else x64_movq_xmm_r(&code, X64_XMM0, X64_RAX);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                        if (is_f32) x64_movd_xmm_r(&code, X64_XMM1, X64_RCX);
                        else x64_movq_xmm_r(&code, X64_XMM1, X64_RCX);
                        if (ins->opcode == IR_FLT || ins->opcode == IR_FLTE) {
                            if (is_f32) x64_ucomiss(&code, X64_XMM1, X64_XMM0);
                            else x64_ucomisd(&code, X64_XMM1, X64_XMM0);
                            x64_setcc_al(&code, ins->opcode == IR_FLT ? X64_CC_A : X64_CC_AE);
                        } else if (ins->opcode == IR_FGT || ins->opcode == IR_FGTE) {
                            if (is_f32) x64_ucomiss(&code, X64_XMM0, X64_XMM1);
                            else x64_ucomisd(&code, X64_XMM0, X64_XMM1);
                            x64_setcc_al(&code, ins->opcode == IR_FGT ? X64_CC_A : X64_CC_AE);
                        } else if (ins->opcode == IR_FEQ) {
                            if (is_f32) x64_ucomiss(&code, X64_XMM0, X64_XMM1);
                            else x64_ucomisd(&code, X64_XMM0, X64_XMM1);
                            x64_setcc_al(&code, X64_CC_E);
                            x64_setcc_cl(&code, X64_CC_NP);
                            x64_andb_al_cl(&code);
                        } else {
                            if (is_f32) x64_ucomiss(&code, X64_XMM0, X64_XMM1);
                            else x64_ucomisd(&code, X64_XMM0, X64_XMM1);
                            x64_setcc_al(&code, X64_CC_NE);
                            x64_setcc_cl(&code, X64_CC_P);
                            x64_orb_al_cl(&code);
                        }
                        x64_movzbq_r_al(&code, X64_RAX);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_NEG:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_neg(&code, X64_RAX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_FNEG:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) {
                            x64_mov_imm64(&code, X64_RCX, 0x80000000LL);
                            x64_xor_rr(&code, X64_RAX, X64_RCX);
                            x64_mov_rr32(&code, X64_RAX, X64_RAX);
                        } else {
                            x64_mov_imm64(&code, X64_RCX, (int64_t)0x8000000000000000ULL);
                            x64_xor_rr(&code, X64_RAX, X64_RCX);
                        }
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_NOT:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_cmp_ri32(&code, X64_RAX, 0);
                        x64_setcc_al(&code, X64_CC_E);
                        x64_movzbq_r_al(&code, X64_RAX);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_BIT_NOT:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_not(&code, X64_RAX);
                        emit_normalize_int_rax(&code, ins->dest.type);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_CAST: {
                        IRType st = ins->src1.type;
                        IRType dt = ins->dest.type;
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        if (st != dt) {
                            if (dt == IR_TY_BOOL) {
                                if (st == IR_TY_F32) {
                                    x64_movd_xmm_r(&code, X64_XMM0, X64_RAX);
                                    x64_xor_rr32(&code, X64_RCX, X64_RCX);
                                    x64_movd_xmm_r(&code, X64_XMM1, X64_RCX);
                                    x64_ucomiss(&code, X64_XMM0, X64_XMM1);
                                    x64_setcc_al(&code, X64_CC_NE);
                                    x64_setcc_cl(&code, X64_CC_P);
                                    x64_orb_al_cl(&code);
                                } else if (st == IR_TY_F64) {
                                    x64_movq_xmm_r(&code, X64_XMM0, X64_RAX);
                                    x64_xor_rr32(&code, X64_RCX, X64_RCX);
                                    x64_movq_xmm_r(&code, X64_XMM1, X64_RCX);
                                    x64_ucomisd(&code, X64_XMM0, X64_XMM1);
                                    x64_setcc_al(&code, X64_CC_NE);
                                    x64_setcc_cl(&code, X64_CC_P);
                                    x64_orb_al_cl(&code);
                                } else {
                                    x64_cmp_ri32(&code, X64_RAX, 0);
                                    x64_setcc_al(&code, X64_CC_NE);
                                }
                                x64_movzbq_r_al(&code, X64_RAX);
                            } else if (dt == IR_TY_F32 || dt == IR_TY_F64) {
                                if (st == IR_TY_F32 && dt == IR_TY_F64) {
                                    x64_movd_xmm_r(&code, X64_XMM0, X64_RAX);
                                    x64_cvtss2sd(&code, X64_XMM0, X64_XMM0);
                                    x64_movq_r_xmm(&code, X64_RAX, X64_XMM0);
                                } else if (st == IR_TY_F64 && dt == IR_TY_F32) {
                                    x64_movq_xmm_r(&code, X64_XMM0, X64_RAX);
                                    x64_cvtsd2ss(&code, X64_XMM0, X64_XMM0);
                                    x64_movd_r_xmm(&code, X64_RAX, X64_XMM0);
                                } else if (st == IR_TY_U64) {
                                    uint32_t l_big = x64_new_label(&code);
                                    uint32_t l_done = x64_new_label(&code);
                                    x64_test_rr(&code, X64_RAX, X64_RAX);
                                    x64_jcc_lbl(&code, X64_CC_S, l_big);
                                    if (dt == IR_TY_F32) x64_cvtsi2ss(&code, X64_XMM0, X64_RAX);
                                    else x64_cvtsi2sd(&code, X64_XMM0, X64_RAX);
                                    x64_jmp_lbl(&code, l_done);
                                    x64_bind_label(&code, l_big);
                                    x64_mov_rr(&code, X64_RDX, X64_RAX);
                                    x64_mov_imm32(&code, X64_RCX, 1);
                                    x64_shr_cl(&code, X64_RAX);
                                    x64_and_ri32(&code, X64_RDX, 1);
                                    x64_or_rr(&code, X64_RAX, X64_RDX);
                                    if (dt == IR_TY_F32) {
                                        x64_cvtsi2ss(&code, X64_XMM0, X64_RAX);
                                        x64_addss(&code, X64_XMM0, X64_XMM0);
                                    } else {
                                        x64_cvtsi2sd(&code, X64_XMM0, X64_RAX);
                                        x64_addsd(&code, X64_XMM0, X64_XMM0);
                                    }
                                    x64_bind_label(&code, l_done);
                                    if (dt == IR_TY_F32) x64_movd_r_xmm(&code, X64_RAX, X64_XMM0);
                                    else x64_movq_r_xmm(&code, X64_RAX, X64_XMM0);
                                } else {
                                    if (dt == IR_TY_F32) {
                                        x64_cvtsi2ss(&code, X64_XMM0, X64_RAX);
                                        x64_movd_r_xmm(&code, X64_RAX, X64_XMM0);
                                    } else {
                                        x64_cvtsi2sd(&code, X64_XMM0, X64_RAX);
                                        x64_movq_r_xmm(&code, X64_RAX, X64_XMM0);
                                    }
                                }
                            } else {
                                if (st == IR_TY_F32) {
                                    x64_movd_xmm_r(&code, X64_XMM0, X64_RAX);
                                    x64_cvttss2si(&code, X64_RAX, X64_XMM0);
                                } else if (st == IR_TY_F64) {
                                    x64_movq_xmm_r(&code, X64_XMM0, X64_RAX);
                                    x64_cvttsd2si(&code, X64_RAX, X64_XMM0);
                                }
                                emit_normalize_int_rax(&code, dt);
                            }
                        }
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_STR_CONCAT:
                        emit_to_str_rax(&code, fn, &ins->src1, str_ro_offs, &rt);
                        x64_mov_rbp_store(&code, scratch0_off, X64_RAX);
                        emit_to_str_rax(&code, fn, &ins->src2, str_ro_offs, &rt);
                        x64_mov_rbp_store(&code, scratch1_off, X64_RAX);
                        x64_mov_rbp_load(&code, X64_RDI, scratch0_off);
                        x64_mov_rbp_load(&code, X64_RSI, scratch1_off);
                        x64_call_lbl(&code, rt.lbl_str_concat);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ARRAY_NEW:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        x64_call_lbl(&code, rt.lbl_array_new);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ARRAY_PUSH:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        x64_call_lbl(&code, rt.lbl_array_push);
                        break;

                    case IR_ARRAY_GET:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        x64_mov_imm64(&code, X64_RDX, (int64_t)ins->line);
                        x64_mov_imm64(&code, X64_RCX, (int64_t)ins->column);
                        x64_call_lbl(&code, rt.lbl_array_get);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_ARRAY_SET:
                        emit_load(&code, fn, &ins->dest, str_ro_offs, X64_RDI);
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RSI);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RDX);
                        x64_mov_imm64(&code, X64_RCX, (int64_t)ins->line);
                        x64_mov_imm64(&code, X64_R8, (int64_t)ins->column);
                        x64_call_lbl(&code, rt.lbl_array_set);
                        break;

                    case IR_STRUCT_NEW:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        x64_call_lbl(&code, rt.lbl_struct_new);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_STRUCT_GET:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RSI);
                        x64_call_lbl(&code, rt.lbl_struct_get);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_STRUCT_SET:
                        emit_load(&code, fn, &ins->dest, str_ro_offs, X64_RDI);
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RSI);
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RDX);
                        x64_call_lbl(&code, rt.lbl_struct_set);
                        break;

                    case IR_ADDR_OF:
                        x64_lea_rbp(&code, X64_RAX, op_rbp_off(fn, &ins->src1));
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;

                    case IR_LOAD: {
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        int32_t disp = 0;
                        if (ins->src2.kind == OP_IMM_I64 &&
                            ins->src2.as.imm_i64 >= INT32_MIN && ins->src2.as.imm_i64 <= INT32_MAX) {
                            disp = (int32_t)ins->src2.as.imm_i64;
                        } else if (ins->src2.kind != OP_NONE) {
                            emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RCX);
                            x64_add_rr(&code, X64_RAX, X64_RCX);
                        }
                        switch (ins->dest.type) {
                            case IR_TY_I8:
                                x64_mov_mem8_load_s_disp(&code, X64_RAX, X64_RAX, disp);
                                break;
                            case IR_TY_U8:
                            case IR_TY_BOOL:
                                x64_mov_mem8_load_z_disp(&code, X64_RAX, X64_RAX, disp);
                                break;
                            case IR_TY_I16:
                                x64_mov_mem16_load_s(&code, X64_RAX, X64_RAX, disp);
                                break;
                            case IR_TY_U16:
                                x64_mov_mem16_load_z(&code, X64_RAX, X64_RAX, disp);
                                break;
                            case IR_TY_I32:
                                x64_mov_mem32_load_s(&code, X64_RAX, X64_RAX, disp);
                                break;
                            case IR_TY_U32:
                            case IR_TY_F32:
                                x64_mov_mem32_load_z(&code, X64_RAX, X64_RAX, disp);
                                break;
                            default:
                                x64_mov_mem_load(&code, X64_RAX, X64_RAX, disp);
                                break;
                        }
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_STORE: {
                        emit_load(&code, fn, &ins->dest, str_ro_offs, X64_RDX);
                        int32_t disp = 0;
                        if (ins->src1.kind == OP_IMM_I64 &&
                            ins->src1.as.imm_i64 >= INT32_MIN && ins->src1.as.imm_i64 <= INT32_MAX) {
                            disp = (int32_t)ins->src1.as.imm_i64;
                        } else if (ins->src1.kind != OP_NONE) {
                            emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RCX);
                            x64_add_rr(&code, X64_RDX, X64_RCX);
                        }
                        emit_load(&code, fn, &ins->src2, str_ro_offs, X64_RAX);
                        switch (ins->src2.type) {
                            case IR_TY_I8:
                            case IR_TY_U8:
                            case IR_TY_BOOL:
                                x64_mov_mem8_store_disp(&code, X64_RDX, disp, X64_RAX);
                                break;
                            case IR_TY_I16:
                            case IR_TY_U16:
                                x64_mov_mem16_store(&code, X64_RDX, disp, X64_RAX);
                                break;
                            case IR_TY_I32:
                            case IR_TY_U32:
                            case IR_TY_F32:
                                x64_mov_mem32_store(&code, X64_RDX, disp, X64_RAX);
                                break;
                            default:
                                x64_mov_mem_store(&code, X64_RDX, disp, X64_RAX);
                                break;
                        }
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
                        uint32_t target_lbl = rt_x86_64_lookup(&rt, ins->call_target);
                        if (target_lbl == UINT32_MAX) {
                            target_lbl = find_fn_label(mod, fn_labels, ins->call_target);
                        }
                        if (target_lbl == UINT32_MAX) {
                            diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                     "Undefined symbol '%s' during ELF64 codegen", ins->call_target);
                            free(pending_args); free(bb_labels);
                            goto fail_cleanup;
                        }

                        int stack_args = pending_count > 6 ? pending_count - 6 : 0;
                        int stack_pad = (stack_args & 1) ? 8 : 0;
                        if (stack_pad > 0) x64_sub_ri32(&code, X64_RSP, stack_pad);
                        for (int i = pending_count - 1; i >= 6; i--) {
                            emit_load(&code, fn, &pending_args[i], str_ro_offs, X64_RAX);
                            x64_push(&code, X64_RAX);
                        }
                        int reg_args = pending_count < 6 ? pending_count : 6;
                        for (int i = 0; i < reg_args; i++) {
                            emit_load(&code, fn, &pending_args[i], str_ro_offs, arg_regs[i]);
                        }
                        x64_call_lbl(&code, target_lbl);
                        if (stack_args > 0 || stack_pad > 0) {
                            x64_add_ri32(&code, X64_RSP, stack_args * 8 + stack_pad);
                        }
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        pending_count = 0;
                        break;
                    }

                    case IR_CALL_INDIRECT: {
                        int stack_args = pending_count > 6 ? pending_count - 6 : 0;
                        int stack_pad = (stack_args & 1) ? 8 : 0;
                        if (stack_pad > 0) x64_sub_ri32(&code, X64_RSP, stack_pad);
                        for (int i = pending_count - 1; i >= 6; i--) {
                            emit_load(&code, fn, &pending_args[i], str_ro_offs, X64_RAX);
                            x64_push(&code, X64_RAX);
                        }
                        int reg_args = pending_count < 6 ? pending_count : 6;
                        for (int i = 0; i < reg_args; i++) {
                            emit_load(&code, fn, &pending_args[i], str_ro_offs, arg_regs[i]);
                        }
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_R11);
                        x64_call_reg(&code, X64_R11);
                        if (stack_args > 0 || stack_pad > 0) {
                            x64_add_ri32(&code, X64_RSP, stack_args * 8 + stack_pad);
                        }
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        pending_count = 0;
                        break;
                    }

                    case IR_FN_ADDR: {
                        uint32_t target_lbl = find_fn_label(mod, fn_labels, ins->call_target);
                        if (target_lbl == UINT32_MAX) {
                            target_lbl = rt_x86_64_lookup(&rt, ins->call_target);
                        }
                        if (target_lbl == UINT32_MAX) {
                            diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                     "Undefined function '%s' in address-of expression", ins->call_target);
                            free(pending_args); free(bb_labels);
                            goto fail_cleanup;
                        }
                        x64_lea_lbl(&code, X64_RAX, target_lbl);
                        emit_store(&code, fn, &ins->dest, X64_RAX);
                        break;
                    }

                    case IR_PRINT_VAL:
                        switch (ins->src1.type) {
                            case IR_TY_F32:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                                x64_movd_xmm_r(&code, X64_XMM0, X64_RAX);
                                x64_cvtss2sd(&code, X64_XMM0, X64_XMM0);
                                x64_call_lbl(&code, rt.lbl_print_f64);
                                break;
                            case IR_TY_F64:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                                x64_movq_xmm_r(&code, X64_XMM0, X64_RAX);
                                x64_call_lbl(&code, rt.lbl_print_f64);
                                break;
                            case IR_TY_U64:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                x64_call_lbl(&code, rt.lbl_print_u64);
                                break;
                            case IR_TY_BOOL:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                x64_call_lbl(&code, rt.lbl_print_bool);
                                break;
                            case IR_TY_STR:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                x64_call_lbl(&code, rt.lbl_print_str);
                                break;
                            case IR_TY_CHAR:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                x64_call_lbl(&code, rt.lbl_print_char);
                                break;
                            case IR_TY_ARRAY:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                x64_call_lbl(&code, rt.lbl_print_array);
                                break;
                            default:
                                emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RDI);
                                x64_call_lbl(&code, rt.lbl_print_i64);
                                break;
                        }
                        break;

                    case IR_PRINT_SPACE:
                        x64_call_lbl(&code, rt.lbl_print_space);
                        break;

                    case IR_PRINT_NL:
                        x64_call_lbl(&code, rt.lbl_print_nl);
                        break;

                    case IR_JMP:
                        x64_jmp_lbl(&code, bb_labels[ins->target_bb]);
                        break;

                    case IR_BR:
                        emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        x64_cmp_ri32(&code, X64_RAX, 0);
                        x64_jcc_lbl(&code, X64_CC_NE, bb_labels[ins->target_bb]);
                        x64_jmp_lbl(&code, bb_labels[ins->false_bb]);
                        break;

                    case IR_RET:
                        if (ins->src1.kind != OP_NONE) {
                            emit_load(&code, fn, &ins->src1, str_ro_offs, X64_RAX);
                        } else {
                            x64_xor_rr32(&code, X64_RAX, X64_RAX);
                        }
                        x64_jmp_lbl(&code, lbl_ret);
                        break;
                }
            }
        }

        free(pending_args);
        free(bb_labels);

        x64_bind_label(&code, lbl_ret);
        x64_leave(&code);
        x64_ret(&code);
        fn_end_offs[f] = code.len;
    }

    /* Compute final ELF64 virtual addresses and patch all rel32 fixups */
    uint64_t text_vaddr = 0, rodata_vaddr = 0, data_vaddr = 0;
    elf64_compute_layout(code.len, ro.len, 0, &text_vaddr, &rodata_vaddr, &data_vaddr);

    if (!x64_patch_fixups(&code, text_vaddr, rodata_vaddr, data_vaddr)) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed to resolve x86-64 branch/data relocations");
        goto fail_cleanup;
    }

    /* Finalize symbol table & debug lines */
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

    Elf64ImageSpec spec = {0};
    spec.text = code.code;
    spec.text_size = code.len;
    spec.rodata = ro.buf;
    spec.rodata_size = ro.len;
    spec.data = NULL;
    spec.data_size = 0;
    spec.bss_size = rt.bss_size;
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

    bool ok = elf64_write_executable(exe_path, &spec, diags);

    free(dbg_lines);
    free(raw_lines);
    free(dbg_vars);
    free(syms);
    free(fn_start_offs);
    free(fn_end_offs);
    free(fn_labels);
    free(str_ro_offs);
    rodata_free(&ro);
    x64_buf_free(&code);
    return ok;

fail_cleanup:
    free(raw_lines);
    free(dbg_vars);
    free(syms);
    free(fn_start_offs);
    free(fn_end_offs);
    free(fn_labels);
    free(str_ro_offs);
    rodata_free(&ro);
    x64_buf_free(&code);
    return false;
}
