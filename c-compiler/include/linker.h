#ifndef AKSUM_LINKER_H
#define AKSUM_LINKER_H

#include "diag.h"
#include "elf64.h"
#include "elf_obj.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    LINK_EXEC_STATIC = 0,
    LINK_EXEC_DYNAMIC,
    LINK_SHARED_LIB
} LinkOutputKind;

typedef struct {
    const ElfObj *const *mem_objs;
    size_t mem_obj_count;
    const char *const *input_paths; /* .o and .a files */
    size_t input_path_count;
    const char *const *shared_libs; /* e.g. "c", "m", "dl", or "libfoo.so" */
    size_t shared_lib_count;
    const char *const *lib_dirs;    /* -L search directories */
    size_t lib_dir_count;
    const char *output_path;
    const char *entry_symbol;       /* default "_start" */
    const char *linker_script;      /* optional -T linker.ld */
    uint64_t stack_size;            /* optional --stack-size for PROVIDE/__stack_top */
    const char *soname;             /* optional DT_SONAME for LINK_SHARED_LIB */
    LinkOutputKind kind;
    uint16_t machine;               /* 0 = infer from input objects (AK_EM_X86_64 or AK_EM_AARCH64) */
    /* Optional debug sections to embed in final ELF */
    const uint8_t *aksum_dbg_buf;
    size_t aksum_dbg_size;
    const Elf64DbgLine *dbg_lines;
    size_t dbg_line_count;
    const Elf64DbgVar *dbg_vars;
    size_t dbg_var_count;
    const char *const *dbg_fn_names;
    const char *const *dbg_fn_files;
    size_t dbg_fn_count;
    const char *dbg_source_file;
} LinkConfig;

bool aksum_link(const LinkConfig *cfg, DiagList *diags);

#endif
