#define _POSIX_C_SOURCE 200809L
#include "arm64_enc.h"
#include "backend.h"
#include "elf_obj.h"
#include "linker.h"
#include "mem.h"
#include "toolchain.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    uint8_t e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} A64Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} A64Phdr;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} A64Shdr;

typedef struct {
    uint64_t offset;
    uint32_t type;
    const char *sym_name;
    int64_t addend;
} A64PendingReloc;

typedef struct {
    A64PendingReloc *items;
    size_t count;
    size_t cap;
} A64RelocList;

typedef struct {
    bool emit_obj;
    const uint32_t *str_lbls;
    const size_t *str_ro_offs;
    uint32_t lbl_globals;
    A64RelocList *relocs;
} A64CodegenCtx;

typedef struct {
    uint32_t lbl_write_all;
    uint32_t lbl_alloc;
    uint32_t lbl_print_str;
    uint32_t lbl_print_nl;
    uint32_t lbl_print_space;
    uint32_t lbl_print_char;
    uint32_t lbl_print_bool;
    uint32_t lbl_print_u64;
    uint32_t lbl_print_i64;
    uint32_t lbl_print_f64;
    uint32_t lbl_str_len;
    uint32_t lbl_str_concat;
    uint32_t lbl_str_eq;
    uint32_t lbl_array_new;
    uint32_t lbl_array_push;
    uint32_t lbl_array_get;
    uint32_t lbl_array_set;
    uint32_t lbl_print_array;
    uint32_t lbl_struct_new;
    uint32_t lbl_struct_get;
    uint32_t lbl_struct_set;
    uint32_t lbl_syscall6;
    uint32_t lbl_trap_oob;
    uint32_t lbl_trap_div0;
    uint32_t lbl_div_check;
    uint32_t lbl_str_true;
    uint32_t lbl_str_false;
    uint32_t lbl_str_null;
} A64RtLabels;

static void add_reloc(A64RelocList *rl, uint64_t offset, uint32_t type, const char *sym_name, int64_t addend) {
    if (!rl) return;
    if (rl->count == rl->cap) {
        size_t nc = rl->cap == 0 ? 64 : rl->cap * 2;
        rl->items = (A64PendingReloc *)ak_realloc(rl->items, nc * sizeof(A64PendingReloc));
        rl->cap = nc;
    }
    rl->items[rl->count].offset = offset;
    rl->items[rl->count].type = type;
    rl->items[rl->count].sym_name = sym_name;
    rl->items[rl->count].addend = addend;
    rl->count++;
}

static int find_fn_idx(const IRModule *mod, const char *target) {
    if (!target) return -1;
    for (size_t i = 0; i < mod->function_count; i++) {
        const IRFunction *fn = &mod->functions[i];
        if ((fn->asm_name && strcmp(fn->asm_name, target) == 0) ||
            (fn->export_name && strcmp(fn->export_name, target) == 0) ||
            (fn->name && strcmp(fn->name, target) == 0)) {
            return (int)i;
        }
    }
    return -1;
}

static uint64_t op_slot_offset(const IROperand *op, int local_count) {
    if (op->kind == OP_VAR) return (uint64_t)op->as.var.slot_id * 8ULL;
    if (op->kind == OP_TEMP) return (uint64_t)(local_count + op->as.temp_id) * 8ULL;
    return 0ULL;
}

static void a64_load_fp_slot(A64Buf *b, A64Reg dst, uint64_t off) {
    if (off / 8ULL <= 4095ULL) {
        a64_ldr_x_uoff(b, dst, A64_FP, (uint16_t)(off / 8ULL));
    } else {
        a64_mov_imm64(b, A64_X16, off);
        a64_ldr_x_rr(b, dst, A64_FP, A64_X16);
    }
}

static void a64_store_fp_slot(A64Buf *b, A64Reg src, uint64_t off) {
    if (off / 8ULL <= 4095ULL) {
        a64_str_x_uoff(b, src, A64_FP, (uint16_t)(off / 8ULL));
    } else {
        a64_mov_imm64(b, A64_X16, off);
        a64_str_x_rr(b, src, A64_FP, A64_X16);
    }
}

static void a64_load_op(A64Buf *b, A64Reg dst, const IROperand *op, int local_count, const A64CodegenCtx *ctx) {
    if (op->kind == OP_IMM_I64) {
        a64_mov_imm64(b, dst, (uint64_t)op->as.imm_i64);
    } else if (op->kind == OP_IMM_F64) {
        if (op->type == IR_TY_F32) {
            float fv = (float)op->as.imm_f64;
            uint32_t bits32 = 0;
            memcpy(&bits32, &fv, 4);
            a64_mov_imm64(b, dst, (uint64_t)bits32);
        } else {
            uint64_t bits = 0;
            memcpy(&bits, &op->as.imm_f64, 8);
            a64_mov_imm64(b, dst, bits);
        }
    } else if (op->kind == OP_IMM_STR) {
        if (ctx->emit_obj) {
            int64_t addend = (int64_t)ctx->str_ro_offs[op->as.str_id];
            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADR_PREL_PG_HI21, ".rodata", addend);
            a64_adrp_nop(b, dst);
            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADD_ABS_LO12_NC, ".rodata", addend);
            a64_add_imm_lo12(b, dst, dst);
        } else {
            a64_adr_lbl(b, dst, ctx->str_lbls[op->as.str_id]);
        }
    } else if (op->kind == OP_VAR || op->kind == OP_TEMP) {
        a64_load_fp_slot(b, dst, op_slot_offset(op, local_count));
    } else {
        a64_mov_imm64(b, dst, 0);
    }
}

static void a64_store_op(A64Buf *b, A64Reg src, const IROperand *dest, int local_count) {
    if (dest->kind == OP_VAR || dest->kind == OP_TEMP) {
        a64_store_fp_slot(b, src, op_slot_offset(dest, local_count));
    }
}

static bool ir_is_float_ty(IRType t) { return t == IR_TY_F32 || t == IR_TY_F64; }
static bool ir_is_unsigned_ty(IRType t) {
    return t == IR_TY_U8 || t == IR_TY_U16 || t == IR_TY_U32 || t == IR_TY_U64;
}

static void a64_load_fp_reg(A64Buf *b, A64FPReg dd, A64Reg scratch, const IROperand *op,
                            bool is_f32, int local_count, const A64CodegenCtx *ctx) {
    a64_load_op(b, scratch, op, local_count, ctx);
    if (is_f32) a64_fmov_sx(b, dd, scratch);
    else a64_fmov_dx(b, dd, scratch);
}

static void a64_store_fp_reg(A64Buf *b, A64FPReg dd, A64Reg scratch, const IROperand *dest,
                             bool is_f32, int local_count) {
    if (is_f32) {
        a64_fmov_xs(b, scratch, dd);
        a64_uxtw(b, scratch, scratch);
    } else {
        a64_fmov_xd(b, scratch, dd);
    }
    a64_store_op(b, scratch, dest, local_count);
}

static uint32_t rt_lookup_lbl(const A64RtLabels *rt, const char *name) {
    if (!rt || !name) return UINT32_MAX;
    if (strcmp(name, "aksum_rt_print_i64") == 0) return rt->lbl_print_i64;
    if (strcmp(name, "aksum_rt_print_u64") == 0) return rt->lbl_print_u64;
    if (strcmp(name, "aksum_rt_print_f64") == 0) return rt->lbl_print_f64;
    if (strcmp(name, "aksum_rt_print_bool") == 0) return rt->lbl_print_bool;
    if (strcmp(name, "aksum_rt_print_char") == 0) return rt->lbl_print_char;
    if (strcmp(name, "aksum_rt_print_str") == 0) return rt->lbl_print_str;
    if (strcmp(name, "aksum_rt_print_nl") == 0) return rt->lbl_print_nl;
    if (strcmp(name, "aksum_rt_print_space") == 0) return rt->lbl_print_space;
    if (strcmp(name, "aksum_rt_str_len") == 0) return rt->lbl_str_len;
    if (strcmp(name, "aksum_rt_str_concat") == 0) return rt->lbl_str_concat;
    if (strcmp(name, "aksum_rt_str_eq") == 0) return rt->lbl_str_eq;
    if (strcmp(name, "aksum_rt_array_new") == 0) return rt->lbl_array_new;
    if (strcmp(name, "aksum_rt_array_push") == 0) return rt->lbl_array_push;
    if (strcmp(name, "aksum_rt_array_get") == 0) return rt->lbl_array_get;
    if (strcmp(name, "aksum_rt_array_set") == 0) return rt->lbl_array_set;
    if (strcmp(name, "aksum_rt_print_array") == 0) return rt->lbl_print_array;
    if (strcmp(name, "aksum_rt_struct_new") == 0) return rt->lbl_struct_new;
    if (strcmp(name, "aksum_rt_struct_get") == 0) return rt->lbl_struct_get;
    if (strcmp(name, "aksum_rt_struct_set") == 0) return rt->lbl_struct_set;
    if (strcmp(name, "aksum_rt_alloc") == 0 || strcmp(name, "__ak_alloc") == 0) return rt->lbl_alloc;
    if (strcmp(name, "aksum_rt_syscall6") == 0) return rt->lbl_syscall6;
    if (strcmp(name, "aksum_rt_div_check") == 0) return rt->lbl_div_check;
    return UINT32_MAX;
}

static void emit_rt_call(A64Buf *b, const A64CodegenCtx *ctx, const A64RtLabels *rt,
                         uint32_t rt_lbl, const char *sym_name) {
    if (ctx->emit_obj) {
        add_reloc(ctx->relocs, b->len, AK_R_AARCH64_CALL26, sym_name, 0);
        a64_emit32(b, 0x94000000u); /* BL #0 */
    } else if (rt && rt_lbl != UINT32_MAX) {
        a64_bl_lbl(b, rt_lbl);
    } else {
        a64_mov_imm64(b, A64_X0, 0);
    }
}

static void init_rt_labels(A64Buf *b, A64RtLabels *rt) {
    rt->lbl_write_all = a64_new_label(b);
    rt->lbl_alloc = a64_new_label(b);
    rt->lbl_print_str = a64_new_label(b);
    rt->lbl_print_nl = a64_new_label(b);
    rt->lbl_print_space = a64_new_label(b);
    rt->lbl_print_char = a64_new_label(b);
    rt->lbl_print_bool = a64_new_label(b);
    rt->lbl_print_u64 = a64_new_label(b);
    rt->lbl_print_i64 = a64_new_label(b);
    rt->lbl_print_f64 = a64_new_label(b);
    rt->lbl_str_len = a64_new_label(b);
    rt->lbl_str_concat = a64_new_label(b);
    rt->lbl_str_eq = a64_new_label(b);
    rt->lbl_array_new = a64_new_label(b);
    rt->lbl_array_push = a64_new_label(b);
    rt->lbl_array_get = a64_new_label(b);
    rt->lbl_array_set = a64_new_label(b);
    rt->lbl_print_array = a64_new_label(b);
    rt->lbl_struct_new = a64_new_label(b);
    rt->lbl_struct_get = a64_new_label(b);
    rt->lbl_struct_set = a64_new_label(b);
    rt->lbl_syscall6 = a64_new_label(b);
    rt->lbl_trap_oob = a64_new_label(b);
    rt->lbl_trap_div0 = a64_new_label(b);
    rt->lbl_div_check = a64_new_label(b);
    rt->lbl_str_true = a64_new_label(b);
    rt->lbl_str_false = a64_new_label(b);
    rt->lbl_str_null = a64_new_label(b);
}

