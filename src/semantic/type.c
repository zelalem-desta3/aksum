#include "type.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

Type* type_create(TypeKind kind) {
    Type* type = malloc(sizeof(Type));
    if (!type) return NULL;
    
    memset(type, 0, sizeof(Type));
    type->kind = kind;
    type->size = 0;
    type->align = 1;
    
    switch (kind) {
        case TYPE_VOID: type->size = 0; type->align = 1; break;
        case TYPE_BOOL: type->size = 1; type->align = 1; break;
        case TYPE_INT8: type->size = 1; type->align = 1; break;
        case TYPE_INT16: type->size = 2; type->align = 2; break;
        case TYPE_INT32: type->size = 4; type->align = 4; break;
        case TYPE_INT64: type->size = 8; type->align = 8; break;
        case TYPE_UINT8: type->size = 1; type->align = 1; type->is_unsigned = true; break;
        case TYPE_UINT16: type->size = 2; type->align = 2; type->is_unsigned = true; break;
        case TYPE_UINT32: type->size = 4; type->align = 4; type->is_unsigned = true; break;
        case TYPE_UINT64: type->size = 8; type->align = 8; type->is_unsigned = true; break;
        case TYPE_FLOAT32: type->size = 4; type->align = 4; break;
        case TYPE_FLOAT64: type->size = 8; type->align = 8; break;
        case TYPE_STRING: type->size = 16; type->align = 8; break;
        case TYPE_CHAR: type->size = 4; type->align = 4; break;
        case TYPE_POINTER: type->size = 8; type->align = 8; break;
        case TYPE_SLICE: type->size = 24; type->align = 8; break;
        default: break;
    }
    
    return type;
}

void type_destroy(Type* type) {
    if (!type) return;
    
    switch (type->kind) {
        case TYPE_POINTER:
        case TYPE_SLICE:
            if (type->base) type_destroy(type->base);
            break;
        case TYPE_ARRAY:
            if (type->array.base) type_destroy(type->array.base);
            break;
        case TYPE_STRUCT:
            for (size_t i = 0; i < type->struct_type.field_count; i++) {
                if (type->struct_type.fields[i]) type_destroy(type->struct_type.fields[i]);
            }
            free(type->struct_type.fields);
            free(type->struct_type.field_names);
            free(type->struct_type.field_offsets);
            break;
        case TYPE_ENUM:
            for (size_t i = 0; i < type->enum_type.variant_count; i++) {
                free((void*)type->enum_type.variant_names[i]);
            }
            free(type->enum_type.variant_names);
            free(type->enum_type.variant_values);
            if (type->enum_type.base_type) type_destroy(type->enum_type.base_type);
            break;
        case TYPE_UNION:
            for (size_t i = 0; i < type->union_type.field_count; i++) {
                if (type->union_type.fields[i]) type_destroy(type->union_type.fields[i]);
            }
            free(type->union_type.fields);
            free(type->union_type.field_names);
            break;
        case TYPE_FUNCTION:
            if (type->function.return_type) type_destroy(type->function.return_type);
            for (size_t i = 0; i < type->function.param_count; i++) {
                if (type->function.param_types[i]) type_destroy(type->function.param_types[i]);
            }
            free(type->function.param_types);
            free(type->function.param_names);
            break;
        default:
            break;
    }
    
    free(type);
}

Type* type_copy(Type* type) {
    if (!type) return NULL;
    
    Type* copy = type_create(type->kind);
    if (!copy) return NULL;
    
    copy->size = type->size;
    copy->align = type->align;
    copy->is_const = type->is_const;
    copy->is_unsigned = type->is_unsigned;
    copy->is_volatile = type->is_volatile;
    
    switch (type->kind) {
        case TYPE_POINTER:
        case TYPE_SLICE:
            copy->base = type_copy(type->base);
            break;
        case TYPE_ARRAY:
            copy->array.base = type_copy(type->array.base);
            copy->array.length = type->array.length;
            break;
        case TYPE_STRUCT:
            copy->struct_type.name = type->struct_type.name;
            copy->struct_type.name_len = type->struct_type.name_len;
            for (size_t i = 0; i < type->struct_type.field_count; i++) {
                type_struct_add_field(copy, type->struct_type.field_names[i],
                                     strlen(type->struct_type.field_names[i]),
                                     type_copy(type->struct_type.fields[i]));
            }
            break;
        case TYPE_ENUM:
            copy->enum_type.name = type->enum_type.name;
            copy->enum_type.name_len = type->enum_type.name_len;
            for (size_t i = 0; i < type->enum_type.variant_count; i++) {
                type_enum_add_variant(copy, type->enum_type.variant_names[i],
                                     strlen(type->enum_type.variant_names[i]),
                                     type->enum_type.variant_values[i]);
            }
            break;
        case TYPE_FUNCTION:
            copy->function.return_type = type_copy(type->function.return_type);
            for (size_t i = 0; i < type->function.param_count; i++) {
                type_function_add_param(copy, type->function.param_names[i],
                                       strlen(type->function.param_names[i]),
                                       type_copy(type->function.param_types[i]));
            }
            break;
        default:
            break;
    }
    
    return copy;
}

