#define _POSIX_C_SOURCE 200809L
#include "backend.h"
#include "codegen_pe64.h"
#include "codegen_wasm.h"
#include "codegen_x86_64.h"
#include "mem.h"
#include "toolchain.h"
#include "ak_platform.h"
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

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
        case AK_TARGET_WASM32_WASI: return "wasm32-wasi";
        case AK_TARGET_WASM32: return "wasm32";
        case AK_TARGET_X86_64_NONE_ELF: return "x86_64-none-elf";
        case AK_TARGET_X86_64_AKSUM_OS: return "x86_64-aksum-os";
        case AK_TARGET_X86_64_WINDOWS: return "x86_64-pc-windows-gnu";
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
    if (strcmp(triple_or_alias, "x86_64-none-elf") == 0 ||
        strcmp(triple_or_alias, "x86_64-unknown-none-elf") == 0 ||
        strcmp(triple_or_alias, "x86_64-unknown-none") == 0 ||
        strcmp(triple_or_alias, "x86_64-elf") == 0 ||
        strcmp(triple_or_alias, "x86_64-freestanding") == 0) {
        out->arch = AK_TARGET_X86_64_NONE_ELF;
        out->canonical_triple = "x86_64-none-elf";
        out->llvm_triple = "x86_64-unknown-none-elf";
        out->llvm_datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128";
        out->pointer_size = 8;
        out->native_supported = true;
        return true;
    }
    if (strcmp(triple_or_alias, "x86_64-aksum-os") == 0 ||
        strcmp(triple_or_alias, "x86_64-unknown-aksum-os") == 0 ||
        strcmp(triple_or_alias, "x86_64-aksum") == 0) {
        out->arch = AK_TARGET_X86_64_AKSUM_OS;
        out->canonical_triple = "x86_64-aksum-os";
        out->llvm_triple = "x86_64-unknown-elf";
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
    if (strcmp(triple_or_alias, "wasm32-wasi") == 0 ||
        strcmp(triple_or_alias, "wasm32-unknown-wasi") == 0 ||
        strcmp(triple_or_alias, "wasi") == 0) {
        out->arch = AK_TARGET_WASM32_WASI;
        out->canonical_triple = "wasm32-wasi";
        out->llvm_triple = "wasm32-unknown-wasi";
        out->llvm_datalayout = "e-m:e-p:32:32-i64:64-n32:64-S128";
        out->pointer_size = 4;
        out->native_supported = true;
        return true;
    }
    if (strcmp(triple_or_alias, "wasm32") == 0 ||
        strcmp(triple_or_alias, "wasm32-unknown-unknown") == 0 ||
        strcmp(triple_or_alias, "wasm") == 0) {
        out->arch = AK_TARGET_WASM32;
        out->canonical_triple = "wasm32";
        out->llvm_triple = "wasm32-unknown-unknown";
        out->llvm_datalayout = "e-m:e-p:32:32-i64:64-n32:64-S128";
        out->pointer_size = 4;
        out->native_supported = true;
        return true;
    }
    if (strcmp(triple_or_alias, "x86_64-pc-windows-gnu") == 0 ||
        strcmp(triple_or_alias, "x86_64-w64-mingw32") == 0 ||
        strcmp(triple_or_alias, "x86_64-windows") == 0 ||
        strcmp(triple_or_alias, "x86_64-win64") == 0 ||
        strcmp(triple_or_alias, "windows") == 0 ||
        strcmp(triple_or_alias, "win64") == 0) {
        out->arch = AK_TARGET_X86_64_WINDOWS;
        out->canonical_triple = "x86_64-pc-windows-gnu";
        out->llvm_triple = "x86_64-pc-windows-gnu";
        out->llvm_datalayout = "e-m:w-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128";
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

typedef enum {
    LL_K_VOID = 0,
    LL_K_I8,
    LL_K_I16,
    LL_K_I32,
    LL_K_I64,
    LL_K_F32,
    LL_K_F64,
    LL_K_PTR
} LlvmTyKind;

static LlvmTyKind llvm_ty_kind(IRType t) {
    switch (t) {
        case IR_TY_VOID: return LL_K_VOID;
        case IR_TY_I8:
        case IR_TY_U8:
        case IR_TY_BOOL: return LL_K_I8;
        case IR_TY_I16:
        case IR_TY_U16:  return LL_K_I16;
        case IR_TY_I32:
        case IR_TY_U32:  return LL_K_I32;
        case IR_TY_F32:  return LL_K_F32;
        case IR_TY_F64:  return LL_K_F64;
        case IR_TY_CHAR:
        case IR_TY_STR:
        case IR_TY_PTR:  return LL_K_PTR;
        default:         return LL_K_I64;
    }
}

static const char *llvm_ty_from_kind(LlvmTyKind k) {
    switch (k) {
        case LL_K_VOID: return "void";
        case LL_K_I8:   return "i8";
        case LL_K_I16:  return "i16";
        case LL_K_I32:  return "i32";
        case LL_K_I64:  return "i64";
        case LL_K_F32:  return "float";
        case LL_K_F64:  return "double";
        case LL_K_PTR:  return "ptr";
    }
    return "i64";
}

static const char *llvm_ty(IRType t) {
    return llvm_ty_from_kind(llvm_ty_kind(t));
}

static int llvm_int_bits(LlvmTyKind k) {
    switch (k) {
        case LL_K_I8:  return 8;
        case LL_K_I16: return 16;
        case LL_K_I32: return 32;
        case LL_K_I64: return 64;
        default: return 64;
    }
}

static bool ir_is_unsigned(IRType t) {
    return t == IR_TY_U8 || t == IR_TY_U16 || t == IR_TY_U32 || t == IR_TY_U64 ||
           t == IR_TY_BOOL;
}

static bool ir_is_float(IRType t) {
    return t == IR_TY_F32 || t == IR_TY_F64;
}

static bool ll_is_int_kind(LlvmTyKind k) {
    return k == LL_K_I8 || k == LL_K_I16 || k == LL_K_I32 || k == LL_K_I64;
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

static void emit_di_escaped(LlvmBuf *b, const char *s) {
    if (!s) return;
    for (const char *p = s; *p; p++) {
        if (*p == '"' || *p == '\\') {
            lb_printf(b, "\\%c", *p);
        } else if ((unsigned char)*p >= 32 && (unsigned char)*p < 127) {
            lb_append(b, p, 1);
        }
    }
}

static void format_llvm_fp_literal(double v, IRType fty, char *out, size_t out_sz) {
    if (isnan(v) || isinf(v)) {
        uint64_t bits = 0;
        if (fty == IR_TY_F32) {
            double dv = (double)(float)v;
            memcpy(&bits, &dv, 8);
        } else {
            memcpy(&bits, &v, 8);
        }
        snprintf(out, out_sz, "0x%016llX", (unsigned long long)bits);
        return;
    }
    if (v == 0.0) {
        snprintf(out, out_sz, signbit(v) ? "-0.0" : "0.0");
        return;
    }
    if (fty == IR_TY_F32) {
        double dv = (double)(float)v;
        uint64_t bits = 0;
        memcpy(&bits, &dv, 8);
        snprintf(out, out_sz, "0x%016llX", (unsigned long long)bits);
    } else {
        uint64_t bits = 0;
        memcpy(&bits, &v, 8);
        snprintf(out, out_sz, "0x%016llX", (unsigned long long)bits);
    }
}

typedef struct {
    const IRFunction *fn;
    int tc;
    int lc;
    bool *temp_is_ssa;
    IRType *temp_ty;
    bool *var_needs_alloca;
    IRType *var_ty;
    int *param_slot_to_arg;
    int dbg_subprogram_id;
} LlvmFnState;

static void coerce_llvm_val(LlvmBuf *b, const char *val, IRType from_ty, IRType to_ty,
                            int *ssa_seq, char *out, size_t out_sz) {
    if (to_ty == IR_TY_VOID) {
        snprintf(out, out_sz, "%s", val);
        return;
    }
    LlvmTyKind fk = llvm_ty_kind(from_ty);
    LlvmTyKind tk = llvm_ty_kind(to_ty);
    if (fk == tk) {
        snprintf(out, out_sz, "%s", val);
        return;
    }
    const char *fty_s = llvm_ty_from_kind(fk);
    const char *tty_s = llvm_ty_from_kind(tk);

    if (ll_is_int_kind(fk) && ll_is_int_kind(tk)) {
        int fb = llvm_int_bits(fk);
        int tb = llvm_int_bits(tk);
        int r = (*ssa_seq)++;
        if (fb < tb) {
            lb_printf(b, "  %%v%d = %s %s %s to %s\n",
                      r, ir_is_unsigned(from_ty) ? "zext" : "sext", fty_s, val, tty_s);
        } else {
            lb_printf(b, "  %%v%d = trunc %s %s to %s\n", r, fty_s, val, tty_s);
        }
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    if (fk == LL_K_PTR && ll_is_int_kind(tk)) {
        int r = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = ptrtoint ptr %s to %s\n", r, val, tty_s);
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    if (ll_is_int_kind(fk) && tk == LL_K_PTR) {
        int r = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = inttoptr %s %s to ptr\n", r, fty_s, val);
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    if (fk == LL_K_F32 && tk == LL_K_F64) {
        int r = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = fpext float %s to double\n", r, val);
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    if (fk == LL_K_F64 && tk == LL_K_F32) {
        int r = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = fptrunc double %s to float\n", r, val);
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    if ((fk == LL_K_F32 || fk == LL_K_F64) && ll_is_int_kind(tk)) {
        int r = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = %s %s %s to %s\n",
                  r, ir_is_unsigned(to_ty) ? "fptoui" : "fptosi", fty_s, val, tty_s);
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    if (ll_is_int_kind(fk) && (tk == LL_K_F32 || tk == LL_K_F64)) {
        int r = (*ssa_seq)++;
        lb_printf(b, "  %%v%d = %s %s %s to %s\n",
                  r, ir_is_unsigned(from_ty) ? "uitofp" : "sitofp", fty_s, val, tty_s);
        snprintf(out, out_sz, "%%v%d", r);
        return;
    }

    snprintf(out, out_sz, "%s", val);
}

static void emit_load_typed(LlvmBuf *b, const IRModule *mod, const LlvmFnState *fs,
                            const IROperand *op, IRType want_ty,
                            int *ssa_seq, char *out, size_t out_sz) {
    if (want_ty == IR_TY_VOID) want_ty = op->type != IR_TY_VOID ? op->type : IR_TY_I64;
    LlvmTyKind wk = llvm_ty_kind(want_ty);
    char raw[128] = {0};
    IRType raw_ty = want_ty;

    switch (op->kind) {
        case OP_NONE:
            if (wk == LL_K_PTR) snprintf(out, out_sz, "null");
            else if (wk == LL_K_F32 || wk == LL_K_F64) snprintf(out, out_sz, "0.0");
            else snprintf(out, out_sz, "0");
            return;

        case OP_IMM_I64:
            if (wk == LL_K_PTR) {
                if (op->as.imm_i64 == 0) {
                    snprintf(out, out_sz, "null");
                } else {
                    int r = (*ssa_seq)++;
                    lb_printf(b, "  %%v%d = inttoptr i64 %lld to ptr\n", r, (long long)op->as.imm_i64);
                    snprintf(out, out_sz, "%%v%d", r);
                }
                return;
            }
            if (wk == LL_K_F32 || wk == LL_K_F64) {
                double d = 0.0;
                if (op->type == IR_TY_F32) {
                    float f32 = 0.0f;
                    uint32_t u32 = (uint32_t)(uint64_t)op->as.imm_i64;
                    memcpy(&f32, &u32, 4);
                    d = (double)f32;
                } else if (op->type == IR_TY_F64) {
                    uint64_t u64 = (uint64_t)op->as.imm_i64;
                    memcpy(&d, &u64, 8);
                } else {
                    d = (double)op->as.imm_i64;
                }
                format_llvm_fp_literal(d, want_ty, out, out_sz);
                return;
            }
            snprintf(out, out_sz, "%lld", (long long)op->as.imm_i64);
            return;

        case OP_IMM_F64:
            if (want_ty == IR_TY_BOOL) {
                bool nonzero = isnan(op->as.imm_f64) || (op->as.imm_f64 != 0.0);
                snprintf(out, out_sz, "%s", nonzero ? "1" : "0");
                return;
            }
            if (wk == LL_K_F32 || wk == LL_K_F64) {
                format_llvm_fp_literal(op->as.imm_f64, want_ty, out, out_sz);
                return;
            }
            {
                uint64_t bits = 0;
                if (op->type == IR_TY_F32) {
                    float f = (float)op->as.imm_f64;
                    uint32_t b32 = 0;
                    memcpy(&b32, &f, 4);
                    bits = b32;
                } else {
                    memcpy(&bits, &op->as.imm_f64, 8);
                }
                snprintf(raw, sizeof(raw), "%llu", (unsigned long long)bits);
                raw_ty = IR_TY_I64;
            }
            break;

        case OP_IMM_STR: {
            size_t sid = op->as.str_id;
            const char *s = (sid < mod->string_count && mod->strings[sid]) ? mod->strings[sid] : "";
            size_t slen = strlen(s) + 1;
            int r = (*ssa_seq)++;
            lb_printf(b, "  %%v%d = getelementptr inbounds ([%zu x i8], ptr @.str.%zu, i64 0, i64 0)\n",
                      r, slen, sid);
            snprintf(raw, sizeof(raw), "%%v%d", r);
            raw_ty = IR_TY_PTR;
            break;
        }

        case OP_TEMP: {
            int tid = op->as.temp_id;
            if (tid >= 0 && tid < fs->tc) {
                raw_ty = fs->temp_ty[tid] != IR_TY_VOID ? fs->temp_ty[tid] : want_ty;
                if (fs->temp_is_ssa[tid]) {
                    snprintf(raw, sizeof(raw), "%%t.%d", tid);
                } else {
                    int r = (*ssa_seq)++;
                    lb_printf(b, "  %%v%d = load %s, ptr %%ta.%d, align 8\n",
                              r, llvm_ty(raw_ty), tid);
                    snprintf(raw, sizeof(raw), "%%v%d", r);
                }
            } else {
                snprintf(raw, sizeof(raw), "0");
                raw_ty = IR_TY_I64;
            }
            break;
        }

        case OP_VAR: {
            int sid = op->as.var.slot_id;
            if (sid >= 0 && sid < fs->lc) {
                raw_ty = fs->var_ty[sid] != IR_TY_VOID ? fs->var_ty[sid] : want_ty;
                if (!fs->var_needs_alloca[sid] && fs->param_slot_to_arg[sid] >= 0) {
                    int pidx = fs->param_slot_to_arg[sid];
                    raw_ty = fs->fn->param_types[pidx] != IR_TY_VOID ? fs->fn->param_types[pidx] : IR_TY_I64;
                    snprintf(raw, sizeof(raw), "%%arg.%d", pidx);
                } else {
                    int r = (*ssa_seq)++;
                    lb_printf(b, "  %%v%d = load %s, ptr %%l.%d, align 8\n",
                              r, llvm_ty(raw_ty), sid);
                    snprintf(raw, sizeof(raw), "%%v%d", r);
                }
            } else {
                snprintf(out, out_sz, "0");
                return;
            }
            break;
        }
    }

    coerce_llvm_val(b, raw, raw_ty, want_ty, ssa_seq, out, out_sz);
}

static void emit_store_or_bind_dest(LlvmBuf *b, const LlvmFnState *fs, const IROperand *dest,
                                    const char *val_reg, IRType val_ty, int *ssa_seq,
                                    const char *dbg_suffix) {
    if (!dest || dest->kind == OP_NONE) return;
    if (dest->kind == OP_TEMP) {
        int tid = dest->as.temp_id;
        if (tid < 0 || tid >= fs->tc) return;
        IRType dty = fs->temp_ty[tid] != IR_TY_VOID ? fs->temp_ty[tid] : val_ty;
        char cval[128];
        coerce_llvm_val(b, val_reg, val_ty, dty, ssa_seq, cval, sizeof(cval));
        if (fs->temp_is_ssa[tid]) {
            const char *lty = llvm_ty(dty);
            lb_printf(b, "  %%t.%d = select i1 true, %s %s, %s %s%s\n",
                      tid, lty, cval, lty, cval, dbg_suffix);
        } else {
            lb_printf(b, "  store %s %s, ptr %%ta.%d, align 8%s\n",
                      llvm_ty(dty), cval, tid, dbg_suffix);
        }
    } else if (dest->kind == OP_VAR) {
        int sid = dest->as.var.slot_id;
        if (sid < 0 || sid >= fs->lc || !fs->var_needs_alloca[sid]) return;
        IRType dty = fs->var_ty[sid] != IR_TY_VOID ? fs->var_ty[sid] : val_ty;
        char cval[128];
        coerce_llvm_val(b, val_reg, val_ty, dty, ssa_seq, cval, sizeof(cval));
        lb_printf(b, "  store %s %s, ptr %%l.%d, align 8%s\n",
                  llvm_ty(dty), cval, sid, dbg_suffix);
    }
}

static void emit_def_binary_or_unary_begin(LlvmBuf *b, const LlvmFnState *fs, const IROperand *dest,
                                           IRType produced_ty, int *ssa_seq, char *out_lhs, size_t lhs_sz) {
    (void)b;
    if (dest->kind == OP_TEMP && dest->as.temp_id >= 0 && dest->as.temp_id < fs->tc &&
        fs->temp_is_ssa[dest->as.temp_id]) {
        IRType dty = fs->temp_ty[dest->as.temp_id] != IR_TY_VOID ? fs->temp_ty[dest->as.temp_id] : produced_ty;
        if (llvm_ty_kind(dty) == llvm_ty_kind(produced_ty)) {
            snprintf(out_lhs, lhs_sz, "%%t.%d", dest->as.temp_id);
            return;
        }
    }
    int r = (*ssa_seq)++;
    snprintf(out_lhs, lhs_sz, "%%v%d", r);
}

static void emit_def_binary_or_unary_end(LlvmBuf *b, const LlvmFnState *fs, const IROperand *dest,
                                         const char *lhs, IRType produced_ty, int *ssa_seq,
                                         const char *dbg_suffix) {
    if (dest->kind == OP_TEMP && dest->as.temp_id >= 0 && dest->as.temp_id < fs->tc &&
        fs->temp_is_ssa[dest->as.temp_id]) {
        IRType dty = fs->temp_ty[dest->as.temp_id] != IR_TY_VOID ? fs->temp_ty[dest->as.temp_id] : produced_ty;
        if (llvm_ty_kind(dty) == llvm_ty_kind(produced_ty)) {
            return;
        }
    }
    emit_store_or_bind_dest(b, fs, dest, lhs, produced_ty, ssa_seq, dbg_suffix);
}

typedef struct {
    IRType ret_ty;
    int param_count;
    bool is_variadic;
    IRType param_types[32];
} LlvmCallSig;

static bool lookup_builtin_rt_sig(const char *sym, LlvmCallSig *out) {
    memset(out, 0, sizeof(*out));
    if (strcmp(sym, "aksum_rt_init") == 0 || strcmp(sym, "aksum_rt_shutdown") == 0 ||
        strcmp(sym, "aksum_rt_print_nl") == 0 || strcmp(sym, "aksum_rt_print_space") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 0; return true;
    }
    if (strcmp(sym, "aksum_rt_print_i64") == 0 ||
        strcmp(sym, "aksum_rt_print_bool") == 0 ||
        strcmp(sym, "aksum_rt_print_array") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_print_u64") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 1; out->param_types[0] = IR_TY_U64; return true;
    }
    if (strcmp(sym, "aksum_rt_print_char") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 1; out->param_types[0] = IR_TY_PTR; return true;
    }
    if (strcmp(sym, "aksum_rt_print_f64") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 1; out->param_types[0] = IR_TY_F64; return true;
    }
    if (strcmp(sym, "aksum_rt_print_str") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 1; out->param_types[0] = IR_TY_STR; return true;
    }
    if (strcmp(sym, "aksum_rt_alloc") == 0) {
        out->ret_ty = IR_TY_PTR; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_free") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 1; out->param_types[0] = IR_TY_PTR; return true;
    }
    if (strcmp(sym, "aksum_rt_memcpy") == 0) {
        out->ret_ty = IR_TY_PTR; out->param_count = 3;
        out->param_types[0] = IR_TY_PTR; out->param_types[1] = IR_TY_PTR; out->param_types[2] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_mem_live_bytes") == 0 || strcmp(sym, "aksum_rt_mem_peak_bytes") == 0 ||
        strcmp(sym, "aksum_rt_mem_alloc_count") == 0 || strcmp(sym, "aksum_rt_mem_free_count") == 0 ||
        strcmp(sym, "aksum_rt_argc") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 0; return true;
    }
    if (strcmp(sym, "aksum_rt_div_check") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 3;
        out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; out->param_types[2] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_str_len") == 0 || strcmp(sym, "aksum_rt_str_byte_len") == 0 ||
        strcmp(sym, "aksum_rt_str_ptr") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 1; out->param_types[0] = IR_TY_STR; return true;
    }
    if (strcmp(sym, "aksum_rt_ptr_to_str") == 0 || strcmp(sym, "aksum_rt_i64_to_str") == 0 ||
        strcmp(sym, "aksum_rt_to_geez_num") == 0 || strcmp(sym, "aksum_rt_bool_to_str") == 0 ||
        strcmp(sym, "aksum_rt_argv") == 0) {
        out->ret_ty = IR_TY_STR; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_u64_to_str") == 0) {
        out->ret_ty = IR_TY_STR; out->param_count = 1; out->param_types[0] = IR_TY_U64; return true;
    }
    if (strcmp(sym, "aksum_rt_f64_to_str") == 0 || strcmp(sym, "aksum_rt_f_to_str") == 0) {
        out->ret_ty = IR_TY_STR; out->param_count = 1; out->param_types[0] = IR_TY_F64; return true;
    }
    if (strcmp(sym, "aksum_rt_read_line") == 0) {
        out->ret_ty = IR_TY_STR; out->param_count = 0; return true;
    }
    if (strcmp(sym, "aksum_rt_file_read") == 0) {
        out->ret_ty = IR_TY_STR; out->param_count = 1; out->param_types[0] = IR_TY_STR; return true;
    }
    if (strcmp(sym, "aksum_rt_file_write") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_STR; out->param_types[1] = IR_TY_STR; return true;
    }
    if (strcmp(sym, "aksum_rt_str_char_at") == 0) {
        out->ret_ty = IR_TY_CHAR; out->param_count = 2; out->param_types[0] = IR_TY_STR; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_str_concat") == 0) {
        out->ret_ty = IR_TY_STR; out->param_count = 2; out->param_types[0] = IR_TY_STR; out->param_types[1] = IR_TY_STR; return true;
    }
    if (strcmp(sym, "aksum_rt_str_eq") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_STR; out->param_types[1] = IR_TY_STR; return true;
    }
    if (strcmp(sym, "aksum_rt_array_new") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_array_push") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_array_len") == 0 || strcmp(sym, "aksum_rt_abs") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_min") == 0 || strcmp(sym, "aksum_rt_max") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_array_get") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 4;
        for (int i = 0; i < 4; i++) out->param_types[i] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_array_set") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 5;
        for (int i = 0; i < 5; i++) out->param_types[i] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_struct_new") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_struct_get") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_struct_set") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 3;
        for (int i = 0; i < 3; i++) out->param_types[i] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_syscall6") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 7;
        for (int i = 0; i < 7; i++) out->param_types[i] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_ccall") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 7;
        out->param_types[0] = IR_TY_PTR;
        for (int i = 1; i < 7; i++) out->param_types[i] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_mem_read8") == 0 || strcmp(sym, "aksum_rt_mem_read64") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_mem_write8") == 0 || strcmp(sym, "aksum_rt_mem_write64") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 3;
        for (int i = 0; i < 3; i++) out->param_types[i] = IR_TY_I64;
        return true;
    }
    if (strcmp(sym, "aksum_rt_sqrt") == 0) {
        out->ret_ty = IR_TY_F64; out->param_count = 1; out->param_types[0] = IR_TY_F64; return true;
    }
    if (strcmp(sym, "aksum_rt_f_to_i") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 1; out->param_types[0] = IR_TY_F64; return true;
    }
    if (strcmp(sym, "aksum_rt_i_to_f") == 0) {
        out->ret_ty = IR_TY_F64; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_thread_spawn") == 0) {
        out->ret_ty = IR_TY_PTR; out->param_count = 2; out->param_types[0] = IR_TY_PTR; out->param_types[1] = IR_TY_PTR; return true;
    }
    if (strcmp(sym, "aksum_rt_thread_join") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 1; out->param_types[0] = IR_TY_PTR; return true;
    }
    if (strcmp(sym, "aksum_rt_atomic_load") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 1; out->param_types[0] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_atomic_store") == 0) {
        out->ret_ty = IR_TY_VOID; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_atomic_add") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 2; out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; return true;
    }
    if (strcmp(sym, "aksum_rt_atomic_cas") == 0) {
        out->ret_ty = IR_TY_I64; out->param_count = 3;
        out->param_types[0] = IR_TY_I64; out->param_types[1] = IR_TY_I64; out->param_types[2] = IR_TY_I64;
        return true;
    }
    return false;
}

static bool lookup_fn_sig(const IRModule *mod, const char *sym, LlvmCallSig *out) {
    if (!sym) return false;
    if (lookup_builtin_rt_sig(sym, out)) return true;

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        const char *fname = fn->export_name ? fn->export_name : (fn->asm_name ? fn->asm_name : fn->name);
        if ((fname && strcmp(fname, sym) == 0) ||
            (fn->asm_name && strcmp(fn->asm_name, sym) == 0)) {
            memset(out, 0, sizeof(*out));
            out->ret_ty = fn->return_type;
            out->param_count = fn->param_count < 32 ? fn->param_count : 32;
            for (int p = 0; p < out->param_count; p++) {
                out->param_types[p] = fn->param_types ? fn->param_types[p] : IR_TY_I64;
            }
            return true;
        }
    }

    for (size_t e = 0; e < mod->extern_fn_count; e++) {
        const IRExternFn *ef = &mod->extern_fns[e];
        if (ef->name && strcmp(ef->name, sym) == 0) {
            memset(out, 0, sizeof(*out));
            out->ret_ty = ef->return_type;
            out->param_count = ef->param_count < 32 ? ef->param_count : 32;
            out->is_variadic = ef->is_variadic;
            for (int p = 0; p < out->param_count; p++) {
                out->param_types[p] = ef->param_types ? ef->param_types[p] : IR_TY_I64;
            }
            return true;
        }
    }
    return false;
}

bool codegen_llvm_emit_string_for_target(const IRModule *mod, AksumTargetArch target,
                                         char **out_text, size_t *out_len, DiagList *diags) {
    if (!mod || !out_text) return false;
    if (!ir_verify(mod, diags)) return false;

    AksumTargetInfo tinfo = {0};
    if (target == AK_TARGET_AARCH64_LINUX || target == AK_TARGET_AARCH64_EXPERIMENTAL) {
        aksum_resolve_target("aarch64-linux-gnu", &tinfo);
    } else if (target == AK_TARGET_WASM32_WASI) {
        aksum_resolve_target("wasm32-wasi", &tinfo);
    } else if (target == AK_TARGET_WASM32) {
        aksum_resolve_target("wasm32", &tinfo);
    } else if (target == AK_TARGET_X86_64_WINDOWS) {
        aksum_resolve_target("x86_64-pc-windows-gnu", &tinfo);
    } else {
        aksum_resolve_target("x86_64-linux-gnu", &tinfo);
    }

    LlvmBuf b = {0};
    const char *src_path = (mod->source_file && mod->source_file[0]) ? mod->source_file : "aksum_program.ak";
    const char *slash = strrchr(src_path, '/');
    const char *src_base = slash ? slash + 1 : src_path;
    char src_dir[1024] = ".";
    if (slash && slash > src_path) {
        size_t dlen = (size_t)(slash - src_path);
        if (dlen >= sizeof(src_dir)) dlen = sizeof(src_dir) - 1;
        memcpy(src_dir, src_path, dlen);
        src_dir[dlen] = '\0';
    } else if (slash == src_path) {
        snprintf(src_dir, sizeof(src_dir), "/");
    }

    lb_printf(&b, "; Generated by AKSUM 3.0.1 Typed SSA LLVM IR Backend\n");
    lb_printf(&b, "; source_file = \"%s\"\n", src_path);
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
    for (size_t g = 0; g < mod->global_count; g++) {
        lb_printf(&b, "@__ak_glob.%zu = internal global i64 0, align 8\n", g);
    }
    if (mod->global_count > 0) lb_printf(&b, "\n");

    /* Typed runtime helper declarations matching C ABI */
    lb_printf(&b, "declare void @aksum_rt_init()\n");
    lb_printf(&b, "declare void @aksum_rt_shutdown()\n");
    lb_printf(&b, "declare void @aksum_rt_print_i64(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_u64(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_f64(double)\n");
    lb_printf(&b, "declare void @aksum_rt_print_bool(i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_char(ptr)\n");
    lb_printf(&b, "declare void @aksum_rt_print_str(ptr)\n");
    lb_printf(&b, "declare void @aksum_rt_print_nl()\n");
    lb_printf(&b, "declare void @aksum_rt_print_space()\n");
    lb_printf(&b, "declare ptr @aksum_rt_str_concat(ptr, ptr)\n");
    lb_printf(&b, "declare i64 @aksum_rt_str_eq(ptr, ptr)\n");
    lb_printf(&b, "declare i64 @aksum_rt_array_new(i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_array_push(i64, i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_array_get(i64, i64, i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_array_set(i64, i64, i64, i64, i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_struct_new(i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_struct_get(i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_struct_set(i64, i64, i64)\n");
    lb_printf(&b, "declare void @aksum_rt_print_array(i64)\n");
    lb_printf(&b, "declare i64 @aksum_rt_str_len(ptr)\n");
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

    static const char *const predecl_syms[] = {
        "aksum_rt_init", "aksum_rt_shutdown",
        "aksum_rt_print_i64", "aksum_rt_print_u64", "aksum_rt_print_f64",
        "aksum_rt_print_bool", "aksum_rt_print_char", "aksum_rt_print_str",
        "aksum_rt_print_nl", "aksum_rt_print_space", "aksum_rt_str_concat",
        "aksum_rt_str_eq", "aksum_rt_array_new", "aksum_rt_array_push",
        "aksum_rt_array_get", "aksum_rt_array_set", "aksum_rt_struct_new",
        "aksum_rt_struct_get", "aksum_rt_struct_set", "aksum_rt_print_array",
        "aksum_rt_str_len", "aksum_rt_syscall6", NULL
    };
    typedef struct {
        const char *sym;
        int argc;
        bool is_void;
        IRType ret_ty;
        IRType *param_types;
    } ExtraDeclRec;
    ExtraDeclRec *extra_decls = NULL;
    size_t extra_decl_cnt = 0;
    size_t extra_decl_cap = 0;
    IRType *scan_arg_tys = NULL;
    int scan_arg_cnt = 0;
    int scan_arg_cap = 0;

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        scan_arg_cnt = 0;
        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->opcode == IR_ARG) {
                    if (scan_arg_cnt == scan_arg_cap) {
                        scan_arg_cap = scan_arg_cap == 0 ? 16 : scan_arg_cap * 2;
                        scan_arg_tys = (IRType *)ak_realloc(scan_arg_tys, (size_t)scan_arg_cap * sizeof(IRType));
                    }
                    scan_arg_tys[scan_arg_cnt++] = ins->src1.type != IR_TY_VOID ? ins->src1.type : IR_TY_I64;
                    continue;
                }
                if ((ins->opcode != IR_CALL && ins->opcode != IR_FN_ADDR) || !ins->call_target) {
                    if (ins->opcode == IR_CALL_INDIRECT || ins->opcode == IR_HW_OP) {
                        int ua = ins->call_argc < scan_arg_cnt ? ins->call_argc : scan_arg_cnt;
                        scan_arg_cnt -= ua;
                    }
                    continue;
                }
                const char *sym = ins->call_target;
                int use_argc = (ins->opcode == IR_CALL)
                                   ? (ins->call_argc < scan_arg_cnt ? ins->call_argc : scan_arg_cnt)
                                   : 0;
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
                    if ((mname && strcmp(mname, sym) == 0) ||
                        (mfn->asm_name && strcmp(mfn->asm_name, sym) == 0)) known = true;
                }
                for (size_t x = 0; !known && x < extra_decl_cnt; x++) {
                    if (strcmp(extra_decls[x].sym, sym) == 0) known = true;
                }
                if (!known) {
                    if (extra_decl_cnt == extra_decl_cap) {
                        extra_decl_cap = extra_decl_cap == 0 ? 32 : extra_decl_cap * 2;
                        extra_decls = (ExtraDeclRec *)ak_realloc(extra_decls, extra_decl_cap * sizeof(ExtraDeclRec));
                    }
                    ExtraDeclRec *ed = &extra_decls[extra_decl_cnt++];
                    memset(ed, 0, sizeof(*ed));
                    ed->sym = sym;
                    LlvmCallSig bsig = {0};
                    if (lookup_builtin_rt_sig(sym, &bsig)) {
                        ed->argc = bsig.param_count;
                        ed->is_void = (bsig.ret_ty == IR_TY_VOID);
                        ed->ret_ty = bsig.ret_ty;
                        if (ed->argc > 0) {
                            ed->param_types = (IRType *)ak_malloc((size_t)ed->argc * sizeof(IRType));
                            for (int a = 0; a < ed->argc; a++) ed->param_types[a] = bsig.param_types[a];
                        }
                    } else {
                        ed->argc = (ins->opcode == IR_CALL) ? ins->call_argc : 0;
                        ed->is_void = (ins->opcode == IR_CALL && ins->dest.kind == OP_NONE);
                        ed->ret_ty = (ins->opcode == IR_CALL && ins->dest.kind != OP_NONE) ? ins->dest.type : IR_TY_I64;
                        if (ed->argc > 0) {
                            ed->param_types = (IRType *)ak_malloc((size_t)ed->argc * sizeof(IRType));
                            int start = scan_arg_cnt - use_argc;
                            for (int a = 0; a < ed->argc; a++) {
                                ed->param_types[a] = (a < use_argc) ? scan_arg_tys[start + a] : IR_TY_I64;
                            }
                        }
                    }
                }
                if (ins->opcode == IR_CALL) {
                    scan_arg_cnt -= use_argc;
                }
            }
        }
    }
    free(scan_arg_tys);
    for (size_t x = 0; x < extra_decl_cnt; x++) {
        lb_printf(&b, "declare %s @%s(", extra_decls[x].is_void ? "void" : llvm_ty(extra_decls[x].ret_ty),
                  extra_decls[x].sym);
        for (int a = 0; a < extra_decls[x].argc; a++) {
            lb_printf(&b, "%s%s", a > 0 ? ", " : "", llvm_ty(extra_decls[x].param_types[a]));
        }
        lb_printf(&b, ")\n");
        free(extra_decls[x].param_types);
    }
    free(extra_decls);
    lb_printf(&b, "\n");

    /* Reserve metadata IDs:
       !0 = DICompileUnit, !1 = Dwarf Version 4, !2 = Debug Info Version 3,
       !3 = DIFile, !4 = DISubroutineType, !5 = !{null},
       followed by per-function DISubprogram (!6 + f) and DILocations (!dbg_seq++) */
    size_t fn_count = mod->function_count;
    int next_dbg_id = 6 + (int)fn_count;
    typedef struct {
        uint32_t line;
        uint32_t col;
        int scope_id;
        int md_id;
    } DbgLocRec;
    size_t dbg_loc_cnt = 0;
    size_t dbg_loc_cap = 128;
    DbgLocRec *dbg_locs = (DbgLocRec *)ak_malloc(dbg_loc_cap * sizeof(DbgLocRec));

    bool has_entry = false;
    IRType entry_ret_ty = IR_TY_I64;

    for (size_t f = 0; f < fn_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        const char *fname = fn->export_name ? fn->export_name : (fn->asm_name ? fn->asm_name : fn->name);
        if (strcmp(fname, "aksum_entry") == 0) {
            has_entry = true;
            entry_ret_ty = fn->return_type;
        }
        int sp_id = 6 + (int)f;
        int tc = fn->temp_count > 0 ? fn->temp_count : 1;
        int lc = fn->local_count > 0 ? fn->local_count : 1;

        int *temp_defs = (int *)ak_calloc((size_t)tc, sizeof(int));
        bool *temp_used = (bool *)ak_calloc((size_t)tc, sizeof(bool));
        bool *temp_addr = (bool *)ak_calloc((size_t)tc, sizeof(bool));
        bool *temp_is_ssa = (bool *)ak_calloc((size_t)tc, sizeof(bool));
        IRType *temp_ty = (IRType *)ak_calloc((size_t)tc, sizeof(IRType));

        bool *var_written_or_addr = (bool *)ak_calloc((size_t)lc, sizeof(bool));
        bool *var_referenced = (bool *)ak_calloc((size_t)lc, sizeof(bool));
        bool *var_needs_alloca = (bool *)ak_calloc((size_t)lc, sizeof(bool));
        IRType *var_ty = (IRType *)ak_calloc((size_t)lc, sizeof(IRType));
        int *param_slot_to_arg = (int *)ak_malloc((size_t)lc * sizeof(int));
        for (int s = 0; s < lc; s++) param_slot_to_arg[s] = -1;

        for (int p = 0; p < fn->param_count; p++) {
            int s = fn->param_slots ? fn->param_slots[p] : p;
            if (s >= 0 && s < lc) {
                param_slot_to_arg[s] = p;
                if (fn->param_types && fn->param_types[p] != IR_TY_VOID) {
                    var_ty[s] = fn->param_types[p];
                }
            }
        }

        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                bool writes_dest = (ins->opcode != IR_STORE && ins->opcode != IR_VSTORE &&
                                    ins->opcode != IR_ARRAY_SET && ins->opcode != IR_STRUCT_SET &&
                                    ins->opcode != IR_GLOBAL_SET && ins->dest.kind != OP_NONE);
                if (writes_dest && ins->dest.kind == OP_TEMP &&
                    ins->dest.as.temp_id >= 0 && ins->dest.as.temp_id < tc) {
                    int tid = ins->dest.as.temp_id;
                    temp_defs[tid]++;
                    temp_used[tid] = true;
                    if (temp_ty[tid] == IR_TY_VOID && ins->dest.type != IR_TY_VOID) temp_ty[tid] = ins->dest.type;
                }
                if (ins->opcode == IR_ADDR_OF && ins->src1.kind == OP_TEMP &&
                    ins->src1.as.temp_id >= 0 && ins->src1.as.temp_id < tc) {
                    temp_addr[ins->src1.as.temp_id] = true;
                }
                if (writes_dest && ins->dest.kind == OP_VAR &&
                    ins->dest.as.var.slot_id >= 0 && ins->dest.as.var.slot_id < lc) {
                    var_written_or_addr[ins->dest.as.var.slot_id] = true;
                    var_referenced[ins->dest.as.var.slot_id] = true;
                }
                if (ins->opcode == IR_ADDR_OF && ins->src1.kind == OP_VAR &&
                    ins->src1.as.var.slot_id >= 0 && ins->src1.as.var.slot_id < lc) {
                    var_written_or_addr[ins->src1.as.var.slot_id] = true;
                    var_referenced[ins->src1.as.var.slot_id] = true;
                }
                const IROperand *all_ops[3] = {&ins->dest, &ins->src1, &ins->src2};
                for (int oi = 0; oi < 3; oi++) {
                    const IROperand *o = all_ops[oi];
                    if (o->kind == OP_VAR && o->as.var.slot_id >= 0 && o->as.var.slot_id < lc) {
                        var_referenced[o->as.var.slot_id] = true;
                        if (var_ty[o->as.var.slot_id] == IR_TY_VOID && o->type != IR_TY_VOID) {
                            var_ty[o->as.var.slot_id] = o->type;
                        }
                    } else if (o->kind == OP_TEMP && o->as.temp_id >= 0 && o->as.temp_id < tc) {
                        temp_used[o->as.temp_id] = true;
                        if (temp_ty[o->as.temp_id] == IR_TY_VOID && o->type != IR_TY_VOID) {
                            temp_ty[o->as.temp_id] = o->type;
                        }
                    }
                }
                if (ins->phi_args) {
                    for (size_t pi = 0; pi < ins->phi_count; pi++) {
                        const IROperand *po = &ins->phi_args[pi].value;
                        if (po->kind == OP_TEMP && po->as.temp_id >= 0 && po->as.temp_id < tc) {
                            temp_used[po->as.temp_id] = true;
                            if (temp_ty[po->as.temp_id] == IR_TY_VOID && po->type != IR_TY_VOID) {
                                temp_ty[po->as.temp_id] = po->type;
                            }
                        } else if (po->kind == OP_VAR && po->as.var.slot_id >= 0 && po->as.var.slot_id < lc) {
                            var_referenced[po->as.var.slot_id] = true;
                        }
                    }
                }
            }
        }

        bool any_allocas = false;
        for (int t = 0; t < fn->temp_count; t++) {
            if (temp_ty[t] == IR_TY_VOID) temp_ty[t] = IR_TY_I64;
            bool dead_temp = (temp_defs[t] == 0 && !temp_used[t]);
            temp_is_ssa[t] = dead_temp || (fn->in_ssa && temp_defs[t] == 1 && !temp_addr[t]);
            if (!temp_is_ssa[t]) any_allocas = true;
        }
        for (int s = 0; s < fn->local_count; s++) {
            if (var_ty[s] == IR_TY_VOID) var_ty[s] = IR_TY_I64;
            /* Pure SSA functions need allocas ONLY for variables still referenced via OP_VAR
               that aren't simple read-only parameter slots! */
            if (!fn->in_ssa) {
                var_needs_alloca[s] = true;
            } else {
                var_needs_alloca[s] = var_written_or_addr[s] ||
                                      (var_referenced[s] && param_slot_to_arg[s] < 0);
            }
            if (var_needs_alloca[s]) any_allocas = true;
        }

        LlvmFnState fs = {
            .fn = fn, .tc = tc, .lc = lc,
            .temp_is_ssa = temp_is_ssa, .temp_ty = temp_ty,
            .var_needs_alloca = var_needs_alloca, .var_ty = var_ty,
            .param_slot_to_arg = param_slot_to_arg,
            .dbg_subprogram_id = sp_id
        };

        const char *ret_ty_str = (fn->return_type == IR_TY_VOID) ? "void" : llvm_ty(fn->return_type);
        lb_printf(&b, "define %s @%s(", ret_ty_str, fname);
        for (int p = 0; p < fn->param_count; p++) {
            IRType pty = fn->param_types ? fn->param_types[p] : IR_TY_I64;
            lb_printf(&b, "%s%s %%arg.%d", p > 0 ? ", " : "", llvm_ty(pty), p);
        }
        lb_printf(&b, ") !dbg !%d {\n", sp_id);
        lb_printf(&b, "entry:\n");
        if (any_allocas) {
            for (int l = 0; l < fn->local_count; l++) {
                if (!var_needs_alloca[l]) continue;
                const char *lty = llvm_ty(var_ty[l]);
                lb_printf(&b, "  %%l.%d = alloca %s, align 8\n", l, lty);
                if (param_slot_to_arg[l] < 0) {
                    const char *z = (llvm_ty_kind(var_ty[l]) == LL_K_PTR) ? "null" :
                                    (ir_is_float(var_ty[l]) ? "0.0" : "0");
                    lb_printf(&b, "  store %s %s, ptr %%l.%d, align 8\n", lty, z, l);
                }
            }
            for (int t = 0; t < fn->temp_count; t++) {
                if (temp_is_ssa[t]) continue;
                const char *lty = llvm_ty(temp_ty[t]);
                const char *z = (llvm_ty_kind(temp_ty[t]) == LL_K_PTR) ? "null" :
                                (ir_is_float(temp_ty[t]) ? "0.0" : "0");
                lb_printf(&b, "  %%ta.%d = alloca %s, align 8\n", t, lty);
                lb_printf(&b, "  store %s %s, ptr %%ta.%d, align 8\n", lty, z, t);
            }
            for (int p = 0; p < fn->param_count; p++) {
                int s = fn->param_slots ? fn->param_slots[p] : p;
                if (s >= 0 && s < fn->local_count && var_needs_alloca[s]) {
                    IRType pty = fn->param_types ? fn->param_types[p] : IR_TY_I64;
                    lb_printf(&b, "  store %s %%arg.%d, ptr %%l.%d, align 8\n", llvm_ty(pty), p, s);
                }
            }
        }
        if (fn->block_count == 0) {
            if (fn->return_type == IR_TY_VOID) {
                lb_printf(&b, "  ret void\n");
            } else {
                const char *z = (llvm_ty_kind(fn->return_type) == LL_K_PTR) ? "null" :
                                (ir_is_float(fn->return_type) ? "0.0" : "0");
                lb_printf(&b, "  ret %s %s\n", llvm_ty(fn->return_type), z);
            }
        } else {
            lb_printf(&b, "  br label %%bb.0\n");
        }

        int ssa_seq = 1;
        IROperand *pending_arg_ops = NULL;
        int arg_cnt = 0;
        int arg_cap = 0;
        typedef struct {
            IROperand dest;
            char val_reg[128];
            IRType ty;
        } DeferredPhiBind;
        DeferredPhiBind *def_phis = NULL;
        size_t def_phi_cnt = 0;
        size_t def_phi_cap = 0;
        bool fn_emit_ok = true;

        for (size_t bi = 0; bi < fn->block_count && fn_emit_ok; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            lb_printf(&b, "bb.%zu:\n", bi);
            def_phi_cnt = 0;

            for (size_t k = 0; k < bb->inst_count && fn_emit_ok; k++) {
                const IRInst *ins = &bb->insts[k];
                char r1[128], r2[128], r3[128], lhs[128];

                if (ins->opcode != IR_PHI && def_phi_cnt > 0) {
                    for (size_t dp = 0; dp < def_phi_cnt; dp++) {
                        emit_store_or_bind_dest(&b, &fs, &def_phis[dp].dest,
                                                def_phis[dp].val_reg, def_phis[dp].ty,
                                                &ssa_seq, "");
                    }
                    def_phi_cnt = 0;
                }

                char dbg_suffix[48] = "";
                if (ins->line > 0 && ins->opcode != IR_PHI) {
                    int md_id = next_dbg_id++;
                    if (dbg_loc_cnt == dbg_loc_cap) {
                        dbg_loc_cap *= 2;
                        dbg_locs = (DbgLocRec *)ak_realloc(dbg_locs, dbg_loc_cap * sizeof(DbgLocRec));
                    }
                    dbg_locs[dbg_loc_cnt++] = (DbgLocRec){
                        (uint32_t)ins->line,
                        (uint32_t)(ins->column > 0 ? ins->column : 1),
                        sp_id, md_id
                    };
                    snprintf(dbg_suffix, sizeof(dbg_suffix), ", !dbg !%d", md_id);
                }

                switch (ins->opcode) {
                    case IR_PHI: {
                        IRType pty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        if (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 &&
                            ins->dest.as.temp_id < tc && temp_is_ssa[ins->dest.as.temp_id] &&
                            temp_ty[ins->dest.as.temp_id] != IR_TY_VOID) {
                            pty = temp_ty[ins->dest.as.temp_id];
                        }
                        const char *lpty = llvm_ty(pty);
                        LlvmTyKind pk = llvm_ty_kind(pty);
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, pty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = phi %s ", lhs, lpty);
                        for (size_t pi = 0; pi < ins->phi_count; pi++) {
                            const IROperand *pv = &ins->phi_args[pi].value;
                            char valbuf[256];
                            if (pv->kind == OP_TEMP) {
                                int tid = pv->as.temp_id;
                                if (tid >= 0 && tid < tc && temp_is_ssa[tid] &&
                                    llvm_ty_kind(temp_ty[tid]) == pk) {
                                    snprintf(valbuf, sizeof(valbuf), "%%t.%d", tid);
                                } else {
                                    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                             "LLVM backend cannot lower non-SSA or type-mismatched IR_PHI incoming temp t%d in '%s'",
                                             tid, fn->name);
                                    fn_emit_ok = false;
                                    break;
                                }
                            } else if (pv->kind == OP_IMM_I64) {
                                if (pk == LL_K_PTR) {
                                    if (pv->as.imm_i64 == 0) snprintf(valbuf, sizeof(valbuf), "null");
                                    else snprintf(valbuf, sizeof(valbuf), "inttoptr (i64 %lld to ptr)", (long long)pv->as.imm_i64);
                                } else if (ir_is_float(pty)) {
                                    format_llvm_fp_literal((double)pv->as.imm_i64, pty, valbuf, sizeof(valbuf));
                                } else {
                                    snprintf(valbuf, sizeof(valbuf), "%lld", (long long)pv->as.imm_i64);
                                }
                            } else if (pv->kind == OP_IMM_F64) {
                                if (!ir_is_float(pty)) {
                                    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                             "LLVM backend received float immediate in non-float IR_PHI in '%s'",
                                             fn->name);
                                    fn_emit_ok = false;
                                    break;
                                }
                                format_llvm_fp_literal(pv->as.imm_f64, pty, valbuf, sizeof(valbuf));
                            } else if (pv->kind == OP_IMM_STR) {
                                size_t sid = pv->as.str_id;
                                const char *s = (sid < mod->string_count && mod->strings[sid]) ? mod->strings[sid] : "";
                                size_t slen = strlen(s) + 1;
                                if (pk == LL_K_PTR) {
                                    snprintf(valbuf, sizeof(valbuf),
                                             "getelementptr inbounds ([%zu x i8], ptr @.str.%zu, i64 0, i64 0)",
                                             slen, sid);
                                } else {
                                    snprintf(valbuf, sizeof(valbuf),
                                             "ptrtoint (ptr getelementptr inbounds ([%zu x i8], ptr @.str.%zu, i64 0, i64 0) to %s)",
                                             slen, sid, lpty);
                                }
                            } else {
                                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                         "LLVM backend encountered unsupported IR_PHI incoming operand kind %d in '%s'",
                                         (int)pv->kind, fn->name);
                                fn_emit_ok = false;
                                break;
                            }
                            lb_printf(&b, "%s[ %s, %%bb.%zu ]", pi > 0 ? ", " : "", valbuf, ins->phi_args[pi].pred_bb);
                        }
                        if (!fn_emit_ok) break;
                        lb_printf(&b, "\n");
                        bool direct_ssa = (ins->dest.kind == OP_TEMP && ins->dest.as.temp_id >= 0 &&
                                           ins->dest.as.temp_id < tc && temp_is_ssa[ins->dest.as.temp_id] &&
                                           llvm_ty_kind(temp_ty[ins->dest.as.temp_id]) == pk);
                        if (!direct_ssa) {
                            if (def_phi_cnt == def_phi_cap) {
                                def_phi_cap = def_phi_cap == 0 ? 16 : def_phi_cap * 2;
                                def_phis = (DeferredPhiBind *)ak_realloc(def_phis, def_phi_cap * sizeof(DeferredPhiBind));
                            }
                            def_phis[def_phi_cnt].dest = ins->dest;
                            snprintf(def_phis[def_phi_cnt].val_reg, sizeof(def_phis[def_phi_cnt].val_reg), "%s", lhs);
                            def_phis[def_phi_cnt].ty = pty;
                            def_phi_cnt++;
                        }
                        break;
                    }

                    case IR_MOV: {
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type :
                                     (ins->src1.type != IR_TY_VOID ? ins->src1.type : IR_TY_I64);
                        emit_load_typed(&b, mod, &fs, &ins->src1, dty, &ssa_seq, r1, sizeof(r1));
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, r1, dty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_ADD: case IR_SUB: case IR_MUL: case IR_DIV: case IR_MOD:
                    case IR_UDIV: case IR_UMOD: case IR_BIT_AND: case IR_BIT_OR: case IR_BIT_XOR:
                    case IR_SHL: case IR_SHR: case IR_USHR: {
                        IRType wty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        if (llvm_ty_kind(wty) == LL_K_PTR || ir_is_float(wty)) wty = IR_TY_I64;
                        const char *lwty = llvm_ty(wty);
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
                        emit_load_typed(&b, mod, &fs, &ins->src1, wty, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, wty, &ssa_seq, r2, sizeof(r2));
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, wty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = %s %s %s, %s%s\n", lhs, op, lwty, r1, r2, dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, wty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: {
                        IRType fty = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) ? IR_TY_F32 : IR_TY_F64;
                        const char *lfty = (fty == IR_TY_F32) ? "float" : "double";
                        const char *op = ins->opcode == IR_FADD ? "fadd" :
                                         ins->opcode == IR_FSUB ? "fsub" :
                                         ins->opcode == IR_FMUL ? "fmul" : "fdiv";
                        emit_load_typed(&b, mod, &fs, &ins->src1, fty, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, fty, &ssa_seq, r2, sizeof(r2));
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, fty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = %s %s %s, %s%s\n", lhs, op, lfty, r1, r2, dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, fty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_FNEG: {
                        IRType fty = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32) ? IR_TY_F32 : IR_TY_F64;
                        const char *lfty = (fty == IR_TY_F32) ? "float" : "double";
                        emit_load_typed(&b, mod, &fs, &ins->src1, fty, &ssa_seq, r1, sizeof(r1));
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, fty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = fneg %s %s%s\n", lhs, lfty, r1, dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, fty, &ssa_seq, dbg_suffix);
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
                        emit_load_typed(&b, mod, &fs, &ins->src1, fty, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, fty, &ssa_seq, r2, sizeof(r2));
                        int c = ssa_seq++;
                        lb_printf(&b, "  %%v%d = fcmp %s %s %s, %s%s\n", c, pred, lfty, r1, r2, dbg_suffix);
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_BOOL;
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, dty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = zext i1 %%v%d to %s%s\n", lhs, c, llvm_ty(dty), dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, dty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_EQ: case IR_NEQ: case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
                    case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE: {
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_BOOL;
                        if ((ins->opcode == IR_EQ || ins->opcode == IR_NEQ) &&
                            (ins->src1.type == IR_TY_STR || ins->src2.type == IR_TY_STR)) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_STR, &ssa_seq, r1, sizeof(r1));
                            emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_STR, &ssa_seq, r2, sizeof(r2));
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = call i64 @aksum_rt_str_eq(ptr %s, ptr %s)%s\n",
                                      res, r1, r2, dbg_suffix);
                            if (ins->opcode == IR_NEQ) {
                                int x = ssa_seq++;
                                lb_printf(&b, "  %%v%d = xor i64 %%v%d, 1\n", x, res);
                                res = x;
                            }
                            snprintf(lhs, sizeof(lhs), "%%v%d", res);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_I64, &ssa_seq, dbg_suffix);
                            break;
                        }
                        IRType cty = ins->src1.type != IR_TY_VOID ? ins->src1.type : IR_TY_I64;
                        if (llvm_ty_kind(cty) != llvm_ty_kind(ins->src2.type)) {
                            if (llvm_ty_kind(cty) == LL_K_PTR || llvm_ty_kind(ins->src2.type) == LL_K_PTR) cty = IR_TY_PTR;
                            else cty = IR_TY_I64;
                        }
                        if (ir_is_float(cty)) cty = IR_TY_I64;
                        const char *pred = ins->opcode == IR_EQ ? "eq" :
                                           ins->opcode == IR_NEQ ? "ne" :
                                           ins->opcode == IR_LT ? "slt" :
                                           ins->opcode == IR_LTE ? "sle" :
                                           ins->opcode == IR_GT ? "sgt" :
                                           ins->opcode == IR_GTE ? "sge" :
                                           ins->opcode == IR_ULT ? "ult" :
                                           ins->opcode == IR_ULTE ? "ule" :
                                           ins->opcode == IR_UGT ? "ugt" : "uge";
                        emit_load_typed(&b, mod, &fs, &ins->src1, cty, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, cty, &ssa_seq, r2, sizeof(r2));
                        int c = ssa_seq++;
                        lb_printf(&b, "  %%v%d = icmp %s %s %s, %s%s\n", c, pred, llvm_ty(cty), r1, r2, dbg_suffix);
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, dty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = zext i1 %%v%d to %s%s\n", lhs, c, llvm_ty(dty), dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, dty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_NEG: {
                        IRType wty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        if (!ll_is_int_kind(llvm_ty_kind(wty))) wty = IR_TY_I64;
                        emit_load_typed(&b, mod, &fs, &ins->src1, wty, &ssa_seq, r1, sizeof(r1));
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, wty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = sub %s 0, %s%s\n", lhs, llvm_ty(wty), r1, dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, wty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_NOT: {
                        IRType sty = ins->src1.type != IR_TY_VOID ? ins->src1.type : IR_TY_I64;
                        if (ir_is_float(sty)) sty = IR_TY_I64;
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_BOOL;
                        const char *zero = llvm_ty_kind(sty) == LL_K_PTR ? "null" : "0";
                        emit_load_typed(&b, mod, &fs, &ins->src1, sty, &ssa_seq, r1, sizeof(r1));
                        int c = ssa_seq++;
                        lb_printf(&b, "  %%v%d = icmp eq %s %s, %s%s\n", c, llvm_ty(sty), r1, zero, dbg_suffix);
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, dty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = zext i1 %%v%d to %s%s\n", lhs, c, llvm_ty(dty), dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, dty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_BIT_NOT: {
                        IRType wty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        if (!ll_is_int_kind(llvm_ty_kind(wty))) wty = IR_TY_I64;
                        emit_load_typed(&b, mod, &fs, &ins->src1, wty, &ssa_seq, r1, sizeof(r1));
                        emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, wty, &ssa_seq, lhs, sizeof(lhs));
                        lb_printf(&b, "  %s = xor %s %s, -1%s\n", lhs, llvm_ty(wty), r1, dbg_suffix);
                        emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, wty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_CAST: {
                        IRType st = ins->src1.type != IR_TY_VOID ? ins->src1.type : IR_TY_I64;
                        IRType dt = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        if (dt == IR_TY_BOOL) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, st, &ssa_seq, r1, sizeof(r1));
                            int c = ssa_seq++;
                            if (ir_is_float(st)) {
                                lb_printf(&b, "  %%v%d = fcmp une %s %s, 0.0%s\n", c, llvm_ty(st), r1, dbg_suffix);
                            } else {
                                lb_printf(&b, "  %%v%d = icmp ne %s %s, %s%s\n", c, llvm_ty(st), r1,
                                          llvm_ty_kind(st) == LL_K_PTR ? "null" : "0", dbg_suffix);
                            }
                            emit_def_binary_or_unary_begin(&b, &fs, &ins->dest, IR_TY_BOOL, &ssa_seq, lhs, sizeof(lhs));
                            lb_printf(&b, "  %s = zext i1 %%v%d to i8%s\n", lhs, c, dbg_suffix);
                            emit_def_binary_or_unary_end(&b, &fs, &ins->dest, lhs, IR_TY_BOOL, &ssa_seq, dbg_suffix);
                        } else {
                            emit_load_typed(&b, mod, &fs, &ins->src1, st, &ssa_seq, r1, sizeof(r1));
                            char cv[128];
                            coerce_llvm_val(&b, r1, st, dt, &ssa_seq, cv, sizeof(cv));
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, cv, dt, &ssa_seq, dbg_suffix);
                        }
                        break;
                    }

                    case IR_ARG:
                        if (arg_cnt == arg_cap) {
                            arg_cap = arg_cap == 0 ? 16 : arg_cap * 2;
                            pending_arg_ops = (IROperand *)ak_realloc(pending_arg_ops, (size_t)arg_cap * sizeof(IROperand));
                        }
                        pending_arg_ops[arg_cnt++] = ins->src1;
                        break;

                    case IR_CALL: {
                        int use_argc = ins->call_argc < arg_cnt ? ins->call_argc : arg_cnt;
                        int start = arg_cnt - use_argc;
                        LlvmCallSig sig = {0};
                        bool have_sig = lookup_fn_sig(mod, ins->call_target, &sig);
                        IRType rty = have_sig ? sig.ret_ty
                                              : (ins->dest.kind != OP_NONE ? ins->dest.type : IR_TY_VOID);
                        char (*loaded_args)[128] = use_argc > 0 ? ak_malloc((size_t)use_argc * sizeof(*loaded_args)) : NULL;
                        IRType *loaded_tys = use_argc > 0 ? (IRType *)ak_malloc((size_t)use_argc * sizeof(IRType)) : NULL;
                        for (int a = 0; a < use_argc; a++) {
                            IRType expected = (have_sig && a < sig.param_count) ? sig.param_types[a] :
                                              (pending_arg_ops[start + a].type != IR_TY_VOID
                                               ? pending_arg_ops[start + a].type : IR_TY_I64);
                            loaded_tys[a] = expected;
                            emit_load_typed(&b, mod, &fs, &pending_arg_ops[start + a],
                                            expected, &ssa_seq, loaded_args[a], sizeof(loaded_args[a]));
                        }
                        if (rty != IR_TY_VOID && ins->dest.kind != OP_NONE) {
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = call %s @%s(", res, llvm_ty(rty), ins->call_target);
                            for (int a = 0; a < use_argc; a++) {
                                lb_printf(&b, "%s%s %s", a > 0 ? ", " : "", llvm_ty(loaded_tys[a]), loaded_args[a]);
                            }
                            lb_printf(&b, ")%s\n", dbg_suffix);
                            snprintf(lhs, sizeof(lhs), "%%v%d", res);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, rty, &ssa_seq, dbg_suffix);
                        } else {
                            lb_printf(&b, "  call %s @%s(", rty == IR_TY_VOID ? "void" : llvm_ty(rty), ins->call_target);
                            for (int a = 0; a < use_argc; a++) {
                                lb_printf(&b, "%s%s %s", a > 0 ? ", " : "", llvm_ty(loaded_tys[a]), loaded_args[a]);
                            }
                            lb_printf(&b, ")%s\n", dbg_suffix);
                        }
                        free(loaded_args);
                        free(loaded_tys);
                        arg_cnt -= use_argc;
                        break;
                    }

                    case IR_FN_ADDR: {
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_PTR;
                        if (llvm_ty_kind(dty) == LL_K_PTR) {
                            char fptr[256];
                            snprintf(fptr, sizeof(fptr), "@%s", ins->call_target);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, fptr, IR_TY_PTR, &ssa_seq, dbg_suffix);
                        } else {
                            int r = ssa_seq++;
                            lb_printf(&b, "  %%v%d = ptrtoint ptr @%s to %s%s\n",
                                      r, ins->call_target, llvm_ty(dty), dbg_suffix);
                            snprintf(lhs, sizeof(lhs), "%%v%d", r);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, dty, &ssa_seq, dbg_suffix);
                        }
                        break;
                    }

                    case IR_CALL_INDIRECT: {
                        int use_argc = ins->call_argc < arg_cnt ? ins->call_argc : arg_cnt;
                        int start = arg_cnt - use_argc;
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_PTR, &ssa_seq, r1, sizeof(r1));
                        char (*loaded_args)[128] = use_argc > 0 ? ak_malloc((size_t)use_argc * sizeof(*loaded_args)) : NULL;
                        IRType *loaded_tys = use_argc > 0 ? (IRType *)ak_malloc((size_t)use_argc * sizeof(IRType)) : NULL;
                        for (int a = 0; a < use_argc; a++) {
                            loaded_tys[a] = pending_arg_ops[start + a].type != IR_TY_VOID
                                            ? pending_arg_ops[start + a].type : IR_TY_I64;
                            emit_load_typed(&b, mod, &fs, &pending_arg_ops[start + a],
                                            loaded_tys[a], &ssa_seq, loaded_args[a], sizeof(loaded_args[a]));
                        }
                        IRType rty = ins->dest.kind != OP_NONE && ins->dest.type != IR_TY_VOID
                                     ? ins->dest.type : IR_TY_VOID;
                        if (rty != IR_TY_VOID) {
                            int res = ssa_seq++;
                            lb_printf(&b, "  %%v%d = call %s %s(", res, llvm_ty(rty), r1);
                            for (int a = 0; a < use_argc; a++) {
                                lb_printf(&b, "%s%s %s", a > 0 ? ", " : "", llvm_ty(loaded_tys[a]), loaded_args[a]);
                            }
                            lb_printf(&b, ")%s\n", dbg_suffix);
                            snprintf(lhs, sizeof(lhs), "%%v%d", res);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, rty, &ssa_seq, dbg_suffix);
                        } else {
                            lb_printf(&b, "  call void %s(", r1);
                            for (int a = 0; a < use_argc; a++) {
                                lb_printf(&b, "%s%s %s", a > 0 ? ", " : "", llvm_ty(loaded_tys[a]), loaded_args[a]);
                            }
                            lb_printf(&b, ")%s\n", dbg_suffix);
                        }
                        free(loaded_args);
                        free(loaded_tys);
                        arg_cnt -= use_argc;
                        break;
                    }

                    case IR_ADDR_OF: {
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_PTR;
                        if (ins->src1.kind == OP_VAR && ins->src1.as.var.slot_id >= 0 &&
                            ins->src1.as.var.slot_id < lc && var_needs_alloca[ins->src1.as.var.slot_id]) {
                            snprintf(r1, sizeof(r1), "%%l.%d", ins->src1.as.var.slot_id);
                        } else if (ins->src1.kind == OP_TEMP && ins->src1.as.temp_id >= 0 &&
                                   ins->src1.as.temp_id < tc && !temp_is_ssa[ins->src1.as.temp_id]) {
                            snprintf(r1, sizeof(r1), "%%ta.%d", ins->src1.as.temp_id);
                        } else {
                            snprintf(r1, sizeof(r1), "null");
                        }
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, r1, IR_TY_PTR, &ssa_seq, dbg_suffix);
                        (void)dty;
                        break;
                    }

                    case IR_LOAD: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_PTR, &ssa_seq, r1, sizeof(r1));
                        if (ins->src2.kind != OP_NONE) {
                            emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                            int gp = ssa_seq++;
                            lb_printf(&b, "  %%v%d = getelementptr i8, ptr %s, i64 %s%s\n", gp, r1, r2, dbg_suffix);
                            snprintf(r1, sizeof(r1), "%%v%d", gp);
                        }
                        IRType dt = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        int res = ssa_seq++;
                        const char *ldt = llvm_ty(dt);
                        int align = (llvm_ty_kind(dt) == LL_K_I8) ? 1 :
                                    (llvm_ty_kind(dt) == LL_K_I16) ? 2 :
                                    (llvm_ty_kind(dt) == LL_K_I32 || llvm_ty_kind(dt) == LL_K_F32) ? 4 : 8;
                        lb_printf(&b, "  %%v%d = load %s, ptr %s, align %d%s\n", res, ldt, r1, align, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, dt, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_STORE: {
                        emit_load_typed(&b, mod, &fs, &ins->dest, IR_TY_PTR, &ssa_seq, r1, sizeof(r1));
                        if (ins->src1.kind != OP_NONE) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                            int gp = ssa_seq++;
                            lb_printf(&b, "  %%v%d = getelementptr i8, ptr %s, i64 %s%s\n", gp, r1, r2, dbg_suffix);
                            snprintf(r1, sizeof(r1), "%%v%d", gp);
                        }
                        IRType st = ins->src2.type != IR_TY_VOID ? ins->src2.type : IR_TY_I64;
                        emit_load_typed(&b, mod, &fs, &ins->src2, st, &ssa_seq, r3, sizeof(r3));
                        int align = (llvm_ty_kind(st) == LL_K_I8) ? 1 :
                                    (llvm_ty_kind(st) == LL_K_I16) ? 2 :
                                    (llvm_ty_kind(st) == LL_K_I32 || llvm_ty_kind(st) == LL_K_F32) ? 4 : 8;
                        lb_printf(&b, "  store %s %s, ptr %s, align %d%s\n", llvm_ty(st), r3, r1, align, dbg_suffix);
                        break;
                    }

                    case IR_GLOBAL_GET: {
                        size_t gid = (size_t)ins->src1.as.imm_i64;
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        int r = ssa_seq++;
                        lb_printf(&b, "  %%v%d = load i64, ptr @__ak_glob.%zu, align 8%s\n", r, gid, dbg_suffix);
                        snprintf(r1, sizeof(r1), "%%v%d", r);
                        char cv[128];
                        coerce_llvm_val(&b, r1, IR_TY_I64, dty, &ssa_seq, cv, sizeof(cv));
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, cv, dty, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_GLOBAL_SET: {
                        size_t gid = (size_t)ins->src1.as.imm_i64;
                        IRType sty = ins->src2.type != IR_TY_VOID ? ins->src2.type : IR_TY_I64;
                        emit_load_typed(&b, mod, &fs, &ins->src2, sty, &ssa_seq, r1, sizeof(r1));
                        char cv[128];
                        coerce_llvm_val(&b, r1, sty, IR_TY_I64, &ssa_seq, cv, sizeof(cv));
                        lb_printf(&b, "  store i64 %s, ptr @__ak_glob.%zu, align 8%s\n", cv, gid, dbg_suffix);
                        break;
                    }

                    case IR_GLOBAL_ADDR: {
                        size_t gid = (size_t)ins->src1.as.imm_i64;
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_U64;
                        if (llvm_ty_kind(dty) == LL_K_PTR) {
                            char gbuf[64];
                            snprintf(gbuf, sizeof(gbuf), "@__ak_glob.%zu", gid);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, gbuf, IR_TY_PTR, &ssa_seq, dbg_suffix);
                        } else {
                            int r = ssa_seq++;
                            lb_printf(&b, "  %%v%d = ptrtoint ptr @__ak_glob.%zu to %s%s\n",
                                      r, gid, llvm_ty(dty), dbg_suffix);
                            snprintf(lhs, sizeof(lhs), "%%v%d", r);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, dty, &ssa_seq, dbg_suffix);
                        }
                        break;
                    }

                    case IR_STACK_ALLOC: {
                        uint64_t sz = (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 > 0)
                                          ? (uint64_t)ins->src1.as.imm_i64
                                          : 8ULL;
                        uint64_t al = (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 > 0)
                                          ? (uint64_t)ins->src2.as.imm_i64
                                          : 8ULL;
                        int ap = ssa_seq++;
                        lb_printf(&b, "  %%v%d = alloca i8, i64 %llu, align %llu%s\n",
                                  ap, (unsigned long long)sz, (unsigned long long)al, dbg_suffix);
                        IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_PTR;
                        if (llvm_ty_kind(dty) == LL_K_PTR) {
                            snprintf(lhs, sizeof(lhs), "%%v%d", ap);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_PTR, &ssa_seq, dbg_suffix);
                        } else {
                            int pi = ssa_seq++;
                            lb_printf(&b, "  %%v%d = ptrtoint ptr %%v%d to %s%s\n",
                                      pi, ap, llvm_ty(dty), dbg_suffix);
                            snprintf(lhs, sizeof(lhs), "%%v%d", pi);
                            emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, dty, &ssa_seq, dbg_suffix);
                        }
                        break;
                    }

                    case IR_VLOAD: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_PTR, &ssa_seq, r1, sizeof(r1));
                        if (ins->src2.kind != OP_NONE) {
                            emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                            int gp = ssa_seq++;
                            lb_printf(&b, "  %%v%d = getelementptr i8, ptr %s, i64 %s%s\n", gp, r1, r2, dbg_suffix);
                            snprintf(r1, sizeof(r1), "%%v%d", gp);
                        }
                        IRType dt = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                        int res = ssa_seq++;
                        const char *ldt = llvm_ty(dt);
                        int align = (llvm_ty_kind(dt) == LL_K_I8) ? 1 :
                                    (llvm_ty_kind(dt) == LL_K_I16) ? 2 :
                                    (llvm_ty_kind(dt) == LL_K_I32 || llvm_ty_kind(dt) == LL_K_F32) ? 4 : 8;
                        lb_printf(&b, "  %%v%d = load volatile %s, ptr %s, align %d%s\n", res, ldt, r1, align, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, dt, &ssa_seq, dbg_suffix);
                        break;
                    }

                    case IR_VSTORE: {
                        emit_load_typed(&b, mod, &fs, &ins->dest, IR_TY_PTR, &ssa_seq, r1, sizeof(r1));
                        if (ins->src1.kind != OP_NONE) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                            int gp = ssa_seq++;
                            lb_printf(&b, "  %%v%d = getelementptr i8, ptr %s, i64 %s%s\n", gp, r1, r2, dbg_suffix);
                            snprintf(r1, sizeof(r1), "%%v%d", gp);
                        }
                        IRType st = ins->src2.type != IR_TY_VOID ? ins->src2.type : IR_TY_I64;
                        emit_load_typed(&b, mod, &fs, &ins->src2, st, &ssa_seq, r3, sizeof(r3));
                        int align = (llvm_ty_kind(st) == LL_K_I8) ? 1 :
                                    (llvm_ty_kind(st) == LL_K_I16) ? 2 :
                                    (llvm_ty_kind(st) == LL_K_I32 || llvm_ty_kind(st) == LL_K_F32) ? 4 : 8;
                        lb_printf(&b, "  store volatile %s %s, ptr %s, align %d%s\n", llvm_ty(st), r3, r1, align, dbg_suffix);
                        break;
                    }

                    case IR_HW_OP: {
                        int use_argc = ins->call_argc < arg_cnt ? ins->call_argc : arg_cnt;
                        arg_cnt -= use_argc;
                        if (ins->dest.kind != OP_NONE) {
                            IRType dty = ins->dest.type != IR_TY_VOID ? ins->dest.type : IR_TY_I64;
                            emit_store_or_bind_dest(&b, &fs, &ins->dest,
                                                    llvm_ty_kind(dty) == LL_K_PTR ? "null" : "0",
                                                    dty, &ssa_seq, dbg_suffix);
                        }
                        break;
                    }

                    case IR_ARRAY_NEW: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_array_new(i64 %s, i64 %s)%s\n", res, r1, r2, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_I64, &ssa_seq, dbg_suffix);
                        break;
                    }
                    case IR_ARRAY_PUSH:
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                        lb_printf(&b, "  call void @aksum_rt_array_push(i64 %s, i64 %s)%s\n", r1, r2, dbg_suffix);
                        break;
                    case IR_ARRAY_GET: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_array_get(i64 %s, i64 %s, i64 %zu, i64 %zu)%s\n",
                                  res, r1, r2, ins->line, ins->column, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_I64, &ssa_seq, dbg_suffix);
                        break;
                    }
                    case IR_ARRAY_SET:
                        emit_load_typed(&b, mod, &fs, &ins->dest, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r3, sizeof(r3));
                        lb_printf(&b, "  call void @aksum_rt_array_set(i64 %s, i64 %s, i64 %s, i64 %zu, i64 %zu)%s\n",
                                  r1, r2, r3, ins->line, ins->column, dbg_suffix);
                        break;
                    case IR_STRUCT_NEW: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_struct_new(i64 %s)%s\n", res, r1, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_I64, &ssa_seq, dbg_suffix);
                        break;
                    }
                    case IR_STRUCT_GET: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call i64 @aksum_rt_struct_get(i64 %s, i64 %s)%s\n", res, r1, r2, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_I64, &ssa_seq, dbg_suffix);
                        break;
                    }
                    case IR_STRUCT_SET:
                        emit_load_typed(&b, mod, &fs, &ins->dest, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r2, sizeof(r2));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_I64, &ssa_seq, r3, sizeof(r3));
                        lb_printf(&b, "  call void @aksum_rt_struct_set(i64 %s, i64 %s, i64 %s)%s\n", r1, r2, r3, dbg_suffix);
                        break;

                    case IR_PRINT_VAL:
                        if (ins->src1.type == IR_TY_STR) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_STR, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_str(ptr %s)%s\n", r1, dbg_suffix);
                        } else if (ins->src1.type == IR_TY_F64) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_F64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_f64(double %s)%s\n", r1, dbg_suffix);
                        } else if (ins->src1.type == IR_TY_F32) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_F64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_f64(double %s)%s\n", r1, dbg_suffix);
                        } else if (ins->src1.type == IR_TY_BOOL) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_bool(i64 %s)%s\n", r1, dbg_suffix);
                        } else if (ins->src1.type == IR_TY_CHAR) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_PTR, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_char(ptr %s)%s\n", r1, dbg_suffix);
                        } else if (ins->src1.type == IR_TY_ARRAY) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_array(i64 %s)%s\n", r1, dbg_suffix);
                        } else if (ir_is_unsigned(ins->src1.type)) {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_U64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_u64(i64 %s)%s\n", r1, dbg_suffix);
                        } else {
                            emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_I64, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  call void @aksum_rt_print_i64(i64 %s)%s\n", r1, dbg_suffix);
                        }
                        break;

                    case IR_PRINT_SPACE:
                        lb_printf(&b, "  call void @aksum_rt_print_space()%s\n", dbg_suffix);
                        break;
                    case IR_PRINT_NL:
                        lb_printf(&b, "  call void @aksum_rt_print_nl()%s\n", dbg_suffix);
                        break;
                    case IR_STR_CONCAT: {
                        emit_load_typed(&b, mod, &fs, &ins->src1, IR_TY_STR, &ssa_seq, r1, sizeof(r1));
                        emit_load_typed(&b, mod, &fs, &ins->src2, IR_TY_STR, &ssa_seq, r2, sizeof(r2));
                        int res = ssa_seq++;
                        lb_printf(&b, "  %%v%d = call ptr @aksum_rt_str_concat(ptr %s, ptr %s)%s\n",
                                  res, r1, r2, dbg_suffix);
                        snprintf(lhs, sizeof(lhs), "%%v%d", res);
                        emit_store_or_bind_dest(&b, &fs, &ins->dest, lhs, IR_TY_STR, &ssa_seq, dbg_suffix);
                        break;
                    }
                    case IR_JMP:
                        lb_printf(&b, "  br label %%bb.%zu%s\n", ins->target_bb, dbg_suffix);
                        break;
                    case IR_BR: {
                        IRType bty = ins->src1.type != IR_TY_VOID ? ins->src1.type : IR_TY_I64;
                        if (ir_is_float(bty)) bty = IR_TY_I64;
                        emit_load_typed(&b, mod, &fs, &ins->src1, bty, &ssa_seq, r1, sizeof(r1));
                        int c = ssa_seq++;
                        lb_printf(&b, "  %%v%d = icmp ne %s %s, %s%s\n",
                                  c, llvm_ty(bty), r1,
                                  llvm_ty_kind(bty) == LL_K_PTR ? "null" : "0", dbg_suffix);
                        lb_printf(&b, "  br i1 %%v%d, label %%bb.%zu, label %%bb.%zu%s\n",
                                  c, ins->target_bb, ins->false_bb, dbg_suffix);
                        break;
                    }
                    case IR_RET:
                        if (fn->return_type == IR_TY_VOID) {
                            lb_printf(&b, "  ret void%s\n", dbg_suffix);
                        } else if (ins->src1.kind == OP_NONE) {
                            const char *z = (llvm_ty_kind(fn->return_type) == LL_K_PTR) ? "null" :
                                            (ir_is_float(fn->return_type) ? "0.0" : "0");
                            lb_printf(&b, "  ret %s %s%s\n", llvm_ty(fn->return_type), z, dbg_suffix);
                        } else {
                            emit_load_typed(&b, mod, &fs, &ins->src1, fn->return_type, &ssa_seq, r1, sizeof(r1));
                            lb_printf(&b, "  ret %s %s%s\n", llvm_ty(fn->return_type), r1, dbg_suffix);
                        }
                        break;
                }
            }
            if (def_phi_cnt > 0) {
                for (size_t dp = 0; dp < def_phi_cnt; dp++) {
                    emit_store_or_bind_dest(&b, &fs, &def_phis[dp].dest,
                                            def_phis[dp].val_reg, def_phis[dp].ty,
                                            &ssa_seq, "");
                }
            }
            bool has_term = (bb->inst_count > 0 &&
                             (bb->insts[bb->inst_count - 1].opcode == IR_JMP ||
                              bb->insts[bb->inst_count - 1].opcode == IR_BR ||
                              bb->insts[bb->inst_count - 1].opcode == IR_RET));
            if (!has_term) {
                if (bi + 1 < fn->block_count) {
                    lb_printf(&b, "  br label %%bb.%zu\n", bi + 1);
                } else if (fn->return_type == IR_TY_VOID) {
                    lb_printf(&b, "  ret void\n");
                } else {
                    const char *z = (llvm_ty_kind(fn->return_type) == LL_K_PTR) ? "null" :
                                    (ir_is_float(fn->return_type) ? "0.0" : "0");
                    lb_printf(&b, "  ret %s %s\n", llvm_ty(fn->return_type), z);
                }
            }
        }
        lb_printf(&b, "}\n\n");

        free(pending_arg_ops);
        free(def_phis);
        free(temp_defs);
        free(temp_used);
        free(temp_addr);
        free(temp_is_ssa);
        free(temp_ty);
        free(var_written_or_addr);
        free(var_referenced);
        free(var_needs_alloca);
        free(var_ty);
        free(param_slot_to_arg);
        if (!fn_emit_ok) {
            free(dbg_locs);
            free(b.buf);
            return false;
        }
    }

    if (has_entry) {
        lb_printf(&b, "define i32 @main() {\nentry:\n");
        lb_printf(&b, "  call void @aksum_rt_init()\n");
        if (entry_ret_ty == IR_TY_VOID) {
            lb_printf(&b, "  call void @aksum_entry()\n");
            lb_printf(&b, "  call void @aksum_rt_shutdown()\n");
            lb_printf(&b, "  ret i32 0\n}\n\n");
        } else {
            const char *er = llvm_ty(entry_ret_ty);
            lb_printf(&b, "  %%ec.raw = call %s @aksum_entry()\n", er);
            lb_printf(&b, "  call void @aksum_rt_shutdown()\n");
            if (llvm_ty_kind(entry_ret_ty) == LL_K_I32) {
                lb_printf(&b, "  ret i32 %%ec.raw\n}\n\n");
            } else {
                int tmp = 1;
                char cr[64];
                coerce_llvm_val(&b, "%ec.raw", entry_ret_ty, IR_TY_I32, &tmp, cr, sizeof(cr));
                lb_printf(&b, "  ret i32 %s\n}\n\n", cr);
            }
        }
    }

    /* Emit standard DWARF-4 LLVM debug metadata */
    lb_printf(&b, "!llvm.dbg.cu = !{!0}\n");
    lb_printf(&b, "!llvm.module.flags = !{!1, !2}\n");
    lb_printf(&b, "!0 = distinct !DICompileUnit(language: DW_LANG_C99, file: !3, producer: \"AKSUM 3.0.1\", "
                  "isOptimized: %s, runtimeVersion: 0, emissionKind: FullDebug)\n",
              mod->opt_level > 0 ? "true" : "false");
    lb_printf(&b, "!1 = !{i32 2, !\"Dwarf Version\", i32 4}\n");
    lb_printf(&b, "!2 = !{i32 2, !\"Debug Info Version\", i32 3}\n");
    lb_printf(&b, "!3 = !DIFile(filename: \"");
    emit_di_escaped(&b, src_base);
    lb_printf(&b, "\", directory: \"");
    emit_di_escaped(&b, src_dir);
    lb_printf(&b, "\")\n");
    lb_printf(&b, "!4 = !DISubroutineType(types: !5)\n");
    lb_printf(&b, "!5 = !{null}\n");

    for (size_t f = 0; f < fn_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        const char *fname = fn->export_name ? fn->export_name : (fn->asm_name ? fn->asm_name : fn->name);
        size_t fline = 1;
        for (size_t bi = 0; bi < fn->block_count && fline == 1; bi++) {
            for (size_t k = 0; k < fn->blocks[bi].inst_count; k++) {
                if (fn->blocks[bi].insts[k].line > 0) {
                    fline = fn->blocks[bi].insts[k].line;
                    break;
                }
            }
        }
        lb_printf(&b, "!%d = distinct !DISubprogram(name: \"", 6 + (int)f);
        emit_di_escaped(&b, fname);
        lb_printf(&b, "\", scope: !3, file: !3, line: %zu, type: !4, scopeLine: %zu, "
                      "spFlags: DISPFlagDefinition, unit: !0)\n", fline, fline);
    }
    for (size_t i = 0; i < dbg_loc_cnt; i++) {
        lb_printf(&b, "!%d = !DILocation(line: %u, column: %u, scope: !%d)\n",
                  dbg_locs[i].md_id, dbg_locs[i].line, dbg_locs[i].col, dbg_locs[i].scope_id);
    }

    free(dbg_locs);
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
#if defined(_WIN32)
    int rc = -1;
    if (!ak_win32_spawn_wait(argv[0], argv, &rc, NULL, 0)) return false;
    return rc == 0;