static void a64_emit_stderr_trap(A64Buf *b, const char msg24[24]) {
    uint64_t w0 = 0, w1 = 0, w2 = 0;
    memcpy(&w0, msg24 + 0, 8);
    memcpy(&w1, msg24 + 8, 8);
    memcpy(&w2, msg24 + 16, 8);
    a64_sub_imm(b, A64_SP, A64_SP, 32);
    a64_mov_imm64(b, A64_X9, w0);
    a64_str_x_uoff(b, A64_X9, A64_SP, 0);
    a64_mov_imm64(b, A64_X9, w1);
    a64_str_x_uoff(b, A64_X9, A64_SP, 1);
    a64_mov_imm64(b, A64_X9, w2);
    a64_str_x_uoff(b, A64_X9, A64_SP, 2);
    a64_mov_imm64(b, A64_X0, 2);
    a64_add_imm(b, A64_X1, A64_SP, 0);
    a64_mov_imm64(b, A64_X2, 24);
    a64_mov_imm64(b, A64_X8, 64); /* sys_write */
    a64_svc(b, 0);
    a64_mov_imm64(b, A64_X0, 1);
    a64_mov_imm64(b, A64_X8, 94); /* sys_exit_group */
    a64_svc(b, 0);
}

static void emit_rt_ro_str(A64Buf *b, A64Reg dst, uint32_t lbl, size_t ro_off,
                           bool emit_obj, A64RelocList *relocs) {
    if (emit_obj) {
        add_reloc(relocs, b->len, AK_R_AARCH64_ADR_PREL_PG_HI21, ".rodata", (int64_t)ro_off);
        a64_adrp_nop(b, dst);
        add_reloc(relocs, b->len, AK_R_AARCH64_ADD_ABS_LO12_NC, ".rodata", (int64_t)ro_off);
        a64_add_imm_lo12(b, dst, dst);
    } else {
        a64_adr_lbl(b, dst, lbl);
    }
}

