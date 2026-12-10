#define _POSIX_C_SOURCE 200809L
#include "elf64.h"
#include "mem.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    uint8_t  e_ident[16];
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
} Elf64_Ehdr_Raw;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr_Raw;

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
} Elf64_Shdr_Raw;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} Elf64_Sym_Raw;

static size_t align_up(size_t val, size_t align) {
    return (val + align - 1) / align * align;
}

void elf64_compute_layout(size_t text_size,
                          size_t rodata_size,
                          size_t data_size,
                          uint64_t *out_text_vaddr,
                          uint64_t *out_rodata_vaddr,
                          uint64_t *out_data_vaddr) {
    (void)data_size;
    size_t text_off = 0x1000u;
    size_t rodata_off = align_up(text_off + text_size, 16u);
    size_t rx_end = rodata_off + rodata_size;
    size_t rw_off = align_up(rx_end, ELF64_PAGE_SIZE);
    if (rw_off == text_off) rw_off += ELF64_PAGE_SIZE;

    if (out_text_vaddr) *out_text_vaddr = ELF64_BASE_VADDR + text_off;
    if (out_rodata_vaddr) *out_rodata_vaddr = ELF64_BASE_VADDR + rodata_off;
    if (out_data_vaddr) *out_data_vaddr = ELF64_BASE_VADDR + rw_off;
}

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} ByteVec;

static void bv_append(ByteVec *v, const void *data, size_t n) {
    if (n == 0) return;
    if (v->len + n > v->cap) {
        size_t nc = (v->cap == 0 ? 512 : v->cap * 2);
        while (nc < v->len + n) nc *= 2;
        v->buf = (uint8_t *)ak_realloc(v->buf, nc);
        v->cap = nc;
    }
    memcpy(v->buf + v->len, data, n);
    v->len += n;
}

static uint32_t bv_add_str(ByteVec *v, const char *s) {
    uint32_t off = (uint32_t)v->len;
    bv_append(v, s ? s : "", (s ? strlen(s) : 0) + 1);
    return off;
}

