#include "x86_64_enc.h"
#include "mem.h"
#include <stdlib.h>
#include <string.h>

static void emit_u8(X64Buf *b, uint8_t v) {
    if (b->len == b->cap) {
        b->cap = b->cap == 0 ? 1024 : b->cap * 2;
        b->code = (uint8_t *)ak_realloc(b->code, b->cap);
    }
    b->code[b->len++] = v;
}

static void emit_u32(X64Buf *b, uint32_t v) {
    emit_u8(b, (uint8_t)(v & 0xFFu));
    emit_u8(b, (uint8_t)((v >> 8) & 0xFFu));
    emit_u8(b, (uint8_t)((v >> 16) & 0xFFu));
    emit_u8(b, (uint8_t)((v >> 24) & 0xFFu));
}

static void emit_i32(X64Buf *b, int32_t v) {
    emit_u32(b, (uint32_t)v);
}

static void emit_u64(X64Buf *b, uint64_t v) {
    emit_u32(b, (uint32_t)(v & 0xFFFFFFFFu));
    emit_u32(b, (uint32_t)((v >> 32) & 0xFFFFFFFFu));
}

static uint8_t modrm(uint8_t mod, uint8_t reg, uint8_t rm) {
    return (uint8_t)(((mod & 3u) << 6) | ((reg & 7u) << 3) | (rm & 7u));
}

static void emit_rex(X64Buf *b, bool w, bool r, bool x, bool bbit) {
    uint8_t v = 0x40u | (w ? 0x08u : 0u) | (r ? 0x04u : 0u) | (x ? 0x02u : 0u) | (bbit ? 0x01u : 0u);
    if (v != 0x40u) emit_u8(b, v);
}

static void add_fixup_ext(X64Buf *b, X64FixupKind kind, size_t patch_off, uint32_t target, const char *sym) {
    if (b->fixup_count == b->fixup_cap) {
        b->fixup_cap = b->fixup_cap == 0 ? 64 : b->fixup_cap * 2;
        b->fixups = (X64Fixup *)ak_realloc(b->fixups, b->fixup_cap * sizeof(X64Fixup));
    }
    b->fixups[b->fixup_count].kind = kind;
    b->fixups[b->fixup_count].patch_offset = patch_off;
    b->fixups[b->fixup_count].target = target;
    b->fixups[b->fixup_count].sym_name = sym ? ak_strdup(sym) : NULL;
    b->fixup_count++;
}

static void add_fixup(X64Buf *b, X64FixupKind kind, size_t patch_off, uint32_t target) {
    add_fixup_ext(b, kind, patch_off, target, NULL);
}

void x64_buf_init(X64Buf *b) {
    memset(b, 0, sizeof(*b));
}

void x64_buf_free(X64Buf *b) {
    if (!b) return;
    free(b->code);
    free(b->label_offsets);
    free(b->label_bound);
    for (size_t i = 0; i < b->fixup_count; i++) free(b->fixups[i].sym_name);
    free(b->fixups);
    memset(b, 0, sizeof(*b));
}

uint32_t x64_new_label(X64Buf *b) {
    if (b->label_count == b->label_cap) {
        b->label_cap = b->label_cap == 0 ? 64 : b->label_cap * 2;
        b->label_offsets = (size_t *)ak_realloc(b->label_offsets, b->label_cap * sizeof(size_t));
        b->label_bound = (bool *)ak_realloc(b->label_bound, b->label_cap * sizeof(bool));
    }
    uint32_t id = (uint32_t)b->label_count++;
    b->label_offsets[id] = 0;
    b->label_bound[id] = false;
    return id;
}

void x64_bind_label(X64Buf *b, uint32_t lbl) {
    if (lbl < b->label_count) {
        b->label_offsets[lbl] = b->len;
        b->label_bound[lbl] = true;
    }
}