static void emit_embedded_arm64_runtime(A64Buf *b, const A64RtLabels *rt,
                                        bool emit_obj, A64RelocList *relocs,
                                        size_t off_true, size_t off_false, size_t off_null) {
    /* rt_write_all(X0=buf, X1=len) -> sys_write(1, buf, len) */
    a64_bind_label(b, rt->lbl_write_all);
    a64_mov_rr(b, A64_X2, A64_X1);
    a64_mov_rr(b, A64_X1, A64_X0);
    a64_mov_imm64(b, A64_X0, 1);
    a64_mov_imm64(b, A64_X8, 64);
    a64_svc(b, 0);
    a64_ret(b);

    /* rt_alloc(X0=size) -> anonymous RW mmap (syscall 222) */
    a64_bind_label(b, rt->lbl_alloc);
    uint32_t alloc_nonempty = a64_new_label(b);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_NE, alloc_nonempty);
    a64_mov_imm64(b, A64_X0, 16);
    a64_bind_label(b, alloc_nonempty);
    a64_mov_imm64(b, A64_X9, 4095);
    a64_add_rr(b, A64_X1, A64_X0, A64_X9);
    a64_mvn_rr(b, A64_X9, A64_X9);
    a64_and_rr(b, A64_X1, A64_X1, A64_X9);
    a64_mov_imm64(b, A64_X0, 0);
    a64_mov_imm64(b, A64_X2, 3);    /* PROT_READ | PROT_WRITE */
    a64_mov_imm64(b, A64_X3, 0x22); /* MAP_PRIVATE | MAP_ANONYMOUS */
    a64_mov_imm64(b, A64_X4, (uint64_t)-1);
    a64_mov_imm64(b, A64_X5, 0);
    a64_mov_imm64(b, A64_X8, 222);  /* sys_mmap */
    a64_svc(b, 0);
    a64_ret(b);

    /* rt_str_len(X0=ptr) -> X0=len */
    a64_bind_label(b, rt->lbl_str_len);
    uint32_t sl_loop = a64_new_label(b), sl_done = a64_new_label(b);
    a64_mov_imm64(b, A64_X9, 0);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, sl_done);
    a64_bind_label(b, sl_loop);
    a64_ldrb_rr(b, A64_X10, A64_X0, A64_X9);
    a64_cmp_imm(b, A64_X10, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, sl_done);
    a64_add_imm(b, A64_X9, A64_X9, 1);
    a64_b_lbl(b, sl_loop);
    a64_bind_label(b, sl_done);
    a64_mov_rr(b, A64_X0, A64_X9);
    a64_ret(b);

    /* rt_print_str(X0=ptr) */
    a64_bind_label(b, rt->lbl_print_str);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 16);
    uint32_t ps_ok = a64_new_label(b);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_NE, ps_ok);
    emit_rt_ro_str(b, A64_X0, rt->lbl_str_null, off_null, emit_obj, relocs);
    a64_bind_label(b, ps_ok);
    a64_str_x_uoff(b, A64_X0, A64_SP, 0);
    a64_bl_lbl(b, rt->lbl_str_len);
    a64_mov_rr(b, A64_X1, A64_X0);
    a64_ldr_x_uoff(b, A64_X0, A64_SP, 0);
    a64_bl_lbl(b, rt->lbl_write_all);
    a64_add_imm(b, A64_SP, A64_SP, 16);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_print_char(X0=ch) */
    a64_bind_label(b, rt->lbl_print_char);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 16);
    a64_mov_imm64(b, A64_X9, 0);
    a64_strb_rr(b, A64_X0, A64_SP, A64_X9);
    a64_add_imm(b, A64_X0, A64_SP, 0);
    a64_mov_imm64(b, A64_X1, 1);
    a64_bl_lbl(b, rt->lbl_write_all);
    a64_add_imm(b, A64_SP, A64_SP, 16);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_print_nl */
    a64_bind_label(b, rt->lbl_print_nl);
    a64_mov_imm64(b, A64_X0, '\n');
    a64_b_lbl(b, rt->lbl_print_char);

    /* rt_print_space */
    a64_bind_label(b, rt->lbl_print_space);
    a64_mov_imm64(b, A64_X0, ' ');
    a64_b_lbl(b, rt->lbl_print_char);

    /* rt_print_bool(X0) */
    a64_bind_label(b, rt->lbl_print_bool);
    uint32_t pb_false = a64_new_label(b);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, pb_false);
    emit_rt_ro_str(b, A64_X0, rt->lbl_str_true, off_true, emit_obj, relocs);
    a64_b_lbl(b, rt->lbl_print_str);
    a64_bind_label(b, pb_false);
    emit_rt_ro_str(b, A64_X0, rt->lbl_str_false, off_false, emit_obj, relocs);
    a64_b_lbl(b, rt->lbl_print_str);

    /* rt_print_u64(X0=val) */
    a64_bind_label(b, rt->lbl_print_u64);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 32);
    a64_mov_imm64(b, A64_X9, 32);  /* idx */
    a64_mov_imm64(b, A64_X10, 10);
    uint32_t u_loop = a64_new_label(b);
    a64_bind_label(b, u_loop);
    a64_sub_imm(b, A64_X9, A64_X9, 1);
    a64_udiv_rr(b, A64_X11, A64_X0, A64_X10);
    a64_msub_rr(b, A64_X12, A64_X11, A64_X10, A64_X0);
    a64_add_imm(b, A64_X12, A64_X12, '0');
    a64_strb_rr(b, A64_X12, A64_SP, A64_X9);
    a64_mov_rr(b, A64_X0, A64_X11);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_NE, u_loop);
    a64_add_imm(b, A64_X0, A64_SP, 0);
    a64_add_rr(b, A64_X0, A64_X0, A64_X9);
    a64_mov_imm64(b, A64_X11, 32);
    a64_sub_rr(b, A64_X1, A64_X11, A64_X9);
    a64_bl_lbl(b, rt->lbl_write_all);
    a64_add_imm(b, A64_SP, A64_SP, 32);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_print_i64(X0=val) */
    a64_bind_label(b, rt->lbl_print_i64);
    uint32_t i_pos = a64_new_label(b);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_GE, i_pos);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 16);
    a64_neg_rr(b, A64_X0, A64_X0);
    a64_str_x_uoff(b, A64_X0, A64_SP, 0);
    a64_mov_imm64(b, A64_X0, '-');
    a64_bl_lbl(b, rt->lbl_print_char);
    a64_ldr_x_uoff(b, A64_X0, A64_SP, 0);
    a64_bl_lbl(b, rt->lbl_print_u64);
    a64_add_imm(b, A64_SP, A64_SP, 16);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);
    a64_bind_label(b, i_pos);
    a64_b_lbl(b, rt->lbl_print_u64);

    /* rt_print_f64(D0=val) -> signed decimal with up to 6 fractional digits */
    a64_bind_label(b, rt->lbl_print_f64);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 48);
    a64_fmov_xd(b, A64_X9, A64_D0);
    a64_mov_imm64(b, A64_X10, 0x8000000000000000ULL);
    a64_and_rr(b, A64_X11, A64_X9, A64_X10);
    uint32_t fp_nonneg = a64_new_label(b);
    a64_cmp_imm(b, A64_X11, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, fp_nonneg);
    a64_mov_imm64(b, A64_X10, 0x7FFFFFFFFFFFFFFFULL);
    a64_and_rr(b, A64_X9, A64_X9, A64_X10);
    a64_str_x_uoff(b, A64_X9, A64_SP, 0);
    a64_mov_imm64(b, A64_X0, '-');
    a64_bl_lbl(b, rt->lbl_print_char);
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 0);
    a64_fmov_dx(b, A64_D0, A64_X9);
    a64_bind_label(b, fp_nonneg);
    a64_fcvtzu_xd(b, A64_X9, A64_D0, false);
    a64_ucvtf_dx(b, A64_D1, A64_X9, false);
    a64_fsub_dd(b, A64_D2, A64_D0, A64_D1, false);
    a64_mov_imm64(b, A64_X10, 0x412E848000000000ULL); /* 1000000.0 */
    a64_fmov_dx(b, A64_D3, A64_X10);
    a64_fmul_dd(b, A64_D2, A64_D2, A64_D3, false);
    a64_mov_imm64(b, A64_X10, 0x3FE0000000000000ULL); /* 0.5 */
    a64_fmov_dx(b, A64_D3, A64_X10);
    a64_fadd_dd(b, A64_D2, A64_D2, A64_D3, false);
    a64_fcvtzu_xd(b, A64_X10, A64_D2, false);
    a64_mov_imm64(b, A64_X11, 1000000);
    uint32_t fp_nocarry = a64_new_label(b);
    a64_cmp_rr(b, A64_X10, A64_X11);
    a64_b_cond_lbl(b, A64_CC_LO, fp_nocarry);
    a64_sub_rr(b, A64_X10, A64_X10, A64_X11);
    a64_add_imm(b, A64_X9, A64_X9, 1);
    a64_bind_label(b, fp_nocarry);
    a64_str_x_uoff(b, A64_X9, A64_SP, 1);
    a64_str_x_uoff(b, A64_X10, A64_SP, 2);
    a64_mov_rr(b, A64_X0, A64_X9);
    a64_bl_lbl(b, rt->lbl_print_u64);
    a64_ldr_x_uoff(b, A64_X10, A64_SP, 2);
    uint32_t fp_done = a64_new_label(b);
    a64_cmp_imm(b, A64_X10, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, fp_done);
    a64_add_imm(b, A64_X14, A64_SP, 24);
    a64_mov_imm64(b, A64_X11, '.');
    a64_mov_imm64(b, A64_X12, 0);
    a64_strb_rr(b, A64_X11, A64_X14, A64_X12);
    a64_mov_imm64(b, A64_X12, 6);
    a64_mov_imm64(b, A64_X13, 10);
    uint32_t fp_dloop = a64_new_label(b);
    a64_bind_label(b, fp_dloop);
    a64_udiv_rr(b, A64_X11, A64_X10, A64_X13);
    a64_msub_rr(b, A64_X9, A64_X11, A64_X13, A64_X10);
    a64_add_imm(b, A64_X9, A64_X9, '0');
    a64_strb_rr(b, A64_X9, A64_X14, A64_X12);
    a64_mov_rr(b, A64_X10, A64_X11);
    a64_sub_imm(b, A64_X12, A64_X12, 1);
    a64_cmp_imm(b, A64_X12, 0);
    a64_b_cond_lbl(b, A64_CC_NE, fp_dloop);
    a64_mov_imm64(b, A64_X12, 7);
    uint32_t fp_tloop = a64_new_label(b), fp_print_frac = a64_new_label(b);
    a64_bind_label(b, fp_tloop);
    a64_cmp_imm(b, A64_X12, 2);
    a64_b_cond_lbl(b, A64_CC_LS, fp_print_frac);
    a64_sub_imm(b, A64_X13, A64_X12, 1);
    a64_ldrb_rr(b, A64_X9, A64_X14, A64_X13);
    a64_cmp_imm(b, A64_X9, '0');
    a64_b_cond_lbl(b, A64_CC_NE, fp_print_frac);
    a64_mov_rr(b, A64_X12, A64_X13);
    a64_b_lbl(b, fp_tloop);
    a64_bind_label(b, fp_print_frac);
    a64_mov_rr(b, A64_X0, A64_X14);
    a64_mov_rr(b, A64_X1, A64_X12);
    a64_bl_lbl(b, rt->lbl_write_all);
    a64_bind_label(b, fp_done);
    a64_add_imm(b, A64_SP, A64_SP, 48);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_str_concat(X0=a, X1=b) */
    a64_bind_label(b, rt->lbl_str_concat);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 48);
    a64_str_x_uoff(b, A64_X0, A64_SP, 0);  /* a */
    a64_str_x_uoff(b, A64_X1, A64_SP, 1);  /* b */
    a64_bl_lbl(b, rt->lbl_str_len);
    a64_str_x_uoff(b, A64_X0, A64_SP, 2);  /* la */
    a64_ldr_x_uoff(b, A64_X0, A64_SP, 1);
    a64_bl_lbl(b, rt->lbl_str_len);
    a64_str_x_uoff(b, A64_X0, A64_SP, 3);  /* lb */
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 2);
    a64_add_rr(b, A64_X0, A64_X9, A64_X0);
    a64_add_imm(b, A64_X0, A64_X0, 1);
    a64_bl_lbl(b, rt->lbl_alloc);
    a64_str_x_uoff(b, A64_X0, A64_SP, 4);  /* dst */
    a64_ldr_x_uoff(b, A64_X10, A64_SP, 0); /* src a */
    a64_ldr_x_uoff(b, A64_X11, A64_SP, 2); /* la */
    a64_mov_imm64(b, A64_X9, 0);
    uint32_t ca_loop = a64_new_label(b), ca_done = a64_new_label(b);
    a64_bind_label(b, ca_loop);
    a64_cmp_rr(b, A64_X9, A64_X11);
    a64_b_cond_lbl(b, A64_CC_HS, ca_done);
    a64_ldrb_rr(b, A64_X12, A64_X10, A64_X9);
    a64_strb_rr(b, A64_X12, A64_X0, A64_X9);
    a64_add_imm(b, A64_X9, A64_X9, 1);
    a64_b_lbl(b, ca_loop);
    a64_bind_label(b, ca_done);
    a64_add_rr(b, A64_X13, A64_X0, A64_X11); /* dst + la */
    a64_ldr_x_uoff(b, A64_X10, A64_SP, 1);   /* src b */
    a64_ldr_x_uoff(b, A64_X11, A64_SP, 3);   /* lb */
    a64_mov_imm64(b, A64_X9, 0);
    uint32_t cb_loop = a64_new_label(b), cb_done = a64_new_label(b);
    a64_bind_label(b, cb_loop);
    a64_cmp_rr(b, A64_X9, A64_X11);
    a64_b_cond_lbl(b, A64_CC_HS, cb_done);
    a64_ldrb_rr(b, A64_X12, A64_X10, A64_X9);
    a64_strb_rr(b, A64_X12, A64_X13, A64_X9);
    a64_add_imm(b, A64_X9, A64_X9, 1);
    a64_b_lbl(b, cb_loop);
    a64_bind_label(b, cb_done);
    a64_mov_imm64(b, A64_X12, 0);
    a64_strb_rr(b, A64_X12, A64_X13, A64_X9);
    a64_add_imm(b, A64_SP, A64_SP, 48);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_array_new(X0=cap, X1=elem_sz) -> header [len=0, cap, elem_sz, data] */
    a64_bind_label(b, rt->lbl_array_new);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 32);
    uint32_t an_ok = a64_new_label(b);
    a64_cmp_imm(b, A64_X0, 16);
    a64_b_cond_lbl(b, A64_CC_GE, an_ok);
    a64_mov_imm64(b, A64_X0, 16);
    a64_bind_label(b, an_ok);
    a64_str_x_uoff(b, A64_X0, A64_SP, 0); /* cap */
    a64_str_x_uoff(b, A64_X1, A64_SP, 1); /* elem_sz */
    a64_mov_imm64(b, A64_X0, 32);
    a64_bl_lbl(b, rt->lbl_alloc);
    a64_str_x_uoff(b, A64_X0, A64_SP, 2); /* hdr */
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 0);
    a64_mov_imm64(b, A64_X10, 8);
    a64_mul_rr(b, A64_X0, A64_X9, A64_X10);
    a64_bl_lbl(b, rt->lbl_alloc);       /* data */
    a64_mov_rr(b, A64_X11, A64_X0);
    a64_ldr_x_uoff(b, A64_X0, A64_SP, 2); /* hdr */
    a64_mov_imm64(b, A64_X9, 0);
    a64_str_x_uoff(b, A64_X9, A64_X0, 0);
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 0);
    a64_str_x_uoff(b, A64_X9, A64_X0, 1);
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 1);
    a64_str_x_uoff(b, A64_X9, A64_X0, 2);
    a64_str_x_uoff(b, A64_X11, A64_X0, 3);
    a64_add_imm(b, A64_SP, A64_SP, 32);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_array_push(X0=arr, X1=val) */
    a64_bind_label(b, rt->lbl_array_push);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, rt->lbl_trap_oob);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 32);
    a64_str_x_uoff(b, A64_X0, A64_SP, 0);
    a64_str_x_uoff(b, A64_X1, A64_SP, 1);
    a64_ldr_x_uoff(b, A64_X9, A64_X0, 0);  /* len */
    a64_ldr_x_uoff(b, A64_X10, A64_X0, 1); /* cap */
    uint32_t ap_fit = a64_new_label(b);
    a64_cmp_rr(b, A64_X9, A64_X10);
    a64_b_cond_lbl(b, A64_CC_LO, ap_fit);
    /* grow cap * 2 */
    a64_add_rr(b, A64_X10, A64_X10, A64_X10);
    a64_str_x_uoff(b, A64_X10, A64_X0, 1);
    a64_mov_imm64(b, A64_X11, 8);
    a64_mul_rr(b, A64_X0, A64_X10, A64_X11);
    a64_bl_lbl(b, rt->lbl_alloc); /* X0 = new_data */
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 0);  /* hdr */
    a64_ldr_x_uoff(b, A64_X10, A64_X9, 0); /* len */
    a64_ldr_x_uoff(b, A64_X11, A64_X9, 3); /* old_data */
    a64_mov_imm64(b, A64_X12, 0);
    uint32_t cp_loop = a64_new_label(b), cp_done = a64_new_label(b);
    a64_bind_label(b, cp_loop);
    a64_cmp_rr(b, A64_X12, A64_X10);
    a64_b_cond_lbl(b, A64_CC_HS, cp_done);
    a64_mov_imm64(b, A64_X14, 8);
    a64_mul_rr(b, A64_X13, A64_X12, A64_X14);
    a64_ldr_x_rr(b, A64_X14, A64_X11, A64_X13);
    a64_str_x_rr(b, A64_X14, A64_X0, A64_X13);
    a64_add_imm(b, A64_X12, A64_X12, 1);
    a64_b_lbl(b, cp_loop);
    a64_bind_label(b, cp_done);
    a64_str_x_uoff(b, A64_X0, A64_X9, 3);
    a64_bind_label(b, ap_fit);
    a64_ldr_x_uoff(b, A64_X0, A64_SP, 0);
    a64_ldr_x_uoff(b, A64_X1, A64_SP, 1);
    a64_ldr_x_uoff(b, A64_X9, A64_X0, 0);
    a64_ldr_x_uoff(b, A64_X10, A64_X0, 3);
    a64_mov_imm64(b, A64_X11, 8);
    a64_mul_rr(b, A64_X12, A64_X9, A64_X11);
    a64_str_x_rr(b, A64_X1, A64_X10, A64_X12);
    a64_add_imm(b, A64_X9, A64_X9, 1);
    a64_str_x_uoff(b, A64_X9, A64_X0, 0);
    a64_add_imm(b, A64_SP, A64_SP, 32);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_array_get(X0=arr, X1=idx) with null + bounds trap */
    a64_bind_label(b, rt->lbl_array_get);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, rt->lbl_trap_oob);
    a64_cmp_imm(b, A64_X1, 0);
    a64_b_cond_lbl(b, A64_CC_LT, rt->lbl_trap_oob);
    a64_ldr_x_uoff(b, A64_X9, A64_X0, 0); /* len */
    a64_cmp_rr(b, A64_X1, A64_X9);
    a64_b_cond_lbl(b, A64_CC_HS, rt->lbl_trap_oob);
    a64_ldr_x_uoff(b, A64_X9, A64_X0, 3);
    a64_mov_imm64(b, A64_X10, 8);
    a64_mul_rr(b, A64_X10, A64_X1, A64_X10);
    a64_ldr_x_rr(b, A64_X0, A64_X9, A64_X10);
    a64_ret(b);

    /* rt_array_set(X0=arr, X1=idx, X2=val) with null + bounds trap */
    a64_bind_label(b, rt->lbl_array_set);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, rt->lbl_trap_oob);
    a64_cmp_imm(b, A64_X1, 0);
    a64_b_cond_lbl(b, A64_CC_LT, rt->lbl_trap_oob);
    a64_ldr_x_uoff(b, A64_X9, A64_X0, 0); /* len */
    a64_cmp_rr(b, A64_X1, A64_X9);
    a64_b_cond_lbl(b, A64_CC_HS, rt->lbl_trap_oob);
    a64_ldr_x_uoff(b, A64_X9, A64_X0, 3);
    a64_mov_imm64(b, A64_X10, 8);
    a64_mul_rr(b, A64_X10, A64_X1, A64_X10);
    a64_str_x_rr(b, A64_X2, A64_X9, A64_X10);
    a64_ret(b);

    /* rt_struct_new(X0=size) */
    a64_bind_label(b, rt->lbl_struct_new);
    a64_b_lbl(b, rt->lbl_alloc);

    /* rt_struct_get(X0=ptr, X1=off) with null trap */
    a64_bind_label(b, rt->lbl_struct_get);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, rt->lbl_trap_oob);
    a64_ldr_x_rr(b, A64_X0, A64_X0, A64_X1);
    a64_ret(b);

    /* rt_struct_set(X0=ptr, X1=off, X2=val) with null trap */
    a64_bind_label(b, rt->lbl_struct_set);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, rt->lbl_trap_oob);
    a64_str_x_rr(b, A64_X2, A64_X0, A64_X1);
    a64_ret(b);

    /* rt_str_eq(X0=a, X1=b) -> 1 or 0 */
    a64_bind_label(b, rt->lbl_str_eq);
    uint32_t se_same = a64_new_label(b), se_false = a64_new_label(b);
    uint32_t se_loop = a64_new_label(b), se_diff = a64_new_label(b);
    a64_cmp_rr(b, A64_X0, A64_X1);
    a64_b_cond_lbl(b, A64_CC_EQ, se_same);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, se_false);
    a64_cmp_imm(b, A64_X1, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, se_false);
    a64_mov_imm64(b, A64_X9, 0);
    a64_bind_label(b, se_loop);
    a64_ldrb_rr(b, A64_X10, A64_X0, A64_X9);
    a64_ldrb_rr(b, A64_X11, A64_X1, A64_X9);
    a64_cmp_rr(b, A64_X10, A64_X11);
    a64_b_cond_lbl(b, A64_CC_NE, se_diff);
    a64_cmp_imm(b, A64_X10, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, se_same);
    a64_add_imm(b, A64_X9, A64_X9, 1);
    a64_b_lbl(b, se_loop);
    a64_bind_label(b, se_diff);
    a64_bind_label(b, se_false);
    a64_mov_imm64(b, A64_X0, 0);
    a64_ret(b);
    a64_bind_label(b, se_same);
    a64_mov_imm64(b, A64_X0, 1);
    a64_ret(b);

    /* rt_print_array(X0=arr) */
    a64_bind_label(b, rt->lbl_print_array);
    a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
    a64_sub_imm(b, A64_SP, A64_SP, 32);
    a64_str_x_uoff(b, A64_X0, A64_SP, 0); /* hdr */
    a64_mov_imm64(b, A64_X0, '[');
    a64_bl_lbl(b, rt->lbl_print_char);
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 0);
    uint32_t pa_done = a64_new_label(b), pa_loop = a64_new_label(b), pa_nosep = a64_new_label(b);
    a64_cmp_imm(b, A64_X9, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, pa_done);
    a64_ldr_x_uoff(b, A64_X10, A64_X9, 0); /* len */
    a64_str_x_uoff(b, A64_X10, A64_SP, 1);
    a64_mov_imm64(b, A64_X11, 0);
    a64_str_x_uoff(b, A64_X11, A64_SP, 2); /* i */
    a64_bind_label(b, pa_loop);
    a64_ldr_x_uoff(b, A64_X11, A64_SP, 2);
    a64_ldr_x_uoff(b, A64_X10, A64_SP, 1);
    a64_cmp_rr(b, A64_X11, A64_X10);
    a64_b_cond_lbl(b, A64_CC_HS, pa_done);
    a64_cmp_imm(b, A64_X11, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, pa_nosep);
    a64_mov_imm64(b, A64_X0, ',');
    a64_bl_lbl(b, rt->lbl_print_char);
    a64_mov_imm64(b, A64_X0, ' ');
    a64_bl_lbl(b, rt->lbl_print_char);
    a64_bind_label(b, pa_nosep);
    a64_ldr_x_uoff(b, A64_X9, A64_SP, 0);
    a64_ldr_x_uoff(b, A64_X12, A64_X9, 3); /* data */
    a64_ldr_x_uoff(b, A64_X11, A64_SP, 2);
    a64_mov_imm64(b, A64_X13, 8);
    a64_mul_rr(b, A64_X13, A64_X11, A64_X13);
    a64_ldr_x_rr(b, A64_X0, A64_X12, A64_X13);
    a64_bl_lbl(b, rt->lbl_print_i64);
    a64_ldr_x_uoff(b, A64_X11, A64_SP, 2);
    a64_add_imm(b, A64_X11, A64_X11, 1);
    a64_str_x_uoff(b, A64_X11, A64_SP, 2);
    a64_b_lbl(b, pa_loop);
    a64_bind_label(b, pa_done);
    a64_mov_imm64(b, A64_X0, ']');
    a64_bl_lbl(b, rt->lbl_print_char);
    a64_add_imm(b, A64_SP, A64_SP, 32);
    a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
    a64_ret(b);

    /* rt_syscall6(X0=nr, X1=a0..X6=a5) */
    a64_bind_label(b, rt->lbl_syscall6);
    a64_mov_rr(b, A64_X8, A64_X0);
    a64_mov_rr(b, A64_X0, A64_X1);
    a64_mov_rr(b, A64_X1, A64_X2);
    a64_mov_rr(b, A64_X2, A64_X3);
    a64_mov_rr(b, A64_X3, A64_X4);
    a64_mov_rr(b, A64_X4, A64_X5);
    a64_mov_rr(b, A64_X5, A64_X6);
    a64_svc(b, 0);
    a64_ret(b);

    /* rt_trap_oob */
    a64_bind_label(b, rt->lbl_trap_oob);
    a64_emit_stderr_trap(b, "aksum: bounds violation\n");

    /* rt_trap_div0 */
    a64_bind_label(b, rt->lbl_trap_div0);
    a64_emit_stderr_trap(b, "aksum: divide by zero!!\n");

    /* rt_div_check(X0=divisor, X1=line, X2=col) */
    a64_bind_label(b, rt->lbl_div_check);
    a64_cmp_imm(b, A64_X0, 0);
    a64_b_cond_lbl(b, A64_CC_EQ, rt->lbl_trap_div0);
    a64_ret(b);
}

