#ifndef AKSUM_CODEGEN_ELF64_H
#define AKSUM_CODEGEN_ELF64_H

#include "diag.h"
#include "ir.h"
#include <stdbool.h>

bool codegen_elf64_build_executable(const IRModule *mod, const char *exe_path, DiagList *diags);

#endif
