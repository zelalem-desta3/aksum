#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "mem.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} LlvmBuf;

static void lb_append(LlvmBuf *b, const char *s, size_t n) {
    if (n == 0) return;
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap == 0 ? 4096 : b->cap * 2;
        while (nc < b->len + n + 1) nc *= 2;
        b->buf = (char *)ak_realloc(b->buf, nc);
        b->cap = nc;
    }
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
}

static void lb_printf(LlvmBuf *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n < sizeof(tmp)) {
        lb_append(b, tmp, (size_t)n);
    } else {
        char *big = (char *)ak_malloc((size_t)n + 1);
        va_start(ap, fmt);
        vsnprintf(big, (size_t)n + 1, fmt, ap);
        va_end(ap);
        lb_append(b, big, (size_t)n);
        free(big);
    }
}

const char *aksum_target_name(AksumTargetArch target) {
    switch (target) {
        case AK_TARGET_X86_64_LINUX: return "x86_64-linux";
        case AK_TARGET_LLVM_IR: return "llvm-ir";
        case AK_TARGET_AARCH64_EXPERIMENTAL: return "aarch64-linux-experimental";
        case AK_TARGET_AARCH64_LINUX: return "aarch64-linux-gnu";
    }
    return "unknown";
}

const char *aksum_backend_name(AksumBackendKind backend) {
    return backend == AK_BACKEND_LLVM ? "llvm" : "native";
}

bool aksum_resolve_target(const char *triple_or_alias, AksumTargetInfo *out) {
    if (!out) return false;
    if (!triple_or_alias || !triple_or_alias[0] ||
        strcmp(triple_or_alias, "x86_64") == 0 ||
        strcmp(triple_or_alias, "x86_64-linux") == 0 ||
        strcmp(triple_or_alias, "x86_64-linux-gnu") == 0 ||
        strcmp(triple_or_alias, "x86_64-unknown-linux-gnu") == 0) {
        out->arch = AK_TARGET_X86_64_LINUX;
        out->canonical_triple = "x86_64-linux-gnu";
        out->llvm_triple = "x86_64-unknown-linux-gnu";
        out->llvm_datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128";
        out->pointer_size = 8;
        out->native_supported = true;
        return true;
    }
    if (strcmp(triple_or_alias, "aarch64-linux") == 0 ||
        strcmp(triple_or_alias, "aarch64-linux-gnu") == 0 ||
        strcmp(triple_or_alias, "aarch64-unknown-linux-gnu") == 0 ||
        strcmp(triple_or_alias, "arm64-linux") == 0 ||
        strcmp(triple_or_alias, "arm64-linux-gnu") == 0 ||
        strcmp(triple_or_alias, "aarch64") == 0) {
        out->arch = AK_TARGET_AARCH64_LINUX;
        out->canonical_triple = "aarch64-linux-gnu";
        out->llvm_triple = "aarch64-unknown-linux-gnu";
        out->llvm_datalayout = "e-m:e-i8:8:32-i16:16:32-i64:64-i128:128-n32:64-S128";
        out->pointer_size = 8;
        out->native_supported = true;
        return true;
    }
    if (strcmp(triple_or_alias, "llvm-ir") == 0) {
        out->arch = AK_TARGET_LLVM_IR;
        out->canonical_triple = "x86_64-unknown-linux-gnu";
        out->llvm_triple = "x86_64-unknown-linux-gnu";
        out->llvm_datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128";
        out->pointer_size = 8;
        out->native_supported = false;
        return true;
    }
    return false;
}

static const char *llvm_ty(IRType t) {
    switch (t) {
        case IR_TY_VOID: return "void";
        case IR_TY_I8:
        case IR_TY_U8:
        case IR_TY_BOOL: return "i8";
        case IR_TY_I16:
        case IR_TY_U16: return "i16";
        case IR_TY_I32:
        case IR_TY_U32:
        case IR_TY_CHAR: return "i32";
        case IR_TY_F32: return "float";
        case IR_TY_F64: return "double";
        case IR_TY_STR:
        case IR_TY_PTR: return "ptr";
        default: return "i64";
    }
}

static bool ir_is_unsigned(IRType t) {
    return t == IR_TY_U8 || t == IR_TY_U16 || t == IR_TY_U32 || t == IR_TY_U64;
}

static bool ir_is_float(IRType t) {
    return t == IR_TY_F32 || t == IR_TY_F64;
}

static void emit_c_escaped_bytes(LlvmBuf *b, const char *s, size_t len) {
    lb_append(b, "c\"", 2);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 32 && c < 127 && c != '"' && c != '\\') {
            lb_append(b, (const char *)&c, 1);
        } else {
            lb_printf(b, "\\%02X", (unsigned)c);
        }
    }
    lb_printf(b, "\\00\"");
}

