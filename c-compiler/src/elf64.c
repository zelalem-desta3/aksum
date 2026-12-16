#define _POSIX_C_SOURCE 200809L
#include "elf64.h"
#include "mem.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr_Raw;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr_Raw;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} Elf64_Shdr_Raw;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} Elf64_Sym_Raw;

static size_t align_up(size_t val, size_t align) {
    return (val + align - 1) / align * align;
}

void elf64_compute_layout(size_t text_size,
                          size_t rodata_size,
                          size_t data_size,
                          uint64_t *out_text_vaddr,
                          uint64_t *out_rodata_vaddr,
                          uint64_t *out_data_vaddr) {
    (void)data_size;
    size_t text_off = 0x1000u;
    size_t rodata_off = align_up(text_off + text_size, 16u);
    size_t rx_end = rodata_off + rodata_size;
    size_t rw_off = align_up(rx_end, ELF64_PAGE_SIZE);
    if (rw_off == text_off) rw_off += ELF64_PAGE_SIZE;

    if (out_text_vaddr) *out_text_vaddr = ELF64_BASE_VADDR + text_off;
    if (out_rodata_vaddr) *out_rodata_vaddr = ELF64_BASE_VADDR + rodata_off;
    if (out_data_vaddr) *out_data_vaddr = ELF64_BASE_VADDR + rw_off;
}

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} ByteVec;

static void bv_append(ByteVec *v, const void *data, size_t n) {
    if (n == 0) return;
    if (v->len + n > v->cap) {
        size_t nc = (v->cap == 0 ? 512 : v->cap * 2);
        while (nc < v->len + n) nc *= 2;
        v->buf = (uint8_t *)ak_realloc(v->buf, nc);
        v->cap = nc;
    }
    memcpy(v->buf + v->len, data, n);
    v->len += n;
}

static uint32_t bv_add_str(ByteVec *v, const char *s) {
    uint32_t off = (uint32_t)v->len;
    bv_append(v, s ? s : "", (s ? strlen(s) : 0) + 1);
    return off;
}

static void bv_add_u8(ByteVec *v, uint8_t b) { bv_append(v, &b, 1); }
static void bv_add_u16(ByteVec *v, uint16_t w) { bv_append(v, &w, 2); }
static void bv_add_u32(ByteVec *v, uint32_t d) { bv_append(v, &d, 4); }
static void bv_add_u64(ByteVec *v, uint64_t q) { bv_append(v, &q, 8); }

static void bv_add_uleb128(ByteVec *v, uint64_t val) {
    do {
        uint8_t byte = (uint8_t)(val & 0x7Fu);
        val >>= 7;
        if (val != 0) byte |= 0x80u;
        bv_add_u8(v, byte);
    } while (val != 0);
}

static void bv_add_sleb128(ByteVec *v, int64_t val) {
    bool more = true;
    while (more) {
        uint8_t byte = (uint8_t)(val & 0x7Fu);
        val >>= 7;
        bool sign_bit = (byte & 0x40u) != 0;
        if ((val == 0 && !sign_bit) || (val == -1 && sign_bit)) {
            more = false;
        } else {
            byte |= 0x80u;
        }
        bv_add_u8(v, byte);
    }
}

static uint8_t x64_reg_to_dwarf(uint8_t x64_reg) {
    static const uint8_t map[16] = {
        0, 2, 1, 3, 7, 6, 4, 5, /* RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI */
        8, 9, 10, 11, 12, 13, 14, 15
    };
    return x64_reg < 16 ? map[x64_reg] : x64_reg;
}

static uint32_t emit_dwarf_base_type(ByteVec *dbg_info, uint8_t byte_sz, uint8_t encoding, uint32_t name_str_off) {
    uint32_t off = (uint32_t)dbg_info->len;
    bv_add_uleb128(dbg_info, 2); /* abbrev 2: DW_TAG_base_type */
    bv_add_u8(dbg_info, byte_sz);
    bv_add_u8(dbg_info, encoding);
    bv_add_u32(dbg_info, name_str_off);
    return off;
}