bool x64_patch_fixups(X64Buf *b, uint64_t text_vaddr, uint64_t rodata_vaddr, uint64_t data_vaddr) {
    for (size_t i = 0; i < b->fixup_count; i++) {
        const X64Fixup *fx = &b->fixups[i];
        uint64_t rip_after = text_vaddr + fx->patch_offset + 4;
        uint64_t target_vaddr = 0;
        if (fx->kind == X64_FIXUP_LABEL_REL32) {
            if (fx->target >= b->label_count || !b->label_bound[fx->target]) return false;
            target_vaddr = text_vaddr + b->label_offsets[fx->target];
        } else if (fx->kind == X64_FIXUP_RODATA_REL32) {
            target_vaddr = rodata_vaddr + fx->target;
        } else if (fx->kind == X64_FIXUP_DATA_REL32) {
            target_vaddr = data_vaddr + fx->target;
        } else {
            return false;
        }
        int64_t rel = (int64_t)target_vaddr - (int64_t)rip_after;
        if (rel < INT32_MIN || rel > INT32_MAX) return false;
        uint32_t u = (uint32_t)(int32_t)rel;
        b->code[fx->patch_offset + 0] = (uint8_t)(u & 0xFFu);
        b->code[fx->patch_offset + 1] = (uint8_t)((u >> 8) & 0xFFu);
        b->code[fx->patch_offset + 2] = (uint8_t)((u >> 16) & 0xFFu);
        b->code[fx->patch_offset + 3] = (uint8_t)((u >> 24) & 0xFFu);
    }
    return true;
}

bool x64_patch_local_labels(X64Buf *b) {
    for (size_t i = 0; i < b->fixup_count; i++) {
        const X64Fixup *fx = &b->fixups[i];
        if (fx->kind != X64_FIXUP_LABEL_REL32) continue;
        if (fx->target >= b->label_count || !b->label_bound[fx->target]) return false;
        int64_t rel = (int64_t)b->label_offsets[fx->target] - (int64_t)(fx->patch_offset + 4);
        if (rel < INT32_MIN || rel > INT32_MAX) return false;
        uint32_t u = (uint32_t)(int32_t)rel;
        b->code[fx->patch_offset + 0] = (uint8_t)(u & 0xFFu);
        b->code[fx->patch_offset + 1] = (uint8_t)((u >> 8) & 0xFFu);
        b->code[fx->patch_offset + 2] = (uint8_t)((u >> 16) & 0xFFu);
        b->code[fx->patch_offset + 3] = (uint8_t)((u >> 24) & 0xFFu);
    }
    return true;
}

void x64_push(X64Buf *b, X64Reg r) {
    if (r >= 8) emit_u8(b, 0x41u);
    emit_u8(b, (uint8_t)(0x50u + (r & 7u)));
}

void x64_pop(X64Buf *b, X64Reg r) {
    if (r >= 8) emit_u8(b, 0x41u);
    emit_u8(b, (uint8_t)(0x58u + (r & 7u)));
}

void x64_mov_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, src >= 8, false, dst >= 8);
    emit_u8(b, 0x89u);
    emit_u8(b, modrm(3, (uint8_t)src, (uint8_t)dst));
}

void x64_mov_imm64(X64Buf *b, X64Reg dst, int64_t imm) {
    if (imm == 0) {
        x64_xor_rr32(b, dst, dst);
        return;
    }
    if (imm >= INT32_MIN && imm <= INT32_MAX) {
        x64_mov_imm32(b, dst, (int32_t)imm);
        return;
    }
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, (uint8_t)(0xB8u + (dst & 7u)));
    emit_u64(b, (uint64_t)imm);
}

void x64_mov_imm32(X64Buf *b, X64Reg dst, int32_t imm) {
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, 0xC7u);
    emit_u8(b, modrm(3, 0, (uint8_t)dst));
    emit_i32(b, imm);
}

void x64_mov_rbp_store(X64Buf *b, int32_t disp, X64Reg src) {
    emit_rex(b, true, src >= 8, false, false);
    emit_u8(b, 0x89u);
    emit_u8(b, modrm(2, (uint8_t)src, 5));
    emit_i32(b, disp);
}

void x64_mov_rbp_load(X64Buf *b, X64Reg dst, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Bu);
    emit_u8(b, modrm(2, (uint8_t)dst, 5));
    emit_i32(b, disp);
}

static void emit_base_disp32(X64Buf *b, uint8_t reg_field, X64Reg base, int32_t disp) {
    emit_u8(b, modrm(2, reg_field, (uint8_t)base));
    if ((base & 7u) == 4) {
        emit_u8(b, 0x24u); /* SIB for RSP/R12 */
    }
    emit_i32(b, disp);
}

void x64_mov_mem_store(X64Buf *b, X64Reg base, int32_t disp, X64Reg src) {
    emit_rex(b, true, src >= 8, false, base >= 8);
    emit_u8(b, 0x89u);
    emit_base_disp32(b, (uint8_t)src, base, disp);
}