static void emit_load_op_i64(LlvmBuf *b, const IRModule *mod, const IROperand *op,
                              int *ssa_seq, char *out_reg, size_t out_sz) {
    switch (op->kind) {
        case OP_IMM_I64:
            snprintf(out_reg, out_sz, "%lld", (long long)op->as.imm_i64);
            return;
        case OP_IMM_F64: {
            if (op->type == IR_TY_F32) {
                float fv = (float)op->as.imm_f64;
                uint32_t bits32 = 0;
                memcpy(&bits32, &fv, 4);
                snprintf(out_reg, out_sz, "%llu", (unsigned long long)bits32);
            } else {
                uint64_t bits = 0;
                memcpy(&bits, &op->as.imm_f64, 8);
                snprintf(out_reg, out_sz, "%llu", (unsigned long long)bits);
            }
            return;
        }
        case OP_IMM_STR: {
            size_t slen = strlen(mod->strings[op->as.str_id]) + 1;
            int r = (*ssa_seq)++;
            lb_printf(b, "  %%v%d = ptrtoint ptr getelementptr inbounds ([%zu x i8], ptr @.str.%zu, i64 0, i64 0) to i64\n",
                      r, slen, op->as.str_id);
            snprintf(out_reg, out_sz, "%%v%d", r);
            return;
        }
        case OP_TEMP: {
            int r = (*ssa_seq)++;
            lb_printf(b, "  %%v%d = load i64, ptr %%t.%d, align 8\n", r, op->as.temp_id);
            snprintf(out_reg, out_sz, "%%v%d", r);
            return;
        }
        case OP_VAR: {
            int r = (*ssa_seq)++;
            lb_printf(b, "  %%v%d = load i64, ptr %%l.%d, align 8\n", r, op->as.var.slot_id);
            snprintf(out_reg, out_sz, "%%v%d", r);
            return;
        }
        case OP_NONE:
            snprintf(out_reg, out_sz, "0");
            return;
    }
    snprintf(out_reg, out_sz, "0");
}

static void emit_load_op_fp(LlvmBuf *b, const IRModule *mod, const IROperand *op,
                             IRType fp_ty, int *ssa_seq, char *out_reg, size_t out_sz) {
    char raw[64];
    emit_load_op_i64(b, mod, op, ssa_seq, raw, sizeof(raw));
    if (fp_ty == IR_TY_F32) {
        int tr = (*ssa_seq)++;
        int fr = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = trunc i64 %s to i32\n", tr, raw);
        lb_printf(b, "  %%v%d = bitcast i32 %%v%d to float\n", fr, tr);
        snprintf(out_reg, out_sz, "%%v%d", fr);
    } else {
        int fr = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = bitcast i64 %s to double\n", fr, raw);
        snprintf(out_reg, out_sz, "%%v%d", fr);
    }
}

static void emit_store_op_i64(LlvmBuf *b, const IROperand *dest, const char *val_reg) {
    if (dest->kind == OP_TEMP) {
        lb_printf(b, "  store i64 %s, ptr %%t.%d, align 8\n", val_reg, dest->as.temp_id);
    } else if (dest->kind == OP_VAR) {
        lb_printf(b, "  store i64 %s, ptr %%l.%d, align 8\n", val_reg, dest->as.var.slot_id);
    }
}

static void emit_store_op_fp(LlvmBuf *b, const IROperand *dest, IRType fp_ty,
                             const char *fp_reg, int *ssa_seq) {
    if (fp_ty == IR_TY_F32) {
        int ir = (*ssa_seq)++;
        int zr = (*ssa_seq)++;
        char rd[64];
        lb_printf(b, "  %%v%d = bitcast float %s to i32\n", ir, fp_reg);
        lb_printf(b, "  %%v%d = zext i32 %%v%d to i64\n", zr, ir);
        snprintf(rd, sizeof(rd), "%%v%d", zr);
        emit_store_op_i64(b, dest, rd);
    } else {
        int ir = (*ssa_seq)++;
        char rd[64];
        lb_printf(b, "  %%v%d = bitcast double %s to i64\n", ir, fp_reg);
        snprintf(rd, sizeof(rd), "%%v%d", ir);
        emit_store_op_i64(b, dest, rd);
    }
}

