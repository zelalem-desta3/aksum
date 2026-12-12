#ifndef AKSUM_RT_X86_64_H
#define AKSUM_RT_X86_64_H

#include "elf64.h"
#include "x86_64_enc.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} RodataBuf;

uint32_t rodata_add_bytes(RodataBuf *r, const void *data, size_t n);
uint32_t rodata_add_cstr(RodataBuf *r, const char *s);
void rodata_free(RodataBuf *r);

typedef struct {
    uint32_t lbl_start;
    uint32_t lbl_alloc;
    uint32_t lbl_free;
    uint32_t lbl_memcpy;
    uint32_t lbl_shutdown;
    uint32_t lbl_syscall6;
    uint32_t lbl_ccall;
    uint32_t lbl_mem_read8;
    uint32_t lbl_mem_write8;
    uint32_t lbl_mem_read64;
    uint32_t lbl_mem_write64;
    uint32_t lbl_str_ptr;
    uint32_t lbl_ptr_to_str;
    uint32_t lbl_str_byte_len;
    uint32_t lbl_argc;
    uint32_t lbl_argv;
    uint32_t lbl_sqrt;
    uint32_t lbl_f_to_i;
    uint32_t lbl_i_to_f;
    uint32_t lbl_f_to_str;
    uint32_t lbl_thread_spawn;
    uint32_t lbl_thread_join;
    uint32_t lbl_atomic_load;
    uint32_t lbl_atomic_store;
    uint32_t lbl_atomic_add;
    uint32_t lbl_atomic_cas;
    uint32_t lbl_mem_live_bytes;
    uint32_t lbl_mem_peak_bytes;
    uint32_t lbl_mem_alloc_count;
    uint32_t lbl_mem_free_count;
    uint32_t lbl_panic_bt;

    uint32_t lbl_div_check;
    uint32_t lbl_print_i64;
    uint32_t lbl_print_u64;
    uint32_t lbl_print_f64;
    uint32_t lbl_print_str;
    uint32_t lbl_print_bool;
    uint32_t lbl_print_char;
    uint32_t lbl_print_array;
    uint32_t lbl_print_space;
    uint32_t lbl_print_nl;

    uint32_t lbl_i64_to_str;
    uint32_t lbl_u64_to_str;
    uint32_t lbl_f64_to_str;
    uint32_t lbl_bool_to_str;
    uint32_t lbl_str_concat;
    uint32_t lbl_str_eq;
    uint32_t lbl_str_len;
    uint32_t lbl_str_char_at;

    uint32_t lbl_array_new;
    uint32_t lbl_array_push;
    uint32_t lbl_array_get;
    uint32_t lbl_array_set;
    uint32_t lbl_array_len;

    uint32_t lbl_struct_new;
    uint32_t lbl_struct_get;
    uint32_t lbl_struct_set;

    uint32_t lbl_abs;
    uint32_t lbl_min;
    uint32_t lbl_max;
    uint32_t lbl_to_geez_num;
    uint32_t lbl_read_line;
    uint32_t lbl_file_read;
    uint32_t lbl_file_write;

    /* Total .bss bytes reserved */
    size_t bss_size;
} RTLabels;

void rt_x86_64_emit(X64Buf *b, RodataBuf *ro, RTLabels *rt, uint32_t entry_fn_label, bool has_entry);
void rt_x86_64_emit_ex(X64Buf *b, RodataBuf *ro, RTLabels *rt, uint32_t entry_fn_label,
                       bool has_entry, bool emit_start, bool external_entry);
uint32_t rt_x86_64_lookup(const RTLabels *rt, const char *name);
size_t rt_x86_64_export_count(void);
const char *rt_x86_64_export_at(const RTLabels *rt, size_t idx, uint32_t *out_label);

#endif
