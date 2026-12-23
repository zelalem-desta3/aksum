#ifndef AKSUM_CODEGEN_PE64_H
#define AKSUM_CODEGEN_PE64_H

#include "diag.h"
#include "ir.h"
#include <stdbool.h>

/* Emit a standalone native Windows x64 PE32+ executable (.exe) using the
 * Windows x64 calling convention (RCX/RDX/R8/R9, XMM0-XMM3, 32-byte shadow
 * space, 16-byte stack alignment), real KERNEL32.dll + msvcrt.dll IAT imports,
 * and a real .reloc DIR64 base relocation table for ASLR compatibility.
 */
bool codegen_pe64_emit_exe(const IRModule *mod, const char *out_path, DiagList *diags);

#endif /* AKSUM_CODEGEN_PE64_H */