void x64_mov_mem_load(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x8Bu);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem8_load_z(X64Buf *b, X64Reg dst, X64Reg base) {
    /* movzbq (%base), %dst : REX.W 0F B6 ModRM */
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xB6u);
    emit_base_disp32(b, (uint8_t)dst, base, 0);
}

void x64_mov_mem8_store(X64Buf *b, X64Reg base, X64Reg src_low8) {
    /* Force REX if src_low8 >= 4 (spl/bpl/sil/dil/r8b..) or base >= 8 */
    uint8_t rex = 0x40u | (src_low8 >= 8 ? 0x04u : 0u) | (base >= 8 ? 0x01u : 0u);
    if (rex != 0x40u || src_low8 >= 4) emit_u8(b, rex);
    emit_u8(b, 0x88u);
    emit_base_disp32(b, (uint8_t)src_low8, base, 0);
}

void x64_mov_mem8_load_s_disp(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xBEu);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem8_load_z_disp(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xB6u);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem16_load_s(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xBFu);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem16_load_z(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xB7u);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem32_load_s(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, base >= 8);
    emit_u8(b, 0x63u);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem32_load_z(X64Buf *b, X64Reg dst, X64Reg base, int32_t disp) {
    emit_rex(b, false, dst >= 8, false, base >= 8);
    emit_u8(b, 0x8Bu);
    emit_base_disp32(b, (uint8_t)dst, base, disp);
}

void x64_mov_mem8_store_disp(X64Buf *b, X64Reg base, int32_t disp, X64Reg src_low8) {
    uint8_t rex = 0x40u | (src_low8 >= 8 ? 0x04u : 0u) | (base >= 8 ? 0x01u : 0u);
    if (rex != 0x40u || src_low8 >= 4) emit_u8(b, rex);
    emit_u8(b, 0x88u);
    emit_base_disp32(b, (uint8_t)src_low8, base, disp);
}

void x64_mov_mem16_store(X64Buf *b, X64Reg base, int32_t disp, X64Reg src) {
    emit_u8(b, 0x66u);
    emit_rex(b, false, src >= 8, false, base >= 8);
    emit_u8(b, 0x89u);
    emit_base_disp32(b, (uint8_t)src, base, disp);
}

void x64_mov_mem32_store(X64Buf *b, X64Reg base, int32_t disp, X64Reg src) {
    emit_rex(b, false, src >= 8, false, base >= 8);
    emit_u8(b, 0x89u);
    emit_base_disp32(b, (uint8_t)src, base, disp);
}

void x64_lea_rbp(X64Buf *b, X64Reg dst, int32_t disp) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Du);
    emit_u8(b, modrm(2, (uint8_t)dst, 5));
    emit_i32(b, disp);
}

void x64_lea_rodata(X64Buf *b, X64Reg dst, uint32_t rodata_off) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Du);
    emit_u8(b, modrm(0, (uint8_t)dst, 5));
    add_fixup(b, X64_FIXUP_RODATA_REL32, b->len, rodata_off);
    emit_i32(b, 0);
}

void x64_lea_data(X64Buf *b, X64Reg dst, uint32_t data_off) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Du);
    emit_u8(b, modrm(0, (uint8_t)dst, 5));
    add_fixup(b, X64_FIXUP_DATA_REL32, b->len, data_off);
    emit_i32(b, 0);
}

void x64_xor_rr32(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, false, src >= 8, false, dst >= 8);
    emit_u8(b, 0x31u);
    emit_u8(b, modrm(3, (uint8_t)src, (uint8_t)dst));
}

static void emit_alu_rr(X64Buf *b, uint8_t opcode, X64Reg dst, X64Reg src) {
    emit_rex(b, true, src >= 8, false, dst >= 8);
    emit_u8(b, opcode);
    emit_u8(b, modrm(3, (uint8_t)src, (uint8_t)dst));
}

void x64_add_rr(X64Buf *b, X64Reg dst, X64Reg src) { emit_alu_rr(b, 0x01u, dst, src); }
void x64_sub_rr(X64Buf *b, X64Reg dst, X64Reg src) { emit_alu_rr(b, 0x29u, dst, src); }
void x64_and_rr(X64Buf *b, X64Reg dst, X64Reg src) { emit_alu_rr(b, 0x21u, dst, src); }
void x64_or_rr(X64Buf *b, X64Reg dst, X64Reg src)  { emit_alu_rr(b, 0x09u, dst, src); }
void x64_xor_rr(X64Buf *b, X64Reg dst, X64Reg src) { emit_alu_rr(b, 0x31u, dst, src); }
void x64_cmp_rr(X64Buf *b, X64Reg left, X64Reg right) { emit_alu_rr(b, 0x39u, left, right); }

