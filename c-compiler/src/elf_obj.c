#define _POSIX_C_SOURCE 200809L
#include "elf_obj.h"
#include "mem.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool elf_range_ok(uint64_t off, uint64_t sz, size_t total_len) {
    return off <= (uint64_t)total_len && sz <= (uint64_t)total_len - off;
}

static bool elf_mul_ok(uint64_t a, uint64_t b, uint64_t *out) {
    if (a != 0 && b > UINT64_MAX / a) return false;
    *out = a * b;
    return true;
}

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
} RawEhdr64;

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
} RawShdr64;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} RawSym64;

typedef struct {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
} RawRela64;

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} ObjBuf;

static void ob_append(ObjBuf *b, const void *data, size_t n) {
    if (n == 0) return;
    if (b->len + n > b->cap) {
        size_t nc = b->cap == 0 ? 512 : b->cap * 2;
        while (nc < b->len + n) nc *= 2;
        b->buf = (uint8_t *)ak_realloc(b->buf, nc);
        b->cap = nc;
    }
    memcpy(b->buf + b->len, data, n);
    b->len += n;
}

static void ob_align(ObjBuf *b, size_t align) {
    if (align <= 1) return;
    size_t rem = b->len % align;
    if (rem != 0) {
        size_t pad = align - rem;
        uint8_t zeros[64] = {0};
        while (pad > 0) {
            size_t chunk = pad > sizeof(zeros) ? sizeof(zeros) : pad;
            ob_append(b, zeros, chunk);
            pad -= chunk;
        }
    }
}

static uint32_t ob_add_str(ObjBuf *b, const char *s) {
    uint32_t off = (uint32_t)b->len;
    const char *str = s ? s : "";
    ob_append(b, str, strlen(str) + 1);
    return off;
}

void elf_obj_init(ElfObj *obj, const char *origin) {
    memset(obj, 0, sizeof(*obj));
    obj->origin = ak_strdup(origin ? origin : "<object>");
    /* Index 0: SHT_NULL */
    obj->sec_cap = 8;
    obj->secs = (ElfObjSection *)ak_calloc(obj->sec_cap, sizeof(ElfObjSection));
    obj->secs[0].name = ak_strdup("");
    obj->sec_count = 1;
    /* Symbol 0: STN_UNDEF */
    obj->sym_cap = 16;
    obj->syms = (ElfObjSym *)ak_calloc(obj->sym_cap, sizeof(ElfObjSym));
    obj->syms[0].name = ak_strdup("");
    obj->sym_count = 1;
}

void elf_obj_free(ElfObj *obj) {
    if (!obj) return;
    free(obj->origin);
    for (size_t i = 0; i < obj->sec_count; i++) {
        free(obj->secs[i].name);
        free(obj->secs[i].data);
        free(obj->secs[i].relas);
    }
    free(obj->secs);
    for (size_t i = 0; i < obj->sym_count; i++) {
        free(obj->syms[i].name);
    }
    free(obj->syms);
    memset(obj, 0, sizeof(*obj));
}

uint16_t elf_obj_add_section(ElfObj *obj, const char *name, uint32_t type,
                             uint64_t flags, uint64_t align,
                             const uint8_t *data, size_t size) {
    if (obj->sec_count == obj->sec_cap) {
        obj->sec_cap *= 2;
        obj->secs = (ElfObjSection *)ak_realloc(obj->secs, obj->sec_cap * sizeof(ElfObjSection));
    }
    uint16_t idx = (uint16_t)obj->sec_count++;
    ElfObjSection *s = &obj->secs[idx];
    memset(s, 0, sizeof(*s));
    s->name = ak_strdup(name ? name : "");
    s->type = type;
    s->flags = flags;
    s->align = align > 0 ? align : 1;
    s->size = size;
    if (data && size > 0 && type != AK_SHT_NOBITS) {
        s->data = (uint8_t *)ak_malloc(size);
        memcpy(s->data, data, size);
    }
    return idx;
}