static void build_dwarf4_sections(const Elf64ImageSpec *spec,
                                  ByteVec *dbg_str,
                                  ByteVec *dbg_abbrev,
                                  ByteVec *dbg_info,
                                  ByteVec *dbg_line) {
    const char *raw_src = (spec->source_file && spec->source_file[0]) ? spec->source_file : "aksum_program.ak";
    const char *sl = strrchr(raw_src, '/');
    char dir_buf[1024] = ".";
    const char *base_name = raw_src;
    bool has_dir = false;
    if (sl) {
        size_t dl = (size_t)(sl - raw_src);
        if (dl == 0) {
            snprintf(dir_buf, sizeof(dir_buf), "/");
        } else {
            if (dl >= sizeof(dir_buf)) dl = sizeof(dir_buf) - 1;
            memcpy(dir_buf, raw_src, dl);
            dir_buf[dl] = '\0';
        }
        base_name = (sl[1] != '\0') ? (sl + 1) : raw_src;
        has_dir = true;
    }

    uint32_t s_prod = bv_add_str(dbg_str, "AKSUM Native 2.2 (x86_64-linux)");
    uint32_t s_unit = bv_add_str(dbg_str, base_name);
    uint32_t s_dir = bv_add_str(dbg_str, dir_buf);
    uint32_t s_i64 = bv_add_str(dbg_str, "i64");
    uint32_t s_i32 = bv_add_str(dbg_str, "i32");
    uint32_t s_u64 = bv_add_str(dbg_str, "u64");
    uint32_t s_f64 = bv_add_str(dbg_str, "f64");
    uint32_t s_f32 = bv_add_str(dbg_str, "f32");
    uint32_t s_bool = bv_add_str(dbg_str, "bool");
    uint32_t s_str = bv_add_str(dbg_str, "str");
    uint32_t s_ptr = bv_add_str(dbg_str, "ptr");

    /* .debug_abbrev */
    /* 1: DW_TAG_compile_unit (0x11), children=1 */
    bv_add_uleb128(dbg_abbrev, 1);
    bv_add_uleb128(dbg_abbrev, 0x11);
    bv_add_u8(dbg_abbrev, 1);
    bv_add_uleb128(dbg_abbrev, 0x25); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_producer, strp */
    bv_add_uleb128(dbg_abbrev, 0x13); bv_add_uleb128(dbg_abbrev, 0x05); /* DW_AT_language, data2 */
    bv_add_uleb128(dbg_abbrev, 0x03); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_name, strp */
    bv_add_uleb128(dbg_abbrev, 0x1b); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_comp_dir, strp */
    bv_add_uleb128(dbg_abbrev, 0x10); bv_add_uleb128(dbg_abbrev, 0x17); /* DW_AT_stmt_list, sec_offset */
    bv_add_uleb128(dbg_abbrev, 0x11); bv_add_uleb128(dbg_abbrev, 0x01); /* DW_AT_low_pc, addr */
    bv_add_uleb128(dbg_abbrev, 0x12); bv_add_uleb128(dbg_abbrev, 0x07); /* DW_AT_high_pc, data8 */
    bv_add_u8(dbg_abbrev, 0); bv_add_u8(dbg_abbrev, 0);

    /* 2: DW_TAG_base_type (0x24), children=0 */
    bv_add_uleb128(dbg_abbrev, 2);
    bv_add_uleb128(dbg_abbrev, 0x24);
    bv_add_u8(dbg_abbrev, 0);
    bv_add_uleb128(dbg_abbrev, 0x0b); bv_add_uleb128(dbg_abbrev, 0x0b); /* DW_AT_byte_size, data1 */
    bv_add_uleb128(dbg_abbrev, 0x3e); bv_add_uleb128(dbg_abbrev, 0x0b); /* DW_AT_encoding, data1 */
    bv_add_uleb128(dbg_abbrev, 0x03); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_name, strp */
    bv_add_u8(dbg_abbrev, 0); bv_add_u8(dbg_abbrev, 0);

    /* 3: DW_TAG_subprogram (0x2e), children=1 */
    bv_add_uleb128(dbg_abbrev, 3);
    bv_add_uleb128(dbg_abbrev, 0x2e);
    bv_add_u8(dbg_abbrev, 1);
    bv_add_uleb128(dbg_abbrev, 0x03); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_name, strp */
    bv_add_uleb128(dbg_abbrev, 0x11); bv_add_uleb128(dbg_abbrev, 0x01); /* DW_AT_low_pc, addr */
    bv_add_uleb128(dbg_abbrev, 0x12); bv_add_uleb128(dbg_abbrev, 0x07); /* DW_AT_high_pc, data8 */
    bv_add_uleb128(dbg_abbrev, 0x40); bv_add_uleb128(dbg_abbrev, 0x18); /* DW_AT_frame_base, exprloc */
    bv_add_u8(dbg_abbrev, 0); bv_add_u8(dbg_abbrev, 0);

    /* 4: DW_TAG_variable (0x34), children=0 */
    bv_add_uleb128(dbg_abbrev, 4);
    bv_add_uleb128(dbg_abbrev, 0x34);
    bv_add_u8(dbg_abbrev, 0);
    bv_add_uleb128(dbg_abbrev, 0x03); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_name, strp */
    bv_add_uleb128(dbg_abbrev, 0x49); bv_add_uleb128(dbg_abbrev, 0x13); /* DW_AT_type, ref4 */
    bv_add_uleb128(dbg_abbrev, 0x02); bv_add_uleb128(dbg_abbrev, 0x18); /* DW_AT_location, exprloc */
    bv_add_u8(dbg_abbrev, 0); bv_add_u8(dbg_abbrev, 0);

    /* 5: DW_TAG_formal_parameter (0x05), children=0 */
    bv_add_uleb128(dbg_abbrev, 5);
    bv_add_uleb128(dbg_abbrev, 0x05);
    bv_add_u8(dbg_abbrev, 0);
    bv_add_uleb128(dbg_abbrev, 0x03); bv_add_uleb128(dbg_abbrev, 0x0e); /* DW_AT_name, strp */
    bv_add_uleb128(dbg_abbrev, 0x49); bv_add_uleb128(dbg_abbrev, 0x13); /* DW_AT_type, ref4 */
    bv_add_uleb128(dbg_abbrev, 0x02); bv_add_uleb128(dbg_abbrev, 0x18); /* DW_AT_location, exprloc */
    bv_add_u8(dbg_abbrev, 0); bv_add_u8(dbg_abbrev, 0);

    bv_add_u8(dbg_abbrev, 0); /* end of abbrev table */

    /* .debug_info (DWARF-4 32-bit unit) */
    bv_add_u32(dbg_info, 0); /* unit_length placeholder */
    bv_add_u16(dbg_info, 4); /* DWARF version 4 */
    bv_add_u32(dbg_info, 0); /* debug_abbrev_offset */
    bv_add_u8(dbg_info, 8);  /* address_size */

    bv_add_uleb128(dbg_info, 1); /* CU DIE */
    bv_add_u32(dbg_info, s_prod);
    bv_add_u16(dbg_info, 0x000c); /* DW_LANG_C99 */
    bv_add_u32(dbg_info, s_unit);
    bv_add_u32(dbg_info, s_dir);
    bv_add_u32(dbg_info, 0);      /* stmt_list */
    bv_add_u64(dbg_info, spec->text_vaddr);
    bv_add_u64(dbg_info, (uint64_t)spec->text_size);

    uint32_t i64_type_off = emit_dwarf_base_type(dbg_info, 8, 5, s_i64);   /* DW_ATE_signed */
    uint32_t i32_type_off = emit_dwarf_base_type(dbg_info, 4, 5, s_i32);   /* DW_ATE_signed */
    uint32_t u64_type_off = emit_dwarf_base_type(dbg_info, 8, 7, s_u64);   /* DW_ATE_unsigned */
    uint32_t f64_type_off = emit_dwarf_base_type(dbg_info, 8, 4, s_f64);   /* DW_ATE_float */
    uint32_t f32_type_off = emit_dwarf_base_type(dbg_info, 4, 4, s_f32);   /* DW_ATE_float */
    uint32_t bool_type_off = emit_dwarf_base_type(dbg_info, 1, 2, s_bool); /* DW_ATE_boolean */
    uint32_t str_type_off = emit_dwarf_base_type(dbg_info, 8, 1, s_str);   /* DW_ATE_address */
    uint32_t ptr_type_off = emit_dwarf_base_type(dbg_info, 8, 1, s_ptr);   /* DW_ATE_address */

    for (size_t i = 0; i < spec->sym_count; i++) {
        uint32_t fn_str = bv_add_str(dbg_str, spec->syms[i].name ? spec->syms[i].name : "");
        uint64_t fn_sz = spec->syms[i].size > 0 ? spec->syms[i].size : 1;
        bv_add_uleb128(dbg_info, 3); /* subprogram */
        bv_add_u32(dbg_info, fn_str);
        bv_add_u64(dbg_info, spec->syms[i].vaddr);
        bv_add_u64(dbg_info, fn_sz);
        bv_add_uleb128(dbg_info, 1);
        bv_add_u8(dbg_info, 0x56); /* DW_OP_reg6 (RBP) */

        if (i >= 1) {
            uint32_t fn_idx = (uint32_t)(i - 1);
            for (size_t v = 0; v < spec->dbg_var_count; v++) {
                const Elf64DbgVar *vr = &spec->dbg_vars[v];
                if (vr->fn_index != fn_idx || !vr->name || !vr->name[0]) continue;
                uint32_t v_str = bv_add_str(dbg_str, vr->name);
                uint32_t ty_off = i64_type_off;
                switch (vr->ir_type) {
                    case 1: case 2: case 3: ty_off = i32_type_off; break; /* I8/I16/I32 */
                    case 5: case 6: case 7: case 8: ty_off = u64_type_off; break; /* U8..U64 */
                    case 9: ty_off = f32_type_off; break; /* F32 */
                    case 10: ty_off = f64_type_off; break; /* F64 */
                    case 11: ty_off = bool_type_off; break; /* BOOL */
                    case 13: ty_off = str_type_off; break; /* STR */
                    case 14: case 15: case 16: ty_off = ptr_type_off; break; /* ARRAY/STRUCT/PTR */
                    default: ty_off = i64_type_off; break;
                }
                bv_add_uleb128(dbg_info, vr->is_param ? 5 : 4); /* formal_parameter or variable */
                bv_add_u32(dbg_info, v_str);
                bv_add_u32(dbg_info, ty_off);
                if ((vr->type_id & 0x100u) != 0 && (vr->type_id & 0xFFu) <= 31u) {
                    uint8_t dreg = x64_reg_to_dwarf((uint8_t)(vr->type_id & 0xFFu));
                    bv_add_uleb128(dbg_info, 1);
                    bv_add_u8(dbg_info, (uint8_t)(0x50u + dreg)); /* DW_OP_regN */
                } else {
                    ByteVec expr = {0};
                    bv_add_u8(&expr, 0x91); /* DW_OP_fbreg */
                    bv_add_sleb128(&expr, (int64_t)vr->rbp_offset);
                    bv_add_uleb128(dbg_info, expr.len);
                    bv_append(dbg_info, expr.buf, expr.len);
                    free(expr.buf);
                }
            }
        }
        bv_add_u8(dbg_info, 0); /* end subprogram children */
    }
    bv_add_u8(dbg_info, 0); /* end CU children */
    uint32_t info_len = (uint32_t)(dbg_info->len - 4);
    memcpy(dbg_info->buf, &info_len, 4);

    /* .debug_line (DWARF-4 Line Program) */
    bv_add_u32(dbg_line, 0); /* unit_length placeholder */
    bv_add_u16(dbg_line, 4); /* version 4 */
    bv_add_u32(dbg_line, 0); /* header_length placeholder */
    bv_add_u8(dbg_line, 1);  /* minimum_instruction_length */
    bv_add_u8(dbg_line, 1);  /* maximum_operations_per_instruction (DWARF-4) */
    bv_add_u8(dbg_line, 1);  /* default_is_stmt */
    bv_add_u8(dbg_line, (uint8_t)(int8_t)-5); /* line_base */
    bv_add_u8(dbg_line, 14); /* line_range */
    bv_add_u8(dbg_line, 13); /* opcode_base */
    static const uint8_t std_lens[12] = {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1};
    bv_append(dbg_line, std_lens, sizeof(std_lens));
    if (has_dir) {
        bv_append(dbg_line, dir_buf, strlen(dir_buf) + 1);
    }
    bv_add_u8(dbg_line, 0); /* end include_directories */
    bv_append(dbg_line, base_name, strlen(base_name) + 1);
    bv_add_uleb128(dbg_line, has_dir ? 1 : 0); /* dir index */
    bv_add_uleb128(dbg_line, 0); /* mtime */
    bv_add_uleb128(dbg_line, 0); /* file size */
    bv_add_u8(dbg_line, 0);      /* end file_names */
    uint32_t line_hdr_len = (uint32_t)(dbg_line->len - 10);
    memcpy(dbg_line->buf + 6, &line_hdr_len, 4);

    uint64_t cur_addr = 0;
    int64_t cur_line = 1;
    bool have_addr = false;
    for (size_t i = 0; i < spec->dbg_line_count; i++) {
        uint64_t addr = spec->dbg_lines[i].vaddr;
        int64_t line = spec->dbg_lines[i].line > 0 ? (int64_t)spec->dbg_lines[i].line : 1;
        uint32_t col = spec->dbg_lines[i].column > 0 ? spec->dbg_lines[i].column : 1;
        if (!have_addr || addr < cur_addr) {
            bv_add_u8(dbg_line, 0x00);
            bv_add_uleb128(dbg_line, 9);
            bv_add_u8(dbg_line, 0x02); /* DW_LNE_set_address */
            bv_add_u64(dbg_line, addr);
            cur_addr = addr;
            have_addr = true;
        } else if (addr > cur_addr) {
            bv_add_u8(dbg_line, 0x02); /* DW_LNS_advance_pc */
            bv_add_uleb128(dbg_line, addr - cur_addr);
            cur_addr = addr;
        }
        bv_add_u8(dbg_line, 0x05); /* DW_LNS_set_column */
        bv_add_uleb128(dbg_line, col);
        if (line != cur_line) {
            bv_add_u8(dbg_line, 0x03); /* DW_LNS_advance_line */
            bv_add_sleb128(dbg_line, line - cur_line);
            cur_line = line;
        }
        bv_add_u8(dbg_line, 0x01); /* DW_LNS_copy */
    }
    uint64_t end_addr = spec->text_vaddr + spec->text_size;
    if (!have_addr) {
        bv_add_u8(dbg_line, 0x00);
        bv_add_uleb128(dbg_line, 9);
        bv_add_u8(dbg_line, 0x02);
        bv_add_u64(dbg_line, end_addr);
    } else if (end_addr > cur_addr) {
        bv_add_u8(dbg_line, 0x02);
        bv_add_uleb128(dbg_line, end_addr - cur_addr);
    }
    bv_add_u8(dbg_line, 0x00);
    bv_add_uleb128(dbg_line, 1);
    bv_add_u8(dbg_line, 0x01); /* DW_LNE_end_sequence */

    uint32_t line_len = (uint32_t)(dbg_line->len - 4);
    memcpy(dbg_line->buf, &line_len, 4);
}

