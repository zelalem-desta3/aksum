#ifndef AKSUM_OS_CMD_H
#define AKSUM_OS_CMD_H

#include "diag.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t entry_vaddr;
    uint16_t machine;
    uint16_t elf_type;
    uint16_t phnum;
    uint16_t shnum;
    bool has_limine_section;
    bool higher_half_entry;
    uint64_t file_size;
} OsKernelElfInfo;

bool os_verify_kernel_elf(const char *elf_path, OsKernelElfInfo *out_info, DiagList *diags);
bool os_build_iso9660_image(const char *kernel_elf_path,
                            const char *limine_conf_path,
                            const char *out_iso_path,
                            DiagList *diags);
bool os_verify_iso9660(const char *iso_path, DiagList *diags);

int os_cmd_dispatch(int argc, char **argv);

#endif