int elf_obj_find_section(const ElfObj *obj, const char *name) {
    if (!obj || !name) return -1;
    for (size_t i = 1; i < obj->sec_count; i++) {
        if (obj->secs[i].name && strcmp(obj->secs[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

uint32_t elf_obj_add_sym(ElfObj *obj, const char *name, uint8_t bind, uint8_t type,
                         uint16_t sec_index, uint64_t value, uint64_t size) {
    if (obj->sym_count == obj->sym_cap) {
        obj->sym_cap *= 2;
        obj->syms = (ElfObjSym *)ak_realloc(obj->syms, obj->sym_cap * sizeof(ElfObjSym));
    }
    uint32_t idx = (uint32_t)obj->sym_count++;
    ElfObjSym *sym = &obj->syms[idx];
    sym->name = ak_strdup(name ? name : "");
    sym->bind = bind;
    sym->type = type;
    sym->sec_index = sec_index;
    sym->value = value;
    sym->size = size;
    return idx;
}

int elf_obj_find_sym(const ElfObj *obj, const char *name) {
    if (!obj || !name) return -1;
    for (size_t i = 1; i < obj->sym_count; i++) {
        if (obj->syms[i].name && strcmp(obj->syms[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

void elf_obj_add_rela(ElfObj *obj, uint16_t sec_index, uint64_t offset,
                      uint32_t sym_index, uint32_t type, int64_t addend) {
    if (sec_index == 0 || sec_index >= obj->sec_count) return;
    ElfObjSection *s = &obj->secs[sec_index];
    if (s->rela_count == s->rela_cap) {
        s->rela_cap = s->rela_cap == 0 ? 32 : s->rela_cap * 2;
        s->relas = (ElfObjRela *)ak_realloc(s->relas, s->rela_cap * sizeof(ElfObjRela));
    }
    s->relas[s->rela_count].offset = offset;
    s->relas[s->rela_count].sym_index = sym_index;
    s->relas[s->rela_count].type = type;
    s->relas[s->rela_count].addend = addend;
    s->rela_count++;
}

bool elf_obj_write_rel(const char *path, const ElfObj *obj, DiagList *diags) {
    if (!path || !obj) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid ET_REL object output arguments");
        return false;
    }

    /* Sort symbols: locals first (index 0 + STB_LOCAL), then globals/weaks */
    uint32_t *sym_remap = (uint32_t *)ak_malloc(obj->sym_count * sizeof(uint32_t));
    sym_remap[0] = 0;

    ObjBuf symtab = {0};
    ObjBuf strtab = {0};
    ob_add_str(&strtab, "");
    RawSym64 zero_sym = {0};
    ob_append(&symtab, &zero_sym, sizeof(zero_sym));

    uint32_t out_idx = 1;
    for (size_t pass = 0; pass < 2; pass++) {
        for (size_t i = 1; i < obj->sym_count; i++) {
            const ElfObjSym *s = &obj->syms[i];
            bool is_local = (s->bind == AK_STB_LOCAL);
            if ((pass == 0 && !is_local) || (pass == 1 && is_local)) continue;
            RawSym64 raw = {0};
            raw.st_name = (s->name && s->name[0]) ? ob_add_str(&strtab, s->name) : 0;
            raw.st_info = (uint8_t)(((s->bind & 0xFu) << 4) | (s->type & 0xFu));
            raw.st_shndx = s->sec_index;
            raw.st_value = s->value;
            raw.st_size = s->size;
            ob_append(&symtab, &raw, sizeof(raw));
            sym_remap[i] = out_idx++;
        }
    }
    uint32_t first_global_idx = 1;
    for (size_t i = 1; i < obj->sym_count; i++) {
        if (obj->syms[i].bind == AK_STB_LOCAL) first_global_idx++;
    }

    size_t rela_sec_count = 0;
    for (size_t i = 1; i < obj->sec_count; i++) {
        if (obj->secs[i].rela_count > 0) rela_sec_count++;
    }

    /* Section table indices:
       0: NULL
       1..sec_count-1: user sections
       sec_count: .symtab
       sec_count+1: .strtab
       sec_count+2 .. +rela_sec_count-1: .rela.*
       last: .shstrtab */
    uint16_t idx_symtab = (uint16_t)obj->sec_count;
    uint16_t idx_strtab = (uint16_t)(obj->sec_count + 1);
    uint16_t idx_rela_base = (uint16_t)(obj->sec_count + 2);
    uint16_t idx_shstrtab = (uint16_t)(idx_rela_base + rela_sec_count);
    uint16_t total_shdrs = (uint16_t)(idx_shstrtab + 1);

    ObjBuf shstr = {0};
    ob_add_str(&shstr, "");

    RawShdr64 *shdrs = (RawShdr64 *)ak_calloc(total_shdrs, sizeof(RawShdr64));
    ObjBuf file = {0};
    RawEhdr64 eh = {0};
    eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
    eh.e_ident[4] = 2; eh.e_ident[5] = 1; eh.e_ident[6] = 1;
    eh.e_type = AK_ET_REL;
    eh.e_machine = AK_EM_X86_64;
    eh.e_version = 1;
    eh.e_ehsize = sizeof(RawEhdr64);
    eh.e_shentsize = sizeof(RawShdr64);
    eh.e_shnum = total_shdrs;
    eh.e_shstrndx = idx_shstrtab;
    ob_append(&file, &eh, sizeof(eh));

    for (size_t i = 1; i < obj->sec_count; i++) {
        const ElfObjSection *s = &obj->secs[i];
        shdrs[i].sh_name = ob_add_str(&shstr, s->name);
        shdrs[i].sh_type = s->type;
        shdrs[i].sh_flags = s->flags;
        shdrs[i].sh_addralign = s->align;
        shdrs[i].sh_size = s->size;
        if (s->type != AK_SHT_NOBITS && s->size > 0) {
            ob_align(&file, s->align);
            shdrs[i].sh_offset = file.len;
            if (s->data) {
                ob_append(&file, s->data, s->size);
            } else {
                uint8_t *z = (uint8_t *)ak_calloc(1, s->size);
                ob_append(&file, z, s->size);
                free(z);
            }
        } else {
            ob_align(&file, s->align);
            shdrs[i].sh_offset = file.len;
        }
    }

    /* .symtab */
    ob_align(&file, 8);
    shdrs[idx_symtab].sh_name = ob_add_str(&shstr, ".symtab");
    shdrs[idx_symtab].sh_type = AK_SHT_SYMTAB;
    shdrs[idx_symtab].sh_offset = file.len;
    shdrs[idx_symtab].sh_size = symtab.len;
    shdrs[idx_symtab].sh_link = idx_strtab;
    shdrs[idx_symtab].sh_info = first_global_idx;
    shdrs[idx_symtab].sh_addralign = 8;
    shdrs[idx_symtab].sh_entsize = sizeof(RawSym64);
    ob_append(&file, symtab.buf, symtab.len);

    /* .strtab */
    shdrs[idx_strtab].sh_name = ob_add_str(&shstr, ".strtab");
    shdrs[idx_strtab].sh_type = AK_SHT_STRTAB;
    shdrs[idx_strtab].sh_offset = file.len;
    shdrs[idx_strtab].sh_size = strtab.len;
    shdrs[idx_strtab].sh_addralign = 1;
    ob_append(&file, strtab.buf, strtab.len);

    /* .rela.* */
    uint16_t rslot = idx_rela_base;
    for (size_t i = 1; i < obj->sec_count; i++) {
        const ElfObjSection *s = &obj->secs[i];
        if (s->rela_count == 0) continue;
        char rname[256];
        snprintf(rname, sizeof(rname), ".rela%s", s->name);
        ob_align(&file, 8);
        shdrs[rslot].sh_name = ob_add_str(&shstr, rname);
        shdrs[rslot].sh_type = AK_SHT_RELA;
        shdrs[rslot].sh_flags = 0x40ULL; /* SHF_INFO_LINK */
        shdrs[rslot].sh_offset = file.len;
        shdrs[rslot].sh_size = s->rela_count * sizeof(RawRela64);
        shdrs[rslot].sh_link = idx_symtab;
        shdrs[rslot].sh_info = (uint32_t)i;
        shdrs[rslot].sh_addralign = 8;
        shdrs[rslot].sh_entsize = sizeof(RawRela64);

        for (size_t k = 0; k < s->rela_count; k++) {
            RawRela64 rr;
            uint32_t mapped_sym = s->relas[k].sym_index < obj->sym_count
                                      ? sym_remap[s->relas[k].sym_index]
                                      : 0;
            rr.r_offset = s->relas[k].offset;
            rr.r_info = (((uint64_t)mapped_sym) << 32) | (uint64_t)(s->relas[k].type & 0xFFFFFFFFu);
            rr.r_addend = s->relas[k].addend;
            ob_append(&file, &rr, sizeof(rr));
        }
        rslot++;
    }

    /* .shstrtab */
    shdrs[idx_shstrtab].sh_name = ob_add_str(&shstr, ".shstrtab");
    shdrs[idx_shstrtab].sh_type = AK_SHT_STRTAB;
    shdrs[idx_shstrtab].sh_offset = file.len;
    shdrs[idx_shstrtab].sh_size = shstr.len;
    shdrs[idx_shstrtab].sh_addralign = 1;
    ob_append(&file, shstr.buf, shstr.len);

    /* Section headers */
    ob_align(&file, 8);
    uint64_t shoff = file.len;
    ob_append(&file, shdrs, (size_t)total_shdrs * sizeof(RawShdr64));

    /* Patch e_shoff */
    memcpy(file.buf + offsetof(RawEhdr64, e_shoff), &shoff, sizeof(shoff));

    FILE *f = fopen(path, "wb");
    bool ok = false;
    if (!f) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot write object file '%s': %s", path, strerror(errno));
    } else {
        size_t wr = fwrite(file.buf, 1, file.len, f);
        fclose(f);
        if (wr != file.len) {
            diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                     "Short write on object file '%s'", path);
        } else {
            ok = true;
        }
    }

    free(sym_remap);
    free(shdrs);
    free(symtab.buf);
    free(strtab.buf);
    free(shstr.buf);
    free(file.buf);
    return ok;
}

bool elf_obj_read_rel_buf(const uint8_t *buf, size_t len, const char *origin,
                          ElfObj *out, DiagList *diags) {
    const char *orig_name = origin ? origin : "<mem>";
    if (!buf || len < sizeof(RawEhdr64)) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Object '%s' is truncated or invalid ELF", orig_name);
        return false;
    }
    if (len > AK_MAX_ELF_FILE_SIZE) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Object '%s' exceeds maximum ELF size (%u bytes)", orig_name, AK_MAX_ELF_FILE_SIZE);
        return false;
    }
    RawEhdr64 eh;
    memcpy(&eh, buf, sizeof(eh));
    if (memcmp(eh.e_ident, "\x7F""ELF", 4) != 0 || eh.e_ident[4] != 2 || eh.e_ident[5] != 1) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Object '%s' is not 64-bit little-endian ELF", orig_name);
        return false;
    }
    if (eh.e_type != AK_ET_REL || eh.e_machine != AK_EM_X86_64) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Object '%s' is not an x86-64 ET_REL relocatable object", orig_name);
        return false;
    }
    if (eh.e_ehsize < sizeof(RawEhdr64) || eh.e_shoff == 0 || eh.e_shnum == 0 ||
        eh.e_shnum > AK_MAX_ELF_SECTIONS || eh.e_shentsize < sizeof(RawShdr64)) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Object '%s' has invalid ELF header / section counts", orig_name);
        return false;
    }
    uint64_t shtab_sz = 0;
    if (!elf_mul_ok((uint64_t)eh.e_shnum, (uint64_t)eh.e_shentsize, &shtab_sz) ||
        !elf_range_ok(eh.e_shoff, shtab_sz, len)) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Object '%s' has out-of-bounds section header table", orig_name);
        return false;
    }

    RawShdr64 *shdrs = (RawShdr64 *)ak_malloc((size_t)eh.e_shnum * sizeof(RawShdr64));
    for (uint16_t i = 0; i < eh.e_shnum; i++) {
        memcpy(&shdrs[i], buf + eh.e_shoff + (size_t)i * eh.e_shentsize, sizeof(RawShdr64));
    }

    const char *shstr = "";
    size_t shstr_sz = 0;
    if (eh.e_shstrndx != 0) {
        if (eh.e_shstrndx >= eh.e_shnum ||
            shdrs[eh.e_shstrndx].sh_type != AK_SHT_STRTAB ||
            shdrs[eh.e_shstrndx].sh_size == 0 ||
            !elf_range_ok(shdrs[eh.e_shstrndx].sh_offset, shdrs[eh.e_shstrndx].sh_size, len)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' has out-of-bounds .shstrtab", orig_name);
            free(shdrs);
            return false;
        }
        if (shdrs[eh.e_shstrndx].sh_size > AK_MAX_ELF_FILE_SIZE) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' section-name table exceeds resource limit", orig_name);
            free(shdrs);
            return false;
        }
        shstr = (const char *)(buf + shdrs[eh.e_shstrndx].sh_offset);
        shstr_sz = (size_t)shdrs[eh.e_shstrndx].sh_size;
        if (shstr[0] != '\0') {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' has malformed .shstrtab", orig_name);
            free(shdrs);
            return false;
        }
    }

    elf_obj_init(out, origin);
    uint16_t *sec_map = (uint16_t *)ak_calloc(eh.e_shnum, sizeof(uint16_t));

    int symtab_sh = -1;
    uint64_t total_section_bytes = 0;
    uint64_t total_section_name_bytes = 0;
    for (uint16_t i = 1; i < eh.e_shnum; i++) {
        const RawShdr64 *sh = &shdrs[i];
        const char *sname = "";
        if (sh->sh_name < shstr_sz &&
            memchr(shstr + sh->sh_name, '\0', shstr_sz - sh->sh_name) != NULL) {
            sname = shstr + sh->sh_name;
        }
        if (sh->sh_type == AK_SHT_SYMTAB) {
            if (symtab_sh >= 0) {
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                         "Object '%s' contains multiple symbol tables", out->origin);
                free(sec_map);
                free(shdrs);
                elf_obj_free(out);
                return false;
            }
            symtab_sh = (int)i;
            continue;
        }
        if (sh->sh_type == AK_SHT_STRTAB || sh->sh_type == AK_SHT_RELA || sh->sh_type == AK_SHT_NULL) {
            continue;
        }
        size_t sname_len = strlen(sname) + 1;
        if (sh->sh_size > AK_MAX_ELF_FILE_SIZE ||
            sh->sh_size > (uint64_t)AK_MAX_ELF_FILE_SIZE - total_section_bytes ||
            sname_len > (size_t)AK_MAX_ELF_FILE_SIZE - total_section_name_bytes ||
            (sh->sh_type != AK_SHT_NOBITS && sh->sh_size > 0 &&
             !elf_range_ok(sh->sh_offset, sh->sh_size, len))) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' section '%s' out of bounds", out->origin, sname);
            free(sec_map);
            free(shdrs);
            elf_obj_free(out);
            return false;
        }
        total_section_bytes += sh->sh_size;
        total_section_name_bytes += sname_len;
        const uint8_t *sdata = (sh->sh_type != AK_SHT_NOBITS && sh->sh_size > 0)
                                   ? (buf + sh->sh_offset) : NULL;
        sec_map[i] = elf_obj_add_section(out, sname, sh->sh_type, sh->sh_flags,
                                         sh->sh_addralign, sdata, (size_t)sh->sh_size);
    }

    uint32_t *sym_map = NULL;
    size_t raw_sym_cnt = 0;
    size_t total_symbol_name_bytes = 0;
    if (symtab_sh >= 0) {
        const RawShdr64 *sh_sym = &shdrs[symtab_sh];
        if (sh_sym->sh_entsize != sizeof(RawSym64) ||
            sh_sym->sh_size % sizeof(RawSym64) != 0 ||
            !elf_range_ok(sh_sym->sh_offset, sh_sym->sh_size, len)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' invalid .symtab", out->origin);
            free(sec_map);
            free(shdrs);
            elf_obj_free(out);
            return false;
        }
        raw_sym_cnt = (size_t)(sh_sym->sh_size / sh_sym->sh_entsize);
        if (raw_sym_cnt == 0 || raw_sym_cnt > AK_MAX_ELF_SYMS ||
            sh_sym->sh_info > raw_sym_cnt) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' symbol count (%zu) exceeds limit", out->origin, raw_sym_cnt);
            free(sec_map);
            free(shdrs);
            elf_obj_free(out);
            return false;
        }
        const char *strtab = "";
        size_t strtab_sz = 0;
        if (sh_sym->sh_link >= eh.e_shnum ||
            shdrs[sh_sym->sh_link].sh_type != AK_SHT_STRTAB ||
            !elf_range_ok(shdrs[sh_sym->sh_link].sh_offset, shdrs[sh_sym->sh_link].sh_size, len)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' invalid .symtab string table link", out->origin);
            free(sec_map);
            free(shdrs);
            elf_obj_free(out);
            return false;
        }
        if (shdrs[sh_sym->sh_link].sh_size > AK_MAX_ELF_FILE_SIZE) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' symbol string table exceeds resource limit", out->origin);
            free(sec_map);
            free(shdrs);
            elf_obj_free(out);
            return false;
        }
        strtab = (const char *)(buf + shdrs[sh_sym->sh_link].sh_offset);
        strtab_sz = (size_t)shdrs[sh_sym->sh_link].sh_size;
        if (strtab_sz == 0 || strtab[0] != '\0') {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' has malformed symbol string table", out->origin);
            free(sec_map);
            free(shdrs);
            elf_obj_free(out);
            return false;
        }

        sym_map = (uint32_t *)ak_calloc(raw_sym_cnt + 1, sizeof(uint32_t));
        for (size_t i = 1; i < raw_sym_cnt; i++) {
            RawSym64 rs;
            memcpy(&rs, buf + sh_sym->sh_offset + i * sh_sym->sh_entsize, sizeof(rs));
            const char *nm = "";
            if (rs.st_name != 0) {
                if (rs.st_name >= strtab_sz ||
                    memchr(strtab + rs.st_name, '\0', strtab_sz - rs.st_name) == NULL) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Object '%s' has out-of-bounds symbol name", out->origin);
                    free(sym_map);
                    free(sec_map);
                    free(shdrs);
                    elf_obj_free(out);
                    return false;
                }
                nm = strtab + rs.st_name;
            }
            size_t nm_len = strlen(nm) + 1;
            if (nm_len > (size_t)AK_MAX_ELF_FILE_SIZE - total_symbol_name_bytes) {
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                         "Object '%s' aggregate symbol names exceed resource limit", out->origin);
                free(sym_map);
                free(sec_map);
                free(shdrs);
                elf_obj_free(out);
                return false;
            }
            total_symbol_name_bytes += nm_len;
            uint8_t bind = (uint8_t)(rs.st_info >> 4);
            uint8_t stype = (uint8_t)(rs.st_info & 0xFu);
            uint16_t mapped_sec = rs.st_shndx;
            if (rs.st_shndx != AK_SHN_UNDEF && rs.st_shndx != AK_SHN_ABS && rs.st_shndx != AK_SHN_COMMON) {
                if (rs.st_shndx >= eh.e_shnum || sec_map[rs.st_shndx] == 0) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Object '%s' symbol '%s' references invalid section %u",
                             out->origin, nm, rs.st_shndx);
                    free(sym_map);
                    free(sec_map);
                    free(shdrs);
                    elf_obj_free(out);
                    return false;
                }
                mapped_sec = sec_map[rs.st_shndx];
            }
            if (stype == AK_STT_SECTION && (!nm || !nm[0]) && mapped_sec > 0 && mapped_sec < out->sec_count) {
                nm = out->secs[mapped_sec].name;
            }
            sym_map[i] = elf_obj_add_sym(out, nm, bind, stype, mapped_sec, rs.st_value, rs.st_size);
        }
    }

    size_t total_relas = 0;
    for (uint16_t i = 1; i < eh.e_shnum; i++) {
        const RawShdr64 *sh = &shdrs[i];
        if (sh->sh_type != AK_SHT_RELA) continue;
        if (sh->sh_entsize != sizeof(RawRela64) ||
            sh->sh_size % sizeof(RawRela64) != 0 ||
            !elf_range_ok(sh->sh_offset, sh->sh_size, len)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' has out-of-bounds RELA table", out->origin);
            free(sym_map); free(sec_map); free(shdrs); elf_obj_free(out);
            return false;
        }
        if (symtab_sh < 0 || sh->sh_link != (uint32_t)symtab_sh ||
            sh->sh_info >= eh.e_shnum || sec_map[sh->sh_info] == 0) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' has invalid RELA section links", out->origin);
            free(sym_map); free(sec_map); free(shdrs); elf_obj_free(out);
            return false;
        }
        uint16_t target_sec = sec_map[sh->sh_info];
        size_t nrel = (size_t)(sh->sh_size / sh->sh_entsize);
        if (nrel > AK_MAX_ELF_RELAS || total_relas > AK_MAX_ELF_RELAS - nrel) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Object '%s' relocation count exceeds limit", out->origin);
            free(sym_map); free(sec_map); free(shdrs); elf_obj_free(out);
            return false;
        }
        total_relas += nrel;
        for (size_t k = 0; k < nrel; k++) {
            RawRela64 rr;
            memcpy(&rr, buf + sh->sh_offset + k * sh->sh_entsize, sizeof(rr));
            uint32_t raw_si = (uint32_t)(rr.r_info >> 32);
            uint32_t rtype = (uint32_t)(rr.r_info & 0xFFFFFFFFu);
            if (raw_si >= raw_sym_cnt || !sym_map) {
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                         "Object '%s' relocation references out-of-bounds symbol %u",
                         out->origin, raw_si);
                free(sym_map); free(sec_map); free(shdrs); elf_obj_free(out);
                return false;
            }
            elf_obj_add_rela(out, target_sec, rr.r_offset, sym_map[raw_si], rtype, rr.r_addend);
        }
    }

    free(sym_map);
    free(sec_map);
    free(shdrs);
    return true;
}

