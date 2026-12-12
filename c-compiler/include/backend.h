#ifndef AKSUM_BACKEND_H
#define AKSUM_BACKEND_H

#include "diag.h"
#include "ir.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    AK_TARGET_X86_64_LINUX = 0,
    AK_TARGET_LLVM_IR,
    AK_TARGET_AARCH64_EXPERIMENTAL
} AksumTargetArch;

typedef enum {
    AK_PROFILE_DEBUG = 0,
    AK_PROFILE_RELEASE = 1
} AksumBuildProfile;

typedef struct {
    AksumTargetArch target;
    AksumBuildProfile profile;
    int opt_level;
    bool opt_size;
    bool emit_dwarf;
} AksumBackendConfig;

const char *aksum_target_name(AksumTargetArch target);

/* Typed LLVM IR emission backend (--emit-llvm) */
bool codegen_llvm_emit_string(const IRModule *mod, char **out_text, size_t *out_len, DiagList *diags);
bool codegen_llvm_emit_file(const IRModule *mod, const char *out_path, DiagList *diags);

/* Experimental AArch64 ELF64 backend (--emit-arm64-elf-experimental) */
bool codegen_arm64_emit_elf64(const IRModule *mod, const char *out_path, DiagList *diags);

#endif