static const IRExternFn *find_extern_fn(const IRModule *mod, const char *target) {
    if (!mod || !target) return NULL;
    for (size_t i = 0; i < mod->extern_fn_count; i++) {
        if (mod->extern_fns[i].name && strcmp(mod->extern_fns[i].name, target) == 0) {
            return &mod->extern_fns[i];
        }
    }
    return NULL;
}

static IRType resolve_call_arg_type(const IRModule *mod, const char *target,
                                    int arg_idx, const IROperand *arg_op) {
    int fi = find_fn_idx(mod, target);
    if (fi >= 0) {
        const IRFunction *callee = &mod->functions[fi];
        if (callee->param_types && arg_idx >= 0 && arg_idx < callee->param_count) {
            return callee->param_types[arg_idx];
        }
    }
    const IRExternFn *ef = find_extern_fn(mod, target);
    if (ef && ef->param_types && arg_idx >= 0 && arg_idx < ef->param_count) {
        return ef->param_types[arg_idx];
    }
    if (target && arg_idx == 0 &&
        (strcmp(target, "aksum_rt_print_f64") == 0 ||
         strcmp(target, "aksum_rt_sqrt") == 0 ||
         strcmp(target, "aksum_rt_f_to_i") == 0 ||
         strcmp(target, "aksum_rt_f64_to_str") == 0 ||
         strcmp(target, "aksum_rt_f_to_str") == 0)) {
        return IR_TY_F64;
    }
    return arg_op->type;
}

static IRType resolve_call_ret_type(const IRModule *mod, const char *target, const IROperand *dest) {
    int fi = find_fn_idx(mod, target);
    if (fi >= 0) return mod->functions[fi].return_type;
    const IRExternFn *ef = find_extern_fn(mod, target);
    if (ef) return ef->return_type;
    if (target &&
        (strcmp(target, "aksum_rt_sqrt") == 0 || strcmp(target, "aksum_rt_i_to_f") == 0)) {
        return IR_TY_F64;
    }
    return dest->type;
}

static void emit_a64_div0_check(A64Buf *b, const IRInst *ins, const A64CodegenCtx *ctx,
                                const A64RtLabels *rt, bool freestanding) {
    uint32_t div_ok = a64_new_label(b);
    a64_cmp_imm(b, A64_X10, 0);
    a64_b_cond_lbl(b, A64_CC_NE, div_ok);
    if (freestanding) {
        a64_mov_imm64(b, A64_X0, 1);
        a64_mov_imm64(b, A64_X8, 94);
        a64_svc(b, 0);
    } else {
        a64_mov_imm64(b, A64_X0, 0);
        a64_mov_imm64(b, A64_X1, (uint64_t)ins->line);
        a64_mov_imm64(b, A64_X2, (uint64_t)ins->column);
        emit_rt_call(b, ctx, rt, rt ? rt->lbl_div_check : UINT32_MAX, "aksum_rt_div_check");
    }
    a64_bind_label(b, div_ok);
}

