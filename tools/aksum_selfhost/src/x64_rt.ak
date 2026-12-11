/// AKSUM 2.1 Self-Hosting Compiler — Native x86-64 Machine-Code Encoder & Embedded Runtime

import "std/core";
import "std/collections";
import "std/str";
import "common";

/// Register encodings
const REG_RAX = 0;
const REG_RCX = 1;
const REG_RDX = 2;
const REG_RBX = 3;
const REG_RSP = 4;
const REG_RBP = 5;
const REG_RSI = 6;
const REG_RDI = 7;
const REG_R8  = 8;
const REG_R9  = 9;
const REG_R10 = 10;
const REG_R11 = 11;
const REG_R12 = 12;
const REG_R13 = 13;
const REG_R14 = 14;
const REG_R15 = 15;

/// Condition codes for Jcc / SETcc
const CC_E  = 0x4;
const CC_NE = 0x5;
const CC_L  = 0xC;
const CC_GE = 0xD;
const CC_LE = 0xE;
const CC_G  = 0xF;
const CC_B  = 0x2;
const CC_AE = 0x3;
const CC_BE = 0x6;
const CC_A  = 0x7;

/// Fixup kinds
const FIX_LBL_REL32 = 1;
const FIX_RO_REL32  = 2;
const FIX_BSS_REL32 = 3;
const FIX_LBL_ABS64 = 4;

/// .bss layout (matching c-compiler runtime diagnostics)
const SH_BSS_ARENA_HEAD  = 0;
const SH_BSS_LARGE_HEAD  = 8;
const SH_BSS_ARGC        = 16;
const SH_BSS_ARGV        = 24;
const SH_BSS_ALLOC_LOCK  = 32;
const SH_BSS_ENVP        = 40;
const SH_BSS_LIVE_BYTES  = 48;
const SH_BSS_PEAK_BYTES  = 56;
const SH_BSS_ALLOC_COUNT = 64;
const SH_BSS_FREE_COUNT  = 72;
const SH_BSS_TOTAL_SIZE  = 128;

/// Fixup record (24 bytes): [0]=patch_off, [8]=kind, [16]=target
/// X64Asm (40 bytes): [0]=code_bb, [8]=ro_bb, [16]=labels_vec (int off), [24]=fixups_vec, [32]=bss_size
func x64_new(): int {
    var xa = __ak_alloc(40);
    __ak_mem_write64(xa, 0, bb_new_cap(16384));
    __ak_mem_write64(xa, 8, bb_new_cap(4096));
    __ak_mem_write64(xa, 16, vec_new());
    __ak_mem_write64(xa, 24, vec_new());
    __ak_mem_write64(xa, 32, SH_BSS_TOTAL_SIZE);
    return xa;
}

func x64_code(xa: int): int { return __ak_mem_read64(xa, 0); }
func x64_ro(xa: int): int { return __ak_mem_read64(xa, 8); }
func x64_labels(xa: int): int { return __ak_mem_read64(xa, 16); }
func x64_fixups(xa: int): int { return __ak_mem_read64(xa, 24); }
func x64_pos(xa: int): int { return bb_len(x64_code(xa)); }
func x64_bss_size(xa: int): int { return __ak_mem_read64(xa, 32); }
func x64_bss_alloc(xa: int, bytes: int): int {
    var cur = sh_align_up(__ak_mem_read64(xa, 32), 8);
    __ak_mem_write64(xa, 32, cur + bytes);
    return cur;
}

func x64_ro_add_cstr(xa: int, s: str): int {
    return bb_push_cstr(x64_ro(xa), s);
}

func x64_new_label(xa: int): int {
    var lv = x64_labels(xa);
    var id = vec_len(lv);
    vec_push(lv, -1);
    return id;
}

func x64_bind(xa: int, lbl: int): void {
    vec_set(x64_labels(xa), lbl, x64_pos(xa));
}

func x64_add_fixup(xa: int, patch_off: int, kind: int, target: int): void {
    var f = __ak_alloc(24);
    __ak_mem_write64(f, 0, patch_off);
    __ak_mem_write64(f, 8, kind);
    __ak_mem_write64(f, 16, target);
    vec_push(x64_fixups(xa), f);
}

func x64_emit_u8(xa: int, v: int): void { bb_push_u8(x64_code(xa), v); }
func x64_emit_u32(xa: int, v: int): void { bb_push_u32_le(x64_code(xa), v); }
func x64_emit_u64(xa: int, v: int): void { bb_push_u64_le(x64_code(xa), v); }

func x64_rex(xa: int, w: int, r: int, x: int, b: int): void {
    var v = 0x40;
    if (w != 0) { v = v | 8; }
    if (r >= 8) { v = v | 4; }
    if (x >= 8) { v = v | 2; }
    if (b >= 8) { v = v | 1; }
    if (w != 0 || r >= 8 || x >= 8 || b >= 8) {
        x64_emit_u8(xa, v);
    }
}

func x64_modrm(xa: int, mod: int, reg: int, rm: int): void {
    x64_emit_u8(xa, ((mod & 3) << 6) | ((reg & 7) << 3) | (rm & 7));
}

func x64_sib(xa: int, scale: int, idx: int, base: int): void {
    x64_emit_u8(xa, ((scale & 3) << 6) | ((idx & 7) << 3) | (base & 7));
}

func x64_mem_disp(xa: int, reg: int, base: int, disp: int): void {
    var b3 = base & 7;
    if (disp == 0 && b3 != 5) {
        x64_modrm(xa, 0, reg, base);
        if (b3 == 4) { x64_sib(xa, 0, 4, 4); }
    } else if (disp >= -128 && disp <= 127) {
        x64_modrm(xa, 1, reg, base);
        if (b3 == 4) { x64_sib(xa, 0, 4, 4); }
        x64_emit_u8(xa, disp & 255);
    } else {
        x64_modrm(xa, 2, reg, base);
        if (b3 == 4) { x64_sib(xa, 0, 4, 4); }
        x64_emit_u32(xa, disp);
    }
}

/// Core x86-64 instructions
func x64_push(xa: int, reg: int): void {
    if (reg >= 8) { x64_emit_u8(xa, 0x41); }
    x64_emit_u8(xa, 0x50 + (reg & 7));
}

func x64_pop(xa: int, reg: int): void {
    if (reg >= 8) { x64_emit_u8(xa, 0x41); }
    x64_emit_u8(xa, 0x58 + (reg & 7));
}

func x64_ret(xa: int): void { x64_emit_u8(xa, 0xC3); }
func x64_leave(xa: int): void { x64_emit_u8(xa, 0xC9); }
func x64_syscall(xa: int): void { x64_emit_u8(xa, 0x0F); x64_emit_u8(xa, 0x05); }
func x64_pause(xa: int): void { x64_emit_u8(xa, 0xF3); x64_emit_u8(xa, 0x90); }
func x64_cqo(xa: int): void { x64_emit_u8(xa, 0x48); x64_emit_u8(xa, 0x99); }

func x64_mov_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, src, 0, dst);
    x64_emit_u8(xa, 0x89);
    x64_modrm(xa, 3, src, dst);
}

func x64_mov_imm64(xa: int, dst: int, val: int): void {
    if (val == 0) {
        x64_xor_rr32(xa, dst, dst);
        return;
    }
    if (val >= 0 && val <= 0x7FFFFFFF) {
        x64_rex(xa, 0, 0, 0, dst);
        x64_emit_u8(xa, 0xB8 + (dst & 7));
        x64_emit_u32(xa, val);
        return;
    }
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xB8 + (dst & 7));
    x64_emit_u64(xa, val);
}

func x64_mov_imm32(xa: int, dst: int, val: int): void {
    x64_mov_imm64(xa, dst, val);
}

func x64_mov_lbl_abs64(xa: int, dst: int, lbl: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xB8 + (dst & 7));
    var po = x64_pos(xa);
    x64_emit_u64(xa, 0);
    x64_add_fixup(xa, po, FIX_LBL_ABS64, lbl);
}

func x64_lea_rodata(xa: int, dst: int, ro_off: int): void {
    x64_rex(xa, 1, dst, 0, 0);
    x64_emit_u8(xa, 0x8D);
    x64_modrm(xa, 0, dst, 5);
    var po = x64_pos(xa);
    x64_emit_u32(xa, 0);
    x64_add_fixup(xa, po, FIX_RO_REL32, ro_off);
}

func x64_lea_bss(xa: int, dst: int, bss_off: int): void {
    x64_rex(xa, 1, dst, 0, 0);
    x64_emit_u8(xa, 0x8D);
    x64_modrm(xa, 0, dst, 5);
    var po = x64_pos(xa);
    x64_emit_u32(xa, 0);
    x64_add_fixup(xa, po, FIX_BSS_REL32, bss_off);
}

func x64_lea_mem(xa: int, dst: int, base: int, disp: int): void {
    x64_rex(xa, 1, dst, 0, base);
    x64_emit_u8(xa, 0x8D);
    x64_mem_disp(xa, dst, base, disp);
}

func x64_load64(xa: int, dst: int, base: int, disp: int): void {
    x64_rex(xa, 1, dst, 0, base);
    x64_emit_u8(xa, 0x8B);
    x64_mem_disp(xa, dst, base, disp);
}

func x64_store64(xa: int, base: int, disp: int, src: int): void {
    x64_rex(xa, 1, src, 0, base);
    x64_emit_u8(xa, 0x89);
    x64_mem_disp(xa, src, base, disp);
}

func x64_load8z(xa: int, dst: int, base: int, disp: int): void {
    x64_rex(xa, 0, dst, 0, base);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0xB6);
    x64_mem_disp(xa, dst, base, disp);
}

func x64_store8(xa: int, base: int, disp: int, src: int): void {
    var need_rex = (src >= 4 || base >= 8);
    if (need_rex) {
        var v = 0x40;
        if (src >= 8) { v = v | 4; }
        if (base >= 8) { v = v | 1; }
        x64_emit_u8(xa, v);
    }
    x64_emit_u8(xa, 0x88);
    x64_mem_disp(xa, src, base, disp);
}

func x64_add_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, src, 0, dst);
    x64_emit_u8(xa, 0x01);
    x64_modrm(xa, 3, src, dst);
}

func x64_sub_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, src, 0, dst);
    x64_emit_u8(xa, 0x29);
    x64_modrm(xa, 3, src, dst);
}