bool codegen_llvm_emit_string_for_target(const IRModule *mod, AksumTargetArch target,
                                         char **out_text, size_t *out_len, DiagList *diags) {
    if (!mod || !out_text) return false;
    if (!ir_verify(mod, diags)) return false;

    AksumTargetInfo tinfo = {0};
    if (target == AK_TARGET_AARCH64_LINUX || target == AK_TARGET_AARCH64_EXPERIMENTAL) {
        aksum_resolve_target("aarch64-linux-gnu", &tinfo);
    } else {
        aksum_resolve_target("x86_64-linux-gnu", &tinfo);
    }

    LlvmBuf b = {0};
    lb_printf(&b, "; Generated by AKSUM 2.2 LLVM IR Backend\n");
    lb_printf(&b, "target datalayout = \"%s\"\n", tinfo.llvm_datalayout);
    lb_printf(&b, "target triple = \"%s\"\n\n", tinfo.llvm_triple);

    for (size_t i = 0; i < mod->string_count; i++) {
        const char *s = mod->strings[i] ? mod->strings[i] : "";
        size_t slen = strlen(s) + 1;
        lb_printf(&b, "@.str.%zu = private unnamed_addr constant [%zu x i8] ", i, slen);
        emit_c_escaped_bytes(&b, s, slen - 1);
        lb_printf(&b, ", align 1\n");
    }
    if (mod->string_count > 0) lb_printf(&b, "\n");

    /* Runtime helper declarations */
    lb_printf(&b, "declare void @aksum_rt_print_i64(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_u64(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_f64(double)\n");
    lb_printf(&b, "declare void @aksum_rt_print_bool(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_char(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_str(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_nl()\n");
    lb_printf(&b, "declare void @aksum_rt_print_space()\n");
    lb_printf(&b, "declare i64 @aksum_rt_str_concat(i64, i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_array_new(i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_array_push(i64, i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_array_get(i64, i64, i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_array_set(i64, i64, i64, i64, i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_struct_new(i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_struct_get(i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_struct_set(i64, i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_array(i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_str_len(i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_syscall6(i64, i64, i64, i64, i64, i64, i64)\n");

    for (size_t i = 0; i < mod->extern_fn_count; i++) {
        const IRExternFn *ef = &mod->extern_fns[i];
        lb_printf(&b, "declare %s @%s(", llvm_ty(ef->return_type), ef->name);
        for (int p = 0; p < ef->param_count; p++) {
            lb_printf(&b, "%s%s", p > 0 ? ", " : "", llvm_ty(ef->param_types[p]));
        }
        if (ef->is_variadic) lb_printf(&b, "%s...", ef->param_count > 0 ? ", " : "");
        lb_printf(&b, ")\n");
    }

    /* Auto-declare any remaining IR_CALL / IR_FN_ADDR runtime helpers used in the module */
    static const char *const predecl_syms[] = {
        "aksum_rt_print_i64", "aksum_rt_print_u64", "aksum_rt_print_f64",
        "aksum_rt_print_bool", "aksum_rt_print_char", "aksum_rt_print_str",
        "aksum_rt_print_nl", "aksum_rt_print_space", "aksum_rt_str_concat",
        "aksum_rt_array_new", "aksum_rt_array_push", "aksum_rt_array_get",
        "aksum_rt_array_set", "aksum_rt_struct_new", "aksum_rt_struct_get",
        "aksum_rt_struct_set", "aksum_rt_print_array", "aksum_rt_str_len",
        "aksum_rt_syscall6", NULL
    };
    const char *extra_decl[128];
    int extra_decl_argc[128];
    bool extra_decl_void[128];
    size_t extra_decl_cnt = 0;
    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if ((ins->opcode != IR_CALL && ins->opcode != IR_FN_ADDR) || !ins->call_target) continue;
                const char *sym = ins->call_target;
                bool known = false;
                for (int p = 0; predecl_syms[p]; p++) {
                    if (strcmp(predecl_syms[p], sym) == 0) { known = true; break; }
                }
                for (size_t e = 0; !known && e < mod->extern_fn_count; e++) {
                    if (mod->extern_fns[e].name && strcmp(mod->extern_fns[e].name, sym) == 0) known = true;
                }
                for (size_t mf = 0; !known && mf < mod->function_count; mf++) {
                    const IRFunction *mfn = &mod->functions[mf];
                    const char *mname = mfn->export_name ? mfn->export_name : (mfn->asm_name ? mfn->asm_name : mfn->name);
                    if (mname && strcmp(mname, sym) == 0) known = true;
                    if (mfn->asm_name && strcmp(mfn->asm_name, sym) == 0) known = true;
                }
                for (size_t x = 0; !known && x < extra_decl_cnt; x++) {
                    if (strcmp(extra_decl[x], sym) == 0) known = true;
                }
                if (!known && extra_decl_cnt < 128) {
                    extra_decl[extra_decl_cnt] = sym;
                    extra_decl_argc[extra_decl_cnt] = ins->opcode == IR_CALL ? ins->call_argc : 0;
                    extra_decl_void[extra_decl_cnt] = (ins->opcode == IR_CALL && ins->dest.kind == OP_NONE);
                    extra_decl_cnt++;
                }
            }
        }
    }
    for (size_t x = 0; x < extra_decl_cnt; x++) {
        lb_printf(&b, "declare %s @%s(", extra_decl_void[x] ? "void" : "i64", extra_decl[x]);
        for (int a = 0; a < extra_decl_argc[x]; a++) {
            lb_printf(&b, "%si64", a > 0 ? ", " : "");
        }
        lb_printf(&b, ")\n");
    }
    lb_printf(&b, "\n");

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        const char *fname = fn->export_name ? fn->export_name : (fn->asm_name ? fn->asm_name : fn->name);
        const char *ret_ty = (fn->return_type == IR_TY_VOID) ? "void" : "i64";
        lb_printf(&b, "define %s @%s(", ret_ty, fname);
        for (int p = 0; p < fn->param_count; p++) {
            lb_printf(&b, "%si64 %%arg.%d", p > 0 ? ", " : "", p);
        }
        lb_printf(&b, ") {\nentry.alloc:\n");
        for (int l = 0; l < fn->local_count; l++) {
            lb_printf(&b, "  %%l.%d = alloca i64, align 8\n", l);
            lb_printf(&b, "  store i64 0, ptr %%l.%d, align 8\n", l);
        }
        for (int t = 0; t < fn->temp_count; t++) {
            lb_printf(&b, "  %%t.%d = alloca i64, align 8\n", t);
            lb_printf(&b, "  store i64 0, ptr %%t.%d, align 8\n", t);
        }
        for (int p = 0; p < fn->param_count; p++) {
            lb_printf(&b, "  store i64 %%arg.%d, ptr %%l.%d, align 8\n", p, fn->param_slots[p]);
        }
        lb_printf(&b, "  br label %%bb.0\n");

        int ssa_seq = 1;
        char arg_regs[32][64];
        int arg_cnt = 0;

        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            lb_printf(&b, "bb.%zu:\n", bi);
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                char r1[64], r2[64], r3[64], rd[64];
                switch (ins->opcode) {
                    case IR_MOV:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_store_op_i64(&b, &ins->dest, r1);
                        break;
                    case IR_ADD: case IR_SUB: case IR_MUL: case IR_DIV: case IR_MOD:
                    case IR_UDIV: case IR_UMOD: case IR_BIT_AND: case IR_BIT_OR: case IR_BIT_XOR:
                    case IR_SHL: case IR_SHR: case IR_USHR: {
                        const char *op = ins->opcode == IR_ADD ? "add" :
                                         ins->opcode == IR_SUB ? "sub" :
                                         ins->opcode == IR_MUL ? "mul" :
                                         ins->opcode == IR_DIV ? "sdiv" :
                                         ins->opcode == IR_MOD ? "srem" :
                                         ins->opcode == IR_UDIV ? "udiv" :
                                         ins->opcode == IR_UMOD ? "urem" :
                                         ins->opcode == IR_BIT_AND ? "and" :
                                         ins->opcode == IR_BIT_OR ? "or" :
                                         ins->opcode == IR_BIT_XOR ? "xor" :
                                         ins->opcode == IR_SHL ? "shl" :
                                         ins->opcode == IR_SHR ? "ashr" : "lshr";
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = %s i64 %s, %s\n", res, op, r1, r2);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: {
                        IRType fty = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) ? IR_TY_F32 : IR_TY_F64;
                        const char *lfty = (fty == IR_TY_F32) ? "float" : "double";
                        const char *op = ins->opcode == IR_FADD ? "fadd" :
                                         ins->opcode == IR_FSUB ? "fsub" :
                                         ins->opcode == IR_FMUL ? "fmul" : "fdiv";
                        emit_load_op_fp(&b, mod, &ins->src1, fty, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_fp(&b, mod, &ins->src2, fty, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = %s %s %s, %s\n", res, op, lfty, r1, r2);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_fp(&b, &ins->dest, fty, rd, &ssa_seq);
                        break;
                    }
                    case IR_FNEG: {
                        IRType fty = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) ? IR_TY_F32 : IR_TY_F64;
                        const char *lfty = (fty == IR_TY_F32) ? "float" : "double";
                        emit_load_op_fp(&b, mod, &ins->src1, fty, &ssa_seq, r1, sizeof(r1));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = fneg %s %s\n", res, lfty, r1);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_fp(&b, &ins->dest, fty, rd, &ssa_seq);
                        break;
                    }
                    case IR_FEQ: case IR_FNEQ: case IR_FLT: case IR_FLTE: case IR_FGT: case IR_FGTE: {
                        IRType fty = (ins->src1.type == IR_TY_F32 || ins->src2.type == IR_TY_F32) ? IR_TY_F32 : IR_TY_F64;
                        const char *lfty = (fty == IR_TY_F32) ? "float" : "double";
                        const char *pred = ins->opcode == IR_FEQ ? "oeq" :
                                           ins->opcode == IR_FNEQ ? "une" :
                                           ins->opcode == IR_FLT ? "olt" :
                                           ins->opcode == IR_FLTE ? "ole" :
                                           ins->opcode == IR_FGT ? "ogt" : "oge";
                        emit_load_op_fp(&b, mod, &ins->src1, fty, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_fp(&b, mod, &ins->src2, fty, &ssa_seq, r2, sizeof(r2));
                        int c = ssa_seq++, z = ssa_seq++;
                        lb_printf(&b, "  %%v%d = fcmp %s %s %s, %s\n", c, pred, lfty, r1, r2);
                        lb_printf(&b, "  %%v%d = zext i1 %%v%d to i64\n", z, c);
                        snprintf(rd, sizeof(rd), "%%v%d", z);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_EQ: case IR_NEQ: case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
                    case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE: {
                        const char *pred = ins->opcode == IR_EQ ? "eq" :
                                           ins->opcode == IR_NEQ ? "ne" :
                                           ins->opcode == IR_LT ? "slt" :
                                           ins->opcode == IR_LTE ? "sle" :
                                           ins->opcode == IR_GT ? "sgt" :
                                           ins->opcode == IR_GTE ? "sge" :
                                           ins->opcode == IR_ULT ? "ult" :
                                           ins->opcode == IR_ULTE ? "ule" :
                                           ins->opcode == IR_UGT ? "ugt" : "uge";
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        int c = ssa_seq++, z = ssa_seq++;
                        lb_printf(&b, "  %%v%d = icmp %s i64 %s, %s\n", c, pred, r1, r2);
                        lb_printf(&b, "  %%v%d = zext i1 %%v%d to i64\n", z, c);
                        snprintf(rd, sizeof(rd), "%%v%d", z);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_NEG:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        { int res = ssa_seq++; lb_printf(&b, "  %%v%d = sub i64 0, %s\n", res, r1); snprintf(rd, sizeof(rd), "%%v%d", res); }
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    case IR_NOT:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        { int c = ssa_seq++, z = ssa_seq++; lb_printf(&b, "  %%v%d = icmp eq i64 %s, 0\n  %%v%d = zext i1 %%v%d to i64\n", c, r1, z, c); snprintf(rd, sizeof(rd), "%%v%d", z); }
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    case IR_BIT_NOT:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        { int res = ssa_seq++; lb_printf(&b, "  %%v%d = xor i64 %s, -1\n", res, r1); snprintf(rd, sizeof(rd), "%%v%d", res); }
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    case IR_CAST: {
                        IRType st = ins->src1.type;
                        IRType dt = ins->dest.type;
                        if (st == dt) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            emit_store_op_i64(&b, &ins->dest, r1);
                        } else if (dt == IR_TY_BOOL) {
                            if (ir_is_float(st)) {
                                emit_load_op_fp(&b, mod, &ins->src1, st, &ssa_seq, r1, sizeof(r1));
                                int c = ssa_seq++, z = ssa_seq++;
                                lb_printf(&b, "  %%v%d = fcmp une %s %s, 0.0\n  %%v%d = zext i1 %%v%d to i64\n",
                                          c, st == IR_TY_F32 ? "float" : "double", r1, z, c);
                                snprintf(rd, sizeof(rd), "%%v%d", z);
                            } else {
                                emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                                int c = ssa_seq++, z = ssa_seq++;
                                lb_printf(&b, "  %%v%d = icmp ne i64 %s, 0\n  %%v%d = zext i1 %%v%d to i64\n", c, r1, z, c);
                                snprintf(rd, sizeof(rd), "%%v%d", z);
                            }
                            emit_store_op_i64(&b, &ins->dest, rd);
                        } else if (ir_is_float(dt) && ir_is_float(st)) {
                            emit_load_op_fp(&b, mod, &ins->src1, st, &ssa_seq, r1, sizeof(r1));
                            int cv = ssa_seq++;
                            if (st == IR_TY_F32 && dt == IR_TY_F64) {
                                lb_printf(&b, "  %%v%d = fpext float %s to double\n", cv, r1);
                            } else {
                                lb_printf(&b, "  %%v%d = fptrunc double %s to float\n", cv, r1);
                            }
                            snprintf(rd, sizeof(rd), "%%v%d", cv);
                            emit_store_op_fp(&b, &ins->dest, dt, rd, &ssa_seq);
                        } else if (ir_is_float(dt) && !ir_is_float(st)) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            int cv = ssa_seq++;
                            const char *op = ir_is_unsigned(st) ? "uitofp" : "sitofp";
                            lb_printf(&b, "  %%v%d = %s i64 %s to %s\n", cv, op, r1, dt == IR_TY_F32 ? "float" : "double");
                            snprintf(rd, sizeof(rd), "%%v%d", cv);
                            emit_store_op_fp(&b, &ins->dest, dt, rd, &ssa_seq);
                        } else if (!ir_is_float(dt) && ir_is_float(st)) {
                            emit_load_op_fp(&b, mod, &ins->src1, st, &ssa_seq, r1, sizeof(r1));
                            int cv = ssa_seq++;
                            const char *op = ir_is_unsigned(dt) ? "fptoui" : "fptosi";
                            lb_printf(&b, "  %%v%d = %s %s %s to i64\n", cv, op, st == IR_TY_F32 ? "float" : "double", r1);
                            snprintf(rd, sizeof(rd), "%%v%d", cv);
                            emit_store_op_i64(&b, &ins->dest, rd);
                        } else {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            const char *nt = llvm_ty(dt);
                            if (strcmp(nt, "i8") == 0 || strcmp(nt, "i16") == 0 || strcmp(nt, "i32") == 0) {
                                int tr = ssa_seq++, ex = ssa_seq++;
                                lb_printf(&b, "  %%v%d = trunc i64 %s to %s\n", tr, r1, nt);
                                lb_printf(&b, "  %%v%d = %s %s %%v%d to i64\n",
                                          ex, ir_is_unsigned(dt) ? "zext" : "sext", nt, tr);
                                snprintf(rd, sizeof(rd), "%%v%d", ex);
                                emit_store_op_i64(&b, &ins->dest, rd);
                            } else {
                                emit_store_op_i64(&b, &ins->dest, r1);
                            }
                        }
                        break;
                    }
                    case IR_ARG:
                        if (arg_cnt < 32) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, arg_regs[arg_cnt], sizeof(arg_regs[arg_cnt]));
                            arg_cnt++;
                        }
                        break;
                    case IR_CALL: {
                        int use_argc = ins->call_argc < arg_cnt ? ins->call_argc : arg_cnt;
                        int start = arg_cnt - use_argc;
                        if (ins->dest.kind != OP_NONE) {
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = call i64 @%s(", res, ins->call_target);
                            for (int a = 0; a < use_argc; a++) lb_printf(&b, "%si64 %s", a > 0 ? ", " : "", arg_regs[start + a]);
                            lb_printf(&b, ")\n");
                            snprintf(rd, sizeof(rd), "%%v%d", res);
                            emit_store_op_i64(&b, &ins->dest, rd);
                        } else {
                            lb_printf(&b, "  call void @%s(", ins->call_target);
                            for (int a = 0; a < use_argc; a++) lb_printf(&b, "%si64 %s", a > 0 ? ", " : "", arg_regs[start + a]);
                            lb_printf(&b, ")\n");
                        }
                        arg_cnt -= use_argc;
                        break;
                    }
                    case IR_FN_ADDR: {
                        int r = ssa_seq++;
                        lb_printf(&b, "  %%v%d = ptrtoint ptr @%s to i64\n", r, ins->call_target);
                        snprintf(rd, sizeof(rd), "%%v%d", r);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_CALL_INDIRECT: {
                        int use_argc = ins->call_argc < arg_cnt ? ins->call_argc : arg_cnt;
                        int start = arg_cnt - use_argc;
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        int fp = ssa_seq++;
                        lb_printf(&b, "  %%v%d = inttoptr i64 %s to ptr\n", fp, r1);
                        if (ins->dest.kind != OP_NONE) {
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = call i64 %%v%d(", res, fp);
                            for (int a = 0; a < use_argc; a++) lb_printf(&b, "%si64 %s", a > 0 ? ", " : "", arg_regs[start + a]);
                            lb_printf(&b, ")\n");
                            snprintf(rd, sizeof(rd), "%%v%d", res);
                            emit_store_op_i64(&b, &ins->dest, rd);
                        } else {
                            lb_printf(&b, "  call void %%v%d(", fp);
                            for (int a = 0; a < use_argc; a++) lb_printf(&b, "%si64 %s", a > 0 ? ", " : "", arg_regs[start + a]);
                            lb_printf(&b, ")\n");
                        }
                        arg_cnt -= use_argc;
                        break;
                    }
                    case IR_ADDR_OF:
                        if (ins->src1.kind == OP_VAR) {
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = ptrtoint ptr %%l.%d to i64\n", res, ins->src1.as.var.slot_id);
                            snprintf(rd, sizeof(rd), "%%v%d", res);
                            emit_store_op_i64(&b, &ins->dest, rd);
                        } else if (ins->src1.kind == OP_TEMP) {
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = ptrtoint ptr %%t.%d to i64\n", res, ins->src1.as.temp_id);
                            snprintf(rd, sizeof(rd), "%%v%d", res);
                            emit_store_op_i64(&b, &ins->dest, rd);
                        }
                        break;
                    case IR_LOAD: {
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        if (ins->src2.kind != OP_NONE) {
                            emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                            int ar = ssa_seq++;
                            lb_printf(&b, "  %%v%d = add i64 %s, %s\n", ar, r1, r2);
                            snprintf(r1, sizeof(r1), "%%v%d", ar);
                        }
                        int p = ssa_seq++, res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = inttoptr i64 %s to ptr\n", p, r1);
                        IRType dt = ins->dest.type;
                        if (dt == IR_TY_I8 || dt == IR_TY_U8 || dt == IR_TY_BOOL) {
                            int ex = ssa_seq++;
                            lb_printf(&b, "  %%v%d = load i8, ptr %%v%d, align 1\n", res, p);
                            lb_printf(&b, "  %%v%d = %s i8 %%v%d to i64\n", ex, dt == IR_TY_I8 ? "sext" : "zext", res);
                            snprintf(rd, sizeof(rd), "%%v%d", ex);
                        } else if (dt == IR_TY_I16 || dt == IR_TY_U16) {
                            int ex = ssa_seq++;
                            lb_printf(&b, "  %%v%d = load i16, ptr %%v%d, align 2\n", res, p);
                            lb_printf(&b, "  %%v%d = %s i16 %%v%d to i64\n", ex, dt == IR_TY_I16 ? "sext" : "zext", res);
                            snprintf(rd, sizeof(rd), "%%v%d", ex);
                        } else if (dt == IR_TY_I32 || dt == IR_TY_U32 || dt == IR_TY_F32 || dt == IR_TY_CHAR) {
                            int ex = ssa_seq++;
                            lb_printf(&b, "  %%v%d = load i32, ptr %%v%d, align 4\n", res, p);
                            lb_printf(&b, "  %%v%d = %s i32 %%v%d to i64\n", ex, dt == IR_TY_I32 ? "sext" : "zext", res);
                            snprintf(rd, sizeof(rd), "%%v%d", ex);
                        } else {
                            lb_printf(&b, "  %%v%d = load i64, ptr %%v%d, align 8\n", res, p);
                            snprintf(rd, sizeof(rd), "%%v%d", res);
                        }
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_STORE: {
                        emit_load_op_i64(&b, mod, &ins->dest, &ssa_seq, r1, sizeof(r1));
                        if (ins->src1.kind != OP_NONE) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r2, sizeof(r2));
                            int ar = ssa_seq++;
                            lb_printf(&b, "  %%v%d = add i64 %s, %s\n", ar, r1, r2);
                            snprintf(r1, sizeof(r1), "%%v%d", ar);
                        }
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r3, sizeof(r3));
                        int p = ssa_seq++;
                        lb_printf(&b, "  %%v%d = inttoptr i64 %s to ptr\n", p, r1);
                        IRType st = ins->src2.type;
                        if (st == IR_TY_I8 || st == IR_TY_U8 || st == IR_TY_BOOL) {
                            int tr = ssa_seq++;
                            lb_printf(&b, "  %%v%d = trunc i64 %s to i8\n  store i8 %%v%d, ptr %%v%d, align 1\n", tr, r3, tr, p);
                        } else if (st == IR_TY_I16 || st == IR_TY_U16) {
                            int tr = ssa_seq++;
                            lb_printf(&b, "  %%v%d = trunc i64 %s to i16\n  store i16 %%v%d, ptr %%v%d, align 2\n", tr, r3, tr, p);
                        } else if (st == IR_TY_I32 || st == IR_TY_U32 || st == IR_TY_F32 || st == IR_TY_CHAR) {
                            int tr = ssa_seq++;
                            lb_printf(&b, "  %%v%d = trunc i64 %s to i32\n  store i32 %%v%d, ptr %%v%d, align 4\n", tr, r3, tr, p);
                        } else {
                            lb_printf(&b, "  store i64 %s, ptr %%v%d, align 8\n", r3, p);
                        }
                        break;
                    }
                    case IR_ARRAY_NEW: {
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_array_new(i64 %s, i64 %s)\n", res, r1, r2);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_ARRAY_PUSH:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        lb_printf(&b, "  call void @aksum_rt_array_push(i64 %s, i64 %s)\n", r1, r2);
                        break;
                    case IR_ARRAY_GET: {
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_array_get(i64 %s, i64 %s, i64 %zu, i64 %zu)\n",
                                  res, r1, r2, ins->line, ins->column);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_ARRAY_SET:
                        emit_load_op_i64(&b, mod, &ins->dest, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r2, sizeof(r2));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r3, sizeof(r3));
                        lb_printf(&b, "  call void @aksum_rt_array_set(i64 %s, i64 %s, i64 %s, i64 %zu, i64 %zu)\n",
                                  r1, r2, r3, ins->line, ins->column);
                        break;
                    case IR_STRUCT_NEW: {
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_struct_new(i64 %s)\n", res, r1);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_STRUCT_GET: {
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_struct_get(i64 %s, i64 %s)\n", res, r1, r2);
                        snprintf(rd, sizeof(rd), "%%v%d", res);
                        emit_store_op_i64(&b, &ins->dest, rd);
                        break;
                    }
                    case IR_STRUCT_SET:
                        emit_load_op_i64(&b, mod, &ins->dest, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r2, sizeof(r2));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r3, sizeof(r3));
                        lb_printf(&b, "  call void @aksum_rt_struct_set(i64 %s, i64 %s, i64 %s)\n", r1, r2, r3);
                        break;
                    case IR_PRINT_VAL:
                        if (ins->src1.type == IR_TY_STR) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_str(i64 %s)\n", r1);
                        } else if (ins->src1.type == IR_TY_F64) {
                            emit_load_op_fp(&b, mod, &ins->src1, IR_TY_F64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_f64(double %s)\n", r1);
                        } else if (ins->src1.type == IR_TY_F32) {
                            emit_load_op_fp(&b, mod, &ins->src1, IR_TY_F32, &ssa_seq, r1, sizeof(r1));
                            int dr = ssa_seq++;
                            lb_printf(&b, "  %%v%d = fpext float %s to double\n  call void @aksum_rt_print_f64(double %%v%d)\n", dr, r1, dr);
                        } else if (ins->src1.type == IR_TY_BOOL) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_bool(i64 %s)\n", r1);
                        } else if (ins->src1.type == IR_TY_CHAR) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_char(i64 %s)\n", r1);
                        } else if (ir_is_unsigned(ins->src1.type)) {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_u64(i64 %s)\n", r1);
                        } else {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_i64(i64 %s)\n", r1);
                        }
                        break;
                    case IR_PRINT_SPACE:
                        lb_printf(&b, "  call void @aksum_rt_print_space()\n");
                        break;
                    case IR_PRINT_NL:
                        lb_printf(&b, "  call void @aksum_rt_print_nl()\n");
                        break;
                    case IR_STR_CONCAT:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        emit_load_op_i64(&b, mod, &ins->src2, &ssa_seq, r2, sizeof(r2));
                        { int res = ssa_seq++; lb_printf(&b, "  %%v%d = call i64 @aksum_rt_str_concat(i64 %s, i64 %s)\n", res, r1, r2); snprintf(rd, sizeof(rd), "%%v%d", res); emit_store_op_i64(&b, &ins->dest, rd); }
                        break;
                    case IR_JMP:
                        lb_printf(&b, "  br label %%bb.%zu\n", ins->target_bb);
                        break;
                    case IR_BR:
                        emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                        { int c = ssa_seq++; lb_printf(&b, "  %%v%d = icmp ne i64 %s, 0\n  br i1 %%v%d, label %%bb.%zu, label %%bb.%zu\n", c, r1, c, ins->target_bb, ins->false_bb); }
                        break;
                    case IR_RET:
                        if (fn->return_type == IR_TY_VOID) {
                            lb_printf(&b, "  ret void\n");
                        } else if (ins->src1.kind == OP_NONE) {
                            lb_printf(&b, "  ret i64 0\n");
                        } else {
                            emit_load_op_i64(&b, mod, &ins->src1, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  ret i64 %s\n", r1);
                        }
                        break;
                }
            }
        }
        lb_printf(&b, "}\n\n");
    }

    *out_text = b.buf;
    if (out_len) *out_len = b.len;
    return true;
}

