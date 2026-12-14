#ifndef AKSUM_CODEGEN_ELF64_H
#define AKSUM_CODEGEN_ELF64_H

#include "ast.h"
#include "diag.h"
#include "elf_obj.h"
#include "ir.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    bool freestanding;
    bool bare_metal;      /* true for x86_64-none-elf */
    bool emit_obj;        /* .o ET_REL */
    bool emit_shared;     /* .so ET_DYN */
    bool emit_static_lib; /* .a */
    const char *const *extra_inputs;
    size_t extra_input_count;
    const char *const *shared_libs;
    size_t shared_lib_count;
    const char *const *lib_dirs;
    size_t lib_dir_count;
    const char *soname;
    const char *entry_symbol;
    const char *linker_script;
    uint64_t stack_size;
} CodegenBuildOpts;

bool codegen_elf64_build_executable(const IRModule *mod, const char *exe_path, DiagList *diags);
bool codegen_elf64_build_with_opts(const IRModule *mod, const char *out_path,
                                   const CodegenBuildOpts *opts, DiagList *diags);
bool codegen_elf64_build_module_obj(const IRModule *mod, ElfObj *out_obj,
                                    bool freestanding, DiagList *diags);
bool codegen_elf64_build_module_obj_with_opts(const IRModule *mod, ElfObj *out_obj,
                                              bool freestanding, bool bare_metal, DiagList *diags);
bool codegen_elf64_build_runtime_obj(ElfObj *out_obj, bool include_start, DiagList *diags);
bool codegen_emit_c_header(const ASTNode *program, const char *header_path, DiagList *diags);

#endif