func x64_add_ri32(xa: int, dst: int, imm: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    if (imm >= -128 && imm <= 127) {
        x64_emit_u8(xa, 0x83);
        x64_modrm(xa, 3, 0, dst);
        x64_emit_u8(xa, imm & 255);
    } else {
        x64_emit_u8(xa, 0x81);
        x64_modrm(xa, 3, 0, dst);
        x64_emit_u32(xa, imm);
    }
}

func x64_sub_ri32(xa: int, dst: int, imm: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    if (imm >= -128 && imm <= 127) {
        x64_emit_u8(xa, 0x83);
        x64_modrm(xa, 3, 5, dst);
        x64_emit_u8(xa, imm & 255);
    } else {
        x64_emit_u8(xa, 0x81);
        x64_modrm(xa, 3, 5, dst);
        x64_emit_u32(xa, imm);
    }
}

func x64_imul_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, dst, 0, src);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0xAF);
    x64_modrm(xa, 3, dst, src);
}

func x64_idiv_r(xa: int, src: int): void {
    x64_rex(xa, 1, 0, 0, src);
    x64_emit_u8(xa, 0xF7);
    x64_modrm(xa, 3, 7, src);
}

func x64_div_r(xa: int, src: int): void {
    x64_rex(xa, 1, 0, 0, src);
    x64_emit_u8(xa, 0xF7);
    x64_modrm(xa, 3, 6, src);
}

func x64_neg(xa: int, dst: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xF7);
    x64_modrm(xa, 3, 3, dst);
}

func x64_not(xa: int, dst: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xF7);
    x64_modrm(xa, 3, 2, dst);
}

func x64_and_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, src, 0, dst);
    x64_emit_u8(xa, 0x21);
    x64_modrm(xa, 3, src, dst);
}

func x64_and_ri32(xa: int, dst: int, imm: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    if (imm >= -128 && imm <= 127) {
        x64_emit_u8(xa, 0x83);
        x64_modrm(xa, 3, 4, dst);
        x64_emit_u8(xa, imm & 255);
    } else {
        x64_emit_u8(xa, 0x81);
        x64_modrm(xa, 3, 4, dst);
        x64_emit_u32(xa, imm);
    }
}

func x64_or_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, src, 0, dst);
    x64_emit_u8(xa, 0x09);
    x64_modrm(xa, 3, src, dst);
}

func x64_xor_rr(xa: int, dst: int, src: int): void {
    x64_rex(xa, 1, src, 0, dst);
    x64_emit_u8(xa, 0x31);
    x64_modrm(xa, 3, src, dst);
}

func x64_xor_rr32(xa: int, dst: int, src: int): void {
    x64_rex(xa, 0, src, 0, dst);
    x64_emit_u8(xa, 0x31);
    x64_modrm(xa, 3, src, dst);
}

func x64_shl_cl(xa: int, dst: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xD3);
    x64_modrm(xa, 3, 4, dst);
}

func x64_sar_cl(xa: int, dst: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xD3);
    x64_modrm(xa, 3, 7, dst);
}

func x64_shr_cl(xa: int, dst: int): void {
    x64_rex(xa, 1, 0, 0, dst);
    x64_emit_u8(xa, 0xD3);
    x64_modrm(xa, 3, 5, dst);
}

func x64_cmp_rr(xa: int, lhs: int, rhs: int): void {
    x64_rex(xa, 1, rhs, 0, lhs);
    x64_emit_u8(xa, 0x39);
    x64_modrm(xa, 3, rhs, lhs);
}

func x64_cmp_ri32(xa: int, lhs: int, imm: int): void {
    x64_rex(xa, 1, 0, 0, lhs);
    if (imm >= -128 && imm <= 127) {
        x64_emit_u8(xa, 0x83);
        x64_modrm(xa, 3, 7, lhs);
        x64_emit_u8(xa, imm & 255);
    } else {
        x64_emit_u8(xa, 0x81);
        x64_modrm(xa, 3, 7, lhs);
        x64_emit_u32(xa, imm);
    }
}

func x64_setcc_al(xa: int, cc: int): void {
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x90 | (cc & 15));
    x64_emit_u8(xa, 0xC0);
    x64_emit_u8(xa, 0x48);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0xB6);
    x64_emit_u8(xa, 0xC0);
}

func x64_jmp_lbl(xa: int, lbl: int): void {
    x64_emit_u8(xa, 0xE9);
    var po = x64_pos(xa);
    x64_emit_u32(xa, 0);
    x64_add_fixup(xa, po, FIX_LBL_REL32, lbl);
}

func x64_jcc_lbl(xa: int, cc: int, lbl: int): void {
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x80 | (cc & 15));
    var po = x64_pos(xa);
    x64_emit_u32(xa, 0);
    x64_add_fixup(xa, po, FIX_LBL_REL32, lbl);
}

func x64_call_lbl(xa: int, lbl: int): void {
    x64_emit_u8(xa, 0xE8);
    var po = x64_pos(xa);
    x64_emit_u32(xa, 0);
    x64_add_fixup(xa, po, FIX_LBL_REL32, lbl);
}

func x64_call_reg(xa: int, reg: int): void {
    if (reg >= 8) { x64_emit_u8(xa, 0x41); }
    x64_emit_u8(xa, 0xFF);
    x64_modrm(xa, 3, 2, reg);
}

func x64_lock_xchg(xa: int, ptr_reg: int, val_reg: int): void {
    x64_emit_u8(xa, 0xF0);
    x64_rex(xa, 1, val_reg, 0, ptr_reg);
    x64_emit_u8(xa, 0x87);
    x64_modrm(xa, 0, val_reg, ptr_reg);
}

func x64_lock_xadd(xa: int, ptr_reg: int, val_reg: int): void {
    x64_emit_u8(xa, 0xF0);
    x64_rex(xa, 1, val_reg, 0, ptr_reg);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0xC1);
    x64_modrm(xa, 0, val_reg, ptr_reg);
}

func x64_lock_cmpxchg(xa: int, ptr_reg: int, desired_reg: int): void {
    x64_emit_u8(xa, 0xF0);
    x64_rex(xa, 1, desired_reg, 0, ptr_reg);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0xB1);
    x64_modrm(xa, 0, desired_reg, ptr_reg);
}

/* Sign/zero extension helpers on RAX */
func x64_movsbq_rax_al(xa: int): void { x64_emit_u8(xa, 0x48); x64_emit_u8(xa, 0x0F); x64_emit_u8(xa, 0xBE); x64_emit_u8(xa, 0xC0); }
func x64_movzbq_rax_al(xa: int): void { x64_emit_u8(xa, 0x48); x64_emit_u8(xa, 0x0F); x64_emit_u8(xa, 0xB6); x64_emit_u8(xa, 0xC0); }
func x64_movswq_rax_ax(xa: int): void { x64_emit_u8(xa, 0x48); x64_emit_u8(xa, 0x0F); x64_emit_u8(xa, 0xBF); x64_emit_u8(xa, 0xC0); }
func x64_movzwq_rax_ax(xa: int): void { x64_emit_u8(xa, 0x48); x64_emit_u8(xa, 0x0F); x64_emit_u8(xa, 0xB7); x64_emit_u8(xa, 0xC0); }
func x64_movslq_rax_eax(xa: int): void { x64_emit_u8(xa, 0x48); x64_emit_u8(xa, 0x63); x64_emit_u8(xa, 0xC0); }
func x64_mov_eax_eax(xa: int): void { x64_emit_u8(xa, 0x89); x64_emit_u8(xa, 0xC0); }

/* SSE2 float ops */
func x64_movq_xmm_r(xa: int, xmm: int, reg: int): void {
    x64_emit_u8(xa, 0x66);
    x64_rex(xa, 1, xmm, 0, reg);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x6E);
    x64_modrm(xa, 3, xmm, reg);
}

func x64_movq_r_xmm(xa: int, reg: int, xmm: int): void {
    x64_emit_u8(xa, 0x66);
    x64_rex(xa, 1, xmm, 0, reg);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x7E);
    x64_modrm(xa, 3, xmm, reg);
}

func x64_sqrtsd(xa: int, dst: int, src: int): void {
    x64_emit_u8(xa, 0xF2);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x51);
    x64_modrm(xa, 3, dst, src);
}

func x64_cvttsd2si(xa: int, reg: int, xmm: int): void {
    x64_emit_u8(xa, 0xF2);
    x64_rex(xa, 1, reg, 0, xmm);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x2C);
    x64_modrm(xa, 3, reg, xmm);
}

func x64_cvtsi2sd(xa: int, xmm: int, reg: int): void {
    x64_emit_u8(xa, 0xF2);
    x64_rex(xa, 1, xmm, 0, reg);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, 0x2A);
    x64_modrm(xa, 3, xmm, reg);
}

func x64_sse_sd(xa: int, opbyte: int, dst: int, src: int): void {
    x64_emit_u8(xa, 0xF2);
    x64_emit_u8(xa, 0x0F);
    x64_emit_u8(xa, opbyte);
    x64_modrm(xa, 3, dst, src);
}

func x64_resolve_fixups(xa: int, text_vaddr: int, ro_vaddr: int, bss_vaddr: int): void {
    var code = x64_code(xa);
    var lv = x64_labels(xa);
    var fv = x64_fixups(xa);
    var i = 0;
    var n = vec_len(fv);
    while (i < n) {
        var f = vec_get(fv, i);
        var po = __ak_mem_read64(f, 0);
        var kind = __ak_mem_read64(f, 8);
        var tgt = __ak_mem_read64(f, 16);
        if (kind == FIX_LBL_REL32) {
            var loff = vec_get(lv, tgt);
            if (loff >= 0) {
                bb_patch_u32_le(code, po, loff - (po + 4));
            }
        } else if (kind == FIX_RO_REL32) {
            bb_patch_u32_le(code, po, (ro_vaddr + tgt) - (text_vaddr + po + 4));
        } else if (kind == FIX_BSS_REL32) {
            bb_patch_u32_le(code, po, (bss_vaddr + tgt) - (text_vaddr + po + 4));
        } else if (kind == FIX_LBL_ABS64) {
            var loff = vec_get(lv, tgt);
            if (loff >= 0) {
                bb_patch_u64_le(code, po, text_vaddr + loff);
            }
        }
        i += 1;
    }
}