static void emit_alu_ri32(X64Buf *b, uint8_t ext, X64Reg dst, int32_t imm) {
    emit_rex(b, true, false, false, dst >= 8);
    if (imm >= -128 && imm <= 127) {
        emit_u8(b, 0x83u);
        emit_u8(b, modrm(3, ext, (uint8_t)dst));
        emit_u8(b, (uint8_t)(int8_t)imm);
    } else {
        emit_u8(b, 0x81u);
        emit_u8(b, modrm(3, ext, (uint8_t)dst));
        emit_i32(b, imm);
    }
}

void x64_add_ri32(X64Buf *b, X64Reg dst, int32_t imm) { emit_alu_ri32(b, 0, dst, imm); }
void x64_sub_ri32(X64Buf *b, X64Reg dst, int32_t imm) { emit_alu_ri32(b, 5, dst, imm); }
void x64_and_ri32(X64Buf *b, X64Reg dst, int32_t imm) { emit_alu_ri32(b, 4, dst, imm); }
void x64_cmp_ri32(X64Buf *b, X64Reg left, int32_t imm) { emit_alu_ri32(b, 7, left, imm); }

void x64_imul_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xAFu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_cqo(X64Buf *b) {
    emit_u8(b, 0x48u);
    emit_u8(b, 0x99u);
}

void x64_idiv_r(X64Buf *b, X64Reg divisor) {
    emit_rex(b, true, false, false, divisor >= 8);
    emit_u8(b, 0xF7u);
    emit_u8(b, modrm(3, 7, (uint8_t)divisor));
}

void x64_div_r(X64Buf *b, X64Reg divisor) {
    emit_rex(b, true, false, false, divisor >= 8);
    emit_u8(b, 0xF7u);
    emit_u8(b, modrm(3, 6, (uint8_t)divisor));
}

void x64_shl_cl(X64Buf *b, X64Reg dst) {
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, 0xD3u);
    emit_u8(b, modrm(3, 4, (uint8_t)dst));
}

void x64_shr_cl(X64Buf *b, X64Reg dst) {
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, 0xD3u);
    emit_u8(b, modrm(3, 5, (uint8_t)dst));
}

void x64_sar_cl(X64Buf *b, X64Reg dst) {
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, 0xD3u);
    emit_u8(b, modrm(3, 7, (uint8_t)dst));
}

void x64_neg(X64Buf *b, X64Reg dst) {
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, 0xF7u);
    emit_u8(b, modrm(3, 3, (uint8_t)dst));
}

void x64_not(X64Buf *b, X64Reg dst) {
    emit_rex(b, true, false, false, dst >= 8);
    emit_u8(b, 0xF7u);
    emit_u8(b, modrm(3, 2, (uint8_t)dst));
}

void x64_test_rr(X64Buf *b, X64Reg a, X64Reg breg) {
    emit_rex(b, true, breg >= 8, false, a >= 8);
    emit_u8(b, 0x85u);
    emit_u8(b, modrm(3, (uint8_t)breg, (uint8_t)a));
}

void x64_setcc_al(X64Buf *b, X64CC cc) {
    emit_u8(b, 0x0Fu);
    emit_u8(b, (uint8_t)(0x90u + (cc & 0x0Fu)));
    emit_u8(b, 0xC0u);
}

void x64_setcc_cl(X64Buf *b, X64CC cc) {
    emit_u8(b, 0x0Fu);
    emit_u8(b, (uint8_t)(0x90u + (cc & 0x0Fu)));
    emit_u8(b, 0xC1u);
}

void x64_orb_al_cl(X64Buf *b) {
    emit_u8(b, 0x08u);
    emit_u8(b, 0xC8u);
}

void x64_andb_al_cl(X64Buf *b) {
    emit_u8(b, 0x20u);
    emit_u8(b, 0xC8u);
}

void x64_movzbq_r_al(X64Buf *b, X64Reg dst) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0xB6u);
    emit_u8(b, modrm(3, (uint8_t)dst, 0));
}