bool elf_obj_read_rel_file(const char *path, ElfObj *out, DiagList *diags) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Cannot open object file '%s': %s", path, strerror(errno));
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0 || (uint64_t)sz > AK_MAX_ELF_FILE_SIZE) {
        fclose(f);
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Empty or oversized object '%s'", path);
        return false;
    }
    rewind(f);
    uint8_t *buf = (uint8_t *)ak_malloc((size_t)sz);
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) {
        free(buf);
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "Failed to read object '%s'", path);
        return false;
    }
    bool ok = elf_obj_read_rel_buf(buf, (size_t)sz, path, out, diags);
    free(buf);
    return ok;
}

/* ---------------- Static Archive (.a) Reader & Writer ---------------- */

static bool read_file_bytes(const char *path, uint8_t **out_buf, size_t *out_sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0 || (uint64_t)sz > AK_MAX_ELF_FILE_SIZE) { fclose(f); return false; }
    rewind(f);
    uint8_t *buf = sz > 0 ? (uint8_t *)ak_malloc((size_t)sz) : NULL;
    size_t got = sz > 0 ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (got != (size_t)sz) { free(buf); return false; }
    *out_buf = buf;
    *out_sz = (size_t)sz;
    return true;
}

static void write_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static void format_ar_hdr(uint8_t hdr[60], const char *name, size_t size) {
    memset(hdr, ' ', 60);
    size_t nlen = strlen(name);
    if (nlen > 15) nlen = 15;
    memcpy(hdr, name, nlen);
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "0"); memcpy(hdr + 16, tmp, strlen(tmp));
    snprintf(tmp, sizeof(tmp), "0"); memcpy(hdr + 28, tmp, strlen(tmp));
    snprintf(tmp, sizeof(tmp), "0"); memcpy(hdr + 34, tmp, strlen(tmp));
    snprintf(tmp, sizeof(tmp), "100644"); memcpy(hdr + 40, tmp, strlen(tmp));
    snprintf(tmp, sizeof(tmp), "%zu", size); memcpy(hdr + 48, tmp, strlen(tmp));
    hdr[58] = 0x60;
    hdr[59] = '\n';
}