#else
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
#endif
}

bool codegen_llvm_build(const IRModule *mod, AksumTargetArch target, const char *out_path,
                        bool emit_obj, bool emit_asm, int opt_level, DiagList *diags) {
    if (!mod || !out_path) return false;
    AksumTargetInfo tinfo = {0};
    if (target == AK_TARGET_AARCH64_LINUX || target == AK_TARGET_AARCH64_EXPERIMENTAL) {
        aksum_resolve_target("aarch64-linux-gnu", &tinfo);
    } else if (target == AK_TARGET_X86_64_WINDOWS) {
        aksum_resolve_target("x86_64-pc-windows-gnu", &tinfo);
    } else {
        aksum_resolve_target("x86_64-linux-gnu", &tinfo);
    }

    char ll_tmp[512];
    snprintf(ll_tmp, sizeof(ll_tmp), "%s.ak.ll", out_path);
    if (!codegen_llvm_emit_file_for_target(mod, target, ll_tmp, diags)) return false;

    const char *llc_opt_flag = opt_level >= 3 ? "-O3" : (opt_level == 2 ? "-O2" : (opt_level == 1 ? "-O1" : "-O0"));
    const char *clang_opt_flag = mod->opt_size ? "-Os" : llc_opt_flag;
    const char *ft = emit_asm ? "asm" : "obj";
    if (emit_obj || emit_asm) {
        char mtriple[128];
        snprintf(mtriple, sizeof(mtriple), "-mtriple=%s", tinfo.llvm_triple);
        char *llc_args[] = {"llc", mtriple, (char *)llc_opt_flag, "-filetype", (char *)ft, ll_tmp, "-o", (char *)out_path, NULL};
        if (run_exec_tool(llc_args)) {
            unlink(ll_tmp);
            return true;
        }
        char *clang_args[] = {"clang", "-target", (char *)tinfo.llvm_triple, (char *)clang_opt_flag,
                              emit_asm ? "-S" : "-c", ll_tmp, "-o", (char *)out_path, NULL};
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

    char rt_lib[4096] = {0};
    bool have_rt = toolchain_find_runtime_lib(NULL, rt_lib, sizeof(rt_lib));
    char *clang_exe[12];
    int ci = 0;
    clang_exe[ci++] = "clang";
    clang_exe[ci++] = "-target";
    clang_exe[ci++] = (char *)tinfo.llvm_triple;
    clang_exe[ci++] = (char *)clang_opt_flag;
    clang_exe[ci++] = ll_tmp;
    if (have_rt) clang_exe[ci++] = rt_lib;
    clang_exe[ci++] = "-lm";
    clang_exe[ci++] = "-ldl";
    clang_exe[ci++] = "-lpthread";
    clang_exe[ci++] = "-o";
    clang_exe[ci++] = (char *)out_path;
    clang_exe[ci] = NULL;
    if (run_exec_tool(clang_exe)) {
        unlink(ll_tmp);
        return true;
    }
    unlink(ll_tmp);
    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
             "LLVM backend requires 'clang' on PATH to link native executables (use --emit-llvm to output .ll IR directly)");
    return false;
}

