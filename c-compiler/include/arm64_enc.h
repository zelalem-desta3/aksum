#ifndef AKSUM_ARM64_ENC_H
#define AKSUM_ARM64_ENC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    A64_X0 = 0, A64_X1, A64_X2, A64_X3, A64_X4, A64_X5, A64_X6, A64_X7,
    A64_X8 = 8, A64_X9 = 9, A64_X10 = 10, A64_X11 = 11, A64_X12 = 12,
    A64_X13 = 13, A64_X14 = 14, A64_X15 = 15,
    A64_X16 = 16, A64_X17 = 17, A64_X18 = 18,
    A64_X19 = 19, A64_X20 = 20, A64_X21 = 21, A64_X22 = 22, A64_X23 = 23,
    A64_X24 = 24, A64_X25 = 25, A64_X26 = 26, A64_X27 = 27, A64_X28 = 28,
    A64_FP = 29, A64_LR = 30, A64_SP = 31, A64_XZR = 31
} A64Reg;

typedef enum {
    A64_D0 = 0, A64_D1, A64_D2, A64_D3, A64_D4, A64_D5, A64_D6, A64_D7
} A64FPReg;

typedef enum {
    A64_CC_EQ = 0x0, A64_CC_NE = 0x1,
    A64_CC_HS = 0x2, A64_CC_LO = 0x3,
    A64_CC_MI = 0x4, A64_CC_PL = 0x5,
    A64_CC_HI = 0x8, A64_CC_LS = 0x9,
    A64_CC_GE = 0xA, A64_CC_LT = 0xB,
    A64_CC_GT = 0xC, A64_CC_LE = 0xD
} A64Cond;

typedef struct {
    size_t offset;
    uint32_t label;
    uint8_t kind; /* 0=B imm26, 1=BL imm26, 2=B.cond imm19, 3=ADR imm21 */
    A64Cond cond;
    A64Reg reg;
} A64Fixup;

typedef struct {
    uint8_t *code;
    size_t len;
    size_t cap;
    size_t *labels;
    size_t label_count;
    size_t label_cap;
    A64Fixup *fixups;
    size_t fixup_count;
    size_t fixup_cap;
} A64Buf;

void a64_init(A64Buf *b);
void a64_free(A64Buf *b);
uint32_t a64_new_label(A64Buf *b);
void a64_bind_label(A64Buf *b, uint32_t lbl);
void a64_emit32(A64Buf *b, uint32_t insn);

void a64_movz(A64Buf *b, A64Reg rd, uint16_t imm16, uint8_t shift16);
void a64_movk(A64Buf *b, A64Reg rd, uint16_t imm16, uint8_t shift16);
void a64_mov_imm64(A64Buf *b, A64Reg rd, uint64_t val);
void a64_mov_rr(A64Buf *b, A64Reg rd, A64Reg rn);

void a64_add_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_sub_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_add_imm(A64Buf *b, A64Reg rd, A64Reg rn, uint16_t imm12);
void a64_sub_imm(A64Buf *b, A64Reg rd, A64Reg rn, uint16_t imm12);
void a64_add_imm_any(A64Buf *b, A64Reg rd, A64Reg rn, uint64_t imm);
void a64_sub_imm_any(A64Buf *b, A64Reg rd, A64Reg rn, uint64_t imm);
void a64_mul_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_sdiv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_udiv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_msub_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm, A64Reg ra);
void a64_and_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_orr_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_eor_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_lslv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_lsrv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_asrv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm);
void a64_neg_rr(A64Buf *b, A64Reg rd, A64Reg rm);
void a64_mvn_rr(A64Buf *b, A64Reg rd, A64Reg rm);
void a64_sxtb(A64Buf *b, A64Reg rd, A64Reg rn);
void a64_uxtb(A64Buf *b, A64Reg rd, A64Reg rn);
void a64_sxth(A64Buf *b, A64Reg rd, A64Reg rn);
void a64_uxth(A64Buf *b, A64Reg rd, A64Reg rn);
void a64_sxtw(A64Buf *b, A64Reg rd, A64Reg rn);
void a64_uxtw(A64Buf *b, A64Reg rd, A64Reg rn);

void a64_cmp_rr(A64Buf *b, A64Reg rn, A64Reg rm);
void a64_cmp_imm(A64Buf *b, A64Reg rn, uint16_t imm12);
void a64_cset(A64Buf *b, A64Reg rd, A64Cond cond);

void a64_ldr_x_uoff(A64Buf *b, A64Reg rt, A64Reg rn, uint16_t imm12_scaled);
void a64_str_x_uoff(A64Buf *b, A64Reg rt, A64Reg rn, uint16_t imm12_scaled);
void a64_ldrb_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_strb_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_ldrh_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_strh_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_ldr_w_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_str_w_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_ldr_x_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_str_x_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm);
void a64_stp_pre(A64Buf *b, A64Reg rt, A64Reg rt2, A64Reg rn, int16_t imm7_scaled);
void a64_ldp_post(A64Buf *b, A64Reg rt, A64Reg rt2, A64Reg rn, int16_t imm7_scaled);

void a64_adrp_nop(A64Buf *b, A64Reg rd);
void a64_add_imm_lo12(A64Buf *b, A64Reg rd, A64Reg rn);
void a64_b_lbl(A64Buf *b, uint32_t lbl);
void a64_bl_lbl(A64Buf *b, uint32_t lbl);
void a64_blr(A64Buf *b, A64Reg rn);
void a64_br(A64Buf *b, A64Reg rn);
void a64_b_cond_lbl(A64Buf *b, A64Cond cond, uint32_t lbl);
void a64_adr_lbl(A64Buf *b, A64Reg rd, uint32_t lbl);
void a64_ret(A64Buf *b);
void a64_svc(A64Buf *b, uint16_t imm16);

/* Scalar Floating-Point (IEEE-754 f32 / f64) */
void a64_fmov_dx(A64Buf *b, A64FPReg dd, A64Reg xn);
void a64_fmov_xd(A64Buf *b, A64Reg xd, A64FPReg dn);
void a64_fmov_sx(A64Buf *b, A64FPReg sd, A64Reg wn);
void a64_fmov_xs(A64Buf *b, A64Reg wd, A64FPReg sn);
void a64_fadd_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32);
void a64_fsub_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32);
void a64_fmul_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32);
void a64_fdiv_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32);
void a64_fneg_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, bool is_f32);
void a64_fcmp_dd(A64Buf *b, A64FPReg dn, A64FPReg dm, bool is_f32);
void a64_fcmp_zero(A64Buf *b, A64FPReg dn, bool is_f32);
void a64_scvtf_dx(A64Buf *b, A64FPReg dd, A64Reg xn, bool is_f32);
void a64_ucvtf_dx(A64Buf *b, A64FPReg dd, A64Reg xn, bool is_f32);
void a64_fcvtzs_xd(A64Buf *b, A64Reg xd, A64FPReg dn, bool is_f32);
void a64_fcvtzu_xd(A64Buf *b, A64Reg xd, A64FPReg dn, bool is_f32);
void a64_fcvt_ds(A64Buf *b, A64FPReg dd, A64FPReg sn);
void a64_fcvt_sd(A64Buf *b, A64FPReg sd, A64FPReg dn);

bool a64_resolve_fixups(A64Buf *b);

#endif