static bool lower_module_arm64(const IRModule *mod, A64Buf *b, uint32_t *fn_lbls,
                               const A64CodegenCtx *ctx, const A64RtLabels *rt,
                               bool freestanding, uint32_t lbl_start, DiagList *diags) {
    if (!ctx->emit_obj) {
        int main_idx = find_fn_idx(mod, "aksum_entry");
        if (main_idx < 0) main_idx = find_fn_idx(mod, "main");
        a64_bind_label(b, lbl_start);
        if (main_idx >= 0) a64_bl_lbl(b, fn_lbls[main_idx]);
        else a64_mov_imm64(b, A64_X0, 0);
        a64_mov_imm64(b, A64_X8, 94); /* Linux AArch64 exit_group */
        a64_svc(b, 0);

        if (!freestanding && rt) {
            emit_embedded_arm64_runtime(b, rt, false, NULL, 0, 0, 0);
        }
    }

    IROperand *pending_args = NULL;
    int pending_count = 0, pending_cap = 0;

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        a64_bind_label(b, fn_lbls[f]);

        int slots = fn->local_count + fn->temp_count + 4;
        uint64_t frame_bytes = ((uint64_t)slots * 8ULL + 15ULL) & ~15ULL;

        a64_stp_pre(b, A64_FP, A64_LR, A64_SP, -2);
        if (frame_bytes > 0) a64_sub_imm_any(b, A64_SP, A64_SP, frame_bytes);
        a64_add_imm(b, A64_FP, A64_SP, 0);

        int gp_idx = 0, fp_idx = 0, stack_idx = 0;
        for (int p = 0; p < fn->param_count; p++) {
            uint64_t off = (uint64_t)fn->param_slots[p] * 8ULL;
            IRType pty = fn->param_types ? fn->param_types[p] : IR_TY_I64;
            if (ir_is_float_ty(pty)) {
                if (fp_idx < 8) {
                    A64FPReg dd = (A64FPReg)(A64_D0 + fp_idx++);
                    if (pty == IR_TY_F32) {
                        a64_fmov_xs(b, A64_X9, dd);
                        a64_uxtw(b, A64_X9, A64_X9);
                    } else {
                        a64_fmov_xd(b, A64_X9, dd);
                    }
                    a64_store_fp_slot(b, A64_X9, off);
                } else {
                    uint64_t caller_off = frame_bytes + 16ULL + (uint64_t)stack_idx * 8ULL;
                    stack_idx++;
                    a64_load_fp_slot(b, A64_X9, caller_off);
                    a64_store_fp_slot(b, A64_X9, off);
                }
            } else {
                if (gp_idx < 8) {
                    a64_store_fp_slot(b, (A64Reg)(A64_X0 + gp_idx++), off);
                } else {
                    uint64_t caller_off = frame_bytes + 16ULL + (uint64_t)stack_idx * 8ULL;
                    stack_idx++;
                    a64_load_fp_slot(b, A64_X9, caller_off);
                    a64_store_fp_slot(b, A64_X9, off);
                }
            }
        }

        uint32_t *bb_lbls = (uint32_t *)ak_malloc(fn->block_count * sizeof(uint32_t));
        for (size_t bi = 0; bi < fn->block_count; bi++) bb_lbls[bi] = a64_new_label(b);
        pending_count = 0;

        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            a64_bind_label(b, bb_lbls[bi]);
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                switch (ins->opcode) {
                    case IR_MOV:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_ADD:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_add_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_SUB:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_sub_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_MUL:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_mul_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_DIV:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        emit_a64_div0_check(b, ins, ctx, rt, freestanding);
                        a64_sdiv_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_MOD:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        emit_a64_div0_check(b, ins, ctx, rt, freestanding);
                        a64_sdiv_rr(b, A64_X11, A64_X9, A64_X10);
                        a64_msub_rr(b, A64_X9, A64_X11, A64_X10, A64_X9);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_UDIV:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        emit_a64_div0_check(b, ins, ctx, rt, freestanding);
                        a64_udiv_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_UMOD:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        emit_a64_div0_check(b, ins, ctx, rt, freestanding);
                        a64_udiv_rr(b, A64_X11, A64_X9, A64_X10);
                        a64_msub_rr(b, A64_X9, A64_X11, A64_X10, A64_X9);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_BIT_AND:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_and_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_BIT_OR:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_orr_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_BIT_XOR:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_eor_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_SHL:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_lslv_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_SHR:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_asrv_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_USHR:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_lsrv_rr(b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_NEG:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_neg_rr(b, A64_X9, A64_X9);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_NOT:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_cmp_imm(b, A64_X9, 0);
                        a64_cset(b, A64_X9, A64_CC_EQ);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_BIT_NOT:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_mvn_rr(b, A64_X9, A64_X9);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_EQ: case IR_NEQ: case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
                    case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE: {
                        if ((ins->opcode == IR_EQ || ins->opcode == IR_NEQ) &&
                            (ins->src1.type == IR_TY_STR || ins->src2.type == IR_TY_STR)) {
                            a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                            a64_load_op(b, A64_X1, &ins->src2, fn->local_count, ctx);
                            emit_rt_call(b, ctx, rt, rt ? rt->lbl_str_eq : UINT32_MAX, "aksum_rt_str_eq");
                            if (ins->opcode == IR_NEQ) {
                                a64_mov_imm64(b, A64_X10, 1);
                                a64_eor_rr(b, A64_X0, A64_X0, A64_X10);
                            }
                            a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                            break;
                        }
                        A64Cond cc = ins->opcode == IR_EQ ? A64_CC_EQ :
                                     ins->opcode == IR_NEQ ? A64_CC_NE :
                                     ins->opcode == IR_LT ? A64_CC_LT :
                                     ins->opcode == IR_LTE ? A64_CC_LE :
                                     ins->opcode == IR_GT ? A64_CC_GT :
                                     ins->opcode == IR_GTE ? A64_CC_GE :
                                     ins->opcode == IR_ULT ? A64_CC_LO :
                                     ins->opcode == IR_ULTE ? A64_CC_LS :
                                     ins->opcode == IR_UGT ? A64_CC_HI : A64_CC_HS;
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        a64_cmp_rr(b, A64_X9, A64_X10);
                        a64_cset(b, A64_X9, cc);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: {
                        bool is_f32 = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32);
                        a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, is_f32, fn->local_count, ctx);
                        a64_load_fp_reg(b, A64_D1, A64_X10, &ins->src2, is_f32, fn->local_count, ctx);
                        if (ins->opcode == IR_FADD) a64_fadd_dd(b, A64_D0, A64_D0, A64_D1, is_f32);
                        else if (ins->opcode == IR_FSUB) a64_fsub_dd(b, A64_D0, A64_D0, A64_D1, is_f32);
                        else if (ins->opcode == IR_FMUL) a64_fmul_dd(b, A64_D0, A64_D0, A64_D1, is_f32);
                        else a64_fdiv_dd(b, A64_D0, A64_D0, A64_D1, is_f32);
                        a64_store_fp_reg(b, A64_D0, A64_X9, &ins->dest, is_f32, fn->local_count);
                        break;
                    }
                    case IR_FNEG: {
                        bool is_f32 = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32);
                        a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, is_f32, fn->local_count, ctx);
                        a64_fneg_dd(b, A64_D0, A64_D0, is_f32);
                        a64_store_fp_reg(b, A64_D0, A64_X9, &ins->dest, is_f32, fn->local_count);
                        break;
                    }
                    case IR_FEQ: case IR_FNEQ: case IR_FLT: case IR_FLTE: case IR_FGT: case IR_FGTE: {
                        bool is_f32 = (ins->src1.type == IR_TY_F32 || ins->src2.type == IR_TY_F32);
                        A64Cond cc = ins->opcode == IR_FEQ ? A64_CC_EQ :
                                     ins->opcode == IR_FNEQ ? A64_CC_NE :
                                     ins->opcode == IR_FLT ? A64_CC_MI :
                                     ins->opcode == IR_FLTE ? A64_CC_LS :
                                     ins->opcode == IR_FGT ? A64_CC_GT : A64_CC_GE;
                        a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, is_f32, fn->local_count, ctx);
                        a64_load_fp_reg(b, A64_D1, A64_X10, &ins->src2, is_f32, fn->local_count, ctx);
                        a64_fcmp_dd(b, A64_D0, A64_D1, is_f32);
                        a64_cset(b, A64_X9, cc);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_CAST: {
                        IRType st = ins->src1.type;
                        IRType dt = ins->dest.type;
                        if (st == dt) {
                            a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                            a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        } else if (dt == IR_TY_BOOL) {
                            if (ir_is_float_ty(st)) {
                                bool s32 = (st == IR_TY_F32);
                                a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, s32, fn->local_count, ctx);
                                a64_fcmp_zero(b, A64_D0, s32);
                                a64_cset(b, A64_X9, A64_CC_NE);
                            } else {
                                a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                                a64_cmp_imm(b, A64_X9, 0);
                                a64_cset(b, A64_X9, A64_CC_NE);
                            }
                            a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        } else if (ir_is_float_ty(dt) && ir_is_float_ty(st)) {
                            bool s32 = (st == IR_TY_F32);
                            bool d32 = (dt == IR_TY_F32);
                            a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, s32, fn->local_count, ctx);
                            if (s32 && !d32) a64_fcvt_ds(b, A64_D0, A64_D0);
                            else if (!s32 && d32) a64_fcvt_sd(b, A64_D0, A64_D0);
                            a64_store_fp_reg(b, A64_D0, A64_X9, &ins->dest, d32, fn->local_count);
                        } else if (ir_is_float_ty(dt) && !ir_is_float_ty(st)) {
                            bool d32 = (dt == IR_TY_F32);
                            a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                            if (ir_is_unsigned_ty(st)) a64_ucvtf_dx(b, A64_D0, A64_X9, d32);
                            else a64_scvtf_dx(b, A64_D0, A64_X9, d32);
                            a64_store_fp_reg(b, A64_D0, A64_X9, &ins->dest, d32, fn->local_count);
                        } else if (!ir_is_float_ty(dt) && ir_is_float_ty(st)) {
                            bool s32 = (st == IR_TY_F32);
                            a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, s32, fn->local_count, ctx);
                            if (ir_is_unsigned_ty(dt)) a64_fcvtzu_xd(b, A64_X9, A64_D0, s32);
                            else a64_fcvtzs_xd(b, A64_X9, A64_D0, s32);
                            a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        } else {
                            a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                            if (dt == IR_TY_I8) a64_sxtb(b, A64_X9, A64_X9);
                            else if (dt == IR_TY_U8) a64_uxtb(b, A64_X9, A64_X9);
                            else if (dt == IR_TY_I16) a64_sxth(b, A64_X9, A64_X9);
                            else if (dt == IR_TY_U16) a64_uxth(b, A64_X9, A64_X9);
                            else if (dt == IR_TY_I32) a64_sxtw(b, A64_X9, A64_X9);
                            else if (dt == IR_TY_U32) a64_uxtw(b, A64_X9, A64_X9);
                            a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        }
                        break;
                    }
                    case IR_ADDR_OF:
                        a64_add_imm_any(b, A64_X9, A64_FP, op_slot_offset(&ins->src1, fn->local_count));
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_LOAD: {
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        if (ins->src2.kind != OP_NONE) {
                            a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        } else {
                            a64_mov_imm64(b, A64_X10, 0);
                        }
                        IRType dt = ins->dest.type;
                        if (dt == IR_TY_I8) {
                            a64_ldrb_rr(b, A64_X9, A64_X9, A64_X10);
                            a64_sxtb(b, A64_X9, A64_X9);
                        } else if (dt == IR_TY_U8 || dt == IR_TY_BOOL) {
                            a64_ldrb_rr(b, A64_X9, A64_X9, A64_X10);
                        } else if (dt == IR_TY_I16) {
                            a64_ldrh_rr(b, A64_X9, A64_X9, A64_X10);
                            a64_sxth(b, A64_X9, A64_X9);
                        } else if (dt == IR_TY_U16) {
                            a64_ldrh_rr(b, A64_X9, A64_X9, A64_X10);
                        } else if (dt == IR_TY_I32) {
                            a64_ldr_w_rr(b, A64_X9, A64_X9, A64_X10);
                            a64_sxtw(b, A64_X9, A64_X9);
                        } else if (dt == IR_TY_U32 || dt == IR_TY_F32) {
                            a64_ldr_w_rr(b, A64_X9, A64_X9, A64_X10);
                        } else {
                            a64_ldr_x_rr(b, A64_X9, A64_X9, A64_X10);
                        }
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_STORE: {
                        a64_load_op(b, A64_X9, &ins->dest, fn->local_count, ctx);
                        if (ins->src1.kind != OP_NONE) {
                            a64_load_op(b, A64_X10, &ins->src1, fn->local_count, ctx);
                        } else {
                            a64_mov_imm64(b, A64_X10, 0);
                        }
                        a64_load_op(b, A64_X11, &ins->src2, fn->local_count, ctx);
                        IRType st = ins->src2.type;
                        if (st == IR_TY_I8 || st == IR_TY_U8 || st == IR_TY_BOOL) {
                            a64_strb_rr(b, A64_X11, A64_X9, A64_X10);
                        } else if (st == IR_TY_I16 || st == IR_TY_U16) {
                            a64_strh_rr(b, A64_X11, A64_X9, A64_X10);
                        } else if (st == IR_TY_I32 || st == IR_TY_U32 || st == IR_TY_F32) {
                            a64_str_w_rr(b, A64_X11, A64_X9, A64_X10);
                        } else {
                            a64_str_x_rr(b, A64_X11, A64_X9, A64_X10);
                        }
                        break;
                    }
                    case IR_GLOBAL_GET: {
                        uint64_t off = (uint64_t)ins->src1.as.imm_i64 * 8ULL;
                        if (ctx->emit_obj) {
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADR_PREL_PG_HI21, ".bss", (int64_t)off);
                            a64_adrp_nop(b, A64_X9);
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADD_ABS_LO12_NC, ".bss", (int64_t)off);
                            a64_add_imm_lo12(b, A64_X9, A64_X9);
                            a64_ldr_x_uoff(b, A64_X9, A64_X9, 0);
                        } else {
                            a64_adr_lbl(b, A64_X9, ctx->lbl_globals);
                            a64_mov_imm64(b, A64_X10, off);
                            a64_ldr_x_rr(b, A64_X9, A64_X9, A64_X10);
                        }
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_GLOBAL_SET: {
                        uint64_t off = (uint64_t)ins->src1.as.imm_i64 * 8ULL;
                        a64_load_op(b, A64_X11, &ins->src2, fn->local_count, ctx);
                        if (ctx->emit_obj) {
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADR_PREL_PG_HI21, ".bss", (int64_t)off);
                            a64_adrp_nop(b, A64_X9);
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADD_ABS_LO12_NC, ".bss", (int64_t)off);
                            a64_add_imm_lo12(b, A64_X9, A64_X9);
                            a64_str_x_uoff(b, A64_X11, A64_X9, 0);
                        } else {
                            a64_adr_lbl(b, A64_X9, ctx->lbl_globals);
                            a64_mov_imm64(b, A64_X10, off);
                            a64_str_x_rr(b, A64_X11, A64_X9, A64_X10);
                        }
                        break;
                    }
                    case IR_GLOBAL_ADDR: {
                        uint64_t off = (uint64_t)ins->src1.as.imm_i64 * 8ULL;
                        if (ctx->emit_obj) {
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADR_PREL_PG_HI21, ".bss", (int64_t)off);
                            a64_adrp_nop(b, A64_X9);
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADD_ABS_LO12_NC, ".bss", (int64_t)off);
                            a64_add_imm_lo12(b, A64_X9, A64_X9);
                        } else {
                            a64_adr_lbl(b, A64_X9, ctx->lbl_globals);
                            a64_add_imm_any(b, A64_X9, A64_X9, off);
                        }
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_STACK_ALLOC: {
                        uint64_t sz = (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 > 0)
                                          ? (uint64_t)ins->src1.as.imm_i64 : 8ULL;
                        uint64_t al = (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 > 16)
                                          ? (uint64_t)ins->src2.as.imm_i64 : 16ULL;
                        uint64_t alloc_sz = (sz + al - 1ULL) & ~(al - 1ULL);
                        if (alloc_sz < 16ULL) alloc_sz = 16ULL;
                        a64_sub_imm_any(b, A64_SP, A64_SP, alloc_sz);
                        a64_add_imm(b, A64_X9, A64_SP, 0);
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_VLOAD: {
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        if (ins->src2.kind != OP_NONE) {
                            a64_load_op(b, A64_X10, &ins->src2, fn->local_count, ctx);
                        } else {
                            a64_mov_imm64(b, A64_X10, 0);
                        }
                        IRType dt = ins->dest.type;
                        if (dt == IR_TY_I8) {
                            a64_ldrb_rr(b, A64_X9, A64_X9, A64_X10);
                            a64_sxtb(b, A64_X9, A64_X9);
                        } else if (dt == IR_TY_U8 || dt == IR_TY_BOOL) {
                            a64_ldrb_rr(b, A64_X9, A64_X9, A64_X10);
                        } else if (dt == IR_TY_I16) {
                            a64_ldrh_rr(b, A64_X9, A64_X9, A64_X10);
                            a64_sxth(b, A64_X9, A64_X9);
                        } else if (dt == IR_TY_U16) {
                            a64_ldrh_rr(b, A64_X9, A64_X9, A64_X10);
                        } else if (dt == IR_TY_I32) {
                            a64_ldr_w_rr(b, A64_X9, A64_X9, A64_X10);
                            a64_sxtw(b, A64_X9, A64_X9);
                        } else if (dt == IR_TY_U32 || dt == IR_TY_F32) {
                            a64_ldr_w_rr(b, A64_X9, A64_X9, A64_X10);
                        } else {
                            a64_ldr_x_rr(b, A64_X9, A64_X9, A64_X10);
                        }
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_VSTORE: {
                        a64_load_op(b, A64_X9, &ins->dest, fn->local_count, ctx);
                        if (ins->src1.kind != OP_NONE) {
                            a64_load_op(b, A64_X10, &ins->src1, fn->local_count, ctx);
                        } else {
                            a64_mov_imm64(b, A64_X10, 0);
                        }
                        a64_load_op(b, A64_X11, &ins->src2, fn->local_count, ctx);
                        IRType st = ins->src2.type;
                        if (st == IR_TY_I8 || st == IR_TY_U8 || st == IR_TY_BOOL) {
                            a64_strb_rr(b, A64_X11, A64_X9, A64_X10);
                        } else if (st == IR_TY_I16 || st == IR_TY_U16) {
                            a64_strh_rr(b, A64_X11, A64_X9, A64_X10);
                        } else if (st == IR_TY_I32 || st == IR_TY_U32 || st == IR_TY_F32) {
                            a64_str_w_rr(b, A64_X11, A64_X9, A64_X10);
                        } else {
                            a64_str_x_rr(b, A64_X11, A64_X9, A64_X10);
                        }
                        break;
                    }
                    case IR_HW_OP: {
                        int use_argc = ins->call_argc < pending_count ? ins->call_argc : pending_count;
                        pending_count -= use_argc;
                        if (ins->dest.kind != OP_NONE) {
                            a64_mov_imm64(b, A64_X9, 0);
                            a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        }
                        break;
                    }
                    case IR_FN_ADDR: {
                        int callee = find_fn_idx(mod, ins->call_target);
                        if (callee >= 0) {
                            a64_adr_lbl(b, A64_X9, fn_lbls[callee]);
                        } else if (ctx->emit_obj) {
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADR_PREL_PG_HI21, ins->call_target, 0);
                            a64_adrp_nop(b, A64_X9);
                            add_reloc(ctx->relocs, b->len, AK_R_AARCH64_ADD_ABS_LO12_NC, ins->call_target, 0);
                            a64_add_imm_lo12(b, A64_X9, A64_X9);
                        } else {
                            uint32_t rl = rt_lookup_lbl(rt, ins->call_target);
                            if (rl != UINT32_MAX) a64_adr_lbl(b, A64_X9, rl);
                            else a64_mov_imm64(b, A64_X9, 0);
                        }
                        a64_store_op(b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_ARG:
                        if (pending_count == pending_cap) {
                            pending_cap = pending_cap == 0 ? 16 : pending_cap * 2;
                            pending_args = (IROperand *)ak_realloc(pending_args, (size_t)pending_cap * sizeof(IROperand));
                        }
                        pending_args[pending_count++] = ins->src1;
                        break;
                    case IR_CALL:
                    case IR_CALL_INDIRECT: {
                        bool is_indirect = (ins->opcode == IR_CALL_INDIRECT);
                        int use_argc = ins->call_argc < pending_count ? ins->call_argc : pending_count;
                        int start = pending_count - use_argc;
                        uint8_t *arg_kind = use_argc > 0 ? (uint8_t *)ak_malloc((size_t)use_argc) : NULL;
                        int *arg_loc = use_argc > 0 ? (int *)ak_malloc((size_t)use_argc * sizeof(int)) : NULL;
                        IRType *arg_tys = use_argc > 0 ? (IRType *)ak_malloc((size_t)use_argc * sizeof(IRType)) : NULL;
                        int gp = 0, fp = 0, st_cnt = 0;
                        const char *target = is_indirect ? NULL : ins->call_target;
                        for (int a = 0; a < use_argc; a++) {
                            IRType aty = resolve_call_arg_type(mod, target, a, &pending_args[start + a]);
                            arg_tys[a] = aty;
                            if (ir_is_float_ty(aty)) {
                                if (fp < 8) { arg_kind[a] = 1; arg_loc[a] = fp++; }
                                else { arg_kind[a] = 2; arg_loc[a] = st_cnt++; }
                            } else {
                                if (gp < 8) { arg_kind[a] = 0; arg_loc[a] = gp++; }
                                else { arg_kind[a] = 2; arg_loc[a] = st_cnt++; }
                            }
                        }
                        uint64_t stack_bytes = ((uint64_t)st_cnt * 8ULL + 15ULL) & ~15ULL;
                        if (stack_bytes > 0) {
                            a64_sub_imm_any(b, A64_SP, A64_SP, stack_bytes);
                            for (int a = 0; a < use_argc; a++) {
                                if (arg_kind[a] != 2) continue;
                                int sa = arg_loc[a];
                                a64_load_op(b, A64_X9, &pending_args[start + a], fn->local_count, ctx);
                                if (sa <= 4095) a64_str_x_uoff(b, A64_X9, A64_SP, (uint16_t)sa);
                                else {
                                    a64_mov_imm64(b, A64_X16, (uint64_t)sa * 8ULL);
                                    a64_str_x_rr(b, A64_X9, A64_SP, A64_X16);
                                }
                            }
                        }
                        if (is_indirect) {
                            a64_load_op(b, A64_X17, &ins->src1, fn->local_count, ctx);
                        }
                        /* Load FP regs first (uses X9 scratch) then GP regs */
                        for (int a = 0; a < use_argc; a++) {
                            if (arg_kind[a] == 1) {
                                a64_load_fp_reg(b, (A64FPReg)(A64_D0 + arg_loc[a]), A64_X9,
                                                &pending_args[start + a], arg_tys[a] == IR_TY_F32,
                                                fn->local_count, ctx);
                            }
                        }
                        for (int a = 0; a < use_argc; a++) {
                            if (arg_kind[a] == 0) {
                                a64_load_op(b, (A64Reg)(A64_X0 + arg_loc[a]),
                                            &pending_args[start + a], fn->local_count, ctx);
                            }
                        }
                        free(arg_kind);
                        free(arg_loc);
                        free(arg_tys);
                        if (is_indirect) {
                            a64_blr(b, A64_X17);
                        } else {
                            int callee = find_fn_idx(mod, ins->call_target);
                            if (callee >= 0) {
                                a64_bl_lbl(b, fn_lbls[callee]);
                            } else if (ctx->emit_obj) {
                                add_reloc(ctx->relocs, b->len, AK_R_AARCH64_CALL26, ins->call_target, 0);
                                a64_emit32(b, 0x94000000u);
                            } else {
                                uint32_t rl = rt_lookup_lbl(rt, ins->call_target);
                                if (rl != UINT32_MAX) a64_bl_lbl(b, rl);
                                else a64_mov_imm64(b, A64_X0, 0);
                            }
                        }
                        if (stack_bytes > 0) a64_add_imm_any(b, A64_SP, A64_SP, stack_bytes);
                        if (ins->dest.kind != OP_NONE) {
                            IRType ret_ty = resolve_call_ret_type(mod, target, &ins->dest);
                            if (ir_is_float_ty(ret_ty)) {
                                a64_store_fp_reg(b, A64_D0, A64_X9, &ins->dest,
                                                 ret_ty == IR_TY_F32, fn->local_count);
                            } else {
                                a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                            }
                        }
                        pending_count -= use_argc;
                        break;
                    }
                    case IR_STR_CONCAT:
                        a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src2, fn->local_count, ctx);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_str_concat : UINT32_MAX, "aksum_rt_str_concat");
                        a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                        break;
                    case IR_ARRAY_NEW:
                        a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src2, fn->local_count, ctx);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_array_new : UINT32_MAX, "aksum_rt_array_new");
                        a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                        break;
                    case IR_ARRAY_PUSH:
                        a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src2, fn->local_count, ctx);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_array_push : UINT32_MAX, "aksum_rt_array_push");
                        break;
                    case IR_ARRAY_GET:
                        a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src2, fn->local_count, ctx);
                        a64_mov_imm64(b, A64_X2, (uint64_t)ins->line);
                        a64_mov_imm64(b, A64_X3, (uint64_t)ins->column);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_array_get : UINT32_MAX, "aksum_rt_array_get");
                        a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                        break;
                    case IR_ARRAY_SET:
                        a64_load_op(b, A64_X0, &ins->dest, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X2, &ins->src2, fn->local_count, ctx);
                        a64_mov_imm64(b, A64_X3, (uint64_t)ins->line);
                        a64_mov_imm64(b, A64_X4, (uint64_t)ins->column);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_array_set : UINT32_MAX, "aksum_rt_array_set");
                        break;
                    case IR_STRUCT_NEW:
                        a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_struct_new : UINT32_MAX, "aksum_rt_struct_new");
                        a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                        break;
                    case IR_STRUCT_GET:
                        a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src2, fn->local_count, ctx);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_struct_get : UINT32_MAX, "aksum_rt_struct_get");
                        a64_store_op(b, A64_X0, &ins->dest, fn->local_count);
                        break;
                    case IR_STRUCT_SET:
                        a64_load_op(b, A64_X0, &ins->dest, fn->local_count, ctx);
                        a64_load_op(b, A64_X1, &ins->src1, fn->local_count, ctx);
                        a64_load_op(b, A64_X2, &ins->src2, fn->local_count, ctx);
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_struct_set : UINT32_MAX, "aksum_rt_struct_set");
                        break;
                    case IR_PRINT_VAL:
                        switch (ins->src1.type) {
                            case IR_TY_F32:
                                a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, true, fn->local_count, ctx);
                                a64_fcvt_ds(b, A64_D0, A64_D0);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_f64 : UINT32_MAX, "aksum_rt_print_f64");
                                break;
                            case IR_TY_F64:
                                a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, false, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_f64 : UINT32_MAX, "aksum_rt_print_f64");
                                break;
                            case IR_TY_U8:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                a64_uxtb(b, A64_X0, A64_X0);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_u64 : UINT32_MAX, "aksum_rt_print_u64");
                                break;
                            case IR_TY_U16:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                a64_uxth(b, A64_X0, A64_X0);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_u64 : UINT32_MAX, "aksum_rt_print_u64");
                                break;
                            case IR_TY_U32:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                a64_uxtw(b, A64_X0, A64_X0);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_u64 : UINT32_MAX, "aksum_rt_print_u64");
                                break;
                            case IR_TY_U64:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_u64 : UINT32_MAX, "aksum_rt_print_u64");
                                break;
                            case IR_TY_BOOL:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_bool : UINT32_MAX, "aksum_rt_print_bool");
                                break;
                            case IR_TY_STR:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_str : UINT32_MAX, "aksum_rt_print_str");
                                break;
                            case IR_TY_CHAR:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_char : UINT32_MAX, "aksum_rt_print_char");
                                break;
                            case IR_TY_ARRAY:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_array : UINT32_MAX, "aksum_rt_print_array");
                                break;
                            default:
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                                emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_i64 : UINT32_MAX, "aksum_rt_print_i64");
                                break;
                        }
                        break;
                    case IR_PRINT_SPACE:
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_space : UINT32_MAX, "aksum_rt_print_space");
                        break;
                    case IR_PRINT_NL:
                        emit_rt_call(b, ctx, rt, rt ? rt->lbl_print_nl : UINT32_MAX, "aksum_rt_print_nl");
                        break;
                    case IR_JMP:
                        a64_b_lbl(b, bb_lbls[ins->target_bb]);
                        break;
                    case IR_BR:
                        a64_load_op(b, A64_X9, &ins->src1, fn->local_count, ctx);
                        a64_cmp_imm(b, A64_X9, 0);
                        a64_b_cond_lbl(b, A64_CC_NE, bb_lbls[ins->target_bb]);
                        a64_b_lbl(b, bb_lbls[ins->false_bb]);
                        break;
                    case IR_RET:
                        if (ir_is_float_ty(fn->return_type)) {
                            bool is_f32 = (fn->return_type == IR_TY_F32);
                            if (ins->src1.kind != OP_NONE) {
                                a64_load_fp_reg(b, A64_D0, A64_X9, &ins->src1, is_f32, fn->local_count, ctx);
                            } else {
                                a64_mov_imm64(b, A64_X9, 0);
                                if (is_f32) a64_fmov_sx(b, A64_D0, A64_X9);
                                else a64_fmov_dx(b, A64_D0, A64_X9);
                            }
                        } else {
                            if (ins->src1.kind != OP_NONE) {
                                a64_load_op(b, A64_X0, &ins->src1, fn->local_count, ctx);
                            } else {
                                a64_mov_imm64(b, A64_X0, 0);
                            }
                        }
                        a64_add_imm(b, A64_SP, A64_FP, 0);
                        if (frame_bytes > 0) a64_add_imm_any(b, A64_SP, A64_SP, frame_bytes);
                        a64_ldp_post(b, A64_FP, A64_LR, A64_SP, 2);
                        a64_ret(b);
                        break;
                    case IR_PHI:
                        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                 "AArch64 backend requires SSA destruction before lowering (unexpected IR_PHI)");
                        free(bb_lbls);
                        free(pending_args);
                        return false;
                }
            }
        }
        free(bb_lbls);
    }

    free(pending_args);
    return true;
}