void x64_movq_xmm_r(X64Buf *b, X64Xmm dst, X64Reg src) {
    emit_u8(b, 0x66u);
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x6Eu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_movq_r_xmm(X64Buf *b, X64Reg dst, X64Xmm src) {
    emit_u8(b, 0x66u);
    emit_rex(b, true, src >= 8, false, dst >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x7Eu);
    emit_u8(b, modrm(3, (uint8_t)src, (uint8_t)dst));
}

static void emit_sse_sd(X64Buf *b, uint8_t op, X64Xmm dst, X64Xmm src) {
    emit_u8(b, 0xF2u);
    emit_rex(b, false, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, op);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_addsd(X64Buf *b, X64Xmm dst, X64Xmm src)  { emit_sse_sd(b, 0x58u, dst, src); }
void x64_subsd(X64Buf *b, X64Xmm dst, X64Xmm src)  { emit_sse_sd(b, 0x5Cu, dst, src); }
void x64_mulsd(X64Buf *b, X64Xmm dst, X64Xmm src)  { emit_sse_sd(b, 0x59u, dst, src); }
void x64_divsd(X64Buf *b, X64Xmm dst, X64Xmm src)  { emit_sse_sd(b, 0x5Eu, dst, src); }
void x64_sqrtsd(X64Buf *b, X64Xmm dst, X64Xmm src) { emit_sse_sd(b, 0x51u, dst, src); }

void x64_ucomisd(X64Buf *b, X64Xmm a, X64Xmm breg) {
    emit_u8(b, 0x66u);
    emit_rex(b, false, a >= 8, false, breg >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x2Eu);
    emit_u8(b, modrm(3, (uint8_t)a, (uint8_t)breg));
}

void x64_cvtsi2sd(X64Buf *b, X64Xmm dst, X64Reg src) {
    emit_u8(b, 0xF2u);
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x2Au);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_cvttsd2si(X64Buf *b, X64Reg dst, X64Xmm src) {
    emit_u8(b, 0xF2u);
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x2Cu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_jmp_lbl(X64Buf *b, uint32_t lbl) {
    emit_u8(b, 0xE9u);
    add_fixup(b, X64_FIXUP_LABEL_REL32, b->len, lbl);
    emit_i32(b, 0);
}

void x64_jcc_lbl(X64Buf *b, X64CC cc, uint32_t lbl) {
    emit_u8(b, 0x0Fu);
    emit_u8(b, (uint8_t)(0x80u + (cc & 0x0Fu)));
    add_fixup(b, X64_FIXUP_LABEL_REL32, b->len, lbl);
    emit_i32(b, 0);
}

void x64_call_lbl(X64Buf *b, uint32_t lbl) {
    emit_u8(b, 0xE8u);
    add_fixup(b, X64_FIXUP_LABEL_REL32, b->len, lbl);
    emit_i32(b, 0);
}

void x64_call_ext(X64Buf *b, const char *sym_name) {
    emit_u8(b, 0xE8u);
    add_fixup_ext(b, X64_FIXUP_EXT_PLT32, b->len, 0, sym_name);
    emit_i32(b, 0);
}

void x64_jmp_ext(X64Buf *b, const char *sym_name) {
    emit_u8(b, 0xE9u);
    add_fixup_ext(b, X64_FIXUP_EXT_PLT32, b->len, 0, sym_name);
    emit_i32(b, 0);
}

void x64_mov_ext_got(X64Buf *b, X64Reg dst, const char *sym_name) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Bu);
    emit_u8(b, modrm(0, (uint8_t)dst, 5));
    add_fixup_ext(b, X64_FIXUP_EXT_GOTPCREL, b->len, 0, sym_name);
    emit_i32(b, 0);
}

void x64_call_reg(X64Buf *b, X64Reg reg) {
    if (reg >= 8) emit_u8(b, 0x41u);
    emit_u8(b, 0xFFu);
    emit_u8(b, (uint8_t)(0xD0u + (reg & 7u)));
}

void x64_syscall(X64Buf *b) {
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x05u);
}

void x64_leave(X64Buf *b) {
    emit_u8(b, 0xC9u);
}

void x64_ret(X64Buf *b) {
    emit_u8(b, 0xC3u);
}

