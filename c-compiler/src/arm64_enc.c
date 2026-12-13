#include "arm64_enc.h"
#include "mem.h"
#include <stdlib.h>
#include <string.h>

void a64_init(A64Buf *b) { memset(b, 0, sizeof(*b)); }

void a64_free(A64Buf *b) {
    if (!b) return;
    free(b->code);
    free(b->labels);
    free(b->fixups);
    memset(b, 0, sizeof(*b));
}

void a64_emit32(A64Buf *b, uint32_t insn) {
    if (b->len + 4 > b->cap) {
        size_t nc = b->cap == 0 ? 512 : b->cap * 2;
        b->code = (uint8_t *)ak_realloc(b->code, nc);
        b->cap = nc;
    }
    b->code[b->len + 0] = (uint8_t)(insn & 0xFFu);
    b->code[b->len + 1] = (uint8_t)((insn >> 8) & 0xFFu);
    b->code[b->len + 2] = (uint8_t)((insn >> 16) & 0xFFu);
    b->code[b->len + 3] = (uint8_t)((insn >> 24) & 0xFFu);
    b->len += 4;
}

uint32_t a64_new_label(A64Buf *b) {
    if (b->label_count == b->label_cap) {
        size_t nc = b->label_cap == 0 ? 64 : b->label_cap * 2;
        b->labels = (size_t *)ak_realloc(b->labels, nc * sizeof(size_t));
        b->label_cap = nc;
    }
    uint32_t id = (uint32_t)b->label_count++;
    b->labels[id] = SIZE_MAX;
    return id;
}

void a64_bind_label(A64Buf *b, uint32_t lbl) {
    if (lbl < b->label_count) b->labels[lbl] = b->len;
}

static void add_fixup(A64Buf *b, uint32_t lbl, uint8_t kind, A64Cond cond, A64Reg reg) {
    if (b->fixup_count == b->fixup_cap) {
        size_t nc = b->fixup_cap == 0 ? 64 : b->fixup_cap * 2;
        b->fixups = (A64Fixup *)ak_realloc(b->fixups, nc * sizeof(A64Fixup));
        b->fixup_cap = nc;
    }
    A64Fixup *f = &b->fixups[b->fixup_count++];
    f->offset = b->len;
    f->label = lbl;
    f->kind = kind;
    f->cond = cond;
    f->reg = reg;
}

void a64_movz(A64Buf *b, A64Reg rd, uint16_t imm16, uint8_t shift16) {
    uint32_t hw = (uint32_t)(shift16 & 3u);
    a64_emit32(b, 0xD2800000u | (hw << 21) | ((uint32_t)imm16 << 5) | (rd & 31u));
}

void a64_movk(A64Buf *b, A64Reg rd, uint16_t imm16, uint8_t shift16) {
    uint32_t hw = (uint32_t)(shift16 & 3u);
    a64_emit32(b, 0xF2800000u | (hw << 21) | ((uint32_t)imm16 << 5) | (rd & 31u));
}

void a64_mov_imm64(A64Buf *b, A64Reg rd, uint64_t val) {
    a64_movz(b, rd, (uint16_t)(val & 0xFFFFu), 0);
    if ((val >> 16) & 0xFFFFu) a64_movk(b, rd, (uint16_t)((val >> 16) & 0xFFFFu), 1);
    if ((val >> 32) & 0xFFFFu) a64_movk(b, rd, (uint16_t)((val >> 32) & 0xFFFFu), 2);
    if ((val >> 48) & 0xFFFFu) a64_movk(b, rd, (uint16_t)((val >> 48) & 0xFFFFu), 3);
}

void a64_mov_rr(A64Buf *b, A64Reg rd, A64Reg rn) {
    /* ORR Xd, XZR, Xn */
    a64_emit32(b, 0xAA0003E0u | ((uint32_t)(rn & 31u) << 16) | (rd & 31u));
}

