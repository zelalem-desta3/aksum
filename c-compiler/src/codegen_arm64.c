#define _POSIX_C_SOURCE 200809L
#include "arm64_enc.h"
#include "backend.h"
#include "mem.h"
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

static uint16_t op_slot_offset(const IROperand *op, int local_count) {
    if (op->kind == OP_VAR) return (uint16_t)(16 + op->as.var.slot_id * 8);
    if (op->kind == OP_TEMP) return (uint16_t)(16 + (local_count + op->as.temp_id) * 8);
    return 16;
}

static void a64_load_op(A64Buf *b, A64Reg dst, const IROperand *op, int local_count, const uint32_t *str_lbls) {
    if (op->kind == OP_IMM_I64) {
        a64_mov_imm64(b, dst, (uint64_t)op->as.imm_i64);
    } else if (op->kind == OP_IMM_STR) {
        a64_adr_lbl(b, dst, str_lbls[op->as.str_id]);
    } else if (op->kind == OP_VAR || op->kind == OP_TEMP) {
        uint16_t off = op_slot_offset(op, local_count);
        a64_ldr_x_uoff(b, dst, A64_FP, (uint16_t)(off / 8));
    } else {
        a64_mov_imm64(b, dst, 0);
    }
}

static void a64_store_op(A64Buf *b, A64Reg src, const IROperand *dest, int local_count) {
    if (dest->kind == OP_VAR || dest->kind == OP_TEMP) {
        uint16_t off = op_slot_offset(dest, local_count);
        a64_str_x_uoff(b, src, A64_FP, (uint16_t)(off / 8));
    }
}