Type* type_void(void) { return type_create(TYPE_VOID); }
Type* type_bool(void) { return type_create(TYPE_BOOL); }
Type* type_int8(void) { return type_create(TYPE_INT8); }
Type* type_int16(void) { return type_create(TYPE_INT16); }
Type* type_int32(void) { return type_create(TYPE_INT32); }
Type* type_int64(void) { return type_create(TYPE_INT64); }
Type* type_uint8(void) { return type_create(TYPE_UINT8); }
Type* type_uint16(void) { return type_create(TYPE_UINT16); }
Type* type_uint32(void) { return type_create(TYPE_UINT32); }
Type* type_uint64(void) { return type_create(TYPE_UINT64); }
Type* type_float32(void) { return type_create(TYPE_FLOAT32); }
Type* type_float64(void) { return type_create(TYPE_FLOAT64); }
Type* type_string(void) { return type_create(TYPE_STRING); }
Type* type_char(void) { return type_create(TYPE_CHAR); }

Type* type_pointer(Type* base) {
    Type* type = type_create(TYPE_POINTER);
    type->base = base;
    return type;
}

Type* type_array(Type* base, size_t length) {
    Type* type = type_create(TYPE_ARRAY);
    type->array.base = base;
    type->array.length = length;
    type->size = base ? base->size * length : 0;
    type->align = base ? base->align : 1;
    return type;
}

Type* type_slice(Type* base) {
    Type* type = type_create(TYPE_SLICE);
    type->base = base;
    return type;
}

Type* type_struct(const char* name, size_t len) {
    Type* type = type_create(TYPE_STRUCT);
    type->struct_type.name = name;
    type->struct_type.name_len = len;
    return type;
}

Type* type_enum(const char* name, size_t len) {
    Type* type = type_create(TYPE_ENUM);
    type->enum_type.name = name;
    type->enum_type.name_len = len;
    type->enum_type.base_type = type_int32();
    return type;
}

Type* type_union(const char* name, size_t len) {
    Type* type = type_create(TYPE_UNION);
    type->union_type.name = name;
    type->union_type.name_len = len;
    return type;
}

void type_struct_add_field(Type* type, const char* name, size_t len, Type* field_type) {
    if (!type || type->kind != TYPE_STRUCT || !field_type) return;
    
    if (type->struct_type.field_count >= type->struct_type.field_capacity) {
        type->struct_type.field_capacity = type->struct_type.field_capacity == 0 ? 4 : type->struct_type.field_capacity * 2;
        type->struct_type.fields = realloc(type->struct_type.fields, type->struct_type.field_capacity * sizeof(Type*));
        type->struct_type.field_names = realloc(type->struct_type.field_names, type->struct_type.field_capacity * sizeof(const char*));
        type->struct_type.field_offsets = realloc(type->struct_type.field_offsets, type->struct_type.field_capacity * sizeof(size_t));
    }
    
    type->struct_type.fields[type->struct_type.field_count] = field_type;
    type->struct_type.field_names[type->struct_type.field_count] = name;
    type->struct_type.field_offsets[type->struct_type.field_count] = type->size;
    type->struct_type.field_count++;
    
    type->size += field_type->size;
    if (field_type->align > type->align) type->align = field_type->align;
}

void type_enum_add_variant(Type* type, const char* name, size_t len, int64_t value) {
    if (!type || type->kind != TYPE_ENUM) return;
    
    if (type->enum_type.variant_count >= type->enum_type.variant_capacity) {
        type->enum_type.variant_capacity = type->enum_type.variant_capacity == 0 ? 4 : type->enum_type.variant_capacity * 2;
        type->enum_type.variant_names = realloc(type->enum_type.variant_names, type->enum_type.variant_capacity * sizeof(const char*));
        type->enum_type.variant_values = realloc(type->enum_type.variant_values, type->enum_type.variant_capacity * sizeof(int64_t));
    }
    
    type->enum_type.variant_names[type->enum_type.variant_count] = name;
    type->enum_type.variant_values[type->enum_type.variant_count] = value;
    type->enum_type.variant_count++;
}

void type_union_add_field(Type* type, const char* name, size_t len, Type* field_type) {
    if (!type || type->kind != TYPE_UNION || !field_type) return;
    
    if (type->union_type.field_count >= type->union_type.field_capacity) {
        type->union_type.field_capacity = type->union_type.field_capacity == 0 ? 4 : type->union_type.field_capacity * 2;
        type->union_type.fields = realloc(type->union_type.fields, type->union_type.field_capacity * sizeof(Type*));
        type->union_type.field_names = realloc(type->union_type.field_names, type->union_type.field_capacity * sizeof(const char*));
    }
    
    type->union_type.fields[type->union_type.field_count] = field_type;
    type->union_type.field_names[type->union_type.field_count] = name;
    type->union_type.field_count++;
    
    if (field_type->size > type->size) type->size = field_type->size;
    if (field_type->align > type->align) type->align = field_type->align;
}