/* ==================== Unified Backend Interface ==================== */

static bool native_x86_64_emit_asm(const IRModule *mod, AksumTargetArch target,
                                   const char *out_path, DiagList *diags) {
    (void)target;
    return codegen_x86_64_emit(mod, out_path, diags);
}

static bool native_x86_64_build(const AksumBackendCompileRequest *req, DiagList *diags) {
    if (!req || !req->mod || !req->out_path) return false;
    if (req->emit_asm && !req->run_after_build) {
        char asm_copy[4104];
        snprintf(asm_copy, sizeof(asm_copy), "%s.s", req->out_path);
        codegen_x86_64_emit(req->mod, asm_copy, diags);
    }
    CodegenBuildOpts opts = {0};
    if (req->build_opts) opts = *req->build_opts;
    if (req->target == AK_TARGET_X86_64_NONE_ELF || req->target == AK_TARGET_X86_64_AKSUM_OS) {
        opts.bare_metal = true;
        opts.freestanding = true;
    }
    return codegen_elf64_build_with_opts(req->mod, req->out_path, &opts, diags);
}

static bool native_arm64_emit_asm(const IRModule *mod, AksumTargetArch target,
                                  const char *out_path, DiagList *diags) {
    (void)mod; (void)target; (void)out_path;
    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
             "AArch64 textual assembly dump is not used by native direct ELF64 backend (use --emit-llvm for IR/ASM)");
    return false;
}