bool elf64_write_executable(const char *path, const Elf64ImageSpec *spec, DiagList *diags) {
    if (!path || !spec) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid ELF64 image specification");
        return false;
    }

    size_t text_off = 0x1000u;
    size_t rodata_off = align_up(text_off + spec->text_size, 16u);
    size_t rx_end = rodata_off + spec->rodata_size;
    size_t rw_off = align_up(rx_end, ELF64_PAGE_SIZE);
    if (rw_off == text_off) rw_off += ELF64_PAGE_SIZE;

    size_t data_off = rw_off;
    size_t bss_off = data_off + spec->data_size;
    size_t rw_filesz = spec->data_size;
    size_t rw_memsz = spec->data_size + spec->bss_size;
    if (rw_memsz == 0) rw_memsz = 16;

    /* Build .shstrtab, .strtab, .symtab, .aksum_dbg */
    ByteVec shstr = {0};
    bv_add_str(&shstr, "");
    uint32_t sh_name_text = bv_add_str(&shstr, ".text");
    uint32_t sh_name_rodata = bv_add_str(&shstr, ".rodata");
    uint32_t sh_name_data = bv_add_str(&shstr, ".data");
    uint32_t sh_name_bss = bv_add_str(&shstr, ".bss");
    uint32_t sh_name_symtab = bv_add_str(&shstr, ".symtab");
    uint32_t sh_name_strtab = bv_add_str(&shstr, ".strtab");
    uint32_t sh_name_dbg = bv_add_str(&shstr, ".aksum_dbg");
    uint32_t sh_name_shstrtab = bv_add_str(&shstr, ".shstrtab");

    ByteVec strtab = {0};
    bv_add_str(&strtab, "");
    ByteVec symtab = {0};
    Elf64_Sym_Raw null_sym = {0};
    bv_append(&symtab, &null_sym, sizeof(null_sym));

    for (size_t i = 0; i < spec->sym_count; i++) {
        Elf64_Sym_Raw sym = {0};
        sym.st_name = bv_add_str(&strtab, spec->syms[i].name);
        sym.st_info = (uint8_t)((1u << 4) | (spec->syms[i].is_func ? 2u : 1u)); /* STB_GLOBAL, STT_FUNC/OBJECT */
        sym.st_shndx = 1; /* .text */
        sym.st_value = spec->syms[i].vaddr;
        sym.st_size = spec->syms[i].size;
        bv_append(&symtab, &sym, sizeof(sym));
    }

    /* Compact custom debug table (.aksum_dbg): magic 'AKDB' + line_count + var_count + lines + vars */
    ByteVec dbg = {0};
    const char magic[4] = {'A', 'K', 'D', 'B'};
    bv_append(&dbg, magic, 4);
    uint32_t line_cnt = (uint32_t)spec->dbg_line_count;
    uint32_t var_cnt = (uint32_t)spec->dbg_var_count;
    bv_append(&dbg, &line_cnt, 4);
    bv_append(&dbg, &var_cnt, 4);
    for (size_t i = 0; i < spec->dbg_line_count; i++) {
        uint64_t addr = spec->dbg_lines[i].vaddr;
        uint32_t ln = spec->dbg_lines[i].line;
        uint32_t col = spec->dbg_lines[i].column;
        uint32_t fni = spec->dbg_lines[i].fn_index;
        bv_append(&dbg, &addr, 8);
        bv_append(&dbg, &ln, 4);
        bv_append(&dbg, &col, 4);
        bv_append(&dbg, &fni, 4);
    }
    for (size_t i = 0; i < spec->dbg_var_count; i++) {
        uint32_t name_off = bv_add_str(&strtab, spec->dbg_vars[i].name);
        int32_t rbp_off = spec->dbg_vars[i].rbp_offset;
        uint32_t fni = spec->dbg_vars[i].fn_index;
        uint32_t tid = spec->dbg_vars[i].type_id;
        bv_append(&dbg, &name_off, 4);
        bv_append(&dbg, &rbp_off, 4);
        bv_append(&dbg, &fni, 4);
        bv_append(&dbg, &tid, 4);
    }

    size_t symtab_off = align_up(data_off + rw_filesz, 8u);
    size_t strtab_off = align_up(symtab_off + symtab.len, 8u);
    size_t dbg_off = align_up(strtab_off + strtab.len, 8u);
    size_t shstr_off = align_up(dbg_off + dbg.len, 8u);
    size_t shdr_off = align_up(shstr_off + shstr.len, 8u);

    const uint16_t num_shdrs = 9;
    size_t total_file_size = shdr_off + (size_t)num_shdrs * sizeof(Elf64_Shdr_Raw);

    uint8_t *img = (uint8_t *)ak_calloc(1, total_file_size);

    Elf64_Ehdr_Raw eh = {0};
    eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
    eh.e_ident[4] = 2; /* ELFCLASS64 */
    eh.e_ident[5] = 1; /* ELFDATA2LSB */
    eh.e_ident[6] = 1; /* EV_CURRENT */
    eh.e_type = 2;     /* ET_EXEC */
    eh.e_machine = 62; /* EM_X86_64 */
    eh.e_version = 1;
    eh.e_entry = spec->entry_vaddr;
    eh.e_phoff = sizeof(Elf64_Ehdr_Raw);
    eh.e_shoff = shdr_off;
    eh.e_ehsize = sizeof(Elf64_Ehdr_Raw);
    eh.e_phentsize = sizeof(Elf64_Phdr_Raw);
    eh.e_phnum = 2;
    eh.e_shentsize = sizeof(Elf64_Shdr_Raw);
    eh.e_shnum = num_shdrs;
    eh.e_shstrndx = 8;
    memcpy(img, &eh, sizeof(eh));

    Elf64_Phdr_Raw ph[2] = {0};
    /* RX Segment covering ELF headers, .text, .rodata */
    ph[0].p_type = 1; /* PT_LOAD */
    ph[0].p_flags = 4 | 1; /* PF_R | PF_X */
    ph[0].p_offset = 0;
    ph[0].p_vaddr = ELF64_BASE_VADDR;
    ph[0].p_paddr = ELF64_BASE_VADDR;
    ph[0].p_filesz = rx_end;
    ph[0].p_memsz = rx_end;
    ph[0].p_align = ELF64_PAGE_SIZE;

    /* RW Segment covering .data and .bss */
    ph[1].p_type = 1; /* PT_LOAD */
    ph[1].p_flags = 4 | 2; /* PF_R | PF_W */
    ph[1].p_offset = rw_off;
    ph[1].p_vaddr = ELF64_BASE_VADDR + rw_off;
    ph[1].p_paddr = ELF64_BASE_VADDR + rw_off;
    ph[1].p_filesz = rw_filesz;
    ph[1].p_memsz = rw_memsz;
    ph[1].p_align = ELF64_PAGE_SIZE;
    memcpy(img + sizeof(Elf64_Ehdr_Raw), ph, sizeof(ph));

    if (spec->text && spec->text_size > 0) memcpy(img + text_off, spec->text, spec->text_size);
    if (spec->rodata && spec->rodata_size > 0) memcpy(img + rodata_off, spec->rodata, spec->rodata_size);
    if (spec->data && spec->data_size > 0) memcpy(img + data_off, spec->data, spec->data_size);
    if (symtab.len > 0) memcpy(img + symtab_off, symtab.buf, symtab.len);
    if (strtab.len > 0) memcpy(img + strtab_off, strtab.buf, strtab.len);
    if (dbg.len > 0) memcpy(img + dbg_off, dbg.buf, dbg.len);
    if (shstr.len > 0) memcpy(img + shstr_off, shstr.buf, shstr.len);

    Elf64_Shdr_Raw sh[9] = {0};
    /* 1: .text */
    sh[1].sh_name = sh_name_text; sh[1].sh_type = 1; sh[1].sh_flags = 6;
    sh[1].sh_addr = ELF64_BASE_VADDR + text_off; sh[1].sh_offset = text_off;
    sh[1].sh_size = spec->text_size; sh[1].sh_addralign = 16;
    /* 2: .rodata */
    sh[2].sh_name = sh_name_rodata; sh[2].sh_type = 1; sh[2].sh_flags = 2;
    sh[2].sh_addr = ELF64_BASE_VADDR + rodata_off; sh[2].sh_offset = rodata_off;
    sh[2].sh_size = spec->rodata_size; sh[2].sh_addralign = 16;
    /* 3: .data */
    sh[3].sh_name = sh_name_data; sh[3].sh_type = 1; sh[3].sh_flags = 3;
    sh[3].sh_addr = ELF64_BASE_VADDR + data_off; sh[3].sh_offset = data_off;
    sh[3].sh_size = spec->data_size; sh[3].sh_addralign = 8;
    /* 4: .bss */
    sh[4].sh_name = sh_name_bss; sh[4].sh_type = 8; sh[4].sh_flags = 3;
    sh[4].sh_addr = ELF64_BASE_VADDR + bss_off; sh[4].sh_offset = bss_off;
    sh[4].sh_size = spec->bss_size; sh[4].sh_addralign = 8;
    /* 5: .symtab */
    sh[5].sh_name = sh_name_symtab; sh[5].sh_type = 2;
    sh[5].sh_offset = symtab_off; sh[5].sh_size = symtab.len;
    sh[5].sh_link = 6; sh[5].sh_info = 1; sh[5].sh_addralign = 8;
    sh[5].sh_entsize = sizeof(Elf64_Sym_Raw);
    /* 6: .strtab */
    sh[6].sh_name = sh_name_strtab; sh[6].sh_type = 3;
    sh[6].sh_offset = strtab_off; sh[6].sh_size = strtab.len; sh[6].sh_addralign = 1;
    /* 7: .aksum_dbg */
    sh[7].sh_name = sh_name_dbg; sh[7].sh_type = 1;
    sh[7].sh_offset = dbg_off; sh[7].sh_size = dbg.len; sh[7].sh_addralign = 8;
    /* 8: .shstrtab */
    sh[8].sh_name = sh_name_shstrtab; sh[8].sh_type = 3;
    sh[8].sh_offset = shstr_off; sh[8].sh_size = shstr.len; sh[8].sh_addralign = 1;

    memcpy(img + shdr_off, sh, sizeof(sh));

    FILE *f = fopen(path, "wb");
    if (!f) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot create executable '%s': %s", path, strerror(errno));
        free(img); free(shstr.buf); free(strtab.buf); free(symtab.buf); free(dbg.buf);
        return false;
    }
    size_t wr = fwrite(img, 1, total_file_size, f);
    fclose(f);

    free(img); free(shstr.buf); free(strtab.buf); free(symtab.buf); free(dbg.buf);

    if (wr != total_file_size) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Short write while writing ELF64 executable '%s'", path);
        return false;
    }
    if (chmod(path, 0755) != 0) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed to set executable permissions on '%s': %s", path, strerror(errno));
        return false;
    }
    return true;
}