void type_function_add_param(Type* type, const char* name, size_t len, Type* param_type) {
    if (!type || type->kind != TYPE_FUNCTION || !param_type) return;
    
    if (type->function.param_count >= type->function.param_capacity) {
        type->function.param_capacity = type->function.param_capacity == 0 ? 4 : type->function.param_capacity * 2;
        type->function.param_types = realloc(type->function.param_types, type->function.param_capacity * sizeof(Type*));
        type->function.param_names = realloc(type->function.param_names, type->function.param_capacity * sizeof(const char*));
    }
    
    type->function.param_types[type->function.param_count] = param_type;
    type->function.param_names[type->function.param_count] = name;
    type->function.param_count++;
}

bool type_is_integer(Type* type) {
    if (!type) return false;
    return type->kind >= TYPE_INT8 && type->kind <= TYPE_UINT64;
}

bool type_is_float(Type* type) {
    if (!type) return false;
    return type->kind == TYPE_FLOAT32 || type->kind == TYPE_FLOAT64;
}

bool type_is_numeric(Type* type) {
    return type_is_integer(type) || type_is_float(type);
}

bool type_is_compatible(Type* a, Type* b) {
    if (!a || !b) return false;
    if (a->kind == b->kind) return true;
    if (type_is_numeric(a) && type_is_numeric(b)) return true;
    if (a->kind == TYPE_POINTER && b->kind == TYPE_VOID) return true;
    if (b->kind == TYPE_POINTER && a->kind == TYPE_VOID) return true;
    return false;
}

bool type_is_assignable(Type* dest, Type* src) {
    if (!dest || !src) return false;
    if (type_is_compatible(dest, src)) return true;
    if (type_is_numeric(dest) && type_is_numeric(src)) return true;
    return false;
}

Type* type_promote(Type* a, Type* b) {
    if (!a || !b) return NULL;
    if (!type_is_numeric(a) || !type_is_numeric(b)) return NULL;
    
    if (type_is_float(a) || type_is_float(b)) {
        if (a->kind == TYPE_FLOAT64 || b->kind == TYPE_FLOAT64) {
            return type_float64();
        }
        return type_float32();
    }
    
    return a->size >= b->size ? a : b;
}

size_t type_size(Type* type) {
    if (!type) return 0;
    return type->size;
}

size_t type_align(Type* type) {
    if (!type) return 1;
    return type->align;
}

const char* type_to_string(Type* type) {
    if (!type) return "<null>";
    
    static char buffer[256];
    buffer[0] = '\0';
    
    switch (type->kind) {
        case TYPE_VOID: return "ባዶ";
        case TYPE_BOOL: return "እውነት";
        case TYPE_INT8: return "ኢ8";
        case TYPE_INT16: return "ኢ16";
        case TYPE_INT32: return "ኢ32";
        case TYPE_INT64: return "ኢ64";
        case TYPE_UINT8: return "ኡ8";
        case TYPE_UINT16: return "ኡ16";
        case TYPE_UINT32: return "ኡ32";
        case TYPE_UINT64: return "ኡ64";
        case TYPE_FLOAT32: return "ኢፍ32";
        case TYPE_FLOAT64: return "ኢፍ64";
        case TYPE_STRING: return "ጽሁፍ";
        case TYPE_CHAR: return "ፊደል";
        case TYPE_POINTER: {
            snprintf(buffer, sizeof(buffer), "*%s", type_to_string(type->base));
            return buffer;
        }
        case TYPE_ARRAY: {
            snprintf(buffer, sizeof(buffer), "[%zu]%s", 
                    type->array.length, type_to_string(type->array.base));
            return buffer;
        }
        case TYPE_SLICE: {
            snprintf(buffer, sizeof(buffer), "[]%s", type_to_string(type->base));
            return buffer;
        }
        case TYPE_STRUCT: {
            snprintf(buffer, sizeof(buffer), "struct %.*s", 
                    (int)type->struct_type.name_len, type->struct_type.name);
            return buffer;
        }
        case TYPE_ENUM: {
            snprintf(buffer, sizeof(buffer), "enum %.*s", 
                    (int)type->enum_type.name_len, type->enum_type.name);
            return buffer;
        }
        case TYPE_UNION: {
            snprintf(buffer, sizeof(buffer), "union %.*s", 
                    (int)type->union_type.name_len, type->union_type.name);
            return buffer;
        }
        case TYPE_FUNCTION: {
            snprintf(buffer, sizeof(buffer), "func(");
            for (size_t i = 0; i < type->function.param_count; i++) {
                strcat(buffer, type_to_string(type->function.param_types[i]));
                if (i < type->function.param_count - 1) strcat(buffer, ", ");
            }
            strcat(buffer, ") -> ");
            strcat(buffer, type_to_string(type->function.return_type));
            return buffer;
        }
        default: return "<unknown>";
    }
}
