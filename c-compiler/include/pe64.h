#ifndef AKSUM_PE64_H
#define AKSUM_PE64_H

#include "diag.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PE64_IMAGE_BASE        0x0000000140000000ULL
#define PE64_SECTION_ALIGN     0x1000u
#define PE64_FILE_ALIGN        0x0200u
#define PE64_SUBSYSTEM_CUI     3u
#define PE64_SUBSYSTEM_GUI     2u

#define PE64_DLL_CHAR_HIGH_ENTROPY_VA  0x0020u
#define PE64_DLL_CHAR_DYNAMIC_BASE     0x0040u
#define PE64_DLL_CHAR_NX_COMPAT        0x0100u

#define PE64_MAX_DLLS 8
#define PE64_MAX_IMPORTS_PER_DLL 64

typedef struct {
    char name[64];
    char funcs[PE64_MAX_IMPORTS_PER_DLL][64];
    size_t func_count;
    uint32_t ilt_off;   /* offset inside .idata */
    uint32_t iat_off;   /* offset inside .idata */
    uint32_t name_off;  /* offset inside .idata */
    uint32_t hint_off[PE64_MAX_IMPORTS_PER_DLL];
} Pe64ImportDll;

typedef struct {
    uint8_t *text;
    size_t text_len;
    uint8_t *rdata;
    size_t rdata_len;
    uint8_t *data;
    size_t data_len;

    uint32_t entry_text_off; /* offset inside .text */
    uint32_t subsystem;

    Pe64ImportDll dlls[PE64_MAX_DLLS];
    size_t dll_count;

    uint32_t *reloc_rvas;
    size_t reloc_count;
    size_t reloc_cap;

    /* Computed layout RVAs */
    uint32_t text_rva;
    uint32_t rdata_rva;
    uint32_t data_rva;
    uint32_t idata_rva;
    uint32_t reloc_rva;
    uint32_t headers_size;
    uint32_t image_size;

    uint8_t *idata;
    size_t idata_len;
    uint8_t *reloc;
    size_t reloc_len;
} Pe64Image;

void pe64_init(Pe64Image *img);
void pe64_free(Pe64Image *img);

int pe64_add_dll(Pe64Image *img, const char *dll_name);
int pe64_add_import(Pe64Image *img, int dll_idx, const char *func_name);
void pe64_add_reloc_dir64(Pe64Image *img, uint32_t rva);

/* Compute final section RVAs and build .idata & .reloc tables. */
bool pe64_finalize_layout(Pe64Image *img, DiagList *diags);

/* Valid after pe64_finalize_layout(): RVA of the IAT slot (8 bytes) for dll/func. */
uint32_t pe64_iat_slot_rva(const Pe64Image *img, int dll_idx, int func_idx);

/* Serialize complete PE32+ executable image to disk. */
bool pe64_write_file(const Pe64Image *img, const char *out_path, DiagList *diags);

#endif /* AKSUM_PE64_H */