static bool native_arm64_build(const AksumBackendCompileRequest *req, DiagList *diags) {
    if (!req || !req->mod || !req->out_path) return false;
#if !defined(__aarch64__)
    if (req->run_after_build) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot execute AArch64 binary directly on x86_64 host (use 'aksum build --target aarch64-linux' to cross-compile)");
        return false;
    }
#endif
    CodegenBuildOpts empty_opts = {0};
    const CodegenBuildOpts *opts = req->build_opts ? req->build_opts : &empty_opts;
    return codegen_arm64_build_with_opts(req->mod, req->out_path, opts, diags);
}

static bool llvm_backend_emit_asm(const IRModule *mod, AksumTargetArch target,
                                  const char *out_path, DiagList *diags) {
    return codegen_llvm_build(mod, target, out_path, false, true, mod ? mod->opt_level : 2, diags);
}

static bool llvm_backend_build(const AksumBackendCompileRequest *req, DiagList *diags) {
    if (!req || !req->mod || !req->out_path) return false;
    if (req->emit_llvm && !req->run_after_build) {
        return codegen_llvm_emit_file_for_target(req->mod, req->target, req->out_path, diags);
    }
    const CodegenBuildOpts *opts = req->build_opts;
    return codegen_llvm_build(req->mod, req->target, req->out_path,
                              opts ? opts->emit_obj : false,
                              req->emit_asm, req->opt_level, diags);
}

