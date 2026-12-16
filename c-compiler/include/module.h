#ifndef AKSUM_MODULE_H
#define AKSUM_MODULE_H

#include "ast.h"
#include "diag.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *project_root;
    const char *entry_dir;
    const char *workspace_root;
    const char *std_dir;
    const char * const *extra_dirs;
    size_t extra_dir_count;
    bool no_stdlib;
    bool bare_metal;
} ModuleSearchConfig;

bool module_find_std_dir(const ModuleSearchConfig *cfg, char *out, size_t out_sz);

bool module_resolve_import(const char *from_file,
                           const char *spec,
                           const ModuleSearchConfig *cfg,
                           char *out,
                           size_t out_sz);

void module_merge_ast(ASTNode *dst, ASTNode *src, bool is_root);

ASTNode *module_load_program(const char *entry_path,
                             const ModuleSearchConfig *cfg,
                             DiagList *diags);

#endif
