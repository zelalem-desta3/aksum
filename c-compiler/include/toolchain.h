#ifndef AKSUM_TOOLCHAIN_H
#define AKSUM_TOOLCHAIN_H

#include "diag.h"
#include <stdbool.h>

bool toolchain_find_exe(const char *name, char *out_buf, size_t out_sz);
bool toolchain_get_self_exe(const char *argv0, char *out_buf, size_t out_sz);
bool toolchain_find_runtime_lib(const char *argv0, char *out_buf, size_t out_sz);

bool toolchain_assemble_and_link(const char *asm_path,
                                 const char *out_exe_path,
                                 const char *runtime_lib_path,
                                 bool keep_asm_copy,
                                 const char *asm_copy_path,
                                 DiagList *diags);

bool toolchain_assemble_s(const char *asm_path, const char *out_obj_path, DiagList *diags);

bool toolchain_run_binary(const char *exe_path, int *out_exit_code, DiagList *diags);
bool toolchain_run_binary_args(const char *exe_path, int argc, char *const user_argv[], int *out_exit_code, DiagList *diags);

bool toolchain_make_temp_dir(char *out_buf, size_t out_sz, DiagList *diags);
void toolchain_cleanup_temp_dir(const char *dir_path, const char *const *files, size_t file_count);

int toolchain_doctor(const char *argv0);

#endif