void elf64_build_dwarf4_sections(const Elf64ImageSpec *spec,
                                 uint8_t **out_dbg_str, size_t *out_dbg_str_len,
                                 uint8_t **out_dbg_abbrev, size_t *out_dbg_abbrev_len,
                                 uint8_t **out_dbg_info, size_t *out_dbg_info_len,
                                 uint8_t **out_dbg_line, size_t *out_dbg_line_len) {
    ByteVec ds = {0}, da = {0}, di = {0}, dl = {0};
    if (spec) {
        build_dwarf4_sections(spec, &ds, &da, &di, &dl);
    }
    if (out_dbg_str) *out_dbg_str = ds.buf; else free(ds.buf);
    if (out_dbg_str_len) *out_dbg_str_len = ds.len;
    if (out_dbg_abbrev) *out_dbg_abbrev = da.buf; else free(da.buf);
    if (out_dbg_abbrev_len) *out_dbg_abbrev_len = da.len;
    if (out_dbg_info) *out_dbg_info = di.buf; else free(di.buf);
    if (out_dbg_info_len) *out_dbg_info_len = di.len;
    if (out_dbg_line) *out_dbg_line = dl.buf; else free(dl.buf);
    if (out_dbg_line_len) *out_dbg_line_len = dl.len;
}

