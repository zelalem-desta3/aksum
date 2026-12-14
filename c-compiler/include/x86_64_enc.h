#ifndef AKSUM_X86_64_ENC_H
#define AKSUM_X86_64_ENC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    X64_RAX = 0,
    X64_RCX = 1,
    X64_RDX = 2,
    X64_RBX = 3,
    X64_RSP = 4,
    X64_RBP = 5,
    X64_RSI = 6,
    X64_RDI = 7,
    X64_R8  = 8,
    X64_R9  = 9,
    X64_R10 = 10,
    X64_R11 = 11,
    X64_R12 = 12,
    X64_R13 = 13,
    X64_R14 = 14,
    X64_R15 = 15
} X64Reg;

typedef enum {
    X64_XMM0 = 0,
    X64_XMM1 = 1,
    X64_XMM2 = 2,
    X64_XMM3 = 3,
    X64_XMM4 = 4,
    X64_XMM5 = 5,
    X64_XMM6 = 6,
    X64_XMM7 = 7
} X64Xmm;

/* x86-64 condition codes (0x80+cc / 0x90+cc) */
typedef enum {
    X64_CC_O  = 0x0,
    X64_CC_NO = 0x1,
    X64_CC_B  = 0x2, /* unsigned < */
    X64_CC_AE = 0x3, /* unsigned >= */
    X64_CC_E  = 0x4, /* == */
    X64_CC_NE = 0x5, /* != */
    X64_CC_BE = 0x6, /* unsigned <= */
    X64_CC_A  = 0x7, /* unsigned > */
    X64_CC_S  = 0x8,
    X64_CC_NS = 0x9,
    X64_CC_P  = 0xA,
    X64_CC_NP = 0xB,
    X64_CC_L  = 0xC, /* signed < */
    X64_CC_GE = 0xD, /* signed >= */
    X64_CC_LE = 0xE, /* signed <= */
    X64_CC_G  = 0xF  /* signed > */
} X64CC;

typedef enum {
    X64_FIXUP_LABEL_REL32 = 0,
    X64_FIXUP_RODATA_REL32,
    X64_FIXUP_DATA_REL32,
    X64_FIXUP_EXT_PLT32,
    X64_FIXUP_EXT_PC32,
    X64_FIXUP_EXT_GOTPCREL
} X64FixupKind;

typedef struct {
    X64FixupKind kind;
    size_t patch_offset;
    uint32_t target; /* label id or rodata/data offset */
    char *sym_name;  /* external symbol name for EXT_* fixups */
} X64Fixup;

typedef struct {
    uint8_t *code;
    size_t len;
    size_t cap;

    size_t *label_offsets;
    bool *label_bound;
    size_t label_count;
    size_t label_cap;

    X64Fixup *fixups;
    size_t fixup_count;
    size_t fixup_cap;
} X64Buf;

void x64_buf_init(X64Buf *b);
void x64_buf_free(X64Buf *b);

uint32_t x64_new_label(X64Buf *b);
void x64_bind_label(X64Buf *b, uint32_t lbl);

bool x64_patch_fixups(X64Buf *b, uint64_t text_vaddr, uint64_t rodata_vaddr, uint64_t data_vaddr);
bool x64_patch_local_labels(X64Buf *b);