/// Runtime label indices stored in a flat table (48 * 8 = 384 bytes)
const RT_START          = 0;
const RT_ALLOC          = 1;
const RT_FREE           = 2;
const RT_SHUTDOWN       = 3;
const RT_SYSCALL6       = 4;
const RT_MEM_READ8      = 5;
const RT_MEM_WRITE8     = 6;
const RT_MEM_READ64     = 7;
const RT_MEM_WRITE64    = 8;
const RT_STR_PTR        = 9;
const RT_PTR_TO_STR     = 10;
const RT_STR_BYTE_LEN   = 11;
const RT_ARGC           = 12;
const RT_ARGV           = 13;
const RT_SQRT           = 14;
const RT_F_TO_I         = 15;
const RT_I_TO_F         = 16;
const RT_F_TO_STR       = 17;
const RT_THREAD_SPAWN   = 18;
const RT_THREAD_JOIN    = 19;
const RT_ATOMIC_LOAD    = 20;
const RT_ATOMIC_STORE   = 21;
const RT_ATOMIC_ADD     = 22;
const RT_ATOMIC_CAS     = 23;
const RT_MEM_LIVE       = 24;
const RT_MEM_PEAK       = 25;
const RT_MEM_ALLOC_CNT  = 26;
const RT_MEM_FREE_CNT   = 27;
const RT_DIV_CHECK      = 28;
const RT_PRINT_I64      = 29;
const RT_PRINT_STR      = 30;
const RT_PRINT_BOOL     = 31;
const RT_PRINT_ARRAY    = 32;
const RT_PRINT_SPACE    = 33;
const RT_PRINT_NL       = 34;
const RT_I64_TO_STR     = 35;
const RT_STR_CONCAT     = 36;
const RT_STR_EQ         = 37;
const RT_STR_LEN        = 38;
const RT_STR_CHAR_AT    = 39;
const RT_ARRAY_NEW      = 40;
const RT_ARRAY_PUSH     = 41;
const RT_ARRAY_GET      = 42;
const RT_ARRAY_SET      = 43;
const RT_ARRAY_LEN      = 44;
const RT_STRUCT_NEW     = 45;
const RT_STRUCT_GET     = 46;
const RT_STRUCT_SET     = 47;
const RT_ABS            = 48;
const RT_MIN            = 49;
const RT_MAX            = 50;
const RT_MEMCPY         = 51;
const RT_FILE_READ      = 52;
const RT_FILE_WRITE     = 53;
const RT_READ_LINE      = 54;
const RT_TO_GEEZ_NUM    = 55;
const RT_PRINT_F64      = 56;
const RT_COUNT          = 57;

func rt_lbl(rt: int, slot: int): int {
    return __ak_mem_read64(rt, slot * 8);
}

func rt_emit_spin_lock(xa: int): void {
    var l_try = x64_new_label(xa);
    var l_got = x64_new_label(xa);
    x64_lea_bss(xa, REG_RCX, SH_BSS_ALLOC_LOCK);
    x64_bind(xa, l_try);
    x64_mov_imm32(xa, REG_RAX, 1);
    x64_lock_xchg(xa, REG_RCX, REG_RAX);
    x64_cmp_ri32(xa, REG_RAX, 0);
    x64_jcc_lbl(xa, CC_E, l_got);
    x64_pause(xa);
    x64_jmp_lbl(xa, l_try);
    x64_bind(xa, l_got);
}

func rt_emit_spin_unlock(xa: int): void {
    x64_lea_bss(xa, REG_RCX, SH_BSS_ALLOC_LOCK);
    x64_xor_rr32(xa, REG_RAX, REG_RAX);
    x64_lock_xchg(xa, REG_RCX, REG_RAX);
}

func rt_emit_write_cstr(xa: int, fd: int, str_reg: int, lbl_blen: int): void {
    x64_push(xa, str_reg);
    x64_mov_rr(xa, REG_RDI, str_reg);
    x64_call_lbl(xa, lbl_blen);
    x64_mov_rr(xa, REG_RDX, REG_RAX);
    x64_pop(xa, REG_RSI);
    x64_mov_imm32(xa, REG_RDI, fd);
    x64_mov_imm32(xa, REG_RAX, 1);
    x64_syscall(xa);
}