void a64_add_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x8B000000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_sub_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xCB000000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_add_imm(A64Buf *b, A64Reg rd, A64Reg rn, uint16_t imm12) {
    a64_emit32(b, 0x91000000u | ((uint32_t)(imm12 & 0xFFFu) << 10) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_sub_imm(A64Buf *b, A64Reg rd, A64Reg rn, uint16_t imm12) {
    a64_emit32(b, 0xD1000000u | ((uint32_t)(imm12 & 0xFFFu) << 10) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_add_imm_any(A64Buf *b, A64Reg rd, A64Reg rn, uint64_t imm) {
    if (imm == 0) {
        if (rd != rn) a64_add_imm(b, rd, rn, 0);
        return;
    }
    if (imm <= 4095ULL) {
        a64_add_imm(b, rd, rn, (uint16_t)imm);
        return;
    }
    a64_mov_imm64(b, A64_X16, imm);
    /* ADD Xd|SP, Xn|SP, X16 (UXTX) */
    a64_emit32(b, 0x8B206000u | ((uint32_t)A64_X16 << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_sub_imm_any(A64Buf *b, A64Reg rd, A64Reg rn, uint64_t imm) {
    if (imm == 0) {
        if (rd != rn) a64_sub_imm(b, rd, rn, 0);
        return;
    }
    if (imm <= 4095ULL) {
        a64_sub_imm(b, rd, rn, (uint16_t)imm);
        return;
    }
    a64_mov_imm64(b, A64_X16, imm);
    /* SUB Xd|SP, Xn|SP, X16 (UXTX) */
    a64_emit32(b, 0xCB206000u | ((uint32_t)A64_X16 << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_mul_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    /* MADD Xd, Xn, Xm, XZR */
    a64_emit32(b, 0x9B007C00u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_sdiv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x9AC00C00u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_udiv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x9AC00800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_msub_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm, A64Reg ra) {
    a64_emit32(b, 0x9B008000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(ra & 31u) << 10) |
                  ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_and_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x8A000000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_orr_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xAA000000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_eor_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xCA000000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_lslv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x9AC02000u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_lsrv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x9AC02400u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_asrv_rr(A64Buf *b, A64Reg rd, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x9AC02800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_neg_rr(A64Buf *b, A64Reg rd, A64Reg rm) {
    a64_sub_rr(b, rd, A64_XZR, rm);
}

void a64_mvn_rr(A64Buf *b, A64Reg rd, A64Reg rm) {
    /* ORN Xd, XZR, Xm */
    a64_emit32(b, 0xAA2003E0u | ((uint32_t)(rm & 31u) << 16) | (rd & 31u));
}

void a64_sxtb(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0x93401C00u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_uxtb(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0xD3401C00u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_sxth(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0x93403C00u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_uxth(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0xD3403C00u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_sxtw(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0x93407C00u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_uxtw(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0xD3407C00u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_cmp_rr(A64Buf *b, A64Reg rn, A64Reg rm) {
    /* SUBS XZR, Xn, Xm */
    a64_emit32(b, 0xEB00001Fu | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5));
}

void a64_cmp_imm(A64Buf *b, A64Reg rn, uint16_t imm12) {
    /* SUBS XZR, Xn, #imm12 */
    a64_emit32(b, 0xF100001Fu | ((uint32_t)(imm12 & 0xFFFu) << 10) | ((uint32_t)(rn & 31u) << 5));
}

void a64_cset(A64Buf *b, A64Reg rd, A64Cond cond) {
    /* CSINC Xd, XZR, XZR, invert(cond) */
    uint32_t inv = ((uint32_t)cond ^ 1u) & 0xFu;
    a64_emit32(b, 0x9A9F07E0u | (inv << 12) | (rd & 31u));
}

void a64_ldr_x_uoff(A64Buf *b, A64Reg rt, A64Reg rn, uint16_t imm12_scaled) {
    a64_emit32(b, 0xF9400000u | ((uint32_t)(imm12_scaled & 0xFFFu) << 10) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_str_x_uoff(A64Buf *b, A64Reg rt, A64Reg rn, uint16_t imm12_scaled) {
    a64_emit32(b, 0xF9000000u | ((uint32_t)(imm12_scaled & 0xFFFu) << 10) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_ldrb_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x38606800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_strb_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x38206800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_ldrh_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x78606800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_strh_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0x78206800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_ldr_w_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xB8606800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_str_w_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xB8206800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_ldr_x_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xF8606800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_str_x_rr(A64Buf *b, A64Reg rt, A64Reg rn, A64Reg rm) {
    a64_emit32(b, 0xF8206800u | ((uint32_t)(rm & 31u) << 16) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_stp_pre(A64Buf *b, A64Reg rt, A64Reg rt2, A64Reg rn, int16_t imm7_scaled) {
    uint32_t imm7 = (uint32_t)(imm7_scaled & 0x7F);
    a64_emit32(b, 0xA9800000u | (imm7 << 15) | ((uint32_t)(rt2 & 31u) << 10) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_ldp_post(A64Buf *b, A64Reg rt, A64Reg rt2, A64Reg rn, int16_t imm7_scaled) {
    uint32_t imm7 = (uint32_t)(imm7_scaled & 0x7F);
    a64_emit32(b, 0xA8C00000u | (imm7 << 15) | ((uint32_t)(rt2 & 31u) << 10) | ((uint32_t)(rn & 31u) << 5) | (rt & 31u));
}

void a64_adrp_nop(A64Buf *b, A64Reg rd) {
    a64_emit32(b, 0x90000000u | (rd & 31u));
}

void a64_add_imm_lo12(A64Buf *b, A64Reg rd, A64Reg rn) {
    a64_emit32(b, 0x91000000u | ((uint32_t)(rn & 31u) << 5) | (rd & 31u));
}

void a64_b_lbl(A64Buf *b, uint32_t lbl) {
    add_fixup(b, lbl, 0, A64_CC_EQ, A64_X0);
    a64_emit32(b, 0x14000000u);
}

void a64_bl_lbl(A64Buf *b, uint32_t lbl) {
    add_fixup(b, lbl, 1, A64_CC_EQ, A64_X0);
    a64_emit32(b, 0x94000000u);
}

void a64_blr(A64Buf *b, A64Reg rn) {
    a64_emit32(b, 0xD63F0000u | ((uint32_t)(rn & 31u) << 5));
}

void a64_br(A64Buf *b, A64Reg rn) {
    a64_emit32(b, 0xD61F0000u | ((uint32_t)(rn & 31u) << 5));
}

void a64_b_cond_lbl(A64Buf *b, A64Cond cond, uint32_t lbl) {
    add_fixup(b, lbl, 2, cond, A64_X0);
    a64_emit32(b, 0x54000000u | ((uint32_t)cond & 0xFu));
}

void a64_adr_lbl(A64Buf *b, A64Reg rd, uint32_t lbl) {
    add_fixup(b, lbl, 3, A64_CC_EQ, rd);
    a64_emit32(b, 0x10000000u | (rd & 31u));
}

void a64_ret(A64Buf *b) { a64_emit32(b, 0xD65F03C0u); }

void a64_svc(A64Buf *b, uint16_t imm16) {
    a64_emit32(b, 0xD4000001u | ((uint32_t)imm16 << 5));
}

void a64_fmov_dx(A64Buf *b, A64FPReg dd, A64Reg xn) {
    a64_emit32(b, 0x9E670000u | ((uint32_t)(xn & 31u) << 5) | (dd & 31u));
}

void a64_fmov_xd(A64Buf *b, A64Reg xd, A64FPReg dn) {
    a64_emit32(b, 0x9E660000u | ((uint32_t)(dn & 31u) << 5) | (xd & 31u));
}

void a64_fmov_sx(A64Buf *b, A64FPReg sd, A64Reg wn) {
    a64_emit32(b, 0x1E270000u | ((uint32_t)(wn & 31u) << 5) | (sd & 31u));
}

void a64_fmov_xs(A64Buf *b, A64Reg wd, A64FPReg sn) {
    a64_emit32(b, 0x1E260000u | ((uint32_t)(sn & 31u) << 5) | (wd & 31u));
}

void a64_fadd_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E202800u : 0x1E602800u;
    a64_emit32(b, ty | ((uint32_t)(dm & 31u) << 16) | ((uint32_t)(dn & 31u) << 5) | (dd & 31u));
}

void a64_fsub_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E203800u : 0x1E603800u;
    a64_emit32(b, ty | ((uint32_t)(dm & 31u) << 16) | ((uint32_t)(dn & 31u) << 5) | (dd & 31u));
}

void a64_fmul_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E200800u : 0x1E600800u;
    a64_emit32(b, ty | ((uint32_t)(dm & 31u) << 16) | ((uint32_t)(dn & 31u) << 5) | (dd & 31u));
}

void a64_fdiv_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, A64FPReg dm, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E201800u : 0x1E601800u;
    a64_emit32(b, ty | ((uint32_t)(dm & 31u) << 16) | ((uint32_t)(dn & 31u) << 5) | (dd & 31u));
}

void a64_fneg_dd(A64Buf *b, A64FPReg dd, A64FPReg dn, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E214000u : 0x1E614000u;
    a64_emit32(b, ty | ((uint32_t)(dn & 31u) << 5) | (dd & 31u));
}

void a64_fcmp_dd(A64Buf *b, A64FPReg dn, A64FPReg dm, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E202000u : 0x1E602000u;
    a64_emit32(b, ty | ((uint32_t)(dm & 31u) << 16) | ((uint32_t)(dn & 31u) << 5));
}

void a64_fcmp_zero(A64Buf *b, A64FPReg dn, bool is_f32) {
    uint32_t ty = is_f32 ? 0x1E202008u : 0x1E602008u;
    a64_emit32(b, ty | ((uint32_t)(dn & 31u) << 5));
}

void a64_scvtf_dx(A64Buf *b, A64FPReg dd, A64Reg xn, bool is_f32) {
    uint32_t ty = is_f32 ? 0x9E220000u : 0x9E620000u;
    a64_emit32(b, ty | ((uint32_t)(xn & 31u) << 5) | (dd & 31u));
}

void a64_ucvtf_dx(A64Buf *b, A64FPReg dd, A64Reg xn, bool is_f32) {
    uint32_t ty = is_f32 ? 0x9E230000u : 0x9E630000u;
    a64_emit32(b, ty | ((uint32_t)(xn & 31u) << 5) | (dd & 31u));
}

void a64_fcvtzs_xd(A64Buf *b, A64Reg xd, A64FPReg dn, bool is_f32) {
    uint32_t ty = is_f32 ? 0x9E380000u : 0x9E780000u;
    a64_emit32(b, ty | ((uint32_t)(dn & 31u) << 5) | (xd & 31u));
}

void a64_fcvtzu_xd(A64Buf *b, A64Reg xd, A64FPReg dn, bool is_f32) {
    uint32_t ty = is_f32 ? 0x9E390000u : 0x9E790000u;
    a64_emit32(b, ty | ((uint32_t)(dn & 31u) << 5) | (xd & 31u));
}

void a64_fcvt_ds(A64Buf *b, A64FPReg dd, A64FPReg sn) {
    a64_emit32(b, 0x1E22C000u | ((uint32_t)(sn & 31u) << 5) | (dd & 31u));
}

void a64_fcvt_sd(A64Buf *b, A64FPReg sd, A64FPReg dn) {
    a64_emit32(b, 0x1E624000u | ((uint32_t)(dn & 31u) << 5) | (sd & 31u));
}

bool a64_resolve_fixups(A64Buf *b) {
    for (size_t i = 0; i < b->fixup_count; i++) {
        const A64Fixup *f = &b->fixups[i];
        if (f->label >= b->label_count || b->labels[f->label] == SIZE_MAX) return false;
        int64_t diff = (int64_t)b->labels[f->label] - (int64_t)f->offset;
        uint32_t insn = (uint32_t)b->code[f->offset] |
                        ((uint32_t)b->code[f->offset + 1] << 8) |
                        ((uint32_t)b->code[f->offset + 2] << 16) |
                        ((uint32_t)b->code[f->offset + 3] << 24);
        if (f->kind == 0 || f->kind == 1) {
            int32_t imm26 = (int32_t)(diff >> 2);
            insn = (insn & 0xFC000000u) | ((uint32_t)imm26 & 0x03FFFFFFu);
        } else if (f->kind == 2) {
            int32_t imm19 = (int32_t)(diff >> 2);
            insn = (insn & 0xFF00001Fu) | (((uint32_t)imm19 & 0x7FFFFu) << 5);
        } else if (f->kind == 3) {
            uint32_t immlo = (uint32_t)(diff & 3);
            uint32_t immhi = (uint32_t)((diff >> 2) & 0x7FFFF);
            insn = (insn & 0x9F00001Fu) | (immlo << 29) | (immhi << 5);
        }
        b->code[f->offset + 0] = (uint8_t)(insn & 0xFFu);
        b->code[f->offset + 1] = (uint8_t)((insn >> 8) & 0xFFu);
        b->code[f->offset + 2] = (uint8_t)((insn >> 16) & 0xFFu);
        b->code[f->offset + 3] = (uint8_t)((insn >> 24) & 0xFFu);
    }
    return true;
}
