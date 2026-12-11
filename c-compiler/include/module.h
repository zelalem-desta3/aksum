#ifndef AKSUM_MODULE_H
#define AKSUM_MODULE_H

#include "ast.h"
#include "diag.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *project_root;
    const char *std_dir;
    const char * const *extra_dirs;
    size_t extra_dir_count;
} ModuleSearchConfig;

bool module_find_std_dir(const ModuleSearchConfig *cfg, char *out, size_t out_sz);

ASTNode *module_load_program(const char *entry_path,
                             const ModuleSearchConfig *cfg,
                             DiagList *diags);

#endif