static bool a64_obj_defines_sym(const ElfObj *obj, const char *name) {
    for (size_t i = 1; i < obj->sym_count; i++) {
        if (obj->syms[i].sec_index != AK_SHN_UNDEF && strcmp(obj->syms[i].name, name) == 0) return true;
    }
    return false;
}

static bool a64_obj_has_undef_prefix(const ElfObj *obj, const char *pfx) {
    size_t pl = strlen(pfx);
    for (size_t i = 1; i < obj->sym_count; i++) {
        if (obj->syms[i].sec_index == AK_SHN_UNDEF && strncmp(obj->syms[i].name, pfx, pl) == 0) return true;
    }
    return false;
}

bool codegen_arm64_build_module_obj(const IRModule *mod, ElfObj *out_obj, bool freestanding, DiagList *diags) {
    if (!mod || !out_obj) return false;
    A64Buf b;
    a64_init(&b);

    uint32_t *fn_lbls = (uint32_t *)ak_malloc((mod->function_count + 1) * sizeof(uint32_t));
    for (size_t f = 0; f < mod->function_count; f++) fn_lbls[f] = a64_new_label(&b);

    /* Concatenate .rodata strings */
    size_t *str_offs = mod->string_count > 0 ? (size_t *)ak_malloc(mod->string_count * sizeof(size_t)) : NULL;
    size_t ro_len = 0;
    for (size_t s = 0; s < mod->string_count; s++) {
        const char *st = mod->strings[s] ? mod->strings[s] : "";
        str_offs[s] = ro_len;
        ro_len += strlen(st) + 1;
    }
    uint8_t *ro_buf = ro_len > 0 ? (uint8_t *)ak_malloc(ro_len) : NULL;
    for (size_t s = 0; s < mod->string_count; s++) {
        const char *st = mod->strings[s] ? mod->strings[s] : "";
        memcpy(ro_buf + str_offs[s], st, strlen(st) + 1);
    }

    A64RelocList relocs = {0};
    A64CodegenCtx ctx = {.emit_obj = true, .str_lbls = NULL, .str_ro_offs = str_offs, .lbl_globals = 0, .relocs = &relocs};

    if (!lower_module_arm64(mod, &b, fn_lbls, &ctx, NULL, freestanding, 0, diags)) {
        free(fn_lbls); free(str_offs); free(ro_buf); free(relocs.items); a64_free(&b);
        return false;
    }

    if (!a64_resolve_fixups(&b)) {
        free(fn_lbls); free(str_offs); free(ro_buf); free(relocs.items); a64_free(&b);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Failed to resolve AArch64 internal object branches");
        return false;
    }

    elf_obj_init(out_obj, mod->source_file ? mod->source_file : "aksum_arm64_module.o");
    out_obj->machine = AK_EM_AARCH64;

    uint16_t sec_text = elf_obj_add_section(out_obj, ".text", AK_SHT_PROGBITS,
                                            AK_SHF_ALLOC | AK_SHF_EXECINSTR, 16, b.code, b.len);
    uint16_t sec_ro = 0;
    if (ro_len > 0) {
        sec_ro = elf_obj_add_section(out_obj, ".rodata", AK_SHT_PROGBITS, AK_SHF_ALLOC, 8, ro_buf, ro_len);
    } else {
        uint8_t dummy = 0;
        sec_ro = elf_obj_add_section(out_obj, ".rodata", AK_SHT_PROGBITS, AK_SHF_ALLOC, 1, &dummy, 0);
    }

    uint32_t sym_ro = elf_obj_add_sym(out_obj, ".rodata", AK_STB_LOCAL, AK_STT_SECTION, sec_ro, 0, 0);
    size_t bss_len = mod->global_count * 8u;
    uint32_t sym_bss = 0;
    if (bss_len > 0) {
        uint16_t sec_bss = elf_obj_add_section(out_obj, ".bss", AK_SHT_NOBITS, AK_SHF_ALLOC | AK_SHF_WRITE, 8, NULL, bss_len);
        sym_bss = elf_obj_add_sym(out_obj, ".bss", AK_STB_LOCAL, AK_STT_SECTION, sec_bss, 0, 0);
    }

    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        const char *sname = fn->export_name ? fn->export_name : (fn->asm_name ? fn->asm_name : fn->name);
        uint64_t foff = b.labels[fn_lbls[f]];
        uint64_t fsize = (f + 1 < mod->function_count) ? (b.labels[fn_lbls[f + 1]] - foff) : (b.len - foff);
        elf_obj_add_sym(out_obj, sname, AK_STB_GLOBAL, AK_STT_FUNC, sec_text, foff, fsize);
    }

    for (size_t r = 0; r < relocs.count; r++) {
        const A64PendingReloc *pr = &relocs.items[r];
        uint32_t sym_idx = 0;
        if (strcmp(pr->sym_name, ".rodata") == 0) {
            sym_idx = sym_ro;
        } else if (sym_bss != 0 && strcmp(pr->sym_name, ".bss") == 0) {
            sym_idx = sym_bss;
        } else {
            int found = elf_obj_find_sym(out_obj, pr->sym_name);
            if (found < 0) {
                sym_idx = elf_obj_add_sym(out_obj, pr->sym_name, AK_STB_GLOBAL, AK_STT_NOTYPE, AK_SHN_UNDEF, 0, 0);
            } else {
                sym_idx = (uint32_t)found;
            }
        }
        elf_obj_add_rela(out_obj, sec_text, pr->offset, sym_idx, pr->type, pr->addend);
    }

    free(fn_lbls);
    free(str_offs);
    free(ro_buf);
    free(relocs.items);
    a64_free(&b);
    return true;
}