/* Stack & Register Moves */
void x64_push(X64Buf *b, X64Reg r);
void x64_pop(X64Buf *b, X64Reg r);
void x64_mov_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_mov_imm64(X64Buf *b, X64Reg dst, int64_t imm);
void x64_mov_imm32(X64Buf *b, X64Reg dst, int32_t imm);
void x64_mov_rbp_store(X64Buf *b, int32_t disp, X64Reg src);
void x64_mov_rbp_load(X64Buf *b, X64Reg dst, int32_t disp);
void x64_mov_mem_store(X64Buf *b, X64Reg base, int32_t disp, X64Reg src);
void x64_mov_mem_load(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem8_load_z(X64Buf *b, X64Reg dst, X64Reg base);
void x64_mov_mem8_store(X64Buf *b, X64Reg base, X64Reg src_low8);
void x64_mov_mem8_load_s_disp(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem8_load_z_disp(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem16_load_s(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem16_load_z(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem32_load_s(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem32_load_z(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp);
void x64_mov_mem8_store_disp(X64Buf *b, X64Reg base, int32_t disp, X64Reg src_low8);
void x64_mov_mem16_store(X64Buf *b, X64Reg base, int32_t disp, X64Reg src);
void x64_mov_mem32_store(X64Buf *b, X64Reg base, int32_t disp, X64Reg src);
void x64_lea_rbp(X64Buf *b, X64Reg dst, int32_t disp);
void x64_lea_rodata(X64Buf *b, X64Reg dst, uint32_t rodata_off);
void x64_lea_data(X64Buf *b, X64Reg dst, uint32_t data_off);
void x64_lea_lbl(X64Buf *b, X64Reg dst, uint32_t lbl);
void x64_lea_ext_pc32(X64Buf *b, X64Reg dst, const char *sym_name);
void x64_xor_rr32(X64Buf *b, X64Reg dst, X64Reg src);

/* Integer ALU */
void x64_add_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_sub_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_add_ri32(X64Buf *b, X64Reg dst, int32_t imm);
void x64_sub_ri32(X64Buf *b, X64Reg dst, int32_t imm);
void x64_imul_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_cqo(X64Buf *b);
void x64_idiv_r(X64Buf *b, X64Reg divisor);
void x64_div_r(X64Buf *b, X64Reg divisor);
void x64_and_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_or_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_xor_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_and_ri32(X64Buf *b, X64Reg dst, int32_t imm);
void x64_shl_cl(X64Buf *b, X64Reg dst);
void x64_shr_cl(X64Buf *b, X64Reg dst);
void x64_sar_cl(X64Buf *b, X64Reg dst);
void x64_neg(X64Buf *b, X64Reg dst);
void x64_not(X64Buf *b, X64Reg dst);
void x64_cmp_rr(X64Buf *b, X64Reg left, X64Reg right);
void x64_cmp_ri32(X64Buf *b, X64Reg left, int32_t imm);
void x64_test_rr(X64Buf *b, X64Reg a, X64Reg breg);
void x64_setcc_al(X64Buf *b, X64CC cc);
void x64_setcc_cl(X64Buf *b, X64CC cc);
void x64_orb_al_cl(X64Buf *b);
void x64_andb_al_cl(X64Buf *b);
void x64_movzbq_r_al(X64Buf *b, X64Reg dst);
void x64_movsxb_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_movsxw_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_movsxd_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_movzxb_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_movzxw_rr(X64Buf *b, X64Reg dst, X64Reg src);
void x64_mov_rr32(X64Buf *b, X64Reg dst, X64Reg src);

/* Atomic & Synchronization */
void x64_lock_xchg(X64Buf *b, X64Reg base, X64Reg reg);
void x64_lock_xadd(X64Buf *b, X64Reg base, X64Reg val);
void x64_lock_cmpxchg(X64Buf *b, X64Reg base, X64Reg new_val);
void x64_pause(X64Buf *b);

/* SSE2 / SSE Floating-point */
void x64_movq_xmm_r(X64Buf *b, X64Xmm dst, X64Reg src);
void x64_movq_r_xmm(X64Buf *b, X64Reg dst, X64Xmm src);
void x64_movd_xmm_r(X64Buf *b, X64Xmm dst, X64Reg src);
void x64_movd_r_xmm(X64Buf *b, X64Reg dst, X64Xmm src);
void x64_addsd(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_subsd(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_mulsd(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_divsd(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_sqrtsd(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_ucomisd(X64Buf *b, X64Xmm a, X64Xmm breg);
void x64_cvtsi2sd(X64Buf *b, X64Xmm dst, X64Reg src);
void x64_cvttsd2si(X64Buf *b, X64Reg dst, X64Xmm src);
void x64_addss(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_subss(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_mulss(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_divss(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_ucomiss(X64Buf *b, X64Xmm a, X64Xmm breg);
void x64_cvtss2sd(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_cvtsd2ss(X64Buf *b, X64Xmm dst, X64Xmm src);
void x64_cvtsi2ss(X64Buf *b, X64Xmm dst, X64Reg src);
void x64_cvttss2si(X64Buf *b, X64Reg dst, X64Xmm src);

/* Control flow & System */
void x64_jmp_lbl(X64Buf *b, uint32_t lbl);
void x64_jcc_lbl(X64Buf *b, X64CC cc, uint32_t lbl);
void x64_call_lbl(X64Buf *b, uint32_t lbl);
void x64_call_ext(X64Buf *b, const char *sym_name);
void x64_jmp_ext(X64Buf *b, const char *sym_name);
void x64_mov_ext_got(X64Buf *b, X64Reg dst, const char *sym_name);
void x64_call_reg(X64Buf *b, X64Reg reg);
void x64_syscall(X64Buf *b);
void x64_leave(X64Buf *b);
void x64_ret(X64Buf *b);
void x64_int3(X64Buf *b);

/* Bare-metal OS instructions */
void x64_cli(X64Buf *b);
void x64_sti(X64Buf *b);
void x64_hlt(X64Buf *b);
void x64_nop(X64Buf *b);
void x64_mfence(X64Buf *b);
void x64_lfence(X64Buf *b);
void x64_sfence(X64Buf *b);
void x64_wbinvd(X64Buf *b);
void x64_swapgs(X64Buf *b);
void x64_ud2(X64Buf *b);
void x64_iretq(X64Buf *b);
void x64_int_imm8(X64Buf *b, uint8_t vec);
void x64_pushfq(X64Buf *b);
void x64_in_al_dx(X64Buf *b);
void x64_in_ax_dx(X64Buf *b);
void x64_in_eax_dx(X64Buf *b);
void x64_out_dx_al(X64Buf *b);
void x64_out_dx_ax(X64Buf *b);
void x64_out_dx_eax(X64Buf *b);
void x64_rdmsr(X64Buf *b);
void x64_wrmsr(X64Buf *b);
void x64_mov_r_cr(X64Buf *b, X64Reg dst, uint8_t cr_num);
void x64_mov_cr_r(X64Buf *b, uint8_t cr_num, X64Reg src);
void x64_invlpg_r(X64Buf *b, X64Reg base);
void x64_lgdt_r(X64Buf *b, X64Reg base);
void x64_lidt_r(X64Buf *b, X64Reg base);
void x64_sgdt_r(X64Buf *b, X64Reg base);
void x64_sidt_r(X64Buf *b, X64Reg base);
void x64_ltr_r(X64Buf *b, X64Reg reg16);
void x64_cpuid(X64Buf *b);
void x64_rdtsc(X64Buf *b);

#endif
