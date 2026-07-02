#ifndef AKSUM_TYPE_H
#define AKSUM_TYPE_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TYPE_VOID,
    TYPE_BOOL,
    TYPE_INT8,
    TYPE_INT16,
    TYPE_INT32,
    TYPE_INT64,
    TYPE_UINT8,
    TYPE_UINT16,
    TYPE_UINT32,
    TYPE_UINT64,
    TYPE_FLOAT32,
    TYPE_FLOAT64,
    TYPE_STRING,
    TYPE_CHAR,
    TYPE_POINTER,
    TYPE_ARRAY,
    TYPE_SLICE,
    TYPE_STRUCT,
    TYPE_ENUM,
    TYPE_UNION,
    TYPE_FUNCTION,
    TYPE_INFERRED,
    TYPE_ERROR
} TypeKind;

typedef struct Type {
    TypeKind kind;
    size_t size;
    size_t align;
    bool is_const;
    bool is_unsigned;
    bool is_volatile;
    
    union {
        struct Type* base; // Pointer, slice
        struct {
            struct Type* base;
            size_t length;
        } array;
        struct {
            const char* name;
            size_t name_len;
            struct Type** fields;
            const char** field_names;
            size_t* field_offsets;
            size_t field_count;
            size_t field_capacity;
        } struct_type;
        struct {
            const char* name;
            size_t name_len;
            struct Type* base_type;
            const char** variant_names;
            int64_t* variant_values;
            size_t variant_count;
            size_t variant_capacity;
        } enum_type;
        struct {
            const char* name;
            size_t name_len;
            struct Type** fields;
            const char** field_names;
            size_t field_count;
            size_t field_capacity;
        } union_type;
        struct {
            struct Type* return_type;
            struct Type** param_types;
            const char** param_names;
            size_t param_count;
            size_t param_capacity;
            bool is_variadic;
        } function;
    };
} Type;

Type* type_create(TypeKind kind);
void type_destroy(Type* type);
Type* type_copy(Type* type);

Type* type_void(void);
Type* type_bool(void);
Type* type_int8(void);
Type* type_int16(void);
Type* type_int32(void);
Type* type_int64(void);
Type* type_uint8(void);
Type* type_uint16(void);
Type* type_uint32(void);
Type* type_uint64(void);
Type* type_float32(void);
Type* type_float64(void);
Type* type_string(void);
Type* type_char(void);

Type* type_pointer(Type* base);
Type* type_array(Type* base, size_t length);
Type* type_slice(Type* base);

Type* type_struct(const char* name, size_t len);
Type* type_enum(const char* name, size_t len);
Type* type_union(const char* name, size_t len);

void type_struct_add_field(Type* type, const char* name, size_t len, Type* field_type);
void type_enum_add_variant(Type* type, const char* name, size_t len, int64_t value);
void type_union_add_field(Type* type, const char* name, size_t len, Type* field_type);
void type_function_add_param(Type* type, const char* name, size_t len, Type* param_type);

bool type_is_integer(Type* type);
bool type_is_float(Type* type);
bool type_is_numeric(Type* type);
bool type_is_compatible(Type* a, Type* b);
bool type_is_assignable(Type* dest, Type* src);
Type* type_promote(Type* a, Type* b);
size_t type_size(Type* type);
size_t type_align(Type* type);
const char* type_to_string(Type* type);

#endif