bool elf_ar_write(const char *ar_path, const char **obj_paths, size_t count, DiagList *diags) {
    if (!ar_path || (!obj_paths && count > 0)) return false;

    uint8_t **m_bufs = (uint8_t **)ak_calloc(count + 1, sizeof(uint8_t *));
    size_t *m_sizes = (size_t *)ak_calloc(count + 1, sizeof(size_t));
    ElfObj *m_objs = (ElfObj *)ak_calloc(count + 1, sizeof(ElfObj));
    char **m_names = (char **)ak_calloc(count + 1, sizeof(char *));

    for (size_t i = 0; i < count; i++) {
        if (!read_file_bytes(obj_paths[i], &m_bufs[i], &m_sizes[i]) ||
            !elf_obj_read_rel_buf(m_bufs[i], m_sizes[i], obj_paths[i], &m_objs[i], diags)) {
            for (size_t j = 0; j <= i; j++) {
                free(m_bufs[j]);
                free(m_names[j]);
                elf_obj_free(&m_objs[j]);
            }
            free(m_bufs); free(m_sizes); free(m_objs); free(m_names);
            return false;
        }
        const char *sl = strrchr(obj_paths[i], '/');
        const char *base = sl ? sl + 1 : obj_paths[i];
        char nm[32];
        snprintf(nm, sizeof(nm), "%.14s/", base);
        m_names[i] = ak_strdup(nm);
    }

    /* Collect exported symbols for '/' GNU ar symbol index */
    size_t sym_total = 0;
    size_t sym_str_bytes = 0;
    for (size_t i = 0; i < count; i++) {
        for (size_t s = 1; s < m_objs[i].sym_count; s++) {
            const ElfObjSym *sym = &m_objs[i].syms[s];
            if ((sym->bind == AK_STB_GLOBAL || sym->bind == AK_STB_WEAK) &&
                sym->sec_index != AK_SHN_UNDEF && sym->name && sym->name[0]) {
                sym_total++;
                sym_str_bytes += strlen(sym->name) + 1;
            }
        }
    }

    size_t idx_payload_sz = 4 + sym_total * 4 + sym_str_bytes;
    size_t idx_total_padded = 60 + idx_payload_sz + (idx_payload_sz & 1u);
    size_t cur_off = 8 + idx_total_padded;
    size_t *member_offs = (size_t *)ak_calloc(count + 1, sizeof(size_t));
    for (size_t i = 0; i < count; i++) {
        member_offs[i] = cur_off;
        cur_off += 60 + m_sizes[i] + (m_sizes[i] & 1u);
    }

    ObjBuf ar = {0};
    ob_append(&ar, "!<arch>\n", 8);

    uint8_t idx_hdr[60];
    format_ar_hdr(idx_hdr, "/", idx_payload_sz);
    ob_append(&ar, idx_hdr, 60);
    uint8_t be4[4];
    write_be32(be4, (uint32_t)sym_total);
    ob_append(&ar, be4, 4);
    for (size_t i = 0; i < count; i++) {
        for (size_t s = 1; s < m_objs[i].sym_count; s++) {
            const ElfObjSym *sym = &m_objs[i].syms[s];
            if ((sym->bind == AK_STB_GLOBAL || sym->bind == AK_STB_WEAK) &&
                sym->sec_index != AK_SHN_UNDEF && sym->name && sym->name[0]) {
                write_be32(be4, (uint32_t)member_offs[i]);
                ob_append(&ar, be4, 4);
            }
        }
    }
    for (size_t i = 0; i < count; i++) {
        for (size_t s = 1; s < m_objs[i].sym_count; s++) {
            const ElfObjSym *sym = &m_objs[i].syms[s];
            if ((sym->bind == AK_STB_GLOBAL || sym->bind == AK_STB_WEAK) &&
                sym->sec_index != AK_SHN_UNDEF && sym->name && sym->name[0]) {
                ob_append(&ar, sym->name, strlen(sym->name) + 1);
            }
        }
    }
    if (idx_payload_sz & 1u) { uint8_t nl = '\n'; ob_append(&ar, &nl, 1); }

    for (size_t i = 0; i < count; i++) {
        uint8_t mhdr[60];
        format_ar_hdr(mhdr, m_names[i], m_sizes[i]);
        ob_append(&ar, mhdr, 60);
        ob_append(&ar, m_bufs[i], m_sizes[i]);
        if (m_sizes[i] & 1u) { uint8_t nl = '\n'; ob_append(&ar, &nl, 1); }
    }

    FILE *f = fopen(ar_path, "wb");
    bool ok = false;
    if (!f) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Cannot create static archive '%s': %s", ar_path, strerror(errno));
    } else {
        ok = (fwrite(ar.buf, 1, ar.len, f) == ar.len);
        fclose(f);
    }

    free(ar.buf);
    free(member_offs);
    for (size_t i = 0; i < count; i++) {
        free(m_bufs[i]);
        free(m_names[i]);
        elf_obj_free(&m_objs[i]);
    }
    free(m_bufs); free(m_sizes); free(m_objs); free(m_names);
    return ok;
}