static const AksumBackendOps g_x86_64_ops = {
    .name = "x86_64-native",
    .emit_ir_text = codegen_llvm_emit_file_for_target,
    .emit_asm = native_x86_64_emit_asm,
    .build_artifact = native_x86_64_build
};

static const AksumBackendOps g_arm64_ops = {
    .name = "aarch64-native",
    .emit_ir_text = codegen_llvm_emit_file_for_target,
    .emit_asm = native_arm64_emit_asm,
    .build_artifact = native_arm64_build
};

static bool native_wasm_emit_asm(const IRModule *mod, AksumTargetArch target,
                                 const char *out_path, DiagList *diags) {
    (void)mod; (void)target; (void)out_path;
    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
             "Textual assembly is not emitted for direct WebAssembly binary backend (use --emit-llvm for LLVM IR)");
    return false;
}

static bool native_wasm_build(const AksumBackendCompileRequest *req, DiagList *diags) {
    if (!req || !req->mod || !req->out_path) return false;
    if (req->run_after_build) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot execute WebAssembly binary directly via native ELF runner (use 'aksum build --target %s')",
                 req->target == AK_TARGET_WASM32 ? "wasm32" : "wasm32-wasi");
        return false;
    }
    WasmEmitOpts wopts = {0};
    wopts.mode = (req->target == AK_TARGET_WASM32) ? WASM_TARGET_STANDALONE : WASM_TARGET_WASI;
    wopts.opt_level = req->opt_level;
    wopts.opt_size = req->mod->opt_size;
    wopts.emit_name_section = !req->mod->opt_size;
    wopts.initial_pages = 4;
    return codegen_wasm_emit_file(req->mod, &wopts, req->out_path, diags);
}