bool codegen_arm64_build_runtime_obj(ElfObj *out_obj, bool emit_start, DiagList *diags) {
    if (!out_obj) return false;
    A64Buf b;
    a64_init(&b);

    A64RtLabels rt = {0};
    init_rt_labels(&b, &rt);
    uint32_t lbl_start = a64_new_label(&b);
    A64RelocList relocs = {0};

    if (emit_start) {
        a64_bind_label(&b, lbl_start);
        add_reloc(&relocs, b.len, AK_R_AARCH64_CALL26, "aksum_entry", 0);
        a64_emit32(&b, 0x94000000u); /* BL aksum_entry */
        a64_mov_imm64(&b, A64_X8, 94); /* sys_exit_group */
        a64_svc(&b, 0);
    }

    const char *s_true = "true";
    const char *s_false = "false";
    const char *s_null = "(null)";
    size_t off_true = 0;
    size_t off_false = strlen(s_true) + 1;
    size_t off_null = off_false + strlen(s_false) + 1;
    size_t ro_len = off_null + strlen(s_null) + 1;
    uint8_t *ro_buf = (uint8_t *)ak_malloc(ro_len);
    memcpy(ro_buf + off_true, s_true, strlen(s_true) + 1);
    memcpy(ro_buf + off_false, s_false, strlen(s_false) + 1);
    memcpy(ro_buf + off_null, s_null, strlen(s_null) + 1);

    emit_embedded_arm64_runtime(&b, &rt, true, &relocs, off_true, off_false, off_null);

    if (!a64_resolve_fixups(&b)) {
        free(ro_buf); free(relocs.items); a64_free(&b);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Failed to resolve AArch64 runtime relocations");
        return false;
    }

    elf_obj_init(out_obj, "aksum_arm64_rt.o");
    out_obj->machine = AK_EM_AARCH64;
    uint16_t sec_text = elf_obj_add_section(out_obj, ".text", AK_SHT_PROGBITS,
                                            AK_SHF_ALLOC | AK_SHF_EXECINSTR, 16, b.code, b.len);
    uint16_t sec_ro = elf_obj_add_section(out_obj, ".rodata", AK_SHT_PROGBITS,
                                          AK_SHF_ALLOC, 8, ro_buf, ro_len);
    uint32_t sym_ro = elf_obj_add_sym(out_obj, ".rodata", AK_STB_LOCAL, AK_STT_SECTION, sec_ro, 0, 0);

    if (emit_start) {
        elf_obj_add_sym(out_obj, "_start", AK_STB_GLOBAL, AK_STT_FUNC, sec_text, b.labels[lbl_start], 16);
    }

    const struct { const char *name; uint32_t lbl; } rt_syms[] = {
        {"aksum_rt_alloc", rt.lbl_alloc},
        {"__ak_alloc", rt.lbl_alloc},
        {"aksum_rt_print_str", rt.lbl_print_str},
        {"aksum_rt_print_nl", rt.lbl_print_nl},
        {"aksum_rt_print_space", rt.lbl_print_space},
        {"aksum_rt_print_char", rt.lbl_print_char},
        {"aksum_rt_print_bool", rt.lbl_print_bool},
        {"aksum_rt_print_u64", rt.lbl_print_u64},
        {"aksum_rt_print_i64", rt.lbl_print_i64},
        {"aksum_rt_print_f64", rt.lbl_print_f64},
        {"aksum_rt_str_len", rt.lbl_str_len},
        {"aksum_rt_str_concat", rt.lbl_str_concat},
        {"aksum_rt_str_eq", rt.lbl_str_eq},
        {"aksum_rt_array_new", rt.lbl_array_new},
        {"aksum_rt_array_push", rt.lbl_array_push},
        {"aksum_rt_array_get", rt.lbl_array_get},
        {"aksum_rt_array_set", rt.lbl_array_set},
        {"aksum_rt_print_array", rt.lbl_print_array},
        {"aksum_rt_struct_new", rt.lbl_struct_new},
        {"aksum_rt_struct_get", rt.lbl_struct_get},
        {"aksum_rt_struct_set", rt.lbl_struct_set},
        {"aksum_rt_syscall6", rt.lbl_syscall6},
        {"aksum_rt_div_check", rt.lbl_div_check}
    };
    for (size_t i = 0; i < sizeof(rt_syms) / sizeof(rt_syms[0]); i++) {
        elf_obj_add_sym(out_obj, rt_syms[i].name, AK_STB_GLOBAL, AK_STT_FUNC, sec_text,
                        b.labels[rt_syms[i].lbl], 8);
    }

    for (size_t r = 0; r < relocs.count; r++) {
        const A64PendingReloc *pr = &relocs.items[r];
        uint32_t sym_idx = 0;
        if (strcmp(pr->sym_name, ".rodata") == 0) {
            sym_idx = sym_ro;
        } else {
            int found = elf_obj_find_sym(out_obj, pr->sym_name);
            if (found < 0) {
                sym_idx = elf_obj_add_sym(out_obj, pr->sym_name, AK_STB_GLOBAL, AK_STT_NOTYPE, AK_SHN_UNDEF, 0, 0);
            } else {
                sym_idx = (uint32_t)found;
            }
        }
        elf_obj_add_rela(out_obj, sec_text, pr->offset, sym_idx, pr->type, pr->addend);
    }

    free(ro_buf);
    free(relocs.items);
    a64_free(&b);
    return true;
}

