#ifndef AKSUM_BACKEND_H
#define AKSUM_BACKEND_H

#include "codegen_elf64.h"
#include "diag.h"
#include "elf_obj.h"
#include "ir.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    AK_TARGET_X86_64_LINUX = 0,
    AK_TARGET_LLVM_IR,
    AK_TARGET_AARCH64_EXPERIMENTAL,
    AK_TARGET_AARCH64_LINUX,
    AK_TARGET_WASM32_WASI,
    AK_TARGET_WASM32,
    AK_TARGET_X86_64_NONE_ELF,
    AK_TARGET_X86_64_AKSUM_OS,
    AK_TARGET_X86_64_WINDOWS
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

typedef struct {
    const IRModule *mod;
    AksumTargetArch target;
    AksumBackendKind backend;
    const char *out_path;
    bool emit_llvm;
    bool emit_asm;
    bool run_after_build;
    int opt_level;
    const CodegenBuildOpts *build_opts;
} AksumBackendCompileRequest;

typedef struct AksumBackendOps {
    const char *name;
    bool (*emit_ir_text)(const IRModule *mod, AksumTargetArch target, const char *out_path, DiagList *diags);
    bool (*emit_asm)(const IRModule *mod, AksumTargetArch target, const char *out_path, DiagList *diags);
    bool (*build_artifact)(const AksumBackendCompileRequest *req, DiagList *diags);
} AksumBackendOps;

const char *aksum_target_name(AksumTargetArch target);
bool aksum_resolve_target(const char *triple_or_alias, AksumTargetInfo *out);
const char *aksum_backend_name(AksumBackendKind backend);
const AksumBackendOps *aksum_get_backend_ops(AksumBackendKind backend, AksumTargetArch target);
bool aksum_backend_compile(const AksumBackendCompileRequest *req, DiagList *diags);

/* Typed SSA LLVM IR emission and LLVM backend compilation (--emit-llvm / --backend llvm) */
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
bool codegen_arm64_build_module_obj(const IRModule *mod, ElfObj *out_obj, bool freestanding, DiagList *diags);
bool codegen_arm64_build_runtime_obj(ElfObj *out_obj, bool emit_start, DiagList *diags);

#endif