static const AksumBackendOps g_wasm_ops = {
    .name = "wasm32-native",
    .emit_ir_text = codegen_llvm_emit_file_for_target,
    .emit_asm = native_wasm_emit_asm,
    .build_artifact = native_wasm_build
};

static bool native_win64_emit_asm(const IRModule *mod, AksumTargetArch target,
                                  const char *out_path, DiagList *diags) {
    (void)mod; (void)target; (void)out_path;
    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
             "Textual assembly is not emitted for direct PE32+ Windows x64 backend (use --emit-llvm for LLVM IR)");
    return false;
}

static bool native_win64_build(const AksumBackendCompileRequest *req, DiagList *diags) {
    if (!req || !req->mod || !req->out_path) return false;
#if !defined(_WIN32)
    if (req->run_after_build) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot execute Windows PE32+ binary directly on non-Windows host (use 'aksum build --target x86_64-pc-windows-gnu' to cross-compile)");
        return false;
    }
#endif
    return codegen_pe64_emit_exe(req->mod, req->out_path, diags);
}

static const AksumBackendOps g_win64_ops = {
    .name = "x86_64-windows-pe64",
    .emit_ir_text = codegen_llvm_emit_file_for_target,
    .emit_asm = native_win64_emit_asm,
    .build_artifact = native_win64_build
};

