#include "codegen_x86_64.h"
#include "mem.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int operand_offset(const IRFunction *fn, const IROperand *op) {
    if (op->kind == OP_VAR) {
        return -8 * (op->as.var.slot_id + 1);
    }
    if (op->kind == OP_TEMP) {
        return -8 * (fn->local_count + op->as.temp_id + 1);
    }
    return 0;
}

static void emit_load_reg(FILE *out, const IRFunction *fn, const IROperand *op, const char *reg) {
    switch (op->kind) {
        case OP_NONE:
            fprintf(out, "    xorq %%%s, %%%s\n", reg, reg);
            break;
        case OP_IMM_I64:
            if (op->as.imm_i64 == 0) {
                fprintf(out, "    xorq %%%s, %%%s\n", reg, reg);
            } else if (op->as.imm_i64 >= INT32_MIN && op->as.imm_i64 <= INT32_MAX) {
                fprintf(out, "    movq $%" PRId64 ", %%%s\n", op->as.imm_i64, reg);
            } else {
                fprintf(out, "    movabsq $%" PRId64 ", %%%s\n", op->as.imm_i64, reg);
            }
            break;
        case OP_IMM_F64: {
            if (op->type == IR_TY_F32) {
                float fv = (float)op->as.imm_f64;
                uint32_t bits32 = 0;
                memcpy(&bits32, &fv, sizeof(bits32));
                if (bits32 == 0) {
                    fprintf(out, "    xorq %%%s, %%%s\n", reg, reg);
                } else {
                    fprintf(out, "    movabsq $0x%08x, %%%s\n", bits32, reg);
                }
            } else {
                uint64_t bits = 0;
                memcpy(&bits, &op->as.imm_f64, sizeof(bits));
                if (bits == 0) {
                    fprintf(out, "    xorq %%%s, %%%s\n", reg, reg);
                } else {
                    fprintf(out, "    movabsq $0x%016" PRIx64 ", %%%s\n", bits, reg);
                }
            }
            break;
        }
        case OP_IMM_STR:
            fprintf(out, "    leaq .L_str_%zu(%%rip), %%%s\n", op->as.str_id, reg);
            break;
        case OP_VAR:
        case OP_TEMP: {
            int off = operand_offset(fn, op);
            fprintf(out, "    movq %d(%%rbp), %%%s\n", off, reg);
            break;
        }
    }
}

static void emit_normalize_int_rax(FILE *out, IRType ty) {
    switch (ty) {
        case IR_TY_I8:  fprintf(out, "    movsbq %%al, %%rax\n"); break;
        case IR_TY_U8:  fprintf(out, "    movzbq %%al, %%rax\n"); break;
        case IR_TY_I16: fprintf(out, "    movswq %%ax, %%rax\n"); break;
        case IR_TY_U16: fprintf(out, "    movzwq %%ax, %%rax\n"); break;
        case IR_TY_I32: fprintf(out, "    movslq %%eax, %%rax\n"); break;
        case IR_TY_U32: fprintf(out, "    movl %%eax, %%eax\n"); break;
        default: break;
    }
}

static void emit_store_reg(FILE *out, const IRFunction *fn, const IROperand *dest, const char *reg) {
    if (dest->kind != OP_VAR && dest->kind != OP_TEMP) return;
    int off = operand_offset(fn, dest);
    fprintf(out, "    movq %%%s, %d(%%rbp)\n", reg, off);
}

static void emit_to_str_rax(FILE *out, const IRFunction *fn, const IROperand *op) {
    switch (op->type) {
        case IR_TY_STR:
        case IR_TY_CHAR:
            emit_load_reg(out, fn, op, "rax");
            break;
        case IR_TY_F32:
            emit_load_reg(out, fn, op, "rax");
            fprintf(out, "    movd %%eax, %%xmm0\n");
            fprintf(out, "    cvtss2sd %%xmm0, %%xmm0\n");
            fprintf(out, "    call aksum_rt_f64_to_str\n");
            break;
        case IR_TY_F64:
            emit_load_reg(out, fn, op, "rax");
            fprintf(out, "    movq %%rax, %%xmm0\n");
            fprintf(out, "    call aksum_rt_f64_to_str\n");
            break;
        case IR_TY_U64:
            emit_load_reg(out, fn, op, "rdi");
            fprintf(out, "    call aksum_rt_u64_to_str\n");
            break;
        case IR_TY_BOOL:
            emit_load_reg(out, fn, op, "rdi");
            fprintf(out, "    call aksum_rt_bool_to_str\n");
            break;
        default:
            emit_load_reg(out, fn, op, "rdi");
            fprintf(out, "    call aksum_rt_i64_to_str\n");
            break;
    }
}

