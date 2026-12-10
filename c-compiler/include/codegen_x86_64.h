#ifndef AKSUM_CODEGEN_X86_64_H
#define AKSUM_CODEGEN_X86_64_H

#include "diag.h"
#include "ir.h"
#include <stdbool.h>

bool codegen_x86_64_emit(const IRModule *mod, const char *asm_path, DiagList *diags);

#endif