bool codegen_arm64_emit_elf64(const IRModule *mod, const char *out_path, DiagList *diags) {
    if (!mod || !out_path) return false;
    if (!ir_verify(mod, diags)) return false;

    A64Buf b;
    a64_init(&b);

    uint32_t *fn_lbls = (uint32_t *)ak_malloc((mod->function_count + 1) * sizeof(uint32_t));
    for (size_t f = 0; f < mod->function_count; f++) fn_lbls[f] = a64_new_label(&b);
    uint32_t *str_lbls = mod->string_count > 0 ? (uint32_t *)ak_malloc(mod->string_count * sizeof(uint32_t)) : NULL;
    for (size_t s = 0; s < mod->string_count; s++) str_lbls[s] = a64_new_label(&b);
    uint32_t lbl_start = a64_new_label(&b);

    /* _start stub calling user main and sys_exit_group (94) */
    int main_idx = find_fn_idx(mod, "aksum_entry");
    if (main_idx < 0) main_idx = find_fn_idx(mod, "main");
    a64_bind_label(&b, lbl_start);
    if (main_idx >= 0) a64_bl_lbl(&b, fn_lbls[main_idx]);
    else a64_mov_imm64(&b, A64_X0, 0);
    a64_mov_imm64(&b, A64_X8, 94); /* Linux AArch64 exit_group */
    a64_svc(&b, 0);

    /* Lower each function with frame slots anchored to X29 (FP) */
    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        a64_bind_label(&b, fn_lbls[f]);

        int slots = fn->local_count + fn->temp_count + 4;
        uint32_t frame_bytes = (uint32_t)((16 + slots * 8 + 15) & ~15);
        if (frame_bytes > 4000) frame_bytes = 4000;

        a64_stp_pre(&b, A64_FP, A64_LR, A64_SP, -2); /* sp -= 16 */
        a64_mov_rr(&b, A64_FP, A64_SP);
        if (frame_bytes > 16) a64_sub_imm(&b, A64_SP, A64_SP, (uint16_t)frame_bytes);
        /* Note: X29 is pushed at bottom, local slots live above current SP; rebase X29 to SP for positive uoff */
        a64_mov_rr(&b, A64_FP, A64_SP);

        for (int p = 0; p < fn->param_count && p < 8; p++) {
            uint16_t off = (uint16_t)(16 + fn->param_slots[p] * 8);
            a64_str_x_uoff(&b, (A64Reg)(A64_X0 + p), A64_FP, (uint16_t)(off / 8));
        }

        uint32_t *bb_lbls = (uint32_t *)ak_malloc(fn->block_count * sizeof(uint32_t));
        for (size_t bi = 0; bi < fn->block_count; bi++) bb_lbls[bi] = a64_new_label(&b);

        int arg_cnt = 0;

        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            a64_bind_label(&b, bb_lbls[bi]);
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                switch (ins->opcode) {
                    case IR_MOV:
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_store_op(&b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_ADD:
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_load_op(&b, A64_X10, &ins->src2, fn->local_count, str_lbls);
                        a64_add_rr(&b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(&b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_SUB:
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_load_op(&b, A64_X10, &ins->src2, fn->local_count, str_lbls);
                        a64_sub_rr(&b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(&b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_MUL:
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_load_op(&b, A64_X10, &ins->src2, fn->local_count, str_lbls);
                        a64_mul_rr(&b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(&b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_DIV:
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_load_op(&b, A64_X10, &ins->src2, fn->local_count, str_lbls);
                        a64_sdiv_rr(&b, A64_X9, A64_X9, A64_X10);
                        a64_store_op(&b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    case IR_EQ: case IR_NEQ: case IR_LT: case IR_LTE: case IR_GT: case IR_GTE: {
                        A64Cond cc = ins->opcode == IR_EQ ? A64_CC_EQ :
                                     ins->opcode == IR_NEQ ? A64_CC_NE :
                                     ins->opcode == IR_LT ? A64_CC_LT :
                                     ins->opcode == IR_LTE ? A64_CC_LE :
                                     ins->opcode == IR_GT ? A64_CC_GT : A64_CC_GE;
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_load_op(&b, A64_X10, &ins->src2, fn->local_count, str_lbls);
                        a64_cmp_rr(&b, A64_X9, A64_X10);
                        a64_cset(&b, A64_X9, cc);
                        a64_store_op(&b, A64_X9, &ins->dest, fn->local_count);
                        break;
                    }
                    case IR_ARG:
                        if (arg_cnt < 8) {
                            a64_load_op(&b, (A64Reg)(A64_X0 + arg_cnt), &ins->src1, fn->local_count, str_lbls);
                            arg_cnt++;
                        }
                        break;
                    case IR_CALL: {
                        int use_argc = ins->call_argc < arg_cnt ? ins->call_argc : arg_cnt;
                        int callee = find_fn_idx(mod, ins->call_target);
                        if (callee >= 0) a64_bl_lbl(&b, fn_lbls[callee]);
                        else a64_mov_imm64(&b, A64_X0, 0);
                        if (ins->dest.kind != OP_NONE) a64_store_op(&b, A64_X0, &ins->dest, fn->local_count);
                        arg_cnt -= use_argc;
                        break;
                    }
                    case IR_JMP:
                        a64_b_lbl(&b, bb_lbls[ins->target_bb]);
                        break;
                    case IR_BR:
                        a64_load_op(&b, A64_X9, &ins->src1, fn->local_count, str_lbls);
                        a64_cmp_imm(&b, A64_X9, 0);
                        a64_b_cond_lbl(&b, A64_CC_NE, bb_lbls[ins->target_bb]);
                        a64_b_lbl(&b, bb_lbls[ins->false_bb]);
                        break;
                    case IR_RET:
                        if (ins->src1.kind != OP_NONE) {
                            a64_load_op(&b, A64_X0, &ins->src1, fn->local_count, str_lbls);
                        } else {
                            a64_mov_imm64(&b, A64_X0, 0);
                        }
                        if (frame_bytes > 16) a64_add_imm(&b, A64_SP, A64_SP, (uint16_t)frame_bytes);
                        a64_ldp_post(&b, A64_FP, A64_LR, A64_SP, 2);
                        a64_ret(&b);
                        break;
                    default:
                        break;
                }
            }
        }
        free(bb_lbls);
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

    if (!a64_resolve_fixups(&b)) {
        free(fn_lbls); free(str_lbls); a64_free(&b);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Failed to resolve AArch64 internal branches");
        return false;
    }

    size_t rw_off = (ro_off + ro_len + 0xFFFu) & ~0xFFFull;
    const char shstr[] = "\0.text\0.rodata\0.shstrtab\0";
    size_t shstr_off = rw_off;
    size_t shdr_off = (shstr_off + sizeof(shstr) + 7u) & ~7u;
    size_t total_sz = shdr_off + 4 * sizeof(A64Shdr);

    uint8_t *img = (uint8_t *)ak_calloc(1, total_sz);
    A64Ehdr eh = {0};
    eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
    eh.e_ident[4] = 2; eh.e_ident[5] = 1; eh.e_ident[6] = 1;
    eh.e_type = 2; /* ET_EXEC */
    eh.e_machine = 183; /* EM_AARCH64 */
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
    ph.p_type = 1; ph.p_flags = 5; /* PF_R | PF_X */
    ph.p_offset = 0; ph.p_vaddr = base_vaddr; ph.p_paddr = base_vaddr;
    ph.p_filesz = ro_off + ro_len; ph.p_memsz = ro_off + ro_len; ph.p_align = 0x1000;
    memcpy(img + sizeof(A64Ehdr), &ph, sizeof(ph));

    if (b.len > 0) memcpy(img + text_off, b.code, b.len);
    size_t rpos = ro_off;
    for (size_t s = 0; s < mod->string_count; s++) {
        size_t sl = strlen(mod->strings[s]) + 1;
        memcpy(img + rpos, mod->strings[s], sl);
        rpos += sl;
    }
    memcpy(img + shstr_off, shstr, sizeof(shstr));

    A64Shdr sh[4] = {0};
    sh[1].sh_name = 1; sh[1].sh_type = 1; sh[1].sh_flags = 6;
    sh[1].sh_addr = base_vaddr + text_off; sh[1].sh_offset = text_off; sh[1].sh_size = b.len; sh[1].sh_addralign = 4;
    sh[2].sh_name = 7; sh[2].sh_type = 1; sh[2].sh_flags = 2;
    sh[2].sh_addr = base_vaddr + ro_off; sh[2].sh_offset = ro_off; sh[2].sh_size = ro_len; sh[2].sh_addralign = 1;
    sh[3].sh_name = 15; sh[3].sh_type = 3;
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