static void emit_escaped_asciz(FILE *out, const char *s) {
    fprintf(out, "    .byte ");
    const unsigned char *p = (const unsigned char *)(s ? s : "");
    for (size_t i = 0; p[i] != '\0'; i++) {
        fprintf(out, "0x%02x, ", (unsigned int)p[i]);
    }
    fprintf(out, "0x00\n");
}

static const char *arg_regs[6] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};

static void emit_function(FILE *out, const IRFunction *fn, size_t fn_idx) {
    int scratch0_off = -8 * (fn->local_count + fn->temp_count + 1);
    int scratch1_off = -8 * (fn->local_count + fn->temp_count + 2);
    int raw_bytes = (fn->local_count + fn->temp_count + 2) * 8;
    int frame_size = ((raw_bytes + 15) / 16) * 16;
    if (frame_size < 16) frame_size = 16;

    fprintf(out, ".globl %s\n", fn->asm_name);
    fprintf(out, ".type %s, @function\n", fn->asm_name);
    fprintf(out, "%s:\n", fn->asm_name);
    fprintf(out, "    pushq %%rbp\n");
    fprintf(out, "    movq %%rsp, %%rbp\n");
    fprintf(out, "    subq $%d, %%rsp\n", frame_size);

    /* Spill incoming parameters to their variable stack slots */
    for (int i = 0; i < fn->param_count; i++) {
        int slot_off = -8 * (fn->param_slots[i] + 1);
        if (i < 6) {
            fprintf(out, "    movq %%%s, %d(%%rbp)\n", arg_regs[i], slot_off);
        } else {
            int stack_off = 16 + (i - 6) * 8;
            fprintf(out, "    movq %d(%%rbp), %%rax\n", stack_off);
            fprintf(out, "    movq %%rax, %d(%%rbp)\n", slot_off);
        }
    }

    IROperand *pending_args = NULL;
    int pending_count = 0;
    int pending_cap = 0;

    for (size_t b = 0; b < fn->block_count; b++) {
        const IRBasicBlock *bb = &fn->blocks[b];
        fprintf(out, ".Lbb_%zu_%zu:\n", fn_idx, b);

        for (size_t k = 0; k < bb->inst_count; k++) {
            const IRInst *ins = &bb->insts[k];
            switch (ins->opcode) {
                case IR_MOV:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_ADD:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    addq %%rcx, %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_SUB:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    subq %%rcx, %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_MUL:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    imulq %%rcx, %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_DIV:
                case IR_MOD: {
                    emit_load_reg(out, fn, &ins->src2, "rdi");
                    fprintf(out, "    movq $%zu, %%rsi\n", ins->line);
                    fprintf(out, "    movq $%zu, %%rdx\n", ins->column);
                    fprintf(out, "    call aksum_rt_div_check\n");

                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    cqto\n");
                    fprintf(out, "    idivq %%rcx\n");
                    if (ins->opcode == IR_MOD) fprintf(out, "    movq %%rdx, %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_UDIV:
                case IR_UMOD: {
                    emit_load_reg(out, fn, &ins->src2, "rdi");
                    fprintf(out, "    movq $%zu, %%rsi\n", ins->line);
                    fprintf(out, "    movq $%zu, %%rdx\n", ins->column);
                    fprintf(out, "    call aksum_rt_div_check\n");

                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    xorl %%edx, %%edx\n");
                    fprintf(out, "    divq %%rcx\n");
                    if (ins->opcode == IR_UMOD) fprintf(out, "    movq %%rdx, %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_FADD:
                case IR_FSUB:
                case IR_FMUL:
                case IR_FDIV: {
                    bool is_f32 = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32);
                    const char *op = is_f32
                        ? (ins->opcode == IR_FADD ? "addss" : ins->opcode == IR_FSUB ? "subss" : ins->opcode == IR_FMUL ? "mulss" : "divss")
                        : (ins->opcode == IR_FADD ? "addsd" : ins->opcode == IR_FSUB ? "subsd" : ins->opcode == IR_FMUL ? "mulsd" : "divsd");
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    fprintf(out, is_f32 ? "    movd %%eax, %%xmm0\n" : "    movq %%rax, %%xmm0\n");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, is_f32 ? "    movd %%ecx, %%xmm1\n" : "    movq %%rcx, %%xmm1\n");
                    fprintf(out, "    %s %%xmm1, %%xmm0\n", op);
                    fprintf(out, is_f32 ? "    movd %%xmm0, %%eax\n" : "    movq %%xmm0, %%rax\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_BIT_AND:
                case IR_BIT_OR:
                case IR_BIT_XOR: {
                    const char *op = ins->opcode == IR_BIT_AND ? "andq"
                                   : ins->opcode == IR_BIT_OR  ? "orq"
                                                               : "xorq";
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    %s %%rcx, %%rax\n", op);
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_SHL:
                case IR_SHR:
                case IR_USHR: {
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    %s %%cl, %%rax\n",
                            ins->opcode == IR_SHL ? "shlq" : ins->opcode == IR_USHR ? "shrq" : "sarq");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_EQ:
                case IR_NEQ:
                    if (ins->src1.type == IR_TY_STR || ins->src2.type == IR_TY_STR ||
                        ins->src1.type == IR_TY_CHAR || ins->src2.type == IR_TY_CHAR) {
                        emit_load_reg(out, fn, &ins->src1, "rdi");
                        emit_load_reg(out, fn, &ins->src2, "rsi");
                        fprintf(out, "    call aksum_rt_str_eq\n");
                        if (ins->opcode == IR_NEQ) {
                            fprintf(out, "    xorq $1, %%rax\n");
                        }
                        emit_store_reg(out, fn, &ins->dest, "rax");
                        break;
                    }
                    /* fallthrough to integer comparison */
                    /* FALLTHROUGH */
                case IR_LT:
                case IR_LTE:
                case IR_GT:
                case IR_GTE:
                case IR_ULT:
                case IR_ULTE:
                case IR_UGT:
                case IR_UGTE: {
                    const char *cc = "sete";
                    switch (ins->opcode) {
                        case IR_EQ:   cc = "sete"; break;
                        case IR_NEQ:  cc = "setne"; break;
                        case IR_LT:   cc = "setl"; break;
                        case IR_LTE:  cc = "setle"; break;
                        case IR_GT:   cc = "setg"; break;
                        case IR_GTE:  cc = "setge"; break;
                        case IR_ULT:  cc = "setb"; break;
                        case IR_ULTE: cc = "setbe"; break;
                        case IR_UGT:  cc = "seta"; break;
                        case IR_UGTE: cc = "setae"; break;
                        default: break;
                    }
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, "    cmpq %%rcx, %%rax\n");
                    fprintf(out, "    %s %%al\n", cc);
                    fprintf(out, "    movzbq %%al, %%rax\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_FEQ:
                case IR_FNEQ:
                case IR_FLT:
                case IR_FLTE:
                case IR_FGT:
                case IR_FGTE: {
                    bool is_f32 = (ins->src1.type == IR_TY_F32 || ins->src2.type == IR_TY_F32);
                    const char *ucmp = is_f32 ? "ucomiss" : "ucomisd";
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    fprintf(out, is_f32 ? "    movd %%eax, %%xmm0\n" : "    movq %%rax, %%xmm0\n");
                    emit_load_reg(out, fn, &ins->src2, "rcx");
                    fprintf(out, is_f32 ? "    movd %%ecx, %%xmm1\n" : "    movq %%rcx, %%xmm1\n");
                    if (ins->opcode == IR_FLT || ins->opcode == IR_FLTE) {
                        fprintf(out, "    %s %%xmm0, %%xmm1\n", ucmp);
                        fprintf(out, "    %s %%al\n", ins->opcode == IR_FLT ? "seta" : "setae");
                    } else if (ins->opcode == IR_FGT || ins->opcode == IR_FGTE) {
                        fprintf(out, "    %s %%xmm1, %%xmm0\n", ucmp);
                        fprintf(out, "    %s %%al\n", ins->opcode == IR_FGT ? "seta" : "setae");
                    } else if (ins->opcode == IR_FEQ) {
                        fprintf(out, "    %s %%xmm1, %%xmm0\n", ucmp);
                        fprintf(out, "    sete %%al\n");
                        fprintf(out, "    setnp %%cl\n");
                        fprintf(out, "    andb %%cl, %%al\n");
                    } else {
                        fprintf(out, "    %s %%xmm1, %%xmm0\n", ucmp);
                        fprintf(out, "    setne %%al\n");
                        fprintf(out, "    setp %%cl\n");
                        fprintf(out, "    orb %%cl, %%al\n");
                    }
                    fprintf(out, "    movzbq %%al, %%rax\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_NEG:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    fprintf(out, "    negq %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_FNEG:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    if (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) {
                        fprintf(out, "    xorl $0x80000000, %%eax\n");
                    } else {
                        fprintf(out, "    movabsq $0x8000000000000000, %%rcx\n");
                        fprintf(out, "    xorq %%rcx, %%rax\n");
                    }
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_NOT:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    fprintf(out, "    cmpq $0, %%rax\n");
                    fprintf(out, "    sete %%al\n");
                    fprintf(out, "    movzbq %%al, %%rax\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_BIT_NOT:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    fprintf(out, "    notq %%rax\n");
                    emit_normalize_int_rax(out, ins->dest.type);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_CAST: {
                    IRType st = ins->src1.type;
                    IRType dt = ins->dest.type;
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    if (st != dt) {
                        if (dt == IR_TY_BOOL) {
                            if (st == IR_TY_F32) {
                                fprintf(out, "    movd %%eax, %%xmm0\n");
                                fprintf(out, "    xorps %%xmm1, %%xmm1\n");
                                fprintf(out, "    ucomiss %%xmm1, %%xmm0\n");
                                fprintf(out, "    setne %%al\n    setp %%cl\n    orb %%cl, %%al\n");
                            } else if (st == IR_TY_F64) {
                                fprintf(out, "    movq %%rax, %%xmm0\n");
                                fprintf(out, "    xorpd %%xmm1, %%xmm1\n");
                                fprintf(out, "    ucomisd %%xmm1, %%xmm0\n");
                                fprintf(out, "    setne %%al\n    setp %%cl\n    orb %%cl, %%al\n");
                            } else {
                                fprintf(out, "    cmpq $0, %%rax\n    setne %%al\n");
                            }
                            fprintf(out, "    movzbq %%al, %%rax\n");
                        } else if (dt == IR_TY_F32 || dt == IR_TY_F64) {
                            if (st == IR_TY_F32 && dt == IR_TY_F64) {
                                fprintf(out, "    movd %%eax, %%xmm0\n    cvtss2sd %%xmm0, %%xmm0\n    movq %%xmm0, %%rax\n");
                            } else if (st == IR_TY_F64 && dt == IR_TY_F32) {
                                fprintf(out, "    movq %%rax, %%xmm0\n    cvtsd2ss %%xmm0, %%xmm0\n    movd %%xmm0, %%eax\n");
                            } else if (st == IR_TY_U64) {
                                fprintf(out, "    testq %%rax, %%rax\n    js .Lcast_big_%zu_%zu_%zu\n", fn_idx, b, k);
                                fprintf(out, "    %s %%rax, %%xmm0\n    jmp .Lcast_done_%zu_%zu_%zu\n",
                                        dt == IR_TY_F32 ? "cvtsi2ssq" : "cvtsi2sdq", fn_idx, b, k);
                                fprintf(out, ".Lcast_big_%zu_%zu_%zu:\n", fn_idx, b, k);
                                fprintf(out, "    movq %%rax, %%rdx\n    shrq $1, %%rax\n    andl $1, %%edx\n    orq %%rdx, %%rax\n");
                                if (dt == IR_TY_F32) fprintf(out, "    cvtsi2ssq %%rax, %%xmm0\n    addss %%xmm0, %%xmm0\n");
                                else fprintf(out, "    cvtsi2sdq %%rax, %%xmm0\n    addsd %%xmm0, %%xmm0\n");
                                fprintf(out, ".Lcast_done_%zu_%zu_%zu:\n", fn_idx, b, k);
                                fprintf(out, dt == IR_TY_F32 ? "    movd %%xmm0, %%eax\n" : "    movq %%xmm0, %%rax\n");
                            } else {
                                if (dt == IR_TY_F32) fprintf(out, "    cvtsi2ssq %%rax, %%xmm0\n    movd %%xmm0, %%eax\n");
                                else fprintf(out, "    cvtsi2sdq %%rax, %%xmm0\n    movq %%xmm0, %%rax\n");
                            }
                        } else {
                            if (st == IR_TY_F32) fprintf(out, "    movd %%eax, %%xmm0\n    cvttss2siq %%xmm0, %%rax\n");
                            else if (st == IR_TY_F64) fprintf(out, "    movq %%rax, %%xmm0\n    cvttsd2siq %%xmm0, %%rax\n");
                            emit_normalize_int_rax(out, dt);
                        }
                    }
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_STR_CONCAT:
                    emit_to_str_rax(out, fn, &ins->src1);
                    fprintf(out, "    movq %%rax, %d(%%rbp)\n", scratch0_off);
                    emit_to_str_rax(out, fn, &ins->src2);
                    fprintf(out, "    movq %%rax, %d(%%rbp)\n", scratch1_off);
                    fprintf(out, "    movq %d(%%rbp), %%rdi\n", scratch0_off);
                    fprintf(out, "    movq %d(%%rbp), %%rsi\n", scratch1_off);
                    fprintf(out, "    call aksum_rt_str_concat\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_ARRAY_NEW:
                    emit_load_reg(out, fn, &ins->src1, "rdi");
                    emit_load_reg(out, fn, &ins->src2, "rsi");
                    fprintf(out, "    call aksum_rt_array_new\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_ARRAY_PUSH:
                    emit_load_reg(out, fn, &ins->src1, "rdi");
                    emit_load_reg(out, fn, &ins->src2, "rsi");
                    fprintf(out, "    call aksum_rt_array_push\n");
                    break;

                case IR_ARRAY_GET:
                    emit_load_reg(out, fn, &ins->src1, "rdi");
                    emit_load_reg(out, fn, &ins->src2, "rsi");
                    fprintf(out, "    movq $%zu, %%rdx\n", ins->line);
                    fprintf(out, "    movq $%zu, %%rcx\n", ins->column);
                    fprintf(out, "    call aksum_rt_array_get\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_ARRAY_SET:
                    emit_load_reg(out, fn, &ins->dest, "rdi");
                    emit_load_reg(out, fn, &ins->src1, "rsi");
                    emit_load_reg(out, fn, &ins->src2, "rdx");
                    fprintf(out, "    movq $%zu, %%rcx\n", ins->line);
                    fprintf(out, "    movq $%zu, %%r8\n", ins->column);
                    fprintf(out, "    call aksum_rt_array_set\n");
                    break;

                case IR_STRUCT_NEW:
                    emit_load_reg(out, fn, &ins->src1, "rdi");
                    fprintf(out, "    call aksum_rt_struct_new\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_STRUCT_GET:
                    emit_load_reg(out, fn, &ins->src1, "rdi");
                    emit_load_reg(out, fn, &ins->src2, "rsi");
                    fprintf(out, "    call aksum_rt_struct_get\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_STRUCT_SET:
                    emit_load_reg(out, fn, &ins->dest, "rdi");
                    emit_load_reg(out, fn, &ins->src1, "rsi");
                    emit_load_reg(out, fn, &ins->src2, "rdx");
                    fprintf(out, "    call aksum_rt_struct_set\n");
                    break;

                case IR_ADDR_OF:
                    fprintf(out, "    leaq %d(%%rbp), %%rax\n", operand_offset(fn, &ins->src1));
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_LOAD: {
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    int32_t disp = 0;
                    if (ins->src2.kind == OP_IMM_I64 &&
                        ins->src2.as.imm_i64 >= INT32_MIN && ins->src2.as.imm_i64 <= INT32_MAX) {
                        disp = (int32_t)ins->src2.as.imm_i64;
                    } else if (ins->src2.kind != OP_NONE) {
                        emit_load_reg(out, fn, &ins->src2, "rcx");
                        fprintf(out, "    addq %%rcx, %%rax\n");
                    }
                    char addr_buf[32];
                    if (disp == 0) snprintf(addr_buf, sizeof(addr_buf), "(%%rax)");
                    else snprintf(addr_buf, sizeof(addr_buf), "%d(%%rax)", disp);
                    switch (ins->dest.type) {
                        case IR_TY_I8:
                            fprintf(out, "    movsbq %s, %%rax\n", addr_buf);
                            break;
                        case IR_TY_U8:
                        case IR_TY_BOOL:
                            fprintf(out, "    movzbq %s, %%rax\n", addr_buf);
                            break;
                        case IR_TY_I16:
                            fprintf(out, "    movswq %s, %%rax\n", addr_buf);
                            break;
                        case IR_TY_U16:
                            fprintf(out, "    movzwq %s, %%rax\n", addr_buf);
                            break;
                        case IR_TY_I32:
                            fprintf(out, "    movslq %s, %%rax\n", addr_buf);
                            break;
                        case IR_TY_U32:
                        case IR_TY_F32:
                            fprintf(out, "    movl %s, %%eax\n", addr_buf);
                            break;
                        default:
                            fprintf(out, "    movq %s, %%rax\n", addr_buf);
                            break;
                    }
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_STORE: {
                    emit_load_reg(out, fn, &ins->dest, "rdx");
                    int32_t disp = 0;
                    if (ins->src1.kind == OP_IMM_I64 &&
                        ins->src1.as.imm_i64 >= INT32_MIN && ins->src1.as.imm_i64 <= INT32_MAX) {
                        disp = (int32_t)ins->src1.as.imm_i64;
                    } else if (ins->src1.kind != OP_NONE) {
                        emit_load_reg(out, fn, &ins->src1, "rcx");
                        fprintf(out, "    addq %%rcx, %%rdx\n");
                    }
                    emit_load_reg(out, fn, &ins->src2, "rax");
                    char addr_buf[32];
                    if (disp == 0) snprintf(addr_buf, sizeof(addr_buf), "(%%rdx)");
                    else snprintf(addr_buf, sizeof(addr_buf), "%d(%%rdx)", disp);
                    switch (ins->src2.type) {
                        case IR_TY_I8:
                        case IR_TY_U8:
                        case IR_TY_BOOL:
                            fprintf(out, "    movb %%al, %s\n", addr_buf);
                            break;
                        case IR_TY_I16:
                        case IR_TY_U16:
                            fprintf(out, "    movw %%ax, %s\n", addr_buf);
                            break;
                        case IR_TY_I32:
                        case IR_TY_U32:
                        case IR_TY_F32:
                            fprintf(out, "    movl %%eax, %s\n", addr_buf);
                            break;
                        default:
                            fprintf(out, "    movq %%rax, %s\n", addr_buf);
                            break;
                    }
                    break;
                }

                case IR_GLOBAL_GET:
                    fprintf(out, "    movq __ak_globals+%lld(%%rip), %%rax\n",
                            (long long)ins->src1.as.imm_i64 * 8LL);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_GLOBAL_SET:
                    emit_load_reg(out, fn, &ins->src2, "rax");
                    fprintf(out, "    movq %%rax, __ak_globals+%lld(%%rip)\n",
                            (long long)ins->src1.as.imm_i64 * 8LL);
                    break;

                case IR_GLOBAL_ADDR:
                    fprintf(out, "    leaq __ak_globals+%lld(%%rip), %%rax\n",
                            (long long)ins->src1.as.imm_i64 * 8LL);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_STACK_ALLOC: {
                    long long sz = (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 > 0)
                                       ? (long long)ins->src1.as.imm_i64 : 8LL;
                    long long al = (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 > 16)
                                       ? (long long)ins->src2.as.imm_i64 : 16LL;
                    long long alloc_sz = (sz + al - 1LL) & ~(al - 1LL);
                    if (alloc_sz < 16LL) alloc_sz = 16LL;
                    fprintf(out, "    subq $%lld, %%rsp\n", alloc_sz);
                    fprintf(out, "    movq %%rsp, %%rax\n");
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_VLOAD: {
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    int32_t disp = 0;
                    if (ins->src2.kind == OP_IMM_I64 &&
                        ins->src2.as.imm_i64 >= INT32_MIN && ins->src2.as.imm_i64 <= INT32_MAX) {
                        disp = (int32_t)ins->src2.as.imm_i64;
                    } else if (ins->src2.kind != OP_NONE) {
                        emit_load_reg(out, fn, &ins->src2, "rcx");
                        fprintf(out, "    addq %%rcx, %%rax\n");
                    }
                    char addr_buf[32];
                    if (disp == 0) snprintf(addr_buf, sizeof(addr_buf), "(%%rax)");
                    else snprintf(addr_buf, sizeof(addr_buf), "%d(%%rax)", disp);
                    switch (ins->dest.type) {
                        case IR_TY_I8: fprintf(out, "    movsbq %s, %%rax\n", addr_buf); break;
                        case IR_TY_U8:
                        case IR_TY_BOOL: fprintf(out, "    movzbq %s, %%rax\n", addr_buf); break;
                        case IR_TY_I16: fprintf(out, "    movswq %s, %%rax\n", addr_buf); break;
                        case IR_TY_U16: fprintf(out, "    movzwq %s, %%rax\n", addr_buf); break;
                        case IR_TY_I32: fprintf(out, "    movslq %s, %%rax\n", addr_buf); break;
                        case IR_TY_U32:
                        case IR_TY_F32: fprintf(out, "    movl %s, %%eax\n", addr_buf); break;
                        default: fprintf(out, "    movq %s, %%rax\n", addr_buf); break;
                    }
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;
                }

                case IR_VSTORE: {
                    emit_load_reg(out, fn, &ins->dest, "rdx");
                    int32_t disp = 0;
                    if (ins->src1.kind == OP_IMM_I64 &&
                        ins->src1.as.imm_i64 >= INT32_MIN && ins->src1.as.imm_i64 <= INT32_MAX) {
                        disp = (int32_t)ins->src1.as.imm_i64;
                    } else if (ins->src1.kind != OP_NONE) {
                        emit_load_reg(out, fn, &ins->src1, "rcx");
                        fprintf(out, "    addq %%rcx, %%rdx\n");
                    }
                    emit_load_reg(out, fn, &ins->src2, "rax");
                    char addr_buf[32];
                    if (disp == 0) snprintf(addr_buf, sizeof(addr_buf), "(%%rdx)");
                    else snprintf(addr_buf, sizeof(addr_buf), "%d(%%rdx)", disp);
                    switch (ins->src2.type) {
                        case IR_TY_I8:
                        case IR_TY_U8:
                        case IR_TY_BOOL: fprintf(out, "    movb %%al, %s\n", addr_buf); break;
                        case IR_TY_I16:
                        case IR_TY_U16: fprintf(out, "    movw %%ax, %s\n", addr_buf); break;
                        case IR_TY_I32:
                        case IR_TY_U32:
                        case IR_TY_F32: fprintf(out, "    movl %%eax, %s\n", addr_buf); break;
                        default: fprintf(out, "    movq %%rax, %s\n", addr_buf); break;
                    }
                    break;
                }

                case IR_HW_OP: {
                    int use_argc = ins->call_argc < pending_count ? ins->call_argc : pending_count;
                    pending_count -= use_argc;
                    const char *op = ins->call_target ? ins->call_target : "nop";
                    if (strcmp(op, "cli") == 0 || strcmp(op, "sti") == 0 ||
                        strcmp(op, "hlt") == 0 || strcmp(op, "pause") == 0 ||
                        strcmp(op, "nop") == 0 || strcmp(op, "mfence") == 0 ||
                        strcmp(op, "lfence") == 0 || strcmp(op, "sfence") == 0 ||
                        strcmp(op, "wbinvd") == 0 || strcmp(op, "swapgs") == 0 ||
                        strcmp(op, "int3") == 0 || strcmp(op, "ud2") == 0 ||
                        strcmp(op, "iretq") == 0 || strcmp(op, "ret") == 0) {
                        fprintf(out, "    %s\n", op);
                    }
                    if (ins->dest.kind != OP_NONE) {
                        fprintf(out, "    xorl %%eax, %%eax\n");
                        emit_store_reg(out, fn, &ins->dest, "rax");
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
                    int stack_args = pending_count > 6 ? pending_count - 6 : 0;
                    int stack_pad = (stack_args & 1) ? 8 : 0;
                    if (stack_pad > 0) {
                        fprintf(out, "    subq $%d, %%rsp\n", stack_pad);
                    }
                    for (int i = pending_count - 1; i >= 6; i--) {
                        emit_load_reg(out, fn, &pending_args[i], "rax");
                        fprintf(out, "    pushq %%rax\n");
                    }
                    int reg_args = pending_count < 6 ? pending_count : 6;
                    for (int i = 0; i < reg_args; i++) {
                        emit_load_reg(out, fn, &pending_args[i], arg_regs[i]);
                    }
                    fprintf(out, "    xorl %%eax, %%eax\n");
                    fprintf(out, "    call %s\n", ins->call_target);
                    if (stack_args > 0 || stack_pad > 0) {
                        fprintf(out, "    addq $%d, %%rsp\n", stack_args * 8 + stack_pad);
                    }
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    pending_count = 0;
                    break;
                }

                case IR_CALL_INDIRECT: {
                    int stack_args = pending_count > 6 ? pending_count - 6 : 0;
                    int stack_pad = (stack_args & 1) ? 8 : 0;
                    if (stack_pad > 0) {
                        fprintf(out, "    subq $%d, %%rsp\n", stack_pad);
                    }
                    for (int i = pending_count - 1; i >= 6; i--) {
                        emit_load_reg(out, fn, &pending_args[i], "rax");
                        fprintf(out, "    pushq %%rax\n");
                    }
                    int reg_args = pending_count < 6 ? pending_count : 6;
                    for (int i = 0; i < reg_args; i++) {
                        emit_load_reg(out, fn, &pending_args[i], arg_regs[i]);
                    }
                    emit_load_reg(out, fn, &ins->src1, "r11");
                    fprintf(out, "    xorl %%eax, %%eax\n");
                    fprintf(out, "    call *%%r11\n");
                    if (stack_args > 0 || stack_pad > 0) {
                        fprintf(out, "    addq $%d, %%rsp\n", stack_args * 8 + stack_pad);
                    }
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    pending_count = 0;
                    break;
                }

                case IR_FN_ADDR:
                    fprintf(out, "    leaq %s(%%rip), %%rax\n", ins->call_target);
                    emit_store_reg(out, fn, &ins->dest, "rax");
                    break;

                case IR_PRINT_VAL:
                    switch (ins->src1.type) {
                        case IR_TY_F32:
                            emit_load_reg(out, fn, &ins->src1, "rax");
                            fprintf(out, "    movd %%eax, %%xmm0\n");
                            fprintf(out, "    cvtss2sd %%xmm0, %%xmm0\n");
                            fprintf(out, "    call aksum_rt_print_f64\n");
                            break;
                        case IR_TY_F64:
                            emit_load_reg(out, fn, &ins->src1, "rax");
                            fprintf(out, "    movq %%rax, %%xmm0\n");
                            fprintf(out, "    call aksum_rt_print_f64\n");
                            break;
                        case IR_TY_U64:
                            emit_load_reg(out, fn, &ins->src1, "rdi");
                            fprintf(out, "    call aksum_rt_print_u64\n");
                            break;
                        case IR_TY_BOOL:
                            emit_load_reg(out, fn, &ins->src1, "rdi");
                            fprintf(out, "    call aksum_rt_print_bool\n");
                            break;
                        case IR_TY_STR:
                            emit_load_reg(out, fn, &ins->src1, "rdi");
                            fprintf(out, "    call aksum_rt_print_str\n");
                            break;
                        case IR_TY_CHAR:
                            emit_load_reg(out, fn, &ins->src1, "rdi");
                            fprintf(out, "    call aksum_rt_print_char\n");
                            break;
                        case IR_TY_ARRAY:
                            emit_load_reg(out, fn, &ins->src1, "rdi");
                            fprintf(out, "    call aksum_rt_print_array\n");
                            break;
                        default:
                            emit_load_reg(out, fn, &ins->src1, "rdi");
                            fprintf(out, "    call aksum_rt_print_i64\n");
                            break;
                    }
                    break;

                case IR_PRINT_SPACE:
                    fprintf(out, "    call aksum_rt_print_space\n");
                    break;

                case IR_PRINT_NL:
                    fprintf(out, "    call aksum_rt_print_nl\n");
                    break;

                case IR_JMP:
                    fprintf(out, "    jmp .Lbb_%zu_%zu\n", fn_idx, ins->target_bb);
                    break;

                case IR_BR:
                    emit_load_reg(out, fn, &ins->src1, "rax");
                    fprintf(out, "    cmpq $0, %%rax\n");
                    fprintf(out, "    jne .Lbb_%zu_%zu\n", fn_idx, ins->target_bb);
                    fprintf(out, "    jmp .Lbb_%zu_%zu\n", fn_idx, ins->false_bb);
                    break;

                case IR_RET:
                    if (ins->src1.kind != OP_NONE) {
                        emit_load_reg(out, fn, &ins->src1, "rax");
                    } else {
                        fprintf(out, "    xorl %%eax, %%eax\n");
                    }
                    fprintf(out, "    jmp .Lfn_ret_%zu\n", fn_idx);
                    break;

                case IR_PHI:
                    break;
            }
        }
    }

    free(pending_args);

    fprintf(out, ".Lfn_ret_%zu:\n", fn_idx);
    fprintf(out, "    leave\n");
    fprintf(out, "    ret\n");
    fprintf(out, ".size %s, .-%s\n\n", fn->asm_name, fn->asm_name);
}

bool codegen_x86_64_emit(const IRModule *mod, const char *asm_path, DiagList *diags) {
    if (!mod || !asm_path) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid codegen input");
        return false;
    }
    FILE *out = fopen(asm_path, "wb");
    if (!out) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Could not open assembly output path '%s'", asm_path);
        return false;
    }

    fprintf(out, "# AKSUM Native x86-64 Assembly (System V AMD64 ABI)\n");
    fprintf(out, ".section .rodata\n");
    for (size_t i = 0; i < mod->string_count; i++) {
        fprintf(out, ".L_str_%zu:\n", i);
        emit_escaped_asciz(out, mod->strings[i]);
    }
    if (mod->global_count > 0) {
        fprintf(out, "\n.section .bss\n.align 8\n__ak_globals:\n    .zero %zu\n",
                mod->global_count * 8u);
    }
    fprintf(out, "\n.section .text\n");

    bool has_entry = false;
    for (size_t f = 0; f < mod->function_count; f++) {
        if (strcmp(mod->functions[f].asm_name, "aksum_entry") == 0) {
            has_entry = true;
        }
        emit_function(out, &mod->functions[f], f);
    }

    /* Emit C-ABI main() wrapper that initializes runtime, executes aksum_entry,
       cleans up all tracked heap allocations, and forwards the exit status. */
    fprintf(out, ".globl main\n");
    fprintf(out, ".type main, @function\n");
    fprintf(out, "main:\n");
    fprintf(out, "    pushq %%rbp\n");
    fprintf(out, "    movq %%rsp, %%rbp\n");
    fprintf(out, "    subq $16, %%rsp\n");
    fprintf(out, "    call aksum_rt_init\n");
    if (has_entry) {
        fprintf(out, "    call aksum_entry\n");
        fprintf(out, "    movq %%rax, -8(%%rbp)\n");
    } else {
        fprintf(out, "    movq $0, -8(%%rbp)\n");
    }
    fprintf(out, "    call aksum_rt_shutdown\n");
    fprintf(out, "    movq -8(%%rbp), %%rax\n");
    fprintf(out, "    leave\n");
    fprintf(out, "    ret\n");
    fprintf(out, ".size main, .-main\n\n");

    fprintf(out, ".section .note.GNU-stack,\"\",@progbits\n");

    if (ferror(out) != 0) {
        fclose(out);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed while writing assembly output '%s'", asm_path);
        return false;
    }
    fclose(out);
    return true;
}