bool elf_ar_read_members(const char *ar_path, ElfObj **out_objs, size_t *out_count, DiagList *diags) {
    *out_objs = NULL;
    *out_count = 0;
    uint8_t *buf = NULL;
    size_t len = 0;
    if (!read_file_bytes(ar_path, &buf, &len)) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Cannot open static archive '%s': %s", ar_path, strerror(errno));
        return false;
    }
    if (len < 8 || memcmp(buf, "!<arch>\n", 8) != 0) {
        free(buf);
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "'%s' is not a valid ar archive", ar_path);
        return false;
    }

    const char *longnames = NULL;
    size_t longnames_sz = 0;
    ElfObj *list = NULL;
    size_t cnt = 0, cap = 0;

    size_t pos = 8;
    while (pos + 60 <= len) {
        const uint8_t *hdr = buf + pos;
        if (hdr[58] != 0x60 || hdr[59] != '\n') {
            for (size_t j = 0; j < cnt; j++) elf_obj_free(&list[j]);
            free(list); free(buf);
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Archive '%s' has corrupt member header", ar_path);
            return false;
        }
        char size_str[16];
        memcpy(size_str, hdr + 48, 10);
        size_str[10] = '\0';
        char *endp = NULL;
        unsigned long long parsed_sz = strtoull(size_str, &endp, 10);
        if (endp == size_str || (*endp != '\0' && *endp != ' ')) {
            for (size_t j = 0; j < cnt; j++) elf_obj_free(&list[j]);
            free(list); free(buf);
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Archive '%s' has invalid member size", ar_path);
            return false;
        }
        pos += 60;
        if (parsed_sz > len - pos) {
            for (size_t j = 0; j < cnt; j++) elf_obj_free(&list[j]);
            free(list); free(buf);
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Archive '%s' member truncated / out-of-bounds", ar_path);
            return false;
        }
        size_t msize = (size_t)parsed_sz;

        char mname[32];
        memcpy(mname, hdr, 16);
        mname[16] = '\0';
        for (int k = 15; k >= 0 && mname[k] == ' '; k--) mname[k] = '\0';

        if (strcmp(mname, "/") == 0 || strcmp(mname, "/SYM64/") == 0) {
            /* Symbol table: skip */
        } else if (strcmp(mname, "//") == 0) {
            longnames = (const char *)(buf + pos);
            longnames_sz = msize;
        } else if (msize >= 4 && memcmp(buf + pos, "\x7F""ELF", 4) == 0) {
            if (cnt >= AK_MAX_AR_MEMBERS) {
                for (size_t j = 0; j < cnt; j++) elf_obj_free(&list[j]);
                free(list); free(buf);
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                         "Archive '%s' exceeds maximum member count (%u)", ar_path, AK_MAX_AR_MEMBERS);
                return false;
            }
            char origin[512];
            const char *disp_name = mname;
            if (mname[0] == '/' && longnames && mname[1] >= '0' && mname[1] <= '9') {
                size_t loff = (size_t)strtoull(mname + 1, NULL, 10);
                if (loff < longnames_sz &&
                    memchr(longnames + loff, '\0', longnames_sz - loff) != NULL) {
                    disp_name = longnames + loff;
                }
            }
            snprintf(origin, sizeof(origin), "%s(%s)", ar_path, disp_name);
            if (cnt == cap) {
                cap = cap == 0 ? 8 : cap * 2;
                list = (ElfObj *)ak_realloc(list, cap * sizeof(ElfObj));
            }
            if (!elf_obj_read_rel_buf(buf + pos, msize, origin, &list[cnt], diags)) {
                for (size_t j = 0; j < cnt; j++) elf_obj_free(&list[j]);
                free(list);
                free(buf);
                return false;
            }
            cnt++;
        }

        pos += msize;
        if (pos < len && (pos & 1u)) pos++;
    }

    free(buf);
    *out_objs = list;
    *out_count = cnt;
    return true;
}