bool elf64_write_executable(const char *path, const Elf64ImageSpec *spec, DiagList *diags) {
    if (!path || !spec) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid ELF64 image specification");
        return false;
    }

    size_t text_off = 0x1000u;
    size_t rodata_off = align_up(text_off + spec->text_size, 16u);
    size_t rx_end = rodata_off + spec->rodata_size;
    size_t rw_off = align_up(rx_end, ELF64_PAGE_SIZE);
    if (rw_off == text_off) rw_off += ELF64_PAGE_SIZE;

    size_t data_off = rw_off;
    size_t bss_off = data_off + spec->data_size;
    size_t rw_filesz = spec->data_size;
    size_t rw_memsz = spec->data_size + spec->bss_size;
    if (rw_memsz == 0) rw_memsz = 16;

    /* Build .shstrtab, .strtab, .symtab, .aksum_dbg, and DWARF-4 sections */
    ByteVec shstr = {0};
    bv_add_str(&shstr, "");
    uint32_t sh_name_text = bv_add_str(&shstr, ".text");
    uint32_t sh_name_rodata = bv_add_str(&shstr, ".rodata");
    uint32_t sh_name_data = bv_add_str(&shstr, ".data");
    uint32_t sh_name_bss = bv_add_str(&shstr, ".bss");
    uint32_t sh_name_symtab = bv_add_str(&shstr, ".symtab");
    uint32_t sh_name_strtab = bv_add_str(&shstr, ".strtab");
    uint32_t sh_name_dbg = bv_add_str(&shstr, ".aksum_dbg");
    uint32_t sh_name_dbg_str = bv_add_str(&shstr, ".debug_str");
    uint32_t sh_name_dbg_abbrev = bv_add_str(&shstr, ".debug_abbrev");
    uint32_t sh_name_dbg_info = bv_add_str(&shstr, ".debug_info");
    uint32_t sh_name_dbg_line = bv_add_str(&shstr, ".debug_line");
    uint32_t sh_name_shstrtab = bv_add_str(&shstr, ".shstrtab");

    ByteVec strtab = {0};
    bv_add_str(&strtab, "");
    ByteVec symtab = {0};
    Elf64_Sym_Raw null_sym = {0};
    bv_append(&symtab, &null_sym, sizeof(null_sym));

    for (size_t i = 0; i < spec->sym_count; i++) {
        Elf64_Sym_Raw sym = {0};
        sym.st_name = bv_add_str(&strtab, spec->syms[i].name);
        sym.st_info = (uint8_t)((1u << 4) | (spec->syms[i].is_func ? 2u : 1u)); /* STB_GLOBAL, STT_FUNC/OBJECT */
        sym.st_shndx = 1; /* .text */
        sym.st_value = spec->syms[i].vaddr;
        sym.st_size = spec->syms[i].size;
        bv_append(&symtab, &sym, sizeof(sym));
    }

    /* Compact custom debug table (.aksum_dbg): magic 'AKDB' + line_count + var_count + lines + vars */
    ByteVec dbg = {0};
    const char magic[4] = {'A', 'K', 'D', 'B'};
    bv_append(&dbg, magic, 4);
    uint32_t line_cnt = (uint32_t)spec->dbg_line_count;
    uint32_t var_cnt = (uint32_t)spec->dbg_var_count;
    bv_append(&dbg, &line_cnt, 4);
    bv_append(&dbg, &var_cnt, 4);
    for (size_t i = 0; i < spec->dbg_line_count; i++) {
        uint64_t addr = spec->dbg_lines[i].vaddr;
        uint32_t ln = spec->dbg_lines[i].line;
        uint32_t col = spec->dbg_lines[i].column;
        uint32_t fni = spec->dbg_lines[i].fn_index;
        bv_append(&dbg, &addr, 8);
        bv_append(&dbg, &ln, 4);
        bv_append(&dbg, &col, 4);
        bv_append(&dbg, &fni, 4);
    }
    for (size_t i = 0; i < spec->dbg_var_count; i++) {
        uint32_t name_off = bv_add_str(&strtab, spec->dbg_vars[i].name);
        int32_t rbp_off = spec->dbg_vars[i].rbp_offset;
        uint32_t fni = spec->dbg_vars[i].fn_index;
        uint32_t tid = spec->dbg_vars[i].type_id;
        bv_append(&dbg, &name_off, 4);
        bv_append(&dbg, &rbp_off, 4);
        bv_append(&dbg, &fni, 4);
        bv_append(&dbg, &tid, 4);
    }
    if (spec->dbg_fn_files && spec->dbg_fn_count > 0) {
        const char fmagic[4] = {'A', 'K', 'F', 'L'};
        bv_append(&dbg, fmagic, 4);
        uint32_t fcnt = (uint32_t)spec->dbg_fn_count;
        bv_append(&dbg, &fcnt, 4);
        for (size_t i = 0; i < spec->dbg_fn_count; i++) {
            const char *fp = spec->dbg_fn_files[i] ? spec->dbg_fn_files[i] : "";
            uint32_t foff = bv_add_str(&strtab, fp);
            bv_append(&dbg, &foff, 4);
        }
    }

    ByteVec dbg_str = {0}, dbg_abbrev = {0}, dbg_info = {0}, dbg_line = {0};
    build_dwarf4_sections(spec, &dbg_str, &dbg_abbrev, &dbg_info, &dbg_line);

    size_t symtab_off = align_up(data_off + rw_filesz, 8u);
    size_t strtab_off = align_up(symtab_off + symtab.len, 8u);
    size_t dbg_off = align_up(strtab_off + strtab.len, 8u);
    size_t dbg_str_off = align_up(dbg_off + dbg.len, 8u);
    size_t dbg_abbrev_off = align_up(dbg_str_off + dbg_str.len, 8u);
    size_t dbg_info_off = align_up(dbg_abbrev_off + dbg_abbrev.len, 8u);
    size_t dbg_line_off = align_up(dbg_info_off + dbg_info.len, 8u);
    size_t shstr_off = align_up(dbg_line_off + dbg_line.len, 8u);
    size_t shdr_off = align_up(shstr_off + shstr.len, 8u);

    const uint16_t num_shdrs = 13;
    size_t total_file_size = shdr_off + (size_t)num_shdrs * sizeof(Elf64_Shdr_Raw);

    uint8_t *img = (uint8_t *)ak_calloc(1, total_file_size);

    Elf64_Ehdr_Raw eh = {0};
    eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
    eh.e_ident[4] = 2; /* ELFCLASS64 */
    eh.e_ident[5] = 1; /* ELFDATA2LSB */
    eh.e_ident[6] = 1; /* EV_CURRENT */
    eh.e_type = 2;     /* ET_EXEC */
    eh.e_machine = 62; /* EM_X86_64 */
    eh.e_version = 1;
    eh.e_entry = spec->entry_vaddr;
    eh.e_phoff = sizeof(Elf64_Ehdr_Raw);
    eh.e_shoff = shdr_off;
    eh.e_ehsize = sizeof(Elf64_Ehdr_Raw);
    eh.e_phentsize = sizeof(Elf64_Phdr_Raw);
    eh.e_phnum = 2;
    eh.e_shentsize = sizeof(Elf64_Shdr_Raw);
    eh.e_shnum = num_shdrs;
    eh.e_shstrndx = 12;
    memcpy(img, &eh, sizeof(eh));

    Elf64_Phdr_Raw ph[2] = {0};
    /* RX Segment covering ELF headers, .text, .rodata */
    ph[0].p_type = 1; /* PT_LOAD */
    ph[0].p_flags = 4 | 1; /* PF_R | PF_X */
    ph[0].p_offset = 0;
    ph[0].p_vaddr = ELF64_BASE_VADDR;
    ph[0].p_paddr = ELF64_BASE_VADDR;
    ph[0].p_filesz = rx_end;
    ph[0].p_memsz = rx_end;
    ph[0].p_align = ELF64_PAGE_SIZE;

    /* RW Segment covering .data and .bss */
    ph[1].p_type = 1; /* PT_LOAD */
    ph[1].p_flags = 4 | 2; /* PF_R | PF_W */
    ph[1].p_offset = rw_off;
    ph[1].p_vaddr = ELF64_BASE_VADDR + rw_off;
    ph[1].p_paddr = ELF64_BASE_VADDR + rw_off;
    ph[1].p_filesz = rw_filesz;
    ph[1].p_memsz = rw_memsz;
    ph[1].p_align = ELF64_PAGE_SIZE;
    memcpy(img + sizeof(Elf64_Ehdr_Raw), ph, sizeof(ph));

    if (spec->text && spec->text_size > 0) memcpy(img + text_off, spec->text, spec->text_size);
    if (spec->rodata && spec->rodata_size > 0) memcpy(img + rodata_off, spec->rodata, spec->rodata_size);
    if (spec->data && spec->data_size > 0) memcpy(img + data_off, spec->data, spec->data_size);
    if (symtab.len > 0) memcpy(img + symtab_off, symtab.buf, symtab.len);
    if (strtab.len > 0) memcpy(img + strtab_off, strtab.buf, strtab.len);
    if (dbg.len > 0) memcpy(img + dbg_off, dbg.buf, dbg.len);
    if (dbg_str.len > 0) memcpy(img + dbg_str_off, dbg_str.buf, dbg_str.len);
    if (dbg_abbrev.len > 0) memcpy(img + dbg_abbrev_off, dbg_abbrev.buf, dbg_abbrev.len);
    if (dbg_info.len > 0) memcpy(img + dbg_info_off, dbg_info.buf, dbg_info.len);
    if (dbg_line.len > 0) memcpy(img + dbg_line_off, dbg_line.buf, dbg_line.len);
    if (shstr.len > 0) memcpy(img + shstr_off, shstr.buf, shstr.len);

    Elf64_Shdr_Raw sh[13] = {0};
    /* 1: .text */
    sh[1].sh_name = sh_name_text; sh[1].sh_type = 1; sh[1].sh_flags = 6;
    sh[1].sh_addr = ELF64_BASE_VADDR + text_off; sh[1].sh_offset = text_off;
    sh[1].sh_size = spec->text_size; sh[1].sh_addralign = 16;
    /* 2: .rodata */
    sh[2].sh_name = sh_name_rodata; sh[2].sh_type = 1; sh[2].sh_flags = 2;
    sh[2].sh_addr = ELF64_BASE_VADDR + rodata_off; sh[2].sh_offset = rodata_off;
    sh[2].sh_size = spec->rodata_size; sh[2].sh_addralign = 16;
    /* 3: .data */
    sh[3].sh_name = sh_name_data; sh[3].sh_type = 1; sh[3].sh_flags = 3;
    sh[3].sh_addr = ELF64_BASE_VADDR + data_off; sh[3].sh_offset = data_off;
    sh[3].sh_size = spec->data_size; sh[3].sh_addralign = 8;
    /* 4: .bss */
    sh[4].sh_name = sh_name_bss; sh[4].sh_type = 8; sh[4].sh_flags = 3;
    sh[4].sh_addr = ELF64_BASE_VADDR + bss_off; sh[4].sh_offset = bss_off;
    sh[4].sh_size = spec->bss_size; sh[4].sh_addralign = 8;
    /* 5: .symtab */
    sh[5].sh_name = sh_name_symtab; sh[5].sh_type = 2;
    sh[5].sh_offset = symtab_off; sh[5].sh_size = symtab.len;
    sh[5].sh_link = 6; sh[5].sh_info = 1; sh[5].sh_addralign = 8;
    sh[5].sh_entsize = sizeof(Elf64_Sym_Raw);
    /* 6: .strtab */
    sh[6].sh_name = sh_name_strtab; sh[6].sh_type = 3;
    sh[6].sh_offset = strtab_off; sh[6].sh_size = strtab.len; sh[6].sh_addralign = 1;
    /* 7: .aksum_dbg */
    sh[7].sh_name = sh_name_dbg; sh[7].sh_type = 1;
    sh[7].sh_offset = dbg_off; sh[7].sh_size = dbg.len; sh[7].sh_addralign = 8;
    /* 8: .debug_str */
    sh[8].sh_name = sh_name_dbg_str; sh[8].sh_type = 1;
    sh[8].sh_offset = dbg_str_off; sh[8].sh_size = dbg_str.len; sh[8].sh_addralign = 1;
    /* 9: .debug_abbrev */
    sh[9].sh_name = sh_name_dbg_abbrev; sh[9].sh_type = 1;
    sh[9].sh_offset = dbg_abbrev_off; sh[9].sh_size = dbg_abbrev.len; sh[9].sh_addralign = 1;
    /* 10: .debug_info */
    sh[10].sh_name = sh_name_dbg_info; sh[10].sh_type = 1;
    sh[10].sh_offset = dbg_info_off; sh[10].sh_size = dbg_info.len; sh[10].sh_addralign = 1;
    /* 11: .debug_line */
    sh[11].sh_name = sh_name_dbg_line; sh[11].sh_type = 1;
    sh[11].sh_offset = dbg_line_off; sh[11].sh_size = dbg_line.len; sh[11].sh_addralign = 1;
    /* 12: .shstrtab */
    sh[12].sh_name = sh_name_shstrtab; sh[12].sh_type = 3;
    sh[12].sh_offset = shstr_off; sh[12].sh_size = shstr.len; sh[12].sh_addralign = 1;

    memcpy(img + shdr_off, sh, sizeof(sh));

    FILE *f = fopen(path, "wb");
    if (!f) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot create executable '%s': %s", path, strerror(errno));
        free(img); free(shstr.buf); free(strtab.buf); free(symtab.buf); free(dbg.buf);
        free(dbg_str.buf); free(dbg_abbrev.buf); free(dbg_info.buf); free(dbg_line.buf);
        return false;
    }
    size_t wr = fwrite(img, 1, total_file_size, f);
    fclose(f);

    free(img); free(shstr.buf); free(strtab.buf); free(symtab.buf); free(dbg.buf);
    free(dbg_str.buf); free(dbg_abbrev.buf); free(dbg_info.buf); free(dbg_line.buf);

    if (wr != total_file_size) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Short write while writing ELF64 executable '%s'", path);
        return false;
    }
    if (chmod(path, 0755) != 0) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed to set executable permissions on '%s': %s", path, strerror(errno));
        return false;
    }
    return true;
}