bool codegen_llvm_emit_string(const IRModule *mod, char **out_text, size_t *out_len, DiagList *diags) {
    return codegen_llvm_emit_string_for_target(mod, AK_TARGET_X86_64_LINUX, out_text, out_len, diags);
}

bool codegen_llvm_emit_file_for_target(const IRModule *mod, AksumTargetArch target,
                                       const char *out_path, DiagList *diags) {
    char *txt = NULL;
    size_t len = 0;
    if (!codegen_llvm_emit_string_for_target(mod, target, &txt, &len, diags)) return false;
    FILE *f = fopen(out_path, "wb");
    if (!f) {
        free(txt);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Cannot open LLVM IR output '%s'", out_path);
        return false;
    }
    bool ok = (fwrite(txt, 1, len, f) == len);
    fclose(f);
    free(txt);
    return ok;
}

bool codegen_llvm_emit_file(const IRModule *mod, const char *out_path, DiagList *diags) {
    return codegen_llvm_emit_file_for_target(mod, AK_TARGET_X86_64_LINUX, out_path, diags);
}

static bool run_exec_tool(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

bool codegen_llvm_build(const IRModule *mod, AksumTargetArch target, const char *out_path,
                        bool emit_obj, bool emit_asm, int opt_level, DiagList *diags) {
    if (!mod || !out_path) return false;
    char ll_tmp[512];
    snprintf(ll_tmp, sizeof(ll_tmp), "%s.ak.ll", out_path);
    if (!codegen_llvm_emit_file_for_target(mod, target, ll_tmp, diags)) return false;

    const char *opt_flag = opt_level >= 3 ? "-O3" : (opt_level == 2 ? "-O2" : (opt_level == 1 ? "-O1" : "-O0"));
    const char *ft = emit_asm ? "asm" : "obj";
    if (emit_obj || emit_asm) {
        char *llc_args[] = {"llc", (char *)opt_flag, "-filetype", (char *)ft, ll_tmp, "-o", (char *)out_path, NULL};
        if (run_exec_tool(llc_args)) {
            unlink(ll_tmp);
            return true;
        }
        char *clang_args[] = {"clang", (char *)opt_flag, emit_asm ? "-S" : "-c", ll_tmp, "-o", (char *)out_path, NULL};
        if (run_exec_tool(clang_args)) {
            unlink(ll_tmp);
            return true;
        }
        unlink(ll_tmp);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "LLVM backend requires 'llc' or 'clang' on PATH to lower LLVM IR to native %s",
                 emit_asm ? "assembly" : "object");
        return false;
    }

    char *clang_exe[] = {"clang", (char *)opt_flag, ll_tmp, "-o", (char *)out_path, NULL};
    if (run_exec_tool(clang_exe)) {
        unlink(ll_tmp);
        return true;
    }
    unlink(ll_tmp);
    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
             "LLVM backend requires 'clang' on PATH to link native executables (use --emit-llvm to output .ll IR directly)");
    return false;
}