func rt_emit_all(xa: int, entry_lbl: int, has_entry: int): int {
    var rt = __ak_alloc(RT_COUNT * 8);
    var i = 0;
    while (i < RT_COUNT) {
        __ak_mem_write64(rt, i * 8, x64_new_label(xa));
        i += 1;
    }

    var ro_true = x64_ro_add_cstr(xa, "true");
    var ro_false = x64_ro_add_cstr(xa, "false");
    var ro_sp = x64_ro_add_cstr(xa, " ");
    var ro_nl = x64_ro_add_cstr(xa, "\n");
    var ro_lb = x64_ro_add_cstr(xa, "[");
    var ro_rb = x64_ro_add_cstr(xa, "]");
    var ro_cm = x64_ro_add_cstr(xa, ", ");
    var ro_empty = x64_ro_add_cstr(xa, "");
    var ro_zero = x64_ro_add_cstr(xa, "0");
    var ro_min = x64_ro_add_cstr(xa, "-9223372036854775808");
    var ro_oom = x64_ro_add_cstr(xa, "aksum runtime error: out of memory\n");
    var ro_dbl = x64_ro_add_cstr(xa, "aksum runtime error: double free detected\n");
    var ro_divz = x64_ro_add_cstr(xa, "aksum runtime error: division by zero\n");
    var ro_oob = x64_ro_add_cstr(xa, "aksum runtime error: index out of bounds\n");

    /* ---------------- _start ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_START));
    x64_load64(xa, REG_RAX, REG_RSP, 0);
    x64_lea_bss(xa, REG_RCX, SH_BSS_ARGC);
    x64_store64(xa, REG_RCX, 0, REG_RAX);
    x64_mov_rr(xa, REG_RDX, REG_RAX);
    x64_add_ri32(xa, REG_RDX, 2);
    x64_mov_imm32(xa, REG_RCX, 3);
    x64_shl_cl(xa, REG_RDX);
    x64_add_rr(xa, REG_RDX, REG_RSP);
    x64_lea_bss(xa, REG_RCX, SH_BSS_ENVP);
    x64_store64(xa, REG_RCX, 0, REG_RDX);
    x64_mov_rr(xa, REG_RAX, REG_RSP);
    x64_add_ri32(xa, REG_RAX, 8);
    x64_lea_bss(xa, REG_RCX, SH_BSS_ARGV);
    x64_store64(xa, REG_RCX, 0, REG_RAX);
    x64_xor_rr32(xa, REG_RBP, REG_RBP);
    x64_and_ri32(xa, REG_RSP, -16);
    if (has_entry != 0) {
        x64_call_lbl(xa, entry_lbl);
        x64_mov_rr(xa, REG_R12, REG_RAX);
    } else {
        x64_xor_rr32(xa, REG_R12, REG_R12);
    }
    x64_call_lbl(xa, rt_lbl(rt, RT_SHUTDOWN));
    x64_mov_rr(xa, REG_RDI, REG_R12);
    x64_mov_imm32(xa, REG_RAX, 231);
    x64_syscall(xa);

    /* ---------------- memcpy(rdi=dst, rsi=src, rdx=n) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_MEMCPY));
        var l_loop = x64_new_label(xa);
        var l_done = x64_new_label(xa);
        x64_mov_rr(xa, REG_RAX, REG_RDI);
        x64_xor_rr32(xa, REG_RCX, REG_RCX);
        x64_bind(xa, l_loop);
        x64_cmp_rr(xa, REG_RCX, REG_RDX);
        x64_jcc_lbl(xa, CC_GE, l_done);
        x64_mov_rr(xa, REG_R8, REG_RSI);
        x64_add_rr(xa, REG_R8, REG_RCX);
        x64_load8z(xa, REG_R9, REG_R8, 0);
        x64_mov_rr(xa, REG_R10, REG_RDI);
        x64_add_rr(xa, REG_R10, REG_RCX);
        x64_store8(xa, REG_R10, 0, REG_R9);
        x64_add_ri32(xa, REG_RCX, 1);
        x64_jmp_lbl(xa, l_loop);
        x64_bind(xa, l_done);
        x64_ret(xa);
    }

    /* ---------------- str_byte_len(rdi=s) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_STR_BYTE_LEN));
        var l_loop = x64_new_label(xa);
        var l_done = x64_new_label(xa);
        x64_xor_rr32(xa, REG_RAX, REG_RAX);
        x64_cmp_ri32(xa, REG_RDI, 0);
        x64_jcc_lbl(xa, CC_E, l_done);
        x64_bind(xa, l_loop);
        x64_mov_rr(xa, REG_RCX, REG_RDI);
        x64_add_rr(xa, REG_RCX, REG_RAX);
        x64_load8z(xa, REG_RDX, REG_RCX, 0);
        x64_cmp_ri32(xa, REG_RDX, 0);
        x64_jcc_lbl(xa, CC_E, l_done);
        x64_add_ri32(xa, REG_RAX, 1);
        x64_jmp_lbl(xa, l_loop);
        x64_bind(xa, l_done);
        x64_ret(xa);
    }

    /* ---------------- alloc(rdi=size) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_ALLOC));
        x64_push(xa, REG_RBP);
        x64_mov_rr(xa, REG_RBP, REG_RSP);
        x64_sub_ri32(xa, REG_RSP, 32);
        x64_push(xa, REG_RBX);
        x64_push(xa, REG_R12);
        x64_push(xa, REG_R13);

        var l_ok_sz = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 1);
        x64_jcc_lbl(xa, CC_GE, l_ok_sz);
        x64_mov_imm32(xa, REG_RDI, 1);
        x64_bind(xa, l_ok_sz);
        x64_mov_rr(xa, REG_R13, REG_RDI); /* req_size */
        x64_add_ri32(xa, REG_RDI, 7);
        x64_and_ri32(xa, REG_RDI, -8);
        x64_mov_rr(xa, REG_R12, REG_RDI); /* aligned user bytes */

        var l_small = x64_new_label(xa);
        var l_oom = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_R12, 32768);
        x64_jcc_lbl(xa, CC_LE, l_small);

        /* Large mmap allocation: 32B header + user */
        x64_mov_rr(xa, REG_RSI, REG_R12);
        x64_add_ri32(xa, REG_RSI, 4127);
        x64_and_ri32(xa, REG_RSI, -4096);
        x64_mov_rr(xa, REG_RBX, REG_RSI);
        x64_xor_rr32(xa, REG_RDI, REG_RDI);
        x64_mov_imm32(xa, REG_RDX, 3);
        x64_mov_imm32(xa, REG_R10, 0x22);
        x64_mov_imm64(xa, REG_R8, -1);
        x64_xor_rr32(xa, REG_R9, REG_R9);
        x64_mov_imm32(xa, REG_RAX, 9);
        x64_syscall(xa);
        x64_cmp_ri32(xa, REG_RAX, 0);
        x64_jcc_lbl(xa, CC_L, l_oom);

        x64_mov_rr(xa, REG_R12, REG_RAX);
        rt_emit_spin_lock(xa);
        x64_lea_bss(xa, REG_RCX, SH_BSS_LARGE_HEAD);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_store64(xa, REG_R12, 0, REG_RDX);
        x64_store64(xa, REG_R12, 8, REG_RBX);
        x64_store64(xa, REG_R12, 16, REG_R13);
        x64_mov_imm32(xa, REG_RDX, 0x414B4C47); /* AKLG */
        x64_store64(xa, REG_R12, 24, REG_RDX);
        x64_store64(xa, REG_RCX, 0, REG_R12);
        /* stats */
        x64_lea_bss(xa, REG_RCX, SH_BSS_ALLOC_COUNT);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_add_ri32(xa, REG_RDX, 1);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_LIVE_BYTES);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_add_rr(xa, REG_RDX, REG_R13);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        var l_lg_pk = x64_new_label(xa);
        x64_lea_bss(xa, REG_RCX, SH_BSS_PEAK_BYTES);
        x64_load64(xa, REG_RAX, REG_RCX, 0);
        x64_cmp_rr(xa, REG_RDX, REG_RAX);
        x64_jcc_lbl(xa, CC_LE, l_lg_pk);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_bind(xa, l_lg_pk);
        rt_emit_spin_unlock(xa);
        x64_mov_rr(xa, REG_RAX, REG_R12);
        x64_add_ri32(xa, REG_RAX, 32);
        x64_pop(xa, REG_R13); x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_leave(xa); x64_ret(xa);

        /* Small arena allocation with 16-byte header [size, magic=0x414B534D] */
        x64_bind(xa, l_small);
        x64_add_ri32(xa, REG_R12, 16);
        rt_emit_spin_lock(xa);
        var l_try_arena = x64_new_label(xa);
        var l_new_arena = x64_new_label(xa);
        x64_lea_bss(xa, REG_RCX, SH_BSS_ARENA_HEAD);
        x64_load64(xa, REG_RBX, REG_RCX, 0);
        x64_bind(xa, l_try_arena);
        x64_cmp_ri32(xa, REG_RBX, 0);
        x64_jcc_lbl(xa, CC_E, l_new_arena);
        x64_load64(xa, REG_RDX, REG_RBX, 8);  /* cap */
        x64_load64(xa, REG_RAX, REG_RBX, 16); /* used */
        x64_mov_rr(xa, REG_RSI, REG_RAX);
        x64_add_rr(xa, REG_RSI, REG_R12);
        x64_cmp_rr(xa, REG_RSI, REG_RDX);
        x64_jcc_lbl(xa, CC_G, l_new_arena);

        /* Fit in current arena */
        x64_store64(xa, REG_RBX, 16, REG_RSI);
        x64_mov_rr(xa, REG_R8, REG_RBX);
        x64_add_rr(xa, REG_R8, REG_RAX);
        x64_store64(xa, REG_R8, 0, REG_R13);
        x64_mov_imm32(xa, REG_RDX, 0x414B534D);
        x64_store64(xa, REG_R8, 8, REG_RDX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_ALLOC_COUNT);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_add_ri32(xa, REG_RDX, 1);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_LIVE_BYTES);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_add_rr(xa, REG_RDX, REG_R13);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        var l_sm_pk = x64_new_label(xa);
        x64_lea_bss(xa, REG_RCX, SH_BSS_PEAK_BYTES);
        x64_load64(xa, REG_RAX, REG_RCX, 0);
        x64_cmp_rr(xa, REG_RDX, REG_RAX);
        x64_jcc_lbl(xa, CC_LE, l_sm_pk);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_bind(xa, l_sm_pk);
        x64_mov_rr(xa, REG_RAX, REG_R8);
        x64_add_ri32(xa, REG_RAX, 16);
        x64_push(xa, REG_RAX);
        rt_emit_spin_unlock(xa);
        x64_pop(xa, REG_RAX);
        x64_pop(xa, REG_R13); x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_leave(xa); x64_ret(xa);

        x64_bind(xa, l_new_arena);
        x64_xor_rr32(xa, REG_RDI, REG_RDI);
        x64_mov_imm32(xa, REG_RSI, 65536);
        x64_mov_imm32(xa, REG_RDX, 3);
        x64_mov_imm32(xa, REG_R10, 0x22);
        x64_mov_imm64(xa, REG_R8, -1);
        x64_xor_rr32(xa, REG_R9, REG_R9);
        x64_mov_imm32(xa, REG_RAX, 9);
        x64_syscall(xa);
        var l_mmap_ok = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RAX, 0);
        x64_jcc_lbl(xa, CC_GE, l_mmap_ok);
        rt_emit_spin_unlock(xa);
        x64_bind(xa, l_oom);
        x64_lea_rodata(xa, REG_RAX, ro_oom);
        rt_emit_write_cstr(xa, 2, REG_RAX, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_mov_imm32(xa, REG_RDI, 1);
        x64_mov_imm32(xa, REG_RAX, 231);
        x64_syscall(xa);

        x64_bind(xa, l_mmap_ok);
        x64_mov_rr(xa, REG_RBX, REG_RAX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_ARENA_HEAD);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_store64(xa, REG_RBX, 0, REG_RDX);
        x64_mov_imm32(xa, REG_RDX, 65536);
        x64_store64(xa, REG_RBX, 8, REG_RDX);
        x64_mov_imm32(xa, REG_RDX, 24);
        x64_store64(xa, REG_RBX, 16, REG_RDX);
        x64_store64(xa, REG_RCX, 0, REG_RBX);
        x64_jmp_lbl(xa, l_try_arena);
    }

    /* ---------------- free(rdi=ptr) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_FREE));
        var l_ret = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0);
        x64_jcc_lbl(xa, CC_E, l_ret);
        x64_push(xa, REG_RBX);
        x64_push(xa, REG_R12);
        x64_mov_rr(xa, REG_RBX, REG_RDI);
        rt_emit_spin_lock(xa);
        x64_load64(xa, REG_RAX, REG_RBX, -8);
        var l_not_dbl = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RAX, 0x44454144);
        x64_jcc_lbl(xa, CC_NE, l_not_dbl);
        rt_emit_spin_unlock(xa);
        x64_lea_rodata(xa, REG_RAX, ro_dbl);
        rt_emit_write_cstr(xa, 2, REG_RAX, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_mov_imm32(xa, REG_RDI, 1);
        x64_mov_imm32(xa, REG_RAX, 231);
        x64_syscall(xa);

        x64_bind(xa, l_not_dbl);
        var l_not_sm = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RAX, 0x414B534D);
        x64_jcc_lbl(xa, CC_NE, l_not_sm);
        x64_mov_imm32(xa, REG_RDX, 0x44454144);
        x64_store64(xa, REG_RBX, -8, REG_RDX);
        x64_load64(xa, REG_R12, REG_RBX, -16);
        x64_lea_bss(xa, REG_RCX, SH_BSS_FREE_COUNT);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_add_ri32(xa, REG_RDX, 1);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_LIVE_BYTES);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_sub_rr(xa, REG_RDX, REG_R12);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        var l_unlock = x64_new_label(xa);
        x64_jmp_lbl(xa, l_unlock);

        x64_bind(xa, l_not_sm);
        x64_cmp_ri32(xa, REG_RAX, 0x414B4C47);
        x64_jcc_lbl(xa, CC_NE, l_unlock);
        x64_mov_rr(xa, REG_R12, REG_RBX);
        x64_sub_ri32(xa, REG_R12, 32);
        x64_load64(xa, REG_RAX, REG_R12, 16);
        x64_lea_bss(xa, REG_RCX, SH_BSS_FREE_COUNT);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_add_ri32(xa, REG_RDX, 1);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_LIVE_BYTES);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_sub_rr(xa, REG_RDX, REG_RAX);
        x64_store64(xa, REG_RCX, 0, REG_RDX);
        x64_lea_bss(xa, REG_RCX, SH_BSS_LARGE_HEAD);
        var l_find = x64_new_label(xa);
        x64_bind(xa, l_find);
        x64_load64(xa, REG_RDX, REG_RCX, 0);
        x64_cmp_ri32(xa, REG_RDX, 0);
        x64_jcc_lbl(xa, CC_E, l_unlock);
        var l_next = x64_new_label(xa);
        x64_cmp_rr(xa, REG_RDX, REG_R12);
        x64_jcc_lbl(xa, CC_NE, l_next);
        x64_load64(xa, REG_RAX, REG_RDX, 0);
        x64_store64(xa, REG_RCX, 0, REG_RAX);
        x64_load64(xa, REG_RSI, REG_RDX, 8);
        x64_mov_rr(xa, REG_RDI, REG_RDX);
        rt_emit_spin_unlock(xa);
        x64_mov_imm32(xa, REG_RAX, 11);
        x64_syscall(xa);
        x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_ret(xa);
        x64_bind(xa, l_next);
        x64_mov_rr(xa, REG_RCX, REG_RDX);
        x64_jmp_lbl(xa, l_find);

        x64_bind(xa, l_unlock);
        rt_emit_spin_unlock(xa);
        x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_bind(xa, l_ret);
        x64_ret(xa);
    }

    /* ---------------- shutdown() ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_SHUTDOWN));
        x64_push(xa, REG_RBX); x64_push(xa, REG_R12);
        x64_lea_bss(xa, REG_RAX, SH_BSS_LARGE_HEAD);
        x64_load64(xa, REG_RBX, REG_RAX, 0);
        x64_xor_rr32(xa, REG_RCX, REG_RCX);
        x64_store64(xa, REG_RAX, 0, REG_RCX);
        var l1 = x64_new_label(xa);
        var l1e = x64_new_label(xa);
        x64_bind(xa, l1);
        x64_cmp_ri32(xa, REG_RBX, 0);
        x64_jcc_lbl(xa, CC_E, l1e);
        x64_load64(xa, REG_R12, REG_RBX, 0);
        x64_load64(xa, REG_RSI, REG_RBX, 8);
        x64_mov_rr(xa, REG_RDI, REG_RBX);
        x64_mov_imm32(xa, REG_RAX, 11);
        x64_syscall(xa);
        x64_mov_rr(xa, REG_RBX, REG_R12);
        x64_jmp_lbl(xa, l1);
        x64_bind(xa, l1e);

        x64_lea_bss(xa, REG_RAX, SH_BSS_ARENA_HEAD);
        x64_load64(xa, REG_RBX, REG_RAX, 0);
        x64_xor_rr32(xa, REG_RCX, REG_RCX);
        x64_store64(xa, REG_RAX, 0, REG_RCX);
        var l2 = x64_new_label(xa);
        var l2e = x64_new_label(xa);
        x64_bind(xa, l2);
        x64_cmp_ri32(xa, REG_RBX, 0);
        x64_jcc_lbl(xa, CC_E, l2e);
        x64_load64(xa, REG_R12, REG_RBX, 0);
        x64_load64(xa, REG_RSI, REG_RBX, 8);
        x64_mov_rr(xa, REG_RDI, REG_RBX);
        x64_mov_imm32(xa, REG_RAX, 11);
        x64_syscall(xa);
        x64_mov_rr(xa, REG_RBX, REG_R12);
        x64_jmp_lbl(xa, l2);
        x64_bind(xa, l2e);
        x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_ret(xa);
    }

    /* ---------------- Memory Diagnostic Counters ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_MEM_LIVE));
    x64_lea_bss(xa, REG_RCX, SH_BSS_LIVE_BYTES); x64_load64(xa, REG_RAX, REG_RCX, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_MEM_PEAK));
    x64_lea_bss(xa, REG_RCX, SH_BSS_PEAK_BYTES); x64_load64(xa, REG_RAX, REG_RCX, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_MEM_ALLOC_CNT));
    x64_lea_bss(xa, REG_RCX, SH_BSS_ALLOC_COUNT); x64_load64(xa, REG_RAX, REG_RCX, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_MEM_FREE_CNT));
    x64_lea_bss(xa, REG_RCX, SH_BSS_FREE_COUNT); x64_load64(xa, REG_RAX, REG_RCX, 0); x64_ret(xa);

    /* ---------------- syscall6 & raw memory ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_SYSCALL6));
    x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP);
    x64_mov_rr(xa, REG_RAX, REG_RDI);
    x64_mov_rr(xa, REG_RDI, REG_RSI);
    x64_mov_rr(xa, REG_RSI, REG_RDX);
    x64_mov_rr(xa, REG_RDX, REG_RCX);
    x64_mov_rr(xa, REG_R10, REG_R8);
    x64_mov_rr(xa, REG_R8, REG_R9);
    x64_load64(xa, REG_R9, REG_RBP, 16);
    x64_syscall(xa);
    x64_leave(xa); x64_ret(xa);

    x64_bind(xa, rt_lbl(rt, RT_MEM_READ8));
    x64_add_rr(xa, REG_RDI, REG_RSI); x64_load8z(xa, REG_RAX, REG_RDI, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_MEM_WRITE8));
    x64_add_rr(xa, REG_RDI, REG_RSI); x64_store8(xa, REG_RDI, 0, REG_RDX); x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_MEM_READ64));
    x64_add_rr(xa, REG_RDI, REG_RSI); x64_load64(xa, REG_RAX, REG_RDI, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_MEM_WRITE64));
    x64_add_rr(xa, REG_RDI, REG_RSI); x64_store64(xa, REG_RDI, 0, REG_RDX); x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_STR_PTR)); x64_mov_rr(xa, REG_RAX, REG_RDI); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_PTR_TO_STR)); x64_mov_rr(xa, REG_RAX, REG_RDI); x64_ret(xa);

    /* ---------------- argc / argv ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_ARGC));
    x64_lea_bss(xa, REG_RCX, SH_BSS_ARGC); x64_load64(xa, REG_RAX, REG_RCX, 0); x64_ret(xa);

    {
        x64_bind(xa, rt_lbl(rt, RT_ARGV));
        var l_oob = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_L, l_oob);
        x64_lea_bss(xa, REG_RCX, SH_BSS_ARGC); x64_load64(xa, REG_RAX, REG_RCX, 0);
        x64_cmp_rr(xa, REG_RDI, REG_RAX); x64_jcc_lbl(xa, CC_GE, l_oob);
        x64_lea_bss(xa, REG_RCX, SH_BSS_ARGV); x64_load64(xa, REG_RAX, REG_RCX, 0);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RDI);
        x64_add_rr(xa, REG_RAX, REG_RDI); x64_load64(xa, REG_RAX, REG_RAX, 0); x64_ret(xa);
        x64_bind(xa, l_oob);
        x64_lea_rodata(xa, REG_RAX, ro_empty); x64_ret(xa);
    }

    /* ---------------- SSE2 float helpers ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_SQRT));
    x64_movq_xmm_r(xa, 0, REG_RDI); x64_sqrtsd(xa, 0, 0); x64_movq_r_xmm(xa, REG_RAX, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_F_TO_I));
    x64_movq_xmm_r(xa, 0, REG_RDI); x64_cvttsd2si(xa, REG_RAX, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_I_TO_F));
    x64_cvtsi2sd(xa, 0, REG_RDI); x64_movq_r_xmm(xa, REG_RAX, 0); x64_ret(xa);
    x64_bind(xa, rt_lbl(rt, RT_F_TO_STR));
    x64_cvttsd2si(xa, REG_RDI, 0);
    x64_jmp_lbl(xa, rt_lbl(rt, RT_I64_TO_STR));

    /* ---------------- Threading & Atomics ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_THREAD_SPAWN));
        x64_push(xa, REG_RBX); x64_push(xa, REG_R12); x64_push(xa, REG_R13); x64_push(xa, REG_R14);
        x64_mov_rr(xa, REG_R12, REG_RDI); x64_mov_rr(xa, REG_R13, REG_RSI);
        x64_xor_rr32(xa, REG_RDI, REG_RDI);
        x64_mov_imm32(xa, REG_RSI, 1048576);
        x64_mov_imm32(xa, REG_RDX, 3);
        x64_mov_imm32(xa, REG_R10, 0x20022);
        x64_mov_imm64(xa, REG_R8, -1);
        x64_xor_rr32(xa, REG_R9, REG_R9);
        x64_mov_imm32(xa, REG_RAX, 9);
        x64_syscall(xa);
        var l_mfail = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_L, l_mfail);
        x64_mov_rr(xa, REG_R14, REG_RAX);
        x64_store64(xa, REG_R14, 0, REG_R14);
        x64_mov_imm32(xa, REG_RCX, 1048576); x64_store64(xa, REG_R14, 8, REG_RCX);
        x64_mov_imm32(xa, REG_RCX, 1); x64_store64(xa, REG_R14, 16, REG_RCX);
        x64_mov_imm32(xa, REG_RDI, 0x01350F00);
        x64_mov_rr(xa, REG_RSI, REG_R14); x64_add_ri32(xa, REG_RSI, 1048576);
        x64_mov_rr(xa, REG_RDX, REG_R14); x64_add_ri32(xa, REG_RDX, 16);
        x64_mov_rr(xa, REG_R10, REG_RDX);
        x64_xor_rr32(xa, REG_R8, REG_R8);
        x64_mov_imm32(xa, REG_RAX, 56);
        x64_syscall(xa);
        var l_par = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_NE, l_par);
        x64_xor_rr32(xa, REG_RBP, REG_RBP);
        x64_mov_rr(xa, REG_RDI, REG_R13);
        x64_call_reg(xa, REG_R12);
        x64_store64(xa, REG_R14, 24, REG_RAX);
        x64_xor_rr32(xa, REG_RDI, REG_RDI);
        x64_mov_imm32(xa, REG_RAX, 60);
        x64_syscall(xa);
        x64_bind(xa, l_par);
        var l_cfail = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_L, l_cfail);
        x64_mov_rr(xa, REG_RAX, REG_R14);
        x64_pop(xa, REG_R14); x64_pop(xa, REG_R13); x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_ret(xa);
        x64_bind(xa, l_cfail);
        x64_mov_rr(xa, REG_RDI, REG_R14); x64_mov_imm32(xa, REG_RSI, 1048576);
        x64_mov_imm32(xa, REG_RAX, 11); x64_syscall(xa);
        x64_bind(xa, l_mfail);
        x64_xor_rr32(xa, REG_RAX, REG_RAX);
        x64_pop(xa, REG_R14); x64_pop(xa, REG_R13); x64_pop(xa, REG_R12); x64_pop(xa, REG_RBX);
        x64_ret(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_THREAD_JOIN));
        var l_null = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_null);
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 16);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        var l_wait = x64_new_label(xa);
        var l_done = x64_new_label(xa);
        x64_bind(xa, l_wait);
        x64_load64(xa, REG_R8, REG_RBP, -8);
        x64_load64(xa, REG_RDX, REG_R8, 16);
        x64_mov_imm64(xa, REG_RCX, 0xFFFFFFFF);
        x64_and_rr(xa, REG_RDX, REG_RCX);
        x64_cmp_ri32(xa, REG_RDX, 0); x64_jcc_lbl(xa, CC_E, l_done);
        x64_mov_rr(xa, REG_RDI, REG_R8); x64_add_ri32(xa, REG_RDI, 16);
        x64_xor_rr32(xa, REG_RSI, REG_RSI); x64_xor_rr32(xa, REG_R10, REG_R10);
        x64_xor_rr32(xa, REG_R8, REG_R8); x64_xor_rr32(xa, REG_R9, REG_R9);
        x64_mov_imm32(xa, REG_RAX, 202); x64_syscall(xa);
        x64_jmp_lbl(xa, l_wait);
        x64_bind(xa, l_done);
        x64_load64(xa, REG_RDI, REG_RBP, -8);
        x64_load64(xa, REG_RAX, REG_RDI, 24);
        x64_store64(xa, REG_RBP, -16, REG_RAX);
        x64_load64(xa, REG_RSI, REG_RDI, 8);
        x64_mov_imm32(xa, REG_RAX, 11); x64_syscall(xa);
        x64_load64(xa, REG_RAX, REG_RBP, -16);
        x64_leave(xa); x64_ret(xa);
        x64_bind(xa, l_null);
        x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_ret(xa);
    }

    x64_bind(xa, rt_lbl(rt, RT_ATOMIC_LOAD));
    x64_load64(xa, REG_RAX, REG_RDI, 0); x64_ret(xa);

    x64_bind(xa, rt_lbl(rt, RT_ATOMIC_STORE));
    x64_lock_xchg(xa, REG_RDI, REG_RSI); x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_ret(xa);

    x64_bind(xa, rt_lbl(rt, RT_ATOMIC_ADD));
    x64_mov_rr(xa, REG_RAX, REG_RSI);
    x64_lock_xadd(xa, REG_RDI, REG_RAX);
    x64_ret(xa);

    x64_bind(xa, rt_lbl(rt, RT_ATOMIC_CAS));
    x64_mov_rr(xa, REG_RAX, REG_RSI);
    x64_lock_cmpxchg(xa, REG_RDI, REG_RDX);
    x64_setcc_al(xa, CC_E);
    x64_ret(xa);

    /* ---------------- div_check(rdi=div) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_DIV_CHECK));
        var l_ok = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0);
        x64_jcc_lbl(xa, CC_NE, l_ok);
        x64_lea_rodata(xa, REG_RAX, ro_divz);
        rt_emit_write_cstr(xa, 2, REG_RAX, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_mov_imm32(xa, REG_RDI, 1);
        x64_mov_imm32(xa, REG_RAX, 231);
        x64_syscall(xa);
        x64_bind(xa, l_ok);
        x64_ret(xa);
    }

    /* ---------------- i64_to_str(rdi=n) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_I64_TO_STR));
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 64);
        var l_not_zero = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_NE, l_not_zero);
        x64_lea_rodata(xa, REG_RAX, ro_zero); x64_leave(xa); x64_ret(xa);
        x64_bind(xa, l_not_zero);
        x64_mov_imm64(xa, REG_RAX, -9223372036854775807 - 1);
        var l_not_min = x64_new_label(xa);
        x64_cmp_rr(xa, REG_RDI, REG_RAX); x64_jcc_lbl(xa, CC_NE, l_not_min);
        x64_lea_rodata(xa, REG_RAX, ro_min); x64_leave(xa); x64_ret(xa);
        x64_bind(xa, l_not_min);
        x64_xor_rr32(xa, REG_R8, REG_R8);
        var l_pos = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_GE, l_pos);
        x64_mov_imm32(xa, REG_R8, 1); x64_neg(xa, REG_RDI);
        x64_bind(xa, l_pos);
        x64_store64(xa, REG_RBP, -8, REG_R8);
        x64_mov_imm32(xa, REG_RCX, 0);
        x64_mov_rr(xa, REG_RAX, REG_RDI);
        var l_dig = x64_new_label(xa);
        var l_dig_done = x64_new_label(xa);
        x64_bind(xa, l_dig);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_E, l_dig_done);
        x64_xor_rr32(xa, REG_RDX, REG_RDX);
        x64_mov_imm32(xa, REG_RSI, 10);
        x64_div_r(xa, REG_RSI);
        x64_add_ri32(xa, REG_RDX, 48);
        x64_lea_mem(xa, REG_R9, REG_RBP, -48);
        x64_add_rr(xa, REG_R9, REG_RCX);
        x64_store8(xa, REG_R9, 0, REG_RDX);
        x64_add_ri32(xa, REG_RCX, 1);
        x64_jmp_lbl(xa, l_dig);
        x64_bind(xa, l_dig_done);
        x64_store64(xa, REG_RBP, -16, REG_RCX);
        x64_mov_rr(xa, REG_RDI, REG_RCX);
        x64_load64(xa, REG_R8, REG_RBP, -8);
        x64_add_rr(xa, REG_RDI, REG_R8);
        x64_add_ri32(xa, REG_RDI, 1);
        x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_store64(xa, REG_RBP, -56, REG_RAX);
        x64_xor_rr32(xa, REG_RSI, REG_RSI);
        x64_load64(xa, REG_R8, REG_RBP, -8);
        var l_nomin = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_R8, 0); x64_jcc_lbl(xa, CC_E, l_nomin);
        x64_mov_imm32(xa, REG_RDX, 45);
        x64_store8(xa, REG_RAX, 0, REG_RDX);
        x64_mov_imm32(xa, REG_RSI, 1);
        x64_bind(xa, l_nomin);
        x64_load64(xa, REG_RCX, REG_RBP, -16);
        var l_rev = x64_new_label(xa);
        var l_rev_done = x64_new_label(xa);
        x64_bind(xa, l_rev);
        x64_cmp_ri32(xa, REG_RCX, 0); x64_jcc_lbl(xa, CC_LE, l_rev_done);
        x64_sub_ri32(xa, REG_RCX, 1);
        x64_lea_mem(xa, REG_R9, REG_RBP, -48);
        x64_add_rr(xa, REG_R9, REG_RCX);
        x64_load8z(xa, REG_RDX, REG_R9, 0);
        x64_load64(xa, REG_RAX, REG_RBP, -56);
        x64_add_rr(xa, REG_RAX, REG_RSI);
        x64_store8(xa, REG_RAX, 0, REG_RDX);
        x64_add_ri32(xa, REG_RSI, 1);
        x64_jmp_lbl(xa, l_rev);
        x64_bind(xa, l_rev_done);
        x64_load64(xa, REG_RAX, REG_RBP, -56);
        x64_add_rr(xa, REG_RAX, REG_RSI);
        x64_xor_rr32(xa, REG_RDX, REG_RDX);
        x64_store8(xa, REG_RAX, 0, REG_RDX);
        x64_load64(xa, REG_RAX, REG_RBP, -56);
        x64_leave(xa); x64_ret(xa);
    }

    /* ---------------- str_concat(rdi=a, rsi=b) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_STR_CONCAT));
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 32);
        var l_aok = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_NE, l_aok);
        x64_lea_rodata(xa, REG_RDI, ro_empty);
        x64_bind(xa, l_aok);
        var l_bok = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RSI, 0); x64_jcc_lbl(xa, CC_NE, l_bok);
        x64_lea_rodata(xa, REG_RSI, ro_empty);
        x64_bind(xa, l_bok);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        x64_store64(xa, REG_RBP, -16, REG_RSI);
        x64_call_lbl(xa, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_store64(xa, REG_RBP, -24, REG_RAX);
        x64_load64(xa, REG_RDI, REG_RBP, -16);
        x64_call_lbl(xa, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_store64(xa, REG_RBP, -32, REG_RAX);
        x64_load64(xa, REG_RDI, REG_RBP, -24);
        x64_add_rr(xa, REG_RDI, REG_RAX);
        x64_add_ri32(xa, REG_RDI, 1);
        x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_push(xa, REG_RAX);
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_load64(xa, REG_RSI, REG_RBP, -8);
        x64_load64(xa, REG_RDX, REG_RBP, -24);
        x64_call_lbl(xa, rt_lbl(rt, RT_MEMCPY));
        x64_load64(xa, REG_RDI, REG_RSP, 0);
        x64_load64(xa, REG_RCX, REG_RBP, -24);
        x64_add_rr(xa, REG_RDI, REG_RCX);
        x64_load64(xa, REG_RSI, REG_RBP, -16);
        x64_load64(xa, REG_RDX, REG_RBP, -32);
        x64_call_lbl(xa, rt_lbl(rt, RT_MEMCPY));
        x64_pop(xa, REG_RAX);
        x64_load64(xa, REG_RCX, REG_RBP, -24);
        x64_load64(xa, REG_RDX, REG_RBP, -32);
        x64_add_rr(xa, REG_RCX, REG_RDX);
        x64_mov_rr(xa, REG_RSI, REG_RAX);
        x64_add_rr(xa, REG_RSI, REG_RCX);
        x64_xor_rr32(xa, REG_RDX, REG_RDX);
        x64_store8(xa, REG_RSI, 0, REG_RDX);
        x64_leave(xa); x64_ret(xa);
    }

    /* ---------------- str_eq(rdi=a, rsi=b) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_STR_EQ));
        var l_loop = x64_new_label(xa);
        var l_eq = x64_new_label(xa);
        var l_neq = x64_new_label(xa);
        x64_cmp_rr(xa, REG_RDI, REG_RSI); x64_jcc_lbl(xa, CC_E, l_eq);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_neq);
        x64_cmp_ri32(xa, REG_RSI, 0); x64_jcc_lbl(xa, CC_E, l_neq);
        x64_xor_rr32(xa, REG_RCX, REG_RCX);
        x64_bind(xa, l_loop);
        x64_mov_rr(xa, REG_R8, REG_RDI); x64_add_rr(xa, REG_R8, REG_RCX);
        x64_load8z(xa, REG_RAX, REG_R8, 0);
        x64_mov_rr(xa, REG_R9, REG_RSI); x64_add_rr(xa, REG_R9, REG_RCX);
        x64_load8z(xa, REG_RDX, REG_R9, 0);
        x64_cmp_rr(xa, REG_RAX, REG_RDX); x64_jcc_lbl(xa, CC_NE, l_neq);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_E, l_eq);
        x64_add_ri32(xa, REG_RCX, 1);
        x64_jmp_lbl(xa, l_loop);
        x64_bind(xa, l_eq); x64_mov_imm32(xa, REG_RAX, 1); x64_ret(xa);
        x64_bind(xa, l_neq); x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_ret(xa);
    }

    /* ---------------- str_len(rdi=s) (UTF-8 codepoint count) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_STR_LEN));
        var l_loop = x64_new_label(xa);
        var l_done = x64_new_label(xa);
        var l_skip = x64_new_label(xa);
        x64_xor_rr32(xa, REG_RAX, REG_RAX);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_done);
        x64_xor_rr32(xa, REG_RCX, REG_RCX);
        x64_bind(xa, l_loop);
        x64_mov_rr(xa, REG_R8, REG_RDI); x64_add_rr(xa, REG_R8, REG_RCX);
        x64_load8z(xa, REG_RDX, REG_R8, 0);
        x64_cmp_ri32(xa, REG_RDX, 0); x64_jcc_lbl(xa, CC_E, l_done);
        x64_and_ri32(xa, REG_RDX, 0xC0);
        x64_cmp_ri32(xa, REG_RDX, 0x80); x64_jcc_lbl(xa, CC_E, l_skip);
        x64_add_ri32(xa, REG_RAX, 1);
        x64_bind(xa, l_skip);
        x64_add_ri32(xa, REG_RCX, 1);
        x64_jmp_lbl(xa, l_loop);
        x64_bind(xa, l_done);
        x64_ret(xa);
    }

    /* ---------------- str_char_at(rdi=s, rsi=idx) -> 1-char str ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_STR_CHAR_AT));
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 32);
        var l_bad = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_bad);
        x64_cmp_ri32(xa, REG_RSI, 0); x64_jcc_lbl(xa, CC_L, l_bad);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        x64_store64(xa, REG_RBP, -16, REG_RSI);
        x64_xor_rr32(xa, REG_RCX, REG_RCX); /* byte pos */
        x64_xor_rr32(xa, REG_R9, REG_R9);   /* cp idx */
        var l_seek = x64_new_label(xa);
        var l_found = x64_new_label(xa);
        x64_bind(xa, l_seek);
        x64_mov_rr(xa, REG_R8, REG_RDI); x64_add_rr(xa, REG_R8, REG_RCX);
        x64_load8z(xa, REG_RDX, REG_R8, 0);
        x64_cmp_ri32(xa, REG_RDX, 0); x64_jcc_lbl(xa, CC_E, l_bad);
        x64_cmp_rr(xa, REG_R9, REG_RSI); x64_jcc_lbl(xa, CC_E, l_found);
        var l_ninc = x64_new_label(xa);
        x64_add_ri32(xa, REG_RCX, 1);
        x64_and_ri32(xa, REG_RDX, 0xC0);
        x64_cmp_ri32(xa, REG_RDX, 0x80); x64_jcc_lbl(xa, CC_E, l_ninc);
        /* Advance rest of UTF-8 char on cp count? Simpler: count non-cont bytes */
        x64_bind(xa, l_ninc);
        x64_mov_rr(xa, REG_R8, REG_RDI); x64_add_rr(xa, REG_R8, REG_RCX);
        x64_load8z(xa, REG_RAX, REG_R8, 0);
        x64_and_ri32(xa, REG_RAX, 0xC0);
        x64_cmp_ri32(xa, REG_RAX, 0x80); x64_jcc_lbl(xa, CC_E, l_seek);
        x64_add_ri32(xa, REG_R9, 1);
        x64_jmp_lbl(xa, l_seek);
        x64_bind(xa, l_found);
        x64_store64(xa, REG_RBP, -24, REG_RCX);
        /* find char byte length */
        x64_mov_imm32(xa, REG_R10, 1);
        var l_clen = x64_new_label(xa);
        var l_cdone = x64_new_label(xa);
        x64_bind(xa, l_clen);
        x64_mov_rr(xa, REG_R8, REG_RDI); x64_add_rr(xa, REG_R8, REG_RCX); x64_add_rr(xa, REG_R8, REG_R10);
        x64_load8z(xa, REG_RAX, REG_R8, 0);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_E, l_cdone);
        x64_and_ri32(xa, REG_RAX, 0xC0);
        x64_cmp_ri32(xa, REG_RAX, 0x80); x64_jcc_lbl(xa, CC_NE, l_cdone);
        x64_add_ri32(xa, REG_R10, 1);
        x64_jmp_lbl(xa, l_clen);
        x64_bind(xa, l_cdone);
        x64_store64(xa, REG_RBP, -32, REG_R10);
        x64_mov_rr(xa, REG_RDI, REG_R10); x64_add_ri32(xa, REG_RDI, 1);
        x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_push(xa, REG_RAX);
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_load64(xa, REG_RSI, REG_RBP, -8);
        x64_load64(xa, REG_RCX, REG_RBP, -24);
        x64_add_rr(xa, REG_RSI, REG_RCX);
        x64_load64(xa, REG_RDX, REG_RBP, -32);
        x64_call_lbl(xa, rt_lbl(rt, RT_MEMCPY));
        x64_pop(xa, REG_RAX);
        x64_load64(xa, REG_RDX, REG_RBP, -32);
        x64_mov_rr(xa, REG_RSI, REG_RAX); x64_add_rr(xa, REG_RSI, REG_RDX);
        x64_xor_rr32(xa, REG_RCX, REG_RCX); x64_store8(xa, REG_RSI, 0, REG_RCX);
        x64_leave(xa); x64_ret(xa);
        x64_bind(xa, l_bad);
        x64_lea_rodata(xa, REG_RAX, ro_empty); x64_leave(xa); x64_ret(xa);
    }

    /* ---------------- Printing ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_PRINT_STR));
    {
        var l_null = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_null);
        rt_emit_write_cstr(xa, 1, REG_RDI, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_bind(xa, l_null);
        x64_ret(xa);
    }

    x64_bind(xa, rt_lbl(rt, RT_PRINT_I64));
    x64_call_lbl(xa, rt_lbl(rt, RT_I64_TO_STR));
    x64_mov_rr(xa, REG_RDI, REG_RAX);
    x64_jmp_lbl(xa, rt_lbl(rt, RT_PRINT_STR));

    x64_bind(xa, rt_lbl(rt, RT_PRINT_BOOL));
    {
        var l_t = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_NE, l_t);
        x64_lea_rodata(xa, REG_RDI, ro_false);
        x64_jmp_lbl(xa, rt_lbl(rt, RT_PRINT_STR));
        x64_bind(xa, l_t);
        x64_lea_rodata(xa, REG_RDI, ro_true);
        x64_jmp_lbl(xa, rt_lbl(rt, RT_PRINT_STR));
    }

    x64_bind(xa, rt_lbl(rt, RT_PRINT_F64));
    x64_cvttsd2si(xa, REG_RDI, 0);
    x64_jmp_lbl(xa, rt_lbl(rt, RT_PRINT_I64));

    x64_bind(xa, rt_lbl(rt, RT_PRINT_SPACE));
    x64_lea_rodata(xa, REG_RDI, ro_sp); x64_jmp_lbl(xa, rt_lbl(rt, RT_PRINT_STR));

    x64_bind(xa, rt_lbl(rt, RT_PRINT_NL));
    x64_lea_rodata(xa, REG_RDI, ro_nl); x64_jmp_lbl(xa, rt_lbl(rt, RT_PRINT_STR));

    /* ---------------- Arrays (32B header: [0]=items, [8]=len, [16]=cap, [24]=elem_kind) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_ARRAY_NEW));
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 16);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        x64_mov_imm32(xa, REG_RDI, 32); x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_store64(xa, REG_RBP, -16, REG_RAX);
        x64_mov_imm32(xa, REG_RDI, 64); x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_load64(xa, REG_RDX, REG_RBP, -16);
        x64_store64(xa, REG_RDX, 0, REG_RAX);
        x64_xor_rr32(xa, REG_RCX, REG_RCX); x64_store64(xa, REG_RDX, 8, REG_RCX);
        x64_mov_imm32(xa, REG_RCX, 8); x64_store64(xa, REG_RDX, 16, REG_RCX);
        x64_load64(xa, REG_RCX, REG_RBP, -8); x64_store64(xa, REG_RDX, 24, REG_RCX);
        x64_mov_rr(xa, REG_RAX, REG_RDX);
        x64_leave(xa); x64_ret(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_ARRAY_PUSH));
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 32);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        x64_store64(xa, REG_RBP, -16, REG_RSI);
        x64_load64(xa, REG_RAX, REG_RDI, 8);
        x64_load64(xa, REG_RCX, REG_RDI, 16);
        var l_fit = x64_new_label(xa);
        x64_cmp_rr(xa, REG_RAX, REG_RCX); x64_jcc_lbl(xa, CC_L, l_fit);
        x64_add_rr(xa, REG_RCX, REG_RCX);
        x64_store64(xa, REG_RBP, -24, REG_RCX);
        x64_mov_rr(xa, REG_RDI, REG_RCX);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RDI);
        x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_store64(xa, REG_RBP, -32, REG_RAX);
        x64_load64(xa, REG_R8, REG_RBP, -8);
        x64_load64(xa, REG_RSI, REG_R8, 0);
        x64_load64(xa, REG_RDX, REG_R8, 8);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RDX);
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_call_lbl(xa, rt_lbl(rt, RT_MEMCPY));
        x64_load64(xa, REG_R8, REG_RBP, -8);
        x64_load64(xa, REG_RDI, REG_R8, 0);
        x64_call_lbl(xa, rt_lbl(rt, RT_FREE));
        x64_load64(xa, REG_R8, REG_RBP, -8);
        x64_load64(xa, REG_RAX, REG_RBP, -32);
        x64_store64(xa, REG_R8, 0, REG_RAX);
        x64_load64(xa, REG_RCX, REG_RBP, -24);
        x64_store64(xa, REG_R8, 16, REG_RCX);
        x64_bind(xa, l_fit);
        x64_load64(xa, REG_R8, REG_RBP, -8);
        x64_load64(xa, REG_RAX, REG_R8, 0);
        x64_load64(xa, REG_RDX, REG_R8, 8);
        x64_mov_rr(xa, REG_R9, REG_RDX); x64_add_ri32(xa, REG_R9, 1);
        x64_store64(xa, REG_R8, 8, REG_R9);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RDX);
        x64_add_rr(xa, REG_RAX, REG_RDX);
        x64_load64(xa, REG_RSI, REG_RBP, -16);
        x64_store64(xa, REG_RAX, 0, REG_RSI);
        x64_leave(xa); x64_ret(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_ARRAY_GET));
        var l_oob = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_oob);
        x64_cmp_ri32(xa, REG_RSI, 0); x64_jcc_lbl(xa, CC_L, l_oob);
        x64_load64(xa, REG_RAX, REG_RDI, 8);
        x64_cmp_rr(xa, REG_RSI, REG_RAX); x64_jcc_lbl(xa, CC_GE, l_oob);
        x64_load64(xa, REG_RAX, REG_RDI, 0);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RSI);
        x64_add_rr(xa, REG_RAX, REG_RSI);
        x64_load64(xa, REG_RAX, REG_RAX, 0);
        x64_ret(xa);
        x64_bind(xa, l_oob);
        x64_lea_rodata(xa, REG_RAX, ro_oob);
        rt_emit_write_cstr(xa, 2, REG_RAX, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_mov_imm32(xa, REG_RDI, 1); x64_mov_imm32(xa, REG_RAX, 231); x64_syscall(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_ARRAY_SET));
        var l_oob = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_oob);
        x64_cmp_ri32(xa, REG_RSI, 0); x64_jcc_lbl(xa, CC_L, l_oob);
        x64_load64(xa, REG_RAX, REG_RDI, 8);
        x64_cmp_rr(xa, REG_RSI, REG_RAX); x64_jcc_lbl(xa, CC_GE, l_oob);
        x64_load64(xa, REG_RAX, REG_RDI, 0);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RSI);
        x64_add_rr(xa, REG_RAX, REG_RSI);
        x64_store64(xa, REG_RAX, 0, REG_RDX);
        x64_ret(xa);
        x64_bind(xa, l_oob);
        x64_lea_rodata(xa, REG_RAX, ro_oob);
        rt_emit_write_cstr(xa, 2, REG_RAX, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_mov_imm32(xa, REG_RDI, 1); x64_mov_imm32(xa, REG_RAX, 231); x64_syscall(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_ARRAY_LEN));
        var l_null = x64_new_label(xa);
        x64_xor_rr32(xa, REG_RAX, REG_RAX);
        x64_cmp_ri32(xa, REG_RDI, 0); x64_jcc_lbl(xa, CC_E, l_null);
        x64_load64(xa, REG_RAX, REG_RDI, 8);
        x64_bind(xa, l_null);
        x64_ret(xa);
    }

    /* ---------------- Structs ([0]=fields, [8]=count) ---------------- */
    {
        x64_bind(xa, rt_lbl(rt, RT_STRUCT_NEW));
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 16);
        var l_ok = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RDI, 1); x64_jcc_lbl(xa, CC_GE, l_ok);
        x64_mov_imm32(xa, REG_RDI, 1);
        x64_bind(xa, l_ok);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        x64_mov_imm32(xa, REG_RDI, 16); x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_store64(xa, REG_RBP, -16, REG_RAX);
        x64_load64(xa, REG_RDI, REG_RBP, -8);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RDI);
        x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_load64(xa, REG_RDX, REG_RBP, -16);
        x64_store64(xa, REG_RDX, 0, REG_RAX);
        x64_load64(xa, REG_RCX, REG_RBP, -8);
        x64_store64(xa, REG_RDX, 8, REG_RCX);
        x64_mov_rr(xa, REG_RAX, REG_RDX);
        x64_leave(xa); x64_ret(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_STRUCT_GET));
        x64_load64(xa, REG_RAX, REG_RDI, 0);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RSI);
        x64_add_rr(xa, REG_RAX, REG_RSI);
        x64_load64(xa, REG_RAX, REG_RAX, 0);
        x64_ret(xa);
    }

    {
        x64_bind(xa, rt_lbl(rt, RT_STRUCT_SET));
        x64_load64(xa, REG_RAX, REG_RDI, 0);
        x64_mov_imm32(xa, REG_RCX, 3); x64_shl_cl(xa, REG_RSI);
        x64_add_rr(xa, REG_RAX, REG_RSI);
        x64_store64(xa, REG_RAX, 0, REG_RDX);
        x64_ret(xa);
    }

    /* ---------------- abs / min / max / stubs for print_array, file_read, file_write, read_line, to_geez_num ---------------- */
    x64_bind(xa, rt_lbl(rt, RT_ABS));
    {
        var l_d = x64_new_label(xa);
        x64_mov_rr(xa, REG_RAX, REG_RDI);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_GE, l_d);
        x64_neg(xa, REG_RAX);
        x64_bind(xa, l_d); x64_ret(xa);
    }
    x64_bind(xa, rt_lbl(rt, RT_MIN));
    {
        var l_d = x64_new_label(xa);
        x64_mov_rr(xa, REG_RAX, REG_RDI);
        x64_cmp_rr(xa, REG_RDI, REG_RSI); x64_jcc_lbl(xa, CC_LE, l_d);
        x64_mov_rr(xa, REG_RAX, REG_RSI);
        x64_bind(xa, l_d); x64_ret(xa);
    }
    x64_bind(xa, rt_lbl(rt, RT_MAX));
    {
        var l_d = x64_new_label(xa);
        x64_mov_rr(xa, REG_RAX, REG_RDI);
        x64_cmp_rr(xa, REG_RDI, REG_RSI); x64_jcc_lbl(xa, CC_GE, l_d);
        x64_mov_rr(xa, REG_RAX, REG_RSI);
        x64_bind(xa, l_d); x64_ret(xa);
    }

    x64_bind(xa, rt_lbl(rt, RT_PRINT_ARRAY));
    {
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 32);
        x64_store64(xa, REG_RBP, -8, REG_RDI);
        x64_lea_rodata(xa, REG_RDI, ro_lb); x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_STR));
        x64_xor_rr32(xa, REG_RCX, REG_RCX); x64_store64(xa, REG_RBP, -16, REG_RCX);
        var l_lp = x64_new_label(xa); var l_dn = x64_new_label(xa);
        x64_bind(xa, l_lp);
        x64_load64(xa, REG_RAX, REG_RBP, -8); x64_load64(xa, REG_RDX, REG_RAX, 8);
        x64_load64(xa, REG_RCX, REG_RBP, -16);
        x64_cmp_rr(xa, REG_RCX, REG_RDX); x64_jcc_lbl(xa, CC_GE, l_dn);
        var l_nc = x64_new_label(xa);
        x64_cmp_ri32(xa, REG_RCX, 0); x64_jcc_lbl(xa, CC_E, l_nc);
        x64_lea_rodata(xa, REG_RDI, ro_cm); x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_STR));
        x64_bind(xa, l_nc);
        x64_load64(xa, REG_RAX, REG_RBP, -8); x64_load64(xa, REG_RSI, REG_RBP, -16);
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_call_lbl(xa, rt_lbl(rt, RT_ARRAY_GET));
        x64_mov_rr(xa, REG_RDI, REG_RAX);
        x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_I64));
        x64_load64(xa, REG_RCX, REG_RBP, -16); x64_add_ri32(xa, REG_RCX, 1);
        x64_store64(xa, REG_RBP, -16, REG_RCX);
        x64_jmp_lbl(xa, l_lp);
        x64_bind(xa, l_dn);
        x64_lea_rodata(xa, REG_RDI, ro_rb); x64_call_lbl(xa, rt_lbl(rt, RT_PRINT_STR));
        x64_leave(xa); x64_ret(xa);
    }

    x64_bind(xa, rt_lbl(rt, RT_FILE_READ));
    {
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 32);
        var l_fail = x64_new_label(xa);
        x64_mov_rr(xa, REG_RSI, REG_RDI);
        x64_mov_imm64(xa, REG_RDI, -100);
        x64_xor_rr32(xa, REG_RDX, REG_RDX); x64_xor_rr32(xa, REG_R10, REG_R10);
        x64_mov_imm32(xa, REG_RAX, 257); x64_syscall(xa);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_L, l_fail);
        x64_store64(xa, REG_RBP, -8, REG_RAX);
        x64_mov_rr(xa, REG_RDI, REG_RAX); x64_xor_rr32(xa, REG_RSI, REG_RSI); x64_mov_imm32(xa, REG_RDX, 2);
        x64_mov_imm32(xa, REG_RAX, 8); x64_syscall(xa);
        x64_store64(xa, REG_RBP, -16, REG_RAX);
        x64_load64(xa, REG_RDI, REG_RBP, -8); x64_xor_rr32(xa, REG_RSI, REG_RSI); x64_xor_rr32(xa, REG_RDX, REG_RDX);
        x64_mov_imm32(xa, REG_RAX, 8); x64_syscall(xa);
        x64_load64(xa, REG_RDI, REG_RBP, -16); x64_add_ri32(xa, REG_RDI, 1);
        x64_call_lbl(xa, rt_lbl(rt, RT_ALLOC));
        x64_store64(xa, REG_RBP, -24, REG_RAX);
        x64_load64(xa, REG_RDI, REG_RBP, -8); x64_mov_rr(xa, REG_RSI, REG_RAX); x64_load64(xa, REG_RDX, REG_RBP, -16);
        x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_syscall(xa);
        x64_load64(xa, REG_RDI, REG_RBP, -8); x64_mov_imm32(xa, REG_RAX, 3); x64_syscall(xa);
        x64_load64(xa, REG_RAX, REG_RBP, -24); x64_load64(xa, REG_RDX, REG_RBP, -16);
        x64_add_rr(xa, REG_RAX, REG_RDX); x64_xor_rr32(xa, REG_RCX, REG_RCX); x64_store8(xa, REG_RAX, 0, REG_RCX);
        x64_load64(xa, REG_RAX, REG_RBP, -24);
        x64_leave(xa); x64_ret(xa);
        x64_bind(xa, l_fail);
        x64_lea_rodata(xa, REG_RAX, ro_empty); x64_leave(xa); x64_ret(xa);
    }

    x64_bind(xa, rt_lbl(rt, RT_FILE_WRITE));
    {
        x64_push(xa, REG_RBP); x64_mov_rr(xa, REG_RBP, REG_RSP); x64_sub_ri32(xa, REG_RSP, 32);
        var l_fail = x64_new_label(xa);
        x64_store64(xa, REG_RBP, -8, REG_RSI);
        x64_mov_rr(xa, REG_RSI, REG_RDI);
        x64_mov_imm64(xa, REG_RDI, -100);
        x64_mov_imm32(xa, REG_RDX, 1 | 64 | 512);
        x64_mov_imm32(xa, REG_R10, 420);
        x64_mov_imm32(xa, REG_RAX, 257); x64_syscall(xa);
        x64_cmp_ri32(xa, REG_RAX, 0); x64_jcc_lbl(xa, CC_L, l_fail);
        x64_store64(xa, REG_RBP, -16, REG_RAX);
        x64_load64(xa, REG_RDI, REG_RBP, -8); x64_call_lbl(xa, rt_lbl(rt, RT_STR_BYTE_LEN));
        x64_mov_rr(xa, REG_RDX, REG_RAX);
        x64_load64(xa, REG_RSI, REG_RBP, -8);
        x64_load64(xa, REG_RDI, REG_RBP, -16);
        x64_mov_imm32(xa, REG_RAX, 1); x64_syscall(xa);
        x64_load64(xa, REG_RDI, REG_RBP, -16); x64_mov_imm32(xa, REG_RAX, 3); x64_syscall(xa);
        x64_mov_imm32(xa, REG_RAX, 1); x64_leave(xa); x64_ret(xa);
        x64_bind(xa, l_fail);
        x64_xor_rr32(xa, REG_RAX, REG_RAX); x64_leave(xa); x64_ret(xa);
    }

    x64_bind(xa, rt_lbl(rt, RT_READ_LINE));
    x64_lea_rodata(xa, REG_RAX, ro_empty); x64_ret(xa);

    x64_bind(xa, rt_lbl(rt, RT_TO_GEEZ_NUM));
    x64_jmp_lbl(xa, rt_lbl(rt, RT_I64_TO_STR));

    return rt;
}
