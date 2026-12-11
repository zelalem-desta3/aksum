#ifndef AKSUM_RUNTIME_H
#define AKSUM_RUNTIME_H

#include <stdint.h>
#include <stddef.h>

typedef enum {
    AK_ELEM_I64 = 0,
    AK_ELEM_F64 = 1,
    AK_ELEM_BOOL = 2,
    AK_ELEM_STR = 3,
    AK_ELEM_ARRAY = 4,
    AK_ELEM_STRUCT = 5
} AksumElemKind;

typedef struct {
    int64_t *items;
    int64_t len;
    int64_t cap;
    int64_t elem_kind;
} AksumArray;

typedef struct {
    int64_t *fields;
    int64_t field_count;
} AksumStruct;

void aksum_rt_init(void);
void aksum_rt_shutdown(void);

void *aksum_alloc(size_t size);
void aksum_free(void *ptr);
void *aksum_rt_alloc(int64_t size);
void aksum_rt_free(void *ptr);
void *aksum_rt_memcpy(void *dst, const void *src, int64_t n);
int64_t aksum_rt_mem_live_bytes(void);
int64_t aksum_rt_mem_peak_bytes(void);
int64_t aksum_rt_mem_alloc_count(void);
int64_t aksum_rt_mem_free_count(void);

void aksum_rt_div_check(int64_t divisor, int64_t line, int64_t col);

void aksum_rt_print_i64(int64_t v);
void aksum_rt_print_u64(uint64_t v);
void aksum_rt_print_f64(double v);
void aksum_rt_print_str(const char *s);
void aksum_rt_print_bool(int64_t b);
void aksum_rt_print_char(const char *s);
void aksum_rt_print_array(const AksumArray *arr);
void aksum_rt_print_space(void);
void aksum_rt_print_nl(void);

const char *aksum_rt_i64_to_str(int64_t v);
const char *aksum_rt_u64_to_str(uint64_t v);
const char *aksum_rt_f64_to_str(double v);
const char *aksum_rt_bool_to_str(int64_t b);
const char *aksum_rt_str_concat(const char *a, const char *b);
int64_t aksum_rt_str_eq(const char *a, const char *b);
int64_t aksum_rt_str_len(const char *s);
const char *aksum_rt_str_char_at(const char *s, int64_t idx);

AksumArray *aksum_rt_array_new(int64_t initial_cap, int64_t elem_kind);
void aksum_rt_array_push(AksumArray *arr, int64_t val);
int64_t aksum_rt_array_get(const AksumArray *arr, int64_t idx, int64_t line, int64_t col);
void aksum_rt_array_set(AksumArray *arr, int64_t idx, int64_t val, int64_t line, int64_t col);
int64_t aksum_rt_array_len(const AksumArray *arr);

AksumStruct *aksum_rt_struct_new(int64_t field_count);
int64_t aksum_rt_struct_get(const AksumStruct *st, int64_t field_idx);
void aksum_rt_struct_set(AksumStruct *st, int64_t field_idx, int64_t val);

int64_t aksum_rt_abs(int64_t v);
int64_t aksum_rt_min(int64_t a, int64_t b);
int64_t aksum_rt_max(int64_t a, int64_t b);
const char *aksum_rt_to_geez_num(int64_t n);
const char *aksum_rt_read_line(void);
const char *aksum_rt_file_read(const char *path);
int64_t aksum_rt_file_write(const char *path, const char *content);

#endif