static const AksumBackendOps g_llvm_ops = {
    .name = "llvm",
    .emit_ir_text = codegen_llvm_emit_file_for_target,
    .emit_asm = llvm_backend_emit_asm,
    .build_artifact = llvm_backend_build
};

const AksumBackendOps *aksum_get_backend_ops(AksumBackendKind backend, AksumTargetArch target) {
    if (backend == AK_BACKEND_LLVM || target == AK_TARGET_LLVM_IR) {
        return &g_llvm_ops;
    }
    if (target == AK_TARGET_WASM32_WASI || target == AK_TARGET_WASM32) {
        return &g_wasm_ops;
    }
    if (target == AK_TARGET_AARCH64_LINUX || target == AK_TARGET_AARCH64_EXPERIMENTAL) {
        return &g_arm64_ops;
    }
    if (target == AK_TARGET_X86_64_WINDOWS) {
        return &g_win64_ops;
    }
    return &g_x86_64_ops;
}

bool aksum_backend_compile(const AksumBackendCompileRequest *req, DiagList *diags) {
    if (!req || !req->mod || !req->out_path) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid backend compilation request");
        return false;
    }
    if (req->emit_llvm && !req->run_after_build) {
        return codegen_llvm_emit_file_for_target(req->mod, req->target, req->out_path, diags);
    }
    const AksumBackendOps *ops = aksum_get_backend_ops(req->backend, req->target);
    return ops->build_artifact(req, diags);
}
