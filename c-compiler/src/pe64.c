#include "pe64.h"
#include "ak_platform.h"
#include "mem.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t align_up(uint32_t v, uint32_t a) {
    return (v + a - 1u) & ~(a - 1u);
}

static void put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void put_u64(uint8_t *p, uint64_t v) {
    put_u32(p, (uint32_t)(v & 0xFFFFFFFFULL));
    put_u32(p + 4, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}

void pe64_init(Pe64Image *img) {
    if (!img) return;
    memset(img, 0, sizeof(*img));
    img->subsystem = PE64_SUBSYSTEM_CUI;
}

void pe64_free(Pe64Image *img) {
    if (!img) return;
    free(img->reloc_rvas);
    free(img->idata);
    free(img->reloc);
    img->reloc_rvas = NULL;
    img->idata = NULL;
    img->reloc = NULL;
}

int pe64_add_dll(Pe64Image *img, const char *dll_name) {
    if (!img || !dll_name || img->dll_count >= PE64_MAX_DLLS) return -1;
    for (size_t i = 0; i < img->dll_count; i++) {
        if (strcmp(img->dlls[i].name, dll_name) == 0) return (int)i;
    }
    int idx = (int)img->dll_count++;
    memset(&img->dlls[idx], 0, sizeof(img->dlls[idx]));
    snprintf(img->dlls[idx].name, sizeof(img->dlls[idx].name), "%s", dll_name);
    return idx;
}

int pe64_add_import(Pe64Image *img, int dll_idx, const char *func_name) {
    if (!img || dll_idx < 0 || (size_t)dll_idx >= img->dll_count || !func_name) return -1;
    Pe64ImportDll *d = &img->dlls[dll_idx];
    for (size_t i = 0; i < d->func_count; i++) {
        if (strcmp(d->funcs[i], func_name) == 0) return (int)i;
    }
    if (d->func_count >= PE64_MAX_IMPORTS_PER_DLL) return -1;
    int fidx = (int)d->func_count++;
    snprintf(d->funcs[fidx], sizeof(d->funcs[fidx]), "%s", func_name);
    return fidx;
}

void pe64_add_reloc_dir64(Pe64Image *img, uint32_t rva) {
    if (!img) return;
    if (img->reloc_count == img->reloc_cap) {
        size_t ncap = img->reloc_cap == 0 ? 16 : img->reloc_cap * 2;
        img->reloc_rvas = (uint32_t *)ak_realloc(img->reloc_rvas, ncap * sizeof(uint32_t));
        img->reloc_cap = ncap;
    }
    img->reloc_rvas[img->reloc_count++] = rva;
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t ua = *(const uint32_t *)a;
    uint32_t ub = *(const uint32_t *)b;
    return (ua > ub) - (ua < ub);
}

static bool build_idata(Pe64Image *img) {
    /* Layout inside .idata:
     *   [0] Import Directory Table: (dll_count + 1) * 20 bytes
     *   [aligned 8] For each DLL: ILT ((func_count + 1) * 8 bytes)
     *   [aligned 8] For each DLL: IAT ((func_count + 1) * 8 bytes)
     *   [aligned 2] For each DLL: DLL name string (NUL-terminated)
     *   [aligned 2] For each DLL & func: Hint (u16=0) + ASCII func name (NUL-terminated)
     */
    uint32_t off = (uint32_t)((img->dll_count + 1u) * 20u);
    off = align_up(off, 8u);
    for (size_t i = 0; i < img->dll_count; i++) {
        img->dlls[i].ilt_off = off;
        off += (uint32_t)((img->dlls[i].func_count + 1u) * 8u);
    }
    for (size_t i = 0; i < img->dll_count; i++) {
        img->dlls[i].iat_off = off;
        off += (uint32_t)((img->dlls[i].func_count + 1u) * 8u);
    }
    for (size_t i = 0; i < img->dll_count; i++) {
        off = align_up(off, 2u);
        img->dlls[i].name_off = off;
        off += (uint32_t)(strlen(img->dlls[i].name) + 1u);
    }
    for (size_t i = 0; i < img->dll_count; i++) {
        for (size_t f = 0; f < img->dlls[i].func_count; f++) {
            off = align_up(off, 2u);
            img->dlls[i].hint_off[f] = off;
            off += (uint32_t)(2u + strlen(img->dlls[i].funcs[f]) + 1u);
        }
    }
    off = align_up(off, 8u);

    free(img->idata);
    img->idata = (uint8_t *)ak_calloc(1, off);
    img->idata_len = off;

    for (size_t i = 0; i < img->dll_count; i++) {
        Pe64ImportDll *d = &img->dlls[i];
        uint8_t *idt = img->idata + i * 20u;
        put_u32(idt + 0, img->idata_rva + d->ilt_off);  /* OriginalFirstThunk */
        put_u32(idt + 4, 0);                            /* TimeDateStamp */
        put_u32(idt + 8, 0);                            /* ForwarderChain */
        put_u32(idt + 12, img->idata_rva + d->name_off);/* Name */
        put_u32(idt + 16, img->idata_rva + d->iat_off); /* FirstThunk (IAT) */

        memcpy(img->idata + d->name_off, d->name, strlen(d->name) + 1u);
        for (size_t f = 0; f < d->func_count; f++) {
            uint32_t hn_rva = img->idata_rva + d->hint_off[f];
            put_u64(img->idata + d->ilt_off + f * 8u, (uint64_t)hn_rva);
            put_u64(img->idata + d->iat_off + f * 8u, (uint64_t)hn_rva);
            put_u16(img->idata + d->hint_off[f], 0);
            memcpy(img->idata + d->hint_off[f] + 2u, d->funcs[f], strlen(d->funcs[f]) + 1u);
        }
    }
    return true;
}

static bool build_reloc(Pe64Image *img) {
    free(img->reloc);
    img->reloc = NULL;
    img->reloc_len = 0;
    if (img->reloc_count == 0) return true;

    qsort(img->reloc_rvas, img->reloc_count, sizeof(uint32_t), cmp_u32);

    size_t cap = 64 + img->reloc_count * 4u;
    uint8_t *buf = (uint8_t *)ak_calloc(1, cap);
    size_t pos = 0;

    size_t i = 0;
    while (i < img->reloc_count) {
        uint32_t page = img->reloc_rvas[i] & ~0xFFFu;
        size_t j = i;
        while (j < img->reloc_count && (img->reloc_rvas[j] & ~0xFFFu) == page) {
            j++;
        }
        size_t count = j - i;
        size_t padded = (count & 1u) ? (count + 1u) : count;
        uint32_t block_sz = (uint32_t)(8u + padded * 2u);
        if (pos + block_sz > cap) {
            cap = (pos + block_sz) * 2u;
            buf = (uint8_t *)ak_realloc(buf, cap);
            memset(buf + pos, 0, cap - pos);
        }
        put_u32(buf + pos + 0, page);
        put_u32(buf + pos + 4, block_sz);
        for (size_t k = 0; k < count; k++) {
            uint16_t entry = (uint16_t)((10u << 12) | (img->reloc_rvas[i + k] & 0xFFFu)); /* IMAGE_REL_BASED_DIR64 */
            put_u16(buf + pos + 8u + k * 2u, entry);
        }
        if (padded > count) {
            put_u16(buf + pos + 8u + count * 2u, 0); /* IMAGE_REL_BASED_ABSOLUTE pad */
        }
        pos += block_sz;
        i = j;
    }
    img->reloc = buf;
    img->reloc_len = pos;
    return true;
}

bool pe64_finalize_layout(Pe64Image *img, DiagList *diags) {
    (void)diags;
    if (!img) return false;
    /* 5 sections: .text, .rdata, .data, .idata, .reloc */
    const uint32_t num_sections = 5u;
    /* DOS(128) + PE(4) + COFF(20) + OptHdr64(240) + 5*SecHdr(40) = 592 -> 0x400 */
    uint32_t hdr_raw = 0x80u + 4u + 20u + 240u + num_sections * 40u;
    img->headers_size = align_up(hdr_raw, PE64_FILE_ALIGN);

    uint32_t rva = PE64_SECTION_ALIGN;
    img->text_rva = rva;
    rva += align_up((uint32_t)(img->text_len ? img->text_len : 16u), PE64_SECTION_ALIGN);

    img->rdata_rva = rva;
    rva += align_up((uint32_t)(img->rdata_len ? img->rdata_len : 16u), PE64_SECTION_ALIGN);

    img->data_rva = rva;
    rva += align_up((uint32_t)(img->data_len ? img->data_len : 16u), PE64_SECTION_ALIGN);

    img->idata_rva = rva;
    build_idata(img);
    rva += align_up((uint32_t)(img->idata_len ? img->idata_len : 16u), PE64_SECTION_ALIGN);

    img->reloc_rva = rva;
    build_reloc(img);
    rva += align_up((uint32_t)(img->reloc_len ? img->reloc_len : 16u), PE64_SECTION_ALIGN);

    img->image_size = rva;
    return true;
}

uint32_t pe64_iat_slot_rva(const Pe64Image *img, int dll_idx, int func_idx) {
    if (!img || dll_idx < 0 || (size_t)dll_idx >= img->dll_count) return 0;
    const Pe64ImportDll *d = &img->dlls[dll_idx];
    if (func_idx < 0 || (size_t)func_idx >= d->func_count) return 0;
    return img->idata_rva + d->iat_off + (uint32_t)(func_idx * 8u);
}

static void write_section_hdr(uint8_t *p, const char *name, uint32_t vsize, uint32_t rva,
                              uint32_t raw_size, uint32_t raw_ptr, uint32_t chars) {
    memset(p, 0, 40);
    size_t n = strlen(name);
    if (n > 8) n = 8;
    memcpy(p, name, n);
    put_u32(p + 8, vsize);
    put_u32(p + 12, rva);
    put_u32(p + 16, raw_size);
    put_u32(p + 20, raw_ptr);
    put_u32(p + 36, chars);
}

bool pe64_write_file(const Pe64Image *img, const char *out_path, DiagList *diags) {
    if (!img || !out_path) return false;

    uint32_t text_raw_sz  = align_up((uint32_t)(img->text_len ? img->text_len : 16u), PE64_FILE_ALIGN);
    uint32_t rdata_raw_sz = align_up((uint32_t)(img->rdata_len ? img->rdata_len : 16u), PE64_FILE_ALIGN);
    uint32_t data_raw_sz  = align_up((uint32_t)(img->data_len ? img->data_len : 16u), PE64_FILE_ALIGN);
    uint32_t idata_raw_sz = align_up((uint32_t)(img->idata_len ? img->idata_len : 16u), PE64_FILE_ALIGN);
    uint32_t reloc_raw_sz = align_up((uint32_t)(img->reloc_len ? img->reloc_len : 16u), PE64_FILE_ALIGN);

    uint32_t text_ptr  = img->headers_size;
    uint32_t rdata_ptr = text_ptr + text_raw_sz;
    uint32_t data_ptr  = rdata_ptr + rdata_raw_sz;
    uint32_t idata_ptr = data_ptr + data_raw_sz;
    uint32_t reloc_ptr = idata_ptr + idata_raw_sz;
    uint32_t total_sz  = reloc_ptr + reloc_raw_sz;

    uint8_t *file_buf = (uint8_t *)ak_calloc(1, total_sz);

    /* DOS header (MZ) with minimal DOS stub message */
    file_buf[0] = 'M';
    file_buf[1] = 'Z';
    put_u16(file_buf + 2, 0x0090);
    put_u16(file_buf + 4, 0x0003);
    put_u16(file_buf + 8, 0x0004);
    put_u16(file_buf + 10, 0x0000);
    put_u16(file_buf + 12, 0xFFFF);
    put_u16(file_buf + 16, 0x00B8);
    put_u16(file_buf + 24, 0x0040);
    put_u32(file_buf + 0x3C, 0x80u); /* e_lfanew -> PE signature */

    /* Minimal 16-bit DOS exit stub */
    static const uint8_t dos_stub[] = {
        0x0E, 0x1F, 0xBA, 0x0E, 0x00, 0xB4, 0x09, 0xCD, 0x21, 0xB8, 0x01, 0x4C, 0xCD, 0x21,
        'T','h','i','s',' ','p','r','o','g','r','a','m',' ','c','a','n','n','o','t',' ',
        'b','e',' ','r','u','n',' ','i','n',' ','D','O','S',' ','m','o','d','e','.','\r','\n','$'
    };
    memcpy(file_buf + 0x40, dos_stub, sizeof(dos_stub));

    /* PE\0\0 signature */
    uint8_t *pe = file_buf + 0x80;
    pe[0] = 'P'; pe[1] = 'E'; pe[2] = 0; pe[3] = 0;

    /* COFF File Header (20 bytes) */
    uint8_t *coff = pe + 4;
    put_u16(coff + 0, 0x8664u); /* IMAGE_FILE_MACHINE_AMD64 */
    put_u16(coff + 2, 5u);      /* NumberOfSections */
    put_u32(coff + 4, 0u);      /* TimeDateStamp (reproducible = 0) */
    put_u32(coff + 8, 0u);      /* PointerToSymbolTable */
    put_u32(coff + 12, 0u);     /* NumberOfSymbols */
    put_u16(coff + 16, 240u);   /* SizeOfOptionalHeader (PE32+) */
    put_u16(coff + 18, 0x0022u);/* EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE */

    /* Optional Header PE32+ (240 bytes) */
    uint8_t *opt = coff + 20;
    put_u16(opt + 0, 0x020Bu);  /* PE32+ */
    opt[2] = 14; opt[3] = 0;    /* Linker version */
    put_u32(opt + 4, text_raw_sz);
    put_u32(opt + 8, rdata_raw_sz + data_raw_sz + idata_raw_sz);
    put_u32(opt + 12, 0u);
    put_u32(opt + 16, img->text_rva + img->entry_text_off); /* AddressOfEntryPoint */
    put_u32(opt + 20, img->text_rva);                       /* BaseOfCode */
    put_u64(opt + 24, PE64_IMAGE_BASE);                     /* ImageBase */
    put_u32(opt + 32, PE64_SECTION_ALIGN);
    put_u32(opt + 36, PE64_FILE_ALIGN);
    put_u16(opt + 40, 6u);      /* MajorOperatingSystemVersion (Vista/Win10) */
    put_u16(opt + 42, 0u);
    put_u16(opt + 44, 0u);
    put_u16(opt + 46, 0u);
    put_u16(opt + 48, 6u);      /* MajorSubsystemVersion */
    put_u16(opt + 50, 0u);
    put_u32(opt + 52, 0u);
    put_u32(opt + 56, img->image_size);
    put_u32(opt + 60, img->headers_size);
    put_u32(opt + 64, 0u);      /* CheckSum */
    put_u16(opt + 68, (uint16_t)img->subsystem);
    put_u16(opt + 70, PE64_DLL_CHAR_HIGH_ENTROPY_VA | PE64_DLL_CHAR_DYNAMIC_BASE | PE64_DLL_CHAR_NX_COMPAT);
    put_u64(opt + 72, 0x00200000ULL); /* SizeOfStackReserve (2 MiB) */
    put_u64(opt + 80, 0x00020000ULL); /* SizeOfStackCommit (128 KiB) */
    put_u64(opt + 88, 0x00200000ULL); /* SizeOfHeapReserve (2 MiB) */
    put_u64(opt + 96, 0x00020000ULL); /* SizeOfHeapCommit (128 KiB) */
    put_u32(opt + 104, 0u);           /* LoaderFlags */
    put_u32(opt + 108, 16u);          /* NumberOfRvaAndSizes */

    /* Data Directories (start at opt + 112) */
    /* [1] Import Directory Table */
    put_u32(opt + 112 + 1 * 8 + 0, img->idata_rva);
    put_u32(opt + 112 + 1 * 8 + 4, (uint32_t)((img->dll_count + 1u) * 20u));
    /* [5] Base Relocation Table */
    if (img->reloc_len > 0) {
        put_u32(opt + 112 + 5 * 8 + 0, img->reloc_rva);
        put_u32(opt + 112 + 5 * 8 + 4, (uint32_t)img->reloc_len);
    }
    /* [12] IAT */
    if (img->dll_count > 0) {
        uint32_t first_iat = img->dlls[0].iat_off;
        uint32_t last_end = first_iat;
        for (size_t i = 0; i < img->dll_count; i++) {
            uint32_t e = img->dlls[i].iat_off + (uint32_t)((img->dlls[i].func_count + 1u) * 8u);
            if (e > last_end) last_end = e;
        }
        put_u32(opt + 112 + 12 * 8 + 0, img->idata_rva + first_iat);
        put_u32(opt + 112 + 12 * 8 + 4, last_end - first_iat);
    }

    /* Section headers (start at opt + 240) */
    uint8_t *sh = opt + 240;
    write_section_hdr(sh + 0 * 40, ".text",
                      (uint32_t)(img->text_len ? img->text_len : 16u), img->text_rva,
                      text_raw_sz, text_ptr, 0x60000020u);  /* CODE | EXECUTE | READ */
    write_section_hdr(sh + 1 * 40, ".rdata",
                      (uint32_t)(img->rdata_len ? img->rdata_len : 16u), img->rdata_rva,
                      rdata_raw_sz, rdata_ptr, 0x40000040u);/* INITIALIZED_DATA | READ */
    write_section_hdr(sh + 2 * 40, ".data",
                      (uint32_t)(img->data_len ? img->data_len : 16u), img->data_rva,
                      data_raw_sz, data_ptr, 0xC0000040u);  /* INITIALIZED_DATA | READ | WRITE */
    write_section_hdr(sh + 3 * 40, ".idata",
                      (uint32_t)(img->idata_len ? img->idata_len : 16u), img->idata_rva,
                      idata_raw_sz, idata_ptr, 0xC0000040u);/* INITIALIZED_DATA | READ | WRITE */
    write_section_hdr(sh + 4 * 40, ".reloc",
                      (uint32_t)(img->reloc_len ? img->reloc_len : 16u), img->reloc_rva,
                      reloc_raw_sz, reloc_ptr, 0x42000040u);/* INITIALIZED_DATA | DISCARDABLE | READ */

    if (img->text && img->text_len) memcpy(file_buf + text_ptr, img->text, img->text_len);
    if (img->rdata && img->rdata_len) memcpy(file_buf + rdata_ptr, img->rdata, img->rdata_len);
    if (img->data && img->data_len) memcpy(file_buf + data_ptr, img->data, img->data_len);
    if (img->idata && img->idata_len) memcpy(file_buf + idata_ptr, img->idata, img->idata_len);
    if (img->reloc && img->reloc_len) memcpy(file_buf + reloc_ptr, img->reloc, img->reloc_len);

    FILE *f = fopen(out_path, "wb");
    if (!f) {
        free(file_buf);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot write PE32+ executable '%s': %s", out_path, strerror(errno));
        return false;
    }
    size_t written = fwrite(file_buf, 1, total_sz, f);
    fclose(f);
    free(file_buf);
    if (written != total_sz) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Short write while emitting PE32+ executable '%s'", out_path);
        return false;
    }
    return true;
}