void x64_lea_lbl(X64Buf *b, X64Reg dst, uint32_t lbl) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Du);
    emit_u8(b, modrm(0, (uint8_t)dst, 5));
    add_fixup(b, X64_FIXUP_LABEL_REL32, b->len, lbl);
    emit_i32(b, 0);
}

static void emit_lock_mem_reg(X64Buf *b, bool two_byte, uint8_t op, X64Reg base, X64Reg reg) {
    emit_u8(b, 0xF0u); /* LOCK prefix */
    emit_rex(b, true, reg >= 8, false, base >= 8);
    if (two_byte) emit_u8(b, 0x0Fu);
    emit_u8(b, op);
    uint8_t b3 = (uint8_t)(base & 7u);
    if (b3 == 5) {
        emit_u8(b, modrm(1, (uint8_t)reg, 5));
        emit_u8(b, 0);
    } else if (b3 == 4) {
        emit_u8(b, modrm(0, (uint8_t)reg, 4));
        emit_u8(b, 0x24u);
    } else {
        emit_u8(b, modrm(0, (uint8_t)reg, b3));
    }
}

void x64_lock_xchg(X64Buf *b, X64Reg base, X64Reg reg) {
    emit_lock_mem_reg(b, false, 0x87u, base, reg);
}

void x64_lock_xadd(X64Buf *b, X64Reg base, X64Reg val) {
    emit_lock_mem_reg(b, true, 0xC1u, base, val);
}

void x64_lock_cmpxchg(X64Buf *b, X64Reg base, X64Reg new_val) {
    emit_lock_mem_reg(b, true, 0xB1u, base, new_val);
}

void x64_pause(X64Buf *b) {
    emit_u8(b, 0xF3u);
    emit_u8(b, 0x90u);
}

void x64_int3(X64Buf *b) {
    emit_u8(b, 0xCCu);
}

void x64_movsxb_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0xBEu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_movsxw_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0xBFu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_movsxd_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x63u);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_movzxb_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0xB6u);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_movzxw_rr(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0xB7u);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_mov_rr32(X64Buf *b, X64Reg dst, X64Reg src) {
    emit_rex(b, false, src >= 8, false, dst >= 8);
    emit_u8(b, 0x89u);
    emit_u8(b, modrm(3, (uint8_t)src, (uint8_t)dst));
}

void x64_movd_xmm_r(X64Buf *b, X64Xmm dst, X64Reg src) {
    emit_u8(b, 0x66u);
    emit_rex(b, false, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x6Eu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_movd_r_xmm(X64Buf *b, X64Reg dst, X64Xmm src) {
    emit_u8(b, 0x66u);
    emit_rex(b, false, src >= 8, false, dst >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x7Eu);
    emit_u8(b, modrm(3, (uint8_t)src, (uint8_t)dst));
}

static void emit_sse_ss(X64Buf *b, uint8_t op, X64Xmm dst, X64Xmm src) {
    emit_u8(b, 0xF3u);
    emit_rex(b, false, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, op);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_addss(X64Buf *b, X64Xmm dst, X64Xmm src) { emit_sse_ss(b, 0x58u, dst, src); }
void x64_subss(X64Buf *b, X64Xmm dst, X64Xmm src) { emit_sse_ss(b, 0x5Cu, dst, src); }
void x64_mulss(X64Buf *b, X64Xmm dst, X64Xmm src) { emit_sse_ss(b, 0x59u, dst, src); }
void x64_divss(X64Buf *b, X64Xmm dst, X64Xmm src) { emit_sse_ss(b, 0x5Eu, dst, src); }

void x64_ucomiss(X64Buf *b, X64Xmm a, X64Xmm breg) {
    emit_rex(b, false, a >= 8, false, breg >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x2Eu);
    emit_u8(b, modrm(3, (uint8_t)a, (uint8_t)breg));
}

void x64_cvtss2sd(X64Buf *b, X64Xmm dst, X64Xmm src) {
    emit_u8(b, 0xF3u);
    emit_rex(b, false, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x5Au);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_cvtsd2ss(X64Buf *b, X64Xmm dst, X64Xmm src) {
    emit_u8(b, 0xF2u);
    emit_rex(b, false, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x5Au);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_cvtsi2ss(X64Buf *b, X64Xmm dst, X64Reg src) {
    emit_u8(b, 0xF3u);
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x2Au);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_cvttss2si(X64Buf *b, X64Reg dst, X64Xmm src) {
    emit_u8(b, 0xF3u);
    emit_rex(b, true, dst >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu); emit_u8(b, 0x2Cu);
    emit_u8(b, modrm(3, (uint8_t)dst, (uint8_t)src));
}

void x64_lea_ext_pc32(X64Buf *b, X64Reg dst, const char *sym_name) {
    emit_rex(b, true, dst >= 8, false, false);
    emit_u8(b, 0x8Du);
    emit_u8(b, modrm(0, (uint8_t)dst, 5));
    add_fixup_ext(b, X64_FIXUP_EXT_PC32, b->len, 0, sym_name);
    emit_i32(b, 0);
}

void x64_cli(X64Buf *b) { emit_u8(b, 0xFAu); }
void x64_sti(X64Buf *b) { emit_u8(b, 0xFBu); }
void x64_hlt(X64Buf *b) { emit_u8(b, 0xF4u); }
void x64_nop(X64Buf *b) { emit_u8(b, 0x90u); }

void x64_mfence(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0xAEu); emit_u8(b, 0xF0u); }
void x64_lfence(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0xAEu); emit_u8(b, 0xE8u); }
void x64_sfence(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0xAEu); emit_u8(b, 0xF8u); }
void x64_wbinvd(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0x09u); }
void x64_swapgs(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0x01u); emit_u8(b, 0xF8u); }
void x64_ud2(X64Buf *b)    { emit_u8(b, 0x0Fu); emit_u8(b, 0x0Bu); }
void x64_iretq(X64Buf *b)  { emit_u8(b, 0x48u); emit_u8(b, 0xCFu); }
void x64_int_imm8(X64Buf *b, uint8_t vec) { emit_u8(b, 0xCDu); emit_u8(b, vec); }
void x64_pushfq(X64Buf *b) { emit_u8(b, 0x9Cu); }

