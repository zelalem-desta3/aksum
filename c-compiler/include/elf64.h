#ifndef AKSUM_ELF64_H
#define AKSUM_ELF64_H

#include "diag.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ELF64_BASE_VADDR 0x400000ULL
#define ELF64_PAGE_SIZE  0x1000ULL

typedef struct {
    char *name;
    uint64_t vaddr;
    uint64_t size;
    bool is_func;
} Elf64SymEntry;

typedef struct {
    uint64_t vaddr;
    uint32_t line;
    uint32_t column;
    uint32_t fn_index;
} Elf64DbgLine;

typedef struct {
    char *name;
    int32_t rbp_offset;
    uint32_t fn_index;
    uint32_t type_id;
    uint8_t ir_type;
    bool is_param;
} Elf64DbgVar;

typedef struct {
    const uint8_t *text;
    size_t text_size;
    const uint8_t *rodata;
    size_t rodata_size;
    const uint8_t *data;
    size_t data_size;
    size_t bss_size;

    uint64_t text_vaddr;
    uint64_t rodata_vaddr;
    uint64_t data_vaddr;
    uint64_t entry_vaddr;

    const Elf64SymEntry *syms;
    size_t sym_count;
    const Elf64DbgLine *dbg_lines;
    size_t dbg_line_count;
    const Elf64DbgVar *dbg_vars;
    size_t dbg_var_count;
    const char *const *dbg_fn_files;
    size_t dbg_fn_count;
    const char *source_file;
} Elf64ImageSpec;

void elf64_compute_layout(size_t text_size,
                          size_t rodata_size,
                          size_t data_size,
                          uint64_t *out_text_vaddr,
                          uint64_t *out_rodata_vaddr,
                          uint64_t *out_data_vaddr);

void elf64_build_dwarf4_sections(const Elf64ImageSpec *spec,
                                 uint8_t **out_dbg_str, size_t *out_dbg_str_len,
                                 uint8_t **out_dbg_abbrev, size_t *out_dbg_abbrev_len,
                                 uint8_t **out_dbg_info, size_t *out_dbg_info_len,
                                 uint8_t **out_dbg_line, size_t *out_dbg_line_len);

bool elf64_write_executable(const char *path, const Elf64ImageSpec *spec, DiagList *diags);

#endif
