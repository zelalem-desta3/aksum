#ifndef AKSUM_BACKEND_H
#define AKSUM_BACKEND_H

#include "codegen_elf64.h"
#include "diag.h"
#include "ir.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    AK_TARGET_X86_64_LINUX = 0,
    AK_TARGET_LLVM_IR,
    AK_TARGET_AARCH64_EXPERIMENTAL,
    AK_TARGET_AARCH64_LINUX
} AksumTargetArch;

typedef enum {
    AK_BACKEND_NATIVE = 0,
    AK_BACKEND_LLVM = 1
} AksumBackendKind;

typedef enum {
    AK_PROFILE_DEBUG = 0,
    AK_PROFILE_RELEASE = 1
} AksumBuildProfile;

typedef struct {
    AksumTargetArch target;
    AksumBackendKind backend;
    AksumBuildProfile profile;
    int opt_level;
    bool opt_size;
    bool emit_dwarf;
} AksumBackendConfig;

typedef struct {
    AksumTargetArch arch;
    const char *canonical_triple;
    const char *llvm_triple;
    const char *llvm_datalayout;
    int pointer_size;
    bool native_supported;
} AksumTargetInfo;

const char *aksum_target_name(AksumTargetArch target);
bool aksum_resolve_target(const char *triple_or_alias, AksumTargetInfo *out);
const char *aksum_backend_name(AksumBackendKind backend);

/* Typed LLVM IR emission and LLVM backend compilation (--emit-llvm / --backend llvm) */
bool codegen_llvm_emit_string(const IRModule *mod, char **out_text, size_t *out_len, DiagList *diags);
bool codegen_llvm_emit_string_for_target(const IRModule *mod, AksumTargetArch target,
                                         char **out_text, size_t *out_len, DiagList *diags);
bool codegen_llvm_emit_file(const IRModule *mod, const char *out_path, DiagList *diags);
bool codegen_llvm_emit_file_for_target(const IRModule *mod, AksumTargetArch target,
                                       const char *out_path, DiagList *diags);
bool codegen_llvm_build(const IRModule *mod, AksumTargetArch target, const char *out_path,
                        bool emit_obj, bool emit_asm, int opt_level, DiagList *diags);

/* Native AArch64 ELF64 backend (--target aarch64-linux-gnu / --emit-arm64-elf-experimental) */
bool codegen_arm64_emit_elf64(const IRModule *mod, const char *out_path, DiagList *diags);
bool codegen_arm64_build_with_opts(const IRModule *mod, const char *out_path,
                                   const CodegenBuildOpts *opts, DiagList *diags);

#endif