void x64_in_al_dx(X64Buf *b)   { emit_u8(b, 0xECu); }
void x64_in_ax_dx(X64Buf *b)   { emit_u8(b, 0x66u); emit_u8(b, 0xEDu); }
void x64_in_eax_dx(X64Buf *b)  { emit_u8(b, 0xEDu); }
void x64_out_dx_al(X64Buf *b)  { emit_u8(b, 0xEEu); }
void x64_out_dx_ax(X64Buf *b)  { emit_u8(b, 0x66u); emit_u8(b, 0xEFu); }
void x64_out_dx_eax(X64Buf *b) { emit_u8(b, 0xEFu); }

void x64_rdmsr(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0x32u); }
void x64_wrmsr(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0x30u); }

void x64_mov_r_cr(X64Buf *b, X64Reg dst, uint8_t cr_num) {
    emit_rex(b, false, cr_num >= 8, false, dst >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x20u);
    emit_u8(b, modrm(3, cr_num & 7u, (uint8_t)dst));
}

void x64_mov_cr_r(X64Buf *b, uint8_t cr_num, X64Reg src) {
    emit_rex(b, false, cr_num >= 8, false, src >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x22u);
    emit_u8(b, modrm(3, cr_num & 7u, (uint8_t)src));
}

void x64_invlpg_r(X64Buf *b, X64Reg base) {
    emit_rex(b, false, false, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x01u);
    emit_base_disp32(b, 7, base, 0);
}

void x64_lgdt_r(X64Buf *b, X64Reg base) {
    emit_rex(b, false, false, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x01u);
    emit_base_disp32(b, 2, base, 0);
}

void x64_lidt_r(X64Buf *b, X64Reg base) {
    emit_rex(b, false, false, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x01u);
    emit_base_disp32(b, 3, base, 0);
}

void x64_sgdt_r(X64Buf *b, X64Reg base) {
    emit_rex(b, false, false, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x01u);
    emit_base_disp32(b, 0, base, 0);
}

void x64_sidt_r(X64Buf *b, X64Reg base) {
    emit_rex(b, false, false, false, base >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x01u);
    emit_base_disp32(b, 1, base, 0);
}

void x64_ltr_r(X64Buf *b, X64Reg reg16) {
    emit_rex(b, false, false, false, reg16 >= 8);
    emit_u8(b, 0x0Fu);
    emit_u8(b, 0x00u);
    emit_u8(b, modrm(3, 3, (uint8_t)reg16));
}

void x64_cpuid(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0xA2u); }
void x64_rdtsc(X64Buf *b) { emit_u8(b, 0x0Fu); emit_u8(b, 0x31u); }

