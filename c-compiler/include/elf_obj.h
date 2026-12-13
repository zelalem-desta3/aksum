#ifndef AKSUM_ELF_OBJ_H
#define AKSUM_ELF_OBJ_H

#include "diag.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ELF64 Constants */
#define AK_ET_REL  1
#define AK_ET_EXEC 2
#define AK_ET_DYN  3
#define AK_EM_X86_64 62
#define AK_EM_AARCH64 183

/* Hardened resource limits for untrusted ELF objects and static archives */
#define AK_MAX_ELF_FILE_SIZE (64u * 1024u * 1024u)
#define AK_MAX_ELF_SECTIONS  4096u
#define AK_MAX_ELF_SYMS      65536u
#define AK_MAX_ELF_RELAS     262144u
#define AK_MAX_AR_MEMBERS    1024u

#define AK_SHT_NULL     0
#define AK_SHT_PROGBITS 1
#define AK_SHT_SYMTAB   2
#define AK_SHT_STRTAB   3
#define AK_SHT_RELA     4
#define AK_SHT_HASH     5
#define AK_SHT_DYNAMIC  6
#define AK_SHT_NOBITS   8
#define AK_SHT_DYNSYM   11

#define AK_SHF_WRITE     0x1ULL
#define AK_SHF_ALLOC     0x2ULL
#define AK_SHF_EXECINSTR 0x4ULL

#define AK_STB_LOCAL  0
#define AK_STB_GLOBAL 1
#define AK_STB_WEAK   2

#define AK_STT_NOTYPE  0
#define AK_STT_OBJECT  1
#define AK_STT_FUNC    2
#define AK_STT_SECTION 3

#define AK_SHN_UNDEF  0
#define AK_SHN_ABS    0xFFF1u
#define AK_SHN_COMMON 0xFFF2u

/* x86-64 Relocation Types */
#define AK_R_X86_64_NONE          0
#define AK_R_X86_64_64            1
#define AK_R_X86_64_PC32          2
#define AK_R_X86_64_GOT32         3
#define AK_R_X86_64_PLT32         4
#define AK_R_X86_64_GLOB_DAT      6
#define AK_R_X86_64_JUMP_SLOT     7
#define AK_R_X86_64_RELATIVE      8
#define AK_R_X86_64_GOTPCREL      9
#define AK_R_X86_64_32            10
#define AK_R_X86_64_32S           11
#define AK_R_X86_64_PC64          24
#define AK_R_X86_64_GOTPCRELX     41
#define AK_R_X86_64_REX_GOTPCRELX 42

/* AArch64 Relocation Types */
#define AK_R_AARCH64_NONE                 0
#define AK_R_AARCH64_ABS64                257
#define AK_R_AARCH64_PREL32               261
#define AK_R_AARCH64_ADR_PREL_PG_HI21     275
#define AK_R_AARCH64_ADD_ABS_LO12_NC      277
#define AK_R_AARCH64_JUMP26               282
#define AK_R_AARCH64_CALL26               283
#define AK_R_AARCH64_LDST64_ABS_LO12_NC   286
#define AK_R_AARCH64_GLOB_DAT             1025
#define AK_R_AARCH64_JUMP_SLOT            1026
#define AK_R_AARCH64_RELATIVE             1027

typedef struct {
    uint64_t offset;
    uint32_t sym_index;
    uint32_t type;
    int64_t addend;
} ElfObjRela;

typedef struct {
    char *name;
    uint32_t type;
    uint64_t flags;
    uint64_t align;
    uint8_t *data;
    size_t size;
    ElfObjRela *relas;
    size_t rela_count;
    size_t rela_cap;
} ElfObjSection;

typedef struct {
    char *name;
    uint8_t bind;
    uint8_t type;
    uint16_t sec_index; /* 1-based section index in obj->secs, or SHN_UNDEF / SHN_ABS / SHN_COMMON */
    uint64_t value;
    uint64_t size;
} ElfObjSym;

typedef struct {
    char *origin;
    uint16_t machine; /* 0 defaults to AK_EM_X86_64 */
    ElfObjSection *secs; /* 1-based index when referenced by sym/rela; secs[0] is dummy SHT_NULL */
    size_t sec_count;
    size_t sec_cap;
    ElfObjSym *syms; /* syms[0] is null symbol */
    size_t sym_count;
    size_t sym_cap;
} ElfObj;

void elf_obj_init(ElfObj *obj, const char *origin);
void elf_obj_free(ElfObj *obj);

uint16_t elf_obj_add_section(ElfObj *obj, const char *name, uint32_t type,
                             uint64_t flags, uint64_t align,
                             const uint8_t *data, size_t size);
int elf_obj_find_section(const ElfObj *obj, const char *name);

uint32_t elf_obj_add_sym(ElfObj *obj, const char *name, uint8_t bind, uint8_t type,
                         uint16_t sec_index, uint64_t value, uint64_t size);
int elf_obj_find_sym(const ElfObj *obj, const char *name);

void elf_obj_add_rela(ElfObj *obj, uint16_t sec_index, uint64_t offset,
                      uint32_t sym_index, uint32_t type, int64_t addend);

bool elf_obj_write_rel(const char *path, const ElfObj *obj, DiagList *diags);
bool elf_obj_read_rel_buf(const uint8_t *buf, size_t len, const char *origin,
                          ElfObj *out, DiagList *diags);
bool elf_obj_read_rel_file(const char *path, ElfObj *out, DiagList *diags);

/* Static archive (.a) support */
bool elf_ar_write(const char *ar_path, const char **obj_paths, size_t count, DiagList *diags);
bool elf_ar_read_members(const char *ar_path, ElfObj **out_objs, size_t *out_count, DiagList *diags);

#endif