bool codegen_arm64_build_with_opts(const IRModule *mod, const char *out_path,
                                   const CodegenBuildOpts *opts, DiagList *diags) {
    if (!mod || !out_path) return false;
    if (!ir_verify(mod, diags)) return false;

    CodegenBuildOpts dflt = {0};
    if (!opts) opts = &dflt;

    if (opts->emit_obj || opts->emit_static_lib || opts->emit_shared ||
        opts->extra_input_count > 0 || opts->shared_lib_count > 0 ||
        mod->extern_fn_count > 0 || opts->freestanding) {
        ElfObj mod_obj;
        if (!codegen_arm64_build_module_obj(mod, &mod_obj, opts->freestanding, diags)) {
            return false;
        }
        if (opts->emit_obj) {
            bool ok = elf_obj_write_rel(out_path, &mod_obj, diags);
            elf_obj_free(&mod_obj);
            return ok;
        }
        if (opts->emit_static_lib) {
            char tmp_dir[256] = {0};
            if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), diags)) {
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
            elf_obj_free(&mod_obj);
            return ok;
        }

        bool need_rt = false;
        bool include_start = false;
        if (!opts->freestanding) {
            if (opts->emit_shared) {
                need_rt = a64_obj_has_undef_prefix(&mod_obj, "aksum_rt_");
                include_start = false;
            } else {
                include_start = !a64_obj_defines_sym(&mod_obj, "_start");
                need_rt = include_start || a64_obj_has_undef_prefix(&mod_obj, "aksum_rt_");
            }
        } else {
            need_rt = a64_obj_has_undef_prefix(&mod_obj, "aksum_rt_");
            include_start = false;
        }

        ElfObj rt_obj;
        bool has_rt = false;
        if (need_rt) {
            if (!codegen_arm64_build_runtime_obj(&rt_obj, include_start, diags)) {
                elf_obj_free(&mod_obj);
                return false;
            }
            has_rt = true;
        }

        const ElfObj *mem_objs[2];
        size_t mem_cnt = 0;
        mem_objs[mem_cnt++] = &mod_obj;
        if (has_rt) mem_objs[mem_cnt++] = &rt_obj;

        const char *auto_libs[4];
        size_t auto_lib_cnt = 0;
        const char *const *libs = opts->shared_libs;
        size_t lib_cnt = opts->shared_lib_count;
        bool auto_dyn_c = (mod->extern_fn_count > 0 && opts->extra_input_count == 0 &&
                           opts->shared_lib_count == 0 && !opts->freestanding);
        bool use_dynamic = (opts->shared_lib_count > 0 || auto_dyn_c);
        if (auto_dyn_c) {
            auto_libs[auto_lib_cnt++] = "c";
            auto_libs[auto_lib_cnt++] = "m";
            libs = auto_libs;
            lib_cnt = auto_lib_cnt;
        }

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
        lcfg.entry_symbol = "_start";
        lcfg.soname = opts->soname;
        lcfg.machine = AK_EM_AARCH64;
        lcfg.kind = opts->emit_shared ? LINK_SHARED_LIB
                    : (use_dynamic ? LINK_EXEC_DYNAMIC : LINK_EXEC_STATIC);

        bool ok = aksum_link(&lcfg, diags);
        if (has_rt) elf_obj_free(&rt_obj);
        elf_obj_free(&mod_obj);
        return ok;
    }

    bool freestanding = false;
    A64Buf b;
    a64_init(&b);

    uint32_t *fn_lbls = (uint32_t *)ak_malloc((mod->function_count + 1) * sizeof(uint32_t));
    for (size_t f = 0; f < mod->function_count; f++) fn_lbls[f] = a64_new_label(&b);
    uint32_t *str_lbls = mod->string_count > 0 ? (uint32_t *)ak_malloc(mod->string_count * sizeof(uint32_t)) : NULL;
    for (size_t s = 0; s < mod->string_count; s++) str_lbls[s] = a64_new_label(&b);
    uint32_t lbl_start = a64_new_label(&b);
    uint32_t lbl_globals = a64_new_label(&b);

    A64RtLabels rt = {0};
    if (!freestanding) init_rt_labels(&b, &rt);

    A64CodegenCtx ctx = {.emit_obj = false, .str_lbls = str_lbls, .str_ro_offs = NULL, .lbl_globals = lbl_globals, .relocs = NULL};
    if (!lower_module_arm64(mod, &b, fn_lbls, &ctx, freestanding ? NULL : &rt, freestanding, lbl_start, diags)) {
        free(fn_lbls); free(str_lbls); a64_free(&b);
        return false;
    }

    /* Assemble read-only string literal offsets inside the same PT_LOAD segment */
    uint64_t base_vaddr = 0x400000ULL;
    size_t text_off = 0x1000;
    size_t ro_off = (text_off + b.len + 15u) & ~15u;
    size_t ro_len = 0;
    for (size_t s = 0; s < mod->string_count; s++) {
        const char *str = mod->strings[s] ? mod->strings[s] : "";
        b.labels[str_lbls[s]] = (ro_off - text_off) + ro_len;
        ro_len += strlen(str) + 1;
    }
    const char *s_true = "true";
    const char *s_false = "false";
    const char *s_null = "(null)";
    if (!freestanding) {
        b.labels[rt.lbl_str_true] = (ro_off - text_off) + ro_len; ro_len += strlen(s_true) + 1;
        b.labels[rt.lbl_str_false] = (ro_off - text_off) + ro_len; ro_len += strlen(s_false) + 1;
        b.labels[rt.lbl_str_null] = (ro_off - text_off) + ro_len; ro_len += strlen(s_null) + 1;
    }

    size_t rw_off = (ro_off + ro_len + 0xFFFu) & ~0xFFFull;
    b.labels[lbl_globals] = rw_off - text_off;

    if (!a64_resolve_fixups(&b)) {
        free(fn_lbls); free(str_lbls); a64_free(&b);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Failed to resolve AArch64 internal branches");
        return false;
    }

    size_t bss_bytes = mod->global_count * 8u;
    const char shstr[] = "\0.text\0.rodata\0.shstrtab\0";
    size_t shstr_off = rw_off;
    size_t shdr_off = (shstr_off + sizeof(shstr) + 7u) & ~7u;
    size_t total_sz = shdr_off + 4 * sizeof(A64Shdr);

    uint8_t *img = (uint8_t *)ak_calloc(1, total_sz);
    A64Ehdr eh = {0};
    eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
    eh.e_ident[4] = 2; eh.e_ident[5] = 1; eh.e_ident[6] = 1;
    eh.e_type = AK_ET_EXEC;
    eh.e_machine = AK_EM_AARCH64;
    eh.e_version = 1;
    eh.e_entry = base_vaddr + text_off;
    eh.e_phoff = sizeof(A64Ehdr);
    eh.e_shoff = shdr_off;
    eh.e_ehsize = sizeof(A64Ehdr);
    eh.e_phentsize = sizeof(A64Phdr);
    eh.e_phnum = 1;
    eh.e_shentsize = sizeof(A64Shdr);
    eh.e_shnum = 4;
    eh.e_shstrndx = 3;
    memcpy(img, &eh, sizeof(eh));

    A64Phdr ph = {0};
    ph.p_type = 1; ph.p_flags = bss_bytes > 0 ? 7u : 5u; /* PF_R | PF_X | optional PF_W */
    ph.p_offset = 0; ph.p_vaddr = base_vaddr; ph.p_paddr = base_vaddr;
    ph.p_filesz = ro_off + ro_len;
    ph.p_memsz = bss_bytes > 0 ? (rw_off + bss_bytes) : (ro_off + ro_len);
    ph.p_align = 0x1000;
    memcpy(img + sizeof(A64Ehdr), &ph, sizeof(ph));

    if (b.len > 0) memcpy(img + text_off, b.code, b.len);
    size_t rpos = ro_off;
    for (size_t s = 0; s < mod->string_count; s++) {
        const char *str = mod->strings[s] ? mod->strings[s] : "";
        size_t sl = strlen(str) + 1;
        memcpy(img + rpos, str, sl);
        rpos += sl;
    }
    if (!freestanding) {
        memcpy(img + rpos, s_true, strlen(s_true) + 1); rpos += strlen(s_true) + 1;
        memcpy(img + rpos, s_false, strlen(s_false) + 1); rpos += strlen(s_false) + 1;
        memcpy(img + rpos, s_null, strlen(s_null) + 1); rpos += strlen(s_null) + 1;
    }
    memcpy(img + shstr_off, shstr, sizeof(shstr));

    A64Shdr sh[4] = {0};
    sh[1].sh_name = 1; sh[1].sh_type = AK_SHT_PROGBITS; sh[1].sh_flags = AK_SHF_ALLOC | AK_SHF_EXECINSTR;
    sh[1].sh_addr = base_vaddr + text_off; sh[1].sh_offset = text_off; sh[1].sh_size = b.len; sh[1].sh_addralign = 4;
    sh[2].sh_name = 7; sh[2].sh_type = AK_SHT_PROGBITS; sh[2].sh_flags = AK_SHF_ALLOC;
    sh[2].sh_addr = base_vaddr + ro_off; sh[2].sh_offset = ro_off; sh[2].sh_size = ro_len; sh[2].sh_addralign = 1;
    sh[3].sh_name = 15; sh[3].sh_type = AK_SHT_STRTAB;
    sh[3].sh_offset = shstr_off; sh[3].sh_size = sizeof(shstr); sh[3].sh_addralign = 1;
    memcpy(img + shdr_off, sh, sizeof(sh));

    FILE *f = fopen(out_path, "wb");
    bool ok = false;
    if (f) {
        ok = (fwrite(img, 1, total_sz, f) == total_sz);
        fclose(f);
        if (ok) chmod(out_path, 0755);
    }

    free(img);
    free(fn_lbls);
    free(str_lbls);
    a64_free(&b);
    return ok;
}

bool codegen_arm64_emit_elf64(const IRModule *mod, const char *out_path, DiagList *diags) {
    return codegen_arm64_build_with_opts(mod, out_path, NULL, diags);
}
