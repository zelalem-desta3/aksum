#include "ast.h"
#include "mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *datatype_name(DataType t) {
    switch (t) {
        case TYPE_VOID: return "void";
        case TYPE_I8: return "i8";
        case TYPE_I16: return "i16";
        case TYPE_I32: return "i32";
        case TYPE_I64: return "i64";
        case TYPE_U8: return "u8";
        case TYPE_U16: return "u16";
        case TYPE_U32: return "u32";
        case TYPE_U64: return "u64";
        case TYPE_USIZE: return "usize";
        case TYPE_F32: return "f32";
        case TYPE_F64: return "f64";
        case TYPE_STRING: return "str";
        case TYPE_CHAR: return "char";
        case TYPE_BOOL: return "bool";
        case TYPE_ARRAY: return "array";
        case TYPE_STRUCT: return "struct";
        case TYPE_ENUM: return "enum";
        case TYPE_TUPLE: return "tuple";
        case TYPE_FN: return "fn";
        case TYPE_REF: return "ref";
        case TYPE_PTR: return "ptr";
        case TYPE_FUTURE: return "Future";
        case TYPE_NEVER: return "never";
        case TYPE_GENERIC: return "generic";
        case TYPE_ERROR: return "error";
        default: return "unknown";
    }
}

bool datatype_is_signed_int(DataType t) {
    return t == TYPE_I8 || t == TYPE_I16 || t == TYPE_I32 || t == TYPE_I64;
}

bool datatype_is_unsigned_int(DataType t) {
    return t == TYPE_U8 || t == TYPE_U16 || t == TYPE_U32 || t == TYPE_U64 || t == TYPE_USIZE;
}

bool datatype_is_int(DataType t) {
    return datatype_is_signed_int(t) || datatype_is_unsigned_int(t);
}

bool datatype_is_float(DataType t) {
    return t == TYPE_F32 || t == TYPE_F64;
}

int datatype_bit_width(DataType t) {
    switch (t) {
        case TYPE_I8: case TYPE_U8: case TYPE_BOOL: return 8;
        case TYPE_I16: case TYPE_U16: return 16;
        case TYPE_I32: case TYPE_U32: case TYPE_F32: return 32;
        default: return 64;
    }
}

TypeDesc *typedesc_new(DataType kind) {
    TypeDesc *t = (TypeDesc *)ak_calloc(1, sizeof(TypeDesc));
    t->kind = kind;
    return t;
}

TypeDesc *typedesc_named(DataType kind, const char *name) {
    TypeDesc *t = typedesc_new(kind);
    t->name = name ? ak_strdup(name) : NULL;
    return t;
}

TypeDesc *typedesc_clone(const TypeDesc *t) {
    if (!t) return NULL;
    TypeDesc *c = (TypeDesc *)ak_calloc(1, sizeof(TypeDesc));
    c->kind = t->kind;
    c->name = t->name ? ak_strdup(t->name) : NULL;
    c->array_len = t->array_len;
    c->is_fixed_size = t->is_fixed_size;
    c->is_mut = t->is_mut;
    c->lifetime = t->lifetime ? ak_strdup(t->lifetime) : NULL;
    c->lifetime_arg_count = t->lifetime_arg_count;
    if (t->lifetime_arg_count > 0 && t->lifetime_args) {
        c->lifetime_args = (char **)ak_calloc(t->lifetime_arg_count, sizeof(char *));
        for (size_t i = 0; i < t->lifetime_arg_count; i++) {
            c->lifetime_args[i] = ak_strdup(t->lifetime_args[i]);
        }
    }
    c->inner = typedesc_clone(t->inner);
    c->param_count = t->param_count;
    if (t->param_count > 0) {
        c->params = (TypeDesc **)ak_calloc(t->param_count, sizeof(TypeDesc *));
        for (size_t i = 0; i < t->param_count; i++) {
            c->params[i] = typedesc_clone(t->params[i]);
        }
    }
    return c;
}

void typedesc_free(TypeDesc *t) {
    if (!t) return;
    free(t->name);
    free(t->lifetime);
    for (size_t i = 0; i < t->lifetime_arg_count; i++) {
        free(t->lifetime_args[i]);
    }
    free(t->lifetime_args);
    typedesc_free(t->inner);
    for (size_t i = 0; i < t->param_count; i++) {
        typedesc_free(t->params[i]);
    }
    free(t->params);
    free(t);
}

bool typedesc_equals(const TypeDesc *a, const TypeDesc *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    if (a->kind != b->kind) return false;
    if (a->array_len != b->array_len || a->is_mut != b->is_mut) return false;
    if (a->name && b->name) {
        if (strcmp(a->name, b->name) != 0) return false;
    } else if (a->name || b->name) {
        return false;
    }
    if (a->param_count != b->param_count) return false;
    if (!typedesc_equals(a->inner, b->inner)) return false;
    for (size_t i = 0; i < a->param_count; i++) {
        if (!typedesc_equals(a->params[i], b->params[i])) return false;
    }
    return true;
}

static void sb_add(char **buf, size_t *len, size_t *cap, const char *s) {
    size_t sl = strlen(s);
    if (*len + sl + 1 > *cap) {
        *cap = (*cap + sl + 32) * 2;
        *buf = (char *)ak_realloc(*buf, *cap);
    }
    memcpy(*buf + *len, s, sl);
    *len += sl;
    (*buf)[*len] = '\0';
}

static void mangle_rec(const TypeDesc *t, char **buf, size_t *len, size_t *cap) {
    if (!t) { sb_add(buf, len, cap, "void"); return; }
    switch (t->kind) {
        case TYPE_STRUCT:
        case TYPE_ENUM:
        case TYPE_GENERIC:
            sb_add(buf, len, cap, t->name ? t->name : "anon");
            if (t->param_count > 0) {
                sb_add(buf, len, cap, "__");
                for (size_t i = 0; i < t->param_count; i++) {
                    if (i > 0) sb_add(buf, len, cap, "_");
                    mangle_rec(t->params[i], buf, len, cap);
                }
            }
            break;
        case TYPE_ARRAY:
            sb_add(buf, len, cap, "arr_");
            mangle_rec(t->inner, buf, len, cap);
            break;
        case TYPE_TUPLE:
            sb_add(buf, len, cap, "tup");
            for (size_t i = 0; i < t->param_count; i++) {
                sb_add(buf, len, cap, "_");
                mangle_rec(t->params[i], buf, len, cap);
            }
            break;
        case TYPE_FN:
            sb_add(buf, len, cap, "fn");
            for (size_t i = 0; i < t->param_count; i++) {
                sb_add(buf, len, cap, "_");
                mangle_rec(t->params[i], buf, len, cap);
            }
            sb_add(buf, len, cap, "_ret_");
            mangle_rec(t->inner, buf, len, cap);
            break;
        case TYPE_REF:
            sb_add(buf, len, cap, t->is_mut ? "refmut_" : "ref_");
            mangle_rec(t->inner, buf, len, cap);
            break;
        case TYPE_PTR:
            sb_add(buf, len, cap, t->is_mut ? "ptrmut_" : "ptr_");
            mangle_rec(t->inner, buf, len, cap);
            break;
        case TYPE_FUTURE:
            sb_add(buf, len, cap, "fut_");
            mangle_rec(t->inner, buf, len, cap);
            break;
        default:
            sb_add(buf, len, cap, datatype_name(t->kind));
            break;
    }
}

char *typedesc_mangle(const TypeDesc *t) {
    size_t len = 0, cap = 64;
    char *buf = (char *)ak_calloc(1, cap);
    mangle_rec(t, &buf, &len, &cap);
    return buf;
}

static void str_rec(const TypeDesc *t, char **buf, size_t *len, size_t *cap) {
    if (!t) { sb_add(buf, len, cap, "void"); return; }
    switch (t->kind) {
        case TYPE_STRUCT:
        case TYPE_ENUM:
        case TYPE_GENERIC:
            sb_add(buf, len, cap, t->name ? t->name : datatype_name(t->kind));
            if (t->param_count > 0) {
                sb_add(buf, len, cap, "<");
                for (size_t i = 0; i < t->param_count; i++) {
                    if (i > 0) sb_add(buf, len, cap, ", ");
                    str_rec(t->params[i], buf, len, cap);
                }
                sb_add(buf, len, cap, ">");
            }
            break;
        case TYPE_ARRAY:
            sb_add(buf, len, cap, "[");
            str_rec(t->inner, buf, len, cap);
            if (t->array_len > 0) {
                char num[32];
                snprintf(num, sizeof(num), "; %zu", t->array_len);
                sb_add(buf, len, cap, num);
            }
            sb_add(buf, len, cap, "]");
            break;
        case TYPE_TUPLE:
            sb_add(buf, len, cap, "(");
            for (size_t i = 0; i < t->param_count; i++) {
                if (i > 0) sb_add(buf, len, cap, ", ");
                str_rec(t->params[i], buf, len, cap);
            }
            sb_add(buf, len, cap, ")");
            break;
        case TYPE_FN:
            sb_add(buf, len, cap, "(");
            for (size_t i = 0; i < t->param_count; i++) {
                if (i > 0) sb_add(buf, len, cap, ", ");
                str_rec(t->params[i], buf, len, cap);
            }
            sb_add(buf, len, cap, ") -> ");
            str_rec(t->inner, buf, len, cap);
            break;
        case TYPE_REF:
            sb_add(buf, len, cap, "&");
            if (t->lifetime) {
                sb_add(buf, len, cap, t->lifetime);
                sb_add(buf, len, cap, " ");
            }
            if (t->is_mut) sb_add(buf, len, cap, "mut ");
            str_rec(t->inner, buf, len, cap);
            break;
        case TYPE_PTR:
            sb_add(buf, len, cap, t->is_mut ? "*mut " : "*");
            str_rec(t->inner, buf, len, cap);
            break;
        case TYPE_FUTURE:
            sb_add(buf, len, cap, "Future<");
            str_rec(t->inner, buf, len, cap);
            sb_add(buf, len, cap, ">");
            break;
        default:
            sb_add(buf, len, cap, datatype_name(t->kind));
            break;
    }
}

char *typedesc_to_string(const TypeDesc *t) {
    size_t len = 0, cap = 64;
    char *buf = (char *)ak_calloc(1, cap);
    str_rec(t, &buf, &len, &cap);
    return buf;
}

ASTNode *ast_new(ASTNodeKind kind, size_t line, size_t column) {
    ASTNode *n = (ASTNode *)ak_calloc(1, sizeof(ASTNode));
    n->kind = kind;
    n->line = line;
    n->column = column;
    n->inferred_type = TYPE_VOID;
    n->resolved_variant_idx = -1;
    n->borrow_origin_param = -1;
    n->source_module_id = -1;
    return n;
}

ASTPattern *ast_pattern_new(PatternKind kind, size_t line, size_t column) {
    ASTPattern *p = (ASTPattern *)ak_calloc(1, sizeof(ASTPattern));
    p->kind = kind;
    p->line = line;
    p->column = column;
    p->resolved_variant_idx = -1;
    return p;
}

ASTPattern *ast_pattern_clone(const ASTPattern *pat) {
    if (!pat) return NULL;
    ASTPattern *c = ast_pattern_new(pat->kind, pat->line, pat->column);
    c->name = pat->name ? ak_strdup(pat->name) : NULL;
    c->enum_name = pat->enum_name ? ak_strdup(pat->enum_name) : NULL;
    c->lit_expr = ast_clone(pat->lit_expr);
    c->range_end = ast_clone(pat->range_end);
    c->inclusive = pat->inclusive;
    c->resolved_variant_idx = pat->resolved_variant_idx;
    c->is_payload_variant = pat->is_payload_variant;
    c->subpattern_count = pat->subpattern_count;
    if (pat->subpattern_count > 0) {
        c->subpatterns = (ASTPattern **)ak_calloc(pat->subpattern_count, sizeof(ASTPattern *));
        for (size_t i = 0; i < pat->subpattern_count; i++) {
            c->subpatterns[i] = ast_pattern_clone(pat->subpatterns[i]);
        }
    }
    return c;
}

void ast_pattern_free(ASTPattern *pat) {
    if (!pat) return;
    free(pat->name);
    free(pat->enum_name);
    ast_free(pat->lit_expr);
    ast_free(pat->range_end);
    for (size_t i = 0; i < pat->subpattern_count; i++) {
        ast_pattern_free(pat->subpatterns[i]);
    }
    free(pat->subpatterns);
    free(pat);
}

static ASTParam clone_param(const ASTParam *p) {
    ASTParam c = {0};
    c.name = p->name ? ak_strdup(p->name) : NULL;
    c.type = p->type;
    c.struct_name = p->struct_name ? ak_strdup(p->struct_name) : NULL;
    c.type_desc = typedesc_clone(p->type_desc);
    c.default_val = ast_clone(p->default_val);
    c.is_mut = p->is_mut;
    c.is_self = p->is_self;
    c.is_ref_self = p->is_ref_self;
    c.type_inferred = p->type_inferred;
    c.line = p->line;
    c.column = p->column;
    return c;
}

static void free_param(ASTParam *p) {
    free(p->name);
    free(p->struct_name);
    typedesc_free(p->type_desc);
    ast_free(p->default_val);
}

ASTNode *ast_clone(const ASTNode *node) {
    if (!node) return NULL;
    ASTNode *c = ast_new(node->kind, node->line, node->column);
    c->inferred_type = node->inferred_type;
    c->inferred_struct_name = node->inferred_struct_name ? ak_strdup(node->inferred_struct_name) : NULL;
    c->inferred_type_desc = typedesc_clone(node->inferred_type_desc);
    c->is_untyped_lit = node->is_untyped_lit;
    c->is_enum_variant = node->is_enum_variant;
    c->resolved_variant_idx = node->resolved_variant_idx;
    c->is_move_out = node->is_move_out;
    c->is_local_borrow = node->is_local_borrow;
    c->borrow_origin_param = node->borrow_origin_param;
    c->borrow_lifetime = node->borrow_lifetime ? ak_strdup(node->borrow_lifetime) : NULL;
    c->is_pub = node->is_pub;
    c->is_private = node->is_private;
    c->source_module_id = node->source_module_id;

    switch (node->kind) {
        case AST_FUNCTION:
            c->as.func.name = ak_strdup(node->as.func.name);
            c->as.func.param_count = node->as.func.param_count;
            if (c->as.func.param_count > 0) {
                c->as.func.params = (ASTParam *)ak_calloc(c->as.func.param_count, sizeof(ASTParam));
                for (size_t i = 0; i < c->as.func.param_count; i++) {
                    c->as.func.params[i] = clone_param(&node->as.func.params[i]);
                }
            }
            c->as.func.return_type = node->as.func.return_type;
            c->as.func.return_struct_name = node->as.func.return_struct_name ? ak_strdup(node->as.func.return_struct_name) : NULL;
            c->as.func.return_type_desc = typedesc_clone(node->as.func.return_type_desc);
            c->as.func.body = ast_clone(node->as.func.body);
            c->as.func.type_param_count = node->as.func.type_param_count;
            if (c->as.func.type_param_count > 0) {
                c->as.func.type_params = (char **)ak_calloc(c->as.func.type_param_count, sizeof(char *));
                c->as.func.type_bounds = (char **)ak_calloc(c->as.func.type_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.func.type_param_count; i++) {
                    c->as.func.type_params[i] = ak_strdup(node->as.func.type_params[i]);
                    c->as.func.type_bounds[i] = node->as.func.type_bounds && node->as.func.type_bounds[i]
                                                    ? ak_strdup(node->as.func.type_bounds[i]) : NULL;
                }
            }
            c->as.func.lifetime_param_count = node->as.func.lifetime_param_count;
            if (c->as.func.lifetime_param_count > 0) {
                c->as.func.lifetime_params = (char **)ak_calloc(c->as.func.lifetime_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.func.lifetime_param_count; i++) {
                    c->as.func.lifetime_params[i] = ak_strdup(node->as.func.lifetime_params[i]);
                }
            }
            c->as.func.is_const = node->as.func.is_const;
            c->as.func.is_inline = node->as.func.is_inline;
            c->as.func.is_unsafe = node->as.func.is_unsafe;
            c->as.func.is_async = node->as.func.is_async;
            c->as.func.is_extern = node->as.func.is_extern;
            c->as.func.is_variadic = node->as.func.is_variadic;
            c->as.func.is_no_mangle = node->as.func.is_no_mangle;
            c->as.func.is_entry = node->as.func.is_entry;
            c->as.func.is_naked = node->as.func.is_naked;
            c->as.func.section_name = node->as.func.section_name ? ak_strdup(node->as.func.section_name) : NULL;
            c->as.func.align_bytes = node->as.func.align_bytes;
            c->as.func.export_name = node->as.func.export_name ? ak_strdup(node->as.func.export_name) : NULL;
            c->as.func.mangled_override = node->as.func.mangled_override ? ak_strdup(node->as.func.mangled_override) : NULL;
            break;

        case AST_STRUCT_DECL:
            c->as.struct_decl.name = ak_strdup(node->as.struct_decl.name);
            c->as.struct_decl.field_count = node->as.struct_decl.field_count;
            c->as.struct_decl.is_packed = node->as.struct_decl.is_packed;
            c->as.struct_decl.is_repr_c = node->as.struct_decl.is_repr_c;
            c->as.struct_decl.align_bytes = node->as.struct_decl.align_bytes;
            if (c->as.struct_decl.field_count > 0) {
                c->as.struct_decl.fields = (ASTStructField *)ak_calloc(c->as.struct_decl.field_count, sizeof(ASTStructField));
                for (size_t i = 0; i < c->as.struct_decl.field_count; i++) {
                    c->as.struct_decl.fields[i].name = ak_strdup(node->as.struct_decl.fields[i].name);
                    c->as.struct_decl.fields[i].type = node->as.struct_decl.fields[i].type;
                    c->as.struct_decl.fields[i].struct_name = node->as.struct_decl.fields[i].struct_name
                                                                  ? ak_strdup(node->as.struct_decl.fields[i].struct_name) : NULL;
                    c->as.struct_decl.fields[i].type_desc = typedesc_clone(node->as.struct_decl.fields[i].type_desc);
                    c->as.struct_decl.fields[i].is_pub = node->as.struct_decl.fields[i].is_pub;
                    c->as.struct_decl.fields[i].is_private = node->as.struct_decl.fields[i].is_private;
                    c->as.struct_decl.fields[i].line = node->as.struct_decl.fields[i].line;
                    c->as.struct_decl.fields[i].column = node->as.struct_decl.fields[i].column;
                }
            }
            c->as.struct_decl.type_param_count = node->as.struct_decl.type_param_count;
            if (c->as.struct_decl.type_param_count > 0) {
                c->as.struct_decl.type_params = (char **)ak_calloc(c->as.struct_decl.type_param_count, sizeof(char *));
                c->as.struct_decl.type_bounds = (char **)ak_calloc(c->as.struct_decl.type_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.struct_decl.type_param_count; i++) {
                    c->as.struct_decl.type_params[i] = ak_strdup(node->as.struct_decl.type_params[i]);
                    c->as.struct_decl.type_bounds[i] = node->as.struct_decl.type_bounds && node->as.struct_decl.type_bounds[i]
                                                           ? ak_strdup(node->as.struct_decl.type_bounds[i]) : NULL;
                }
            }
            c->as.struct_decl.lifetime_param_count = node->as.struct_decl.lifetime_param_count;
            if (c->as.struct_decl.lifetime_param_count > 0) {
                c->as.struct_decl.lifetime_params = (char **)ak_calloc(c->as.struct_decl.lifetime_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.struct_decl.lifetime_param_count; i++) {
                    c->as.struct_decl.lifetime_params[i] = ak_strdup(node->as.struct_decl.lifetime_params[i]);
                }
            }
            break;

        case AST_ENUM_DECL:
            c->as.enum_decl.name = ak_strdup(node->as.enum_decl.name);
            c->as.enum_decl.variant_count = node->as.enum_decl.variant_count;
            if (c->as.enum_decl.variant_count > 0) {
                c->as.enum_decl.variants = (char **)ak_calloc(c->as.enum_decl.variant_count, sizeof(char *));
                c->as.enum_decl.variant_payloads = (ASTEnumPayload *)ak_calloc(c->as.enum_decl.variant_count, sizeof(ASTEnumPayload));
                for (size_t i = 0; i < c->as.enum_decl.variant_count; i++) {
                    c->as.enum_decl.variants[i] = ak_strdup(node->as.enum_decl.variants[i]);
                    if (node->as.enum_decl.variant_payloads && node->as.enum_decl.variant_payloads[i].count > 0) {
                        size_t pc = node->as.enum_decl.variant_payloads[i].count;
                        c->as.enum_decl.variant_payloads[i].count = pc;
                        c->as.enum_decl.variant_payloads[i].types = (TypeDesc **)ak_calloc(pc, sizeof(TypeDesc *));
                        for (size_t j = 0; j < pc; j++) {
                            c->as.enum_decl.variant_payloads[i].types[j] =
                                typedesc_clone(node->as.enum_decl.variant_payloads[i].types[j]);
                        }
                    }
                }
            }
            c->as.enum_decl.type_param_count = node->as.enum_decl.type_param_count;
            if (c->as.enum_decl.type_param_count > 0) {
                c->as.enum_decl.type_params = (char **)ak_calloc(c->as.enum_decl.type_param_count, sizeof(char *));
                c->as.enum_decl.type_bounds = (char **)ak_calloc(c->as.enum_decl.type_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.enum_decl.type_param_count; i++) {
                    c->as.enum_decl.type_params[i] = ak_strdup(node->as.enum_decl.type_params[i]);
                    c->as.enum_decl.type_bounds[i] = node->as.enum_decl.type_bounds && node->as.enum_decl.type_bounds[i]
                                                         ? ak_strdup(node->as.enum_decl.type_bounds[i]) : NULL;
                }
            }
            c->as.enum_decl.lifetime_param_count = node->as.enum_decl.lifetime_param_count;
            if (c->as.enum_decl.lifetime_param_count > 0) {
                c->as.enum_decl.lifetime_params = (char **)ak_calloc(c->as.enum_decl.lifetime_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.enum_decl.lifetime_param_count; i++) {
                    c->as.enum_decl.lifetime_params[i] = ak_strdup(node->as.enum_decl.lifetime_params[i]);
                }
            }
            break;

        case AST_TRAIT_DECL:
            c->as.trait_decl.name = node->as.trait_decl.name ? ak_strdup(node->as.trait_decl.name) : NULL;
            c->as.trait_decl.type_param_count = node->as.trait_decl.type_param_count;
            if (c->as.trait_decl.type_param_count > 0) {
                c->as.trait_decl.type_params = (char **)ak_calloc(c->as.trait_decl.type_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.trait_decl.type_param_count; i++) {
                    c->as.trait_decl.type_params[i] = ak_strdup(node->as.trait_decl.type_params[i]);
                }
            }
            c->as.trait_decl.assoc_type_count = node->as.trait_decl.assoc_type_count;
            if (c->as.trait_decl.assoc_type_count > 0) {
                c->as.trait_decl.assoc_types = (char **)ak_calloc(c->as.trait_decl.assoc_type_count, sizeof(char *));
                for (size_t i = 0; i < c->as.trait_decl.assoc_type_count; i++) {
                    c->as.trait_decl.assoc_types[i] = ak_strdup(node->as.trait_decl.assoc_types[i]);
                }
            }
            c->as.trait_decl.method_count = node->as.trait_decl.method_count;
            if (c->as.trait_decl.method_count > 0) {
                c->as.trait_decl.methods = (ASTNode **)ak_calloc(c->as.trait_decl.method_count, sizeof(ASTNode *));
                for (size_t i = 0; i < c->as.trait_decl.method_count; i++) {
                    c->as.trait_decl.methods[i] = ast_clone(node->as.trait_decl.methods[i]);
                }
            }
            break;

        case AST_IMPL_BLOCK:
            c->as.impl_block.trait_name = node->as.impl_block.trait_name ? ak_strdup(node->as.impl_block.trait_name) : NULL;
            c->as.impl_block.trait_type = typedesc_clone(node->as.impl_block.trait_type);
            c->as.impl_block.target_name = node->as.impl_block.target_name ? ak_strdup(node->as.impl_block.target_name) : NULL;
            c->as.impl_block.target_type = typedesc_clone(node->as.impl_block.target_type);
            c->as.impl_block.type_param_count = node->as.impl_block.type_param_count;
            if (c->as.impl_block.type_param_count > 0) {
                c->as.impl_block.type_params = (char **)ak_calloc(c->as.impl_block.type_param_count, sizeof(char *));
                c->as.impl_block.type_bounds = (char **)ak_calloc(c->as.impl_block.type_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.impl_block.type_param_count; i++) {
                    c->as.impl_block.type_params[i] = ak_strdup(node->as.impl_block.type_params[i]);
                    c->as.impl_block.type_bounds[i] = node->as.impl_block.type_bounds && node->as.impl_block.type_bounds[i]
                                                         ? ak_strdup(node->as.impl_block.type_bounds[i]) : NULL;
                }
            }
            c->as.impl_block.assoc_type_count = node->as.impl_block.assoc_type_count;
            if (c->as.impl_block.assoc_type_count > 0) {
                c->as.impl_block.assoc_types = (ASTAssocType *)ak_calloc(c->as.impl_block.assoc_type_count, sizeof(ASTAssocType));
                for (size_t i = 0; i < c->as.impl_block.assoc_type_count; i++) {
                    c->as.impl_block.assoc_types[i].name = node->as.impl_block.assoc_types[i].name
                                                               ? ak_strdup(node->as.impl_block.assoc_types[i].name) : NULL;
                    c->as.impl_block.assoc_types[i].type = typedesc_clone(node->as.impl_block.assoc_types[i].type);
                    c->as.impl_block.assoc_types[i].line = node->as.impl_block.assoc_types[i].line;
                    c->as.impl_block.assoc_types[i].column = node->as.impl_block.assoc_types[i].column;
                }
            }
            c->as.impl_block.method_count = node->as.impl_block.method_count;
            if (c->as.impl_block.method_count > 0) {
                c->as.impl_block.methods = (ASTNode **)ak_calloc(c->as.impl_block.method_count, sizeof(ASTNode *));
                for (size_t i = 0; i < c->as.impl_block.method_count; i++) {
                    c->as.impl_block.methods[i] = ast_clone(node->as.impl_block.methods[i]);
                }
            }
            c->as.impl_block.lifetime_param_count = node->as.impl_block.lifetime_param_count;
            if (c->as.impl_block.lifetime_param_count > 0) {
                c->as.impl_block.lifetime_params = (char **)ak_calloc(c->as.impl_block.lifetime_param_count, sizeof(char *));
                for (size_t i = 0; i < c->as.impl_block.lifetime_param_count; i++) {
                    c->as.impl_block.lifetime_params[i] = ak_strdup(node->as.impl_block.lifetime_params[i]);
                }
            }
            break;

        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            c->as.block.stmt_count = node->as.block.stmt_count;
            if (c->as.block.stmt_count > 0) {
                c->as.block.statements = (ASTNode **)ak_calloc(c->as.block.stmt_count, sizeof(ASTNode *));
                for (size_t i = 0; i < c->as.block.stmt_count; i++) {
                    c->as.block.statements[i] = ast_clone(node->as.block.statements[i]);
                }
            }
            break;

        case AST_VAR_DECL:
            c->as.var_decl.name = ak_strdup(node->as.var_decl.name);
            c->as.var_decl.has_declared_type = node->as.var_decl.has_declared_type;
            c->as.var_decl.declared_type = node->as.var_decl.declared_type;
            c->as.var_decl.declared_struct_name = node->as.var_decl.declared_struct_name
                                                      ? ak_strdup(node->as.var_decl.declared_struct_name) : NULL;
            c->as.var_decl.declared_type_desc = typedesc_clone(node->as.var_decl.declared_type_desc);
            c->as.var_decl.init = ast_clone(node->as.var_decl.init);
            c->as.var_decl.is_mutable = node->as.var_decl.is_mutable;
            c->as.var_decl.is_no_mangle = node->as.var_decl.is_no_mangle;
            c->as.var_decl.section_name = node->as.var_decl.section_name ? ak_strdup(node->as.var_decl.section_name) : NULL;
            c->as.var_decl.align_bytes = node->as.var_decl.align_bytes;
            c->as.var_decl.tuple_name_count = node->as.var_decl.tuple_name_count;
            if (c->as.var_decl.tuple_name_count > 0) {
                c->as.var_decl.tuple_names = (char **)ak_calloc(c->as.var_decl.tuple_name_count, sizeof(char *));
                for (size_t i = 0; i < c->as.var_decl.tuple_name_count; i++) {
                    c->as.var_decl.tuple_names[i] = ak_strdup(node->as.var_decl.tuple_names[i]);
                }
            }
            break;

        case AST_ASSIGN:
            c->as.assign.target_kind = node->as.assign.target_kind;
            c->as.assign.var_name = node->as.assign.var_name ? ak_strdup(node->as.assign.var_name) : NULL;
            c->as.assign.target_obj = ast_clone(node->as.assign.target_obj);
            c->as.assign.target_index = ast_clone(node->as.assign.target_index);
            c->as.assign.target_prop = node->as.assign.target_prop ? ak_strdup(node->as.assign.target_prop) : NULL;
            c->as.assign.op = node->as.assign.op;
            c->as.assign.expr = ast_clone(node->as.assign.expr);
            break;

        case AST_RETURN:
            c->as.ret.expr = ast_clone(node->as.ret.expr);
            break;

        case AST_DEFER:
            c->as.defer.statement = ast_clone(node->as.defer.statement);
            break;

        case AST_IF:
            c->as.if_stmt.condition = ast_clone(node->as.if_stmt.condition);
            c->as.if_stmt.then_branch = ast_clone(node->as.if_stmt.then_branch);
            c->as.if_stmt.else_branch = ast_clone(node->as.if_stmt.else_branch);
            break;

        case AST_WHILE:
            c->as.while_stmt.condition = ast_clone(node->as.while_stmt.condition);
            c->as.while_stmt.body = ast_clone(node->as.while_stmt.body);
            break;

        case AST_FOR:
            c->as.for_stmt.init = ast_clone(node->as.for_stmt.init);
            c->as.for_stmt.condition = ast_clone(node->as.for_stmt.condition);
            c->as.for_stmt.update = ast_clone(node->as.for_stmt.update);
            c->as.for_stmt.body = ast_clone(node->as.for_stmt.body);
            break;

        case AST_FOR_IN:
            c->as.for_in.variable = ak_strdup(node->as.for_in.variable);
            c->as.for_in.iterable = ast_clone(node->as.for_in.iterable);
            c->as.for_in.range_end = ast_clone(node->as.for_in.range_end);
            c->as.for_in.inclusive = node->as.for_in.inclusive;
            c->as.for_in.body = ast_clone(node->as.for_in.body);
            break;

        case AST_SWITCH:
            c->as.switch_stmt.discriminant = ast_clone(node->as.switch_stmt.discriminant);
            c->as.switch_stmt.case_count = node->as.switch_stmt.case_count;
            if (c->as.switch_stmt.case_count > 0) {
                c->as.switch_stmt.cases = (ASTSwitchCase *)ak_calloc(c->as.switch_stmt.case_count, sizeof(ASTSwitchCase));
                for (size_t i = 0; i < c->as.switch_stmt.case_count; i++) {
                    c->as.switch_stmt.cases[i].value = ast_clone(node->as.switch_stmt.cases[i].value);
                    c->as.switch_stmt.cases[i].line = node->as.switch_stmt.cases[i].line;
                    c->as.switch_stmt.cases[i].column = node->as.switch_stmt.cases[i].column;
                    size_t sc = node->as.switch_stmt.cases[i].stmt_count;
                    c->as.switch_stmt.cases[i].stmt_count = sc;
                    if (sc > 0) {
                        c->as.switch_stmt.cases[i].statements = (ASTNode **)ak_calloc(sc, sizeof(ASTNode *));
                        for (size_t j = 0; j < sc; j++) {
                            c->as.switch_stmt.cases[i].statements[j] = ast_clone(node->as.switch_stmt.cases[i].statements[j]);
                        }
                    }
                }
            }
            break;

        case AST_MATCH:
            c->as.match_stmt.discriminant = ast_clone(node->as.match_stmt.discriminant);
            c->as.match_stmt.arm_count = node->as.match_stmt.arm_count;
            if (c->as.match_stmt.arm_count > 0) {
                c->as.match_stmt.arms = (ASTMatchArm *)ak_calloc(c->as.match_stmt.arm_count, sizeof(ASTMatchArm));
                for (size_t i = 0; i < c->as.match_stmt.arm_count; i++) {
                    c->as.match_stmt.arms[i].pattern = ast_pattern_clone(node->as.match_stmt.arms[i].pattern);
                    c->as.match_stmt.arms[i].guard = ast_clone(node->as.match_stmt.arms[i].guard);
                    c->as.match_stmt.arms[i].body = ast_clone(node->as.match_stmt.arms[i].body);
                    c->as.match_stmt.arms[i].line = node->as.match_stmt.arms[i].line;
                    c->as.match_stmt.arms[i].column = node->as.match_stmt.arms[i].column;
                }
            }
            break;

        case AST_CALL:
            c->as.call.callee = node->as.call.callee ? ak_strdup(node->as.call.callee) : NULL;
            c->as.call.callee_expr = ast_clone(node->as.call.callee_expr);
            c->as.call.resolved_callee = node->as.call.resolved_callee ? ak_strdup(node->as.call.resolved_callee) : NULL;
            c->as.call.is_indirect_fn = node->as.call.is_indirect_fn;
            c->as.call.is_method_call = node->as.call.is_method_call;
            c->as.call.is_async_call = node->as.call.is_async_call;
            c->as.call.arg_count = node->as.call.arg_count;
            if (c->as.call.arg_count > 0) {
                c->as.call.args = (ASTNode **)ak_calloc(c->as.call.arg_count, sizeof(ASTNode *));
                for (size_t i = 0; i < c->as.call.arg_count; i++) {
                    c->as.call.args[i] = ast_clone(node->as.call.args[i]);
                }
            }
            c->as.call.type_arg_count = node->as.call.type_arg_count;
            if (c->as.call.type_arg_count > 0) {
                c->as.call.type_args = (TypeDesc **)ak_calloc(c->as.call.type_arg_count, sizeof(TypeDesc *));
                for (size_t i = 0; i < c->as.call.type_arg_count; i++) {
                    c->as.call.type_args[i] = typedesc_clone(node->as.call.type_args[i]);
                }
            }
            break;

        case AST_CLOSURE:
            c->as.closure.param_count = node->as.closure.param_count;
            if (c->as.closure.param_count > 0) {
                c->as.closure.params = (ASTParam *)ak_calloc(c->as.closure.param_count, sizeof(ASTParam));
                for (size_t i = 0; i < c->as.closure.param_count; i++) {
                    c->as.closure.params[i] = clone_param(&node->as.closure.params[i]);
                }
            }
            c->as.closure.return_type = node->as.closure.return_type;
            c->as.closure.return_type_desc = typedesc_clone(node->as.closure.return_type_desc);
            c->as.closure.body = ast_clone(node->as.closure.body);
            c->as.closure.lifted_fn_name = node->as.closure.lifted_fn_name ? ak_strdup(node->as.closure.lifted_fn_name) : NULL;
            break;

        case AST_ARRAY_LIT:
            c->as.array_lit.element_count = node->as.array_lit.element_count;
            if (c->as.array_lit.element_count > 0) {
                c->as.array_lit.elements = (ASTNode **)ak_calloc(c->as.array_lit.element_count, sizeof(ASTNode *));
                for (size_t i = 0; i < c->as.array_lit.element_count; i++) {
                    c->as.array_lit.elements[i] = ast_clone(node->as.array_lit.elements[i]);
                }
            }
            break;

        case AST_ARRAY_REPEAT:
            c->as.array_repeat.value = ast_clone(node->as.array_repeat.value);
            c->as.array_repeat.count_expr = ast_clone(node->as.array_repeat.count_expr);
            c->as.array_repeat.resolved_count = node->as.array_repeat.resolved_count;
            break;

        case AST_TUPLE_LIT:
            c->as.tuple_lit.element_count = node->as.tuple_lit.element_count;
            if (c->as.tuple_lit.element_count > 0) {
                c->as.tuple_lit.elements = (ASTNode **)ak_calloc(c->as.tuple_lit.element_count, sizeof(ASTNode *));
                for (size_t i = 0; i < c->as.tuple_lit.element_count; i++) {
                    c->as.tuple_lit.elements[i] = ast_clone(node->as.tuple_lit.elements[i]);
                }
            }
            break;

        case AST_INDEX_EXPR:
            c->as.index_expr.object = ast_clone(node->as.index_expr.object);
            c->as.index_expr.index = ast_clone(node->as.index_expr.index);
            break;

        case AST_STRUCT_LIT:
            c->as.struct_lit.struct_name = ak_strdup(node->as.struct_lit.struct_name);
            c->as.struct_lit.field_count = node->as.struct_lit.field_count;
            if (c->as.struct_lit.field_count > 0) {
                c->as.struct_lit.fields = (ASTStructInitField *)ak_calloc(c->as.struct_lit.field_count, sizeof(ASTStructInitField));
                for (size_t i = 0; i < c->as.struct_lit.field_count; i++) {
                    c->as.struct_lit.fields[i].name = ak_strdup(node->as.struct_lit.fields[i].name);
                    c->as.struct_lit.fields[i].value = ast_clone(node->as.struct_lit.fields[i].value);
                }
            }
            c->as.struct_lit.type_arg_count = node->as.struct_lit.type_arg_count;
            if (c->as.struct_lit.type_arg_count > 0) {
                c->as.struct_lit.type_args = (TypeDesc **)ak_calloc(c->as.struct_lit.type_arg_count, sizeof(TypeDesc *));
                for (size_t i = 0; i < c->as.struct_lit.type_arg_count; i++) {
                    c->as.struct_lit.type_args[i] = typedesc_clone(node->as.struct_lit.type_args[i]);
                }
            }
            break;

        case AST_MEMBER_EXPR:
            c->as.member_expr.object = ast_clone(node->as.member_expr.object);
            c->as.member_expr.property = ak_strdup(node->as.member_expr.property);
            c->as.member_expr.tuple_index = node->as.member_expr.tuple_index;
            c->as.member_expr.is_static_path = node->as.member_expr.is_static_path;
            c->as.member_expr.type_arg_count = node->as.member_expr.type_arg_count;
            if (c->as.member_expr.type_arg_count > 0) {
                c->as.member_expr.type_args = (TypeDesc **)ak_calloc(c->as.member_expr.type_arg_count, sizeof(TypeDesc *));
                for (size_t i = 0; i < c->as.member_expr.type_arg_count; i++) {
                    c->as.member_expr.type_args[i] = typedesc_clone(node->as.member_expr.type_args[i]);
                }
            }
            break;

        case AST_CAST:
            c->as.cast_expr.expr = ast_clone(node->as.cast_expr.expr);
            c->as.cast_expr.target_type = node->as.cast_expr.target_type;
            c->as.cast_expr.target_struct_name = node->as.cast_expr.target_struct_name
                                                     ? ak_strdup(node->as.cast_expr.target_struct_name) : NULL;
            c->as.cast_expr.target_type_desc = typedesc_clone(node->as.cast_expr.target_type_desc);
            break;

        case AST_BINARY_OP:
            c->as.binary.op = node->as.binary.op;
            c->as.binary.left = ast_clone(node->as.binary.left);
            c->as.binary.right = ast_clone(node->as.binary.right);
            break;

        case AST_STATIC_ASSERT:
            c->as.static_assert.cond = ast_clone(node->as.static_assert.cond);
            c->as.static_assert.message = node->as.static_assert.message ? ak_strdup(node->as.static_assert.message) : NULL;
            break;

        case AST_UNARY_OP:
            c->as.unary.op = node->as.unary.op;
            c->as.unary.operand = ast_clone(node->as.unary.operand);
            c->as.unary.is_mut_ref = node->as.unary.is_mut_ref;
            c->as.unary.is_raw_addr = node->as.unary.is_raw_addr;
            c->as.unary.is_await = node->as.unary.is_await;
            c->as.unary.is_try = node->as.unary.is_try;
            break;

        case AST_INTEGER:
            c->as.int_lit.value = node->as.int_lit.value;
            c->as.int_lit.explicit_type = node->as.int_lit.explicit_type;
            break;
        case AST_FLOAT:
            c->as.float_lit.value = node->as.float_lit.value;
            c->as.float_lit.explicit_type = node->as.float_lit.explicit_type;
            break;
        case AST_STRING:
            c->as.str_lit.value = ak_strdup(node->as.str_lit.value);
            break;
        case AST_CHAR:
            c->as.char_lit.value = ak_strdup(node->as.char_lit.value);
            break;
        case AST_BOOL:
            c->as.bool_lit.value = node->as.bool_lit.value;
            break;
        case AST_IDENTIFIER:
            c->as.ident.name = ak_strdup(node->as.ident.name);
            break;
        case AST_ASM:
            c->as.inline_asm.code = node->as.inline_asm.code ? ak_strdup(node->as.inline_asm.code) : NULL;
            break;
        default:
            break;
    }
    return c;
}

void ast_free(ASTNode *node) {
    if (!node) return;
    free(node->inferred_struct_name);
    free(node->borrow_lifetime);
    typedesc_free(node->inferred_type_desc);

    switch (node->kind) {
        case AST_PROGRAM:
            for (size_t i = 0; i < node->as.program.import_count; i++) free(node->as.program.imports[i]);
            free(node->as.program.imports);
            for (size_t i = 0; i < node->as.program.module_count; i++) free(node->as.program.module_paths[i]);
            free(node->as.program.module_paths);
            free(node->as.program.module_has_vis);
            for (size_t i = 0; i < node->as.program.struct_count; i++) ast_free(node->as.program.structs[i]);
            free(node->as.program.structs);
            for (size_t i = 0; i < node->as.program.enum_count; i++) ast_free(node->as.program.enums[i]);
            free(node->as.program.enums);
            for (size_t i = 0; i < node->as.program.trait_count; i++) ast_free(node->as.program.traits[i]);
            free(node->as.program.traits);
            for (size_t i = 0; i < node->as.program.impl_count; i++) ast_free(node->as.program.impls[i]);
            free(node->as.program.impls);
            for (size_t i = 0; i < node->as.program.function_count; i++) ast_free(node->as.program.functions[i]);
            free(node->as.program.functions);
            for (size_t i = 0; i < node->as.program.extern_fn_count; i++) ast_free(node->as.program.extern_fns[i]);
            free(node->as.program.extern_fns);
            for (size_t i = 0; i < node->as.program.stmt_count; i++) ast_free(node->as.program.statements[i]);
            free(node->as.program.statements);
            break;

        case AST_FUNCTION:
            free(node->as.func.name);
            free(node->as.func.return_struct_name);
            typedesc_free(node->as.func.return_type_desc);
            free(node->as.func.section_name);
            free(node->as.func.export_name);
            free(node->as.func.mangled_override);
            for (size_t i = 0; i < node->as.func.param_count; i++) {
                free_param(&node->as.func.params[i]);
            }
            free(node->as.func.params);
            for (size_t i = 0; i < node->as.func.type_param_count; i++) {
                free(node->as.func.type_params[i]);
                if (node->as.func.type_bounds) free(node->as.func.type_bounds[i]);
            }
            free(node->as.func.type_params);
            free(node->as.func.type_bounds);
            for (size_t i = 0; i < node->as.func.lifetime_param_count; i++) free(node->as.func.lifetime_params[i]);
            free(node->as.func.lifetime_params);
            ast_free(node->as.func.body);
            break;

        case AST_STRUCT_DECL:
            free(node->as.struct_decl.name);
            for (size_t i = 0; i < node->as.struct_decl.field_count; i++) {
                free(node->as.struct_decl.fields[i].name);
                free(node->as.struct_decl.fields[i].struct_name);
                typedesc_free(node->as.struct_decl.fields[i].type_desc);
            }
            free(node->as.struct_decl.fields);
            for (size_t i = 0; i < node->as.struct_decl.type_param_count; i++) {
                free(node->as.struct_decl.type_params[i]);
                if (node->as.struct_decl.type_bounds) free(node->as.struct_decl.type_bounds[i]);
            }
            free(node->as.struct_decl.type_params);
            free(node->as.struct_decl.type_bounds);
            for (size_t i = 0; i < node->as.struct_decl.lifetime_param_count; i++) free(node->as.struct_decl.lifetime_params[i]);
            free(node->as.struct_decl.lifetime_params);
            break;

        case AST_ENUM_DECL:
            free(node->as.enum_decl.name);
            for (size_t i = 0; i < node->as.enum_decl.variant_count; i++) {
                free(node->as.enum_decl.variants[i]);
                if (node->as.enum_decl.variant_payloads) {
                    for (size_t j = 0; j < node->as.enum_decl.variant_payloads[i].count; j++) {
                        typedesc_free(node->as.enum_decl.variant_payloads[i].types[j]);
                    }
                    free(node->as.enum_decl.variant_payloads[i].types);
                }
            }
            free(node->as.enum_decl.variants);
            free(node->as.enum_decl.variant_payloads);
            for (size_t i = 0; i < node->as.enum_decl.type_param_count; i++) {
                free(node->as.enum_decl.type_params[i]);
                if (node->as.enum_decl.type_bounds) free(node->as.enum_decl.type_bounds[i]);
            }
            free(node->as.enum_decl.type_params);
            free(node->as.enum_decl.type_bounds);
            for (size_t i = 0; i < node->as.enum_decl.lifetime_param_count; i++) free(node->as.enum_decl.lifetime_params[i]);
            free(node->as.enum_decl.lifetime_params);
            break;

        case AST_TRAIT_DECL:
            free(node->as.trait_decl.name);
            for (size_t i = 0; i < node->as.trait_decl.type_param_count; i++) {
                free(node->as.trait_decl.type_params[i]);
            }
            free(node->as.trait_decl.type_params);
            for (size_t i = 0; i < node->as.trait_decl.assoc_type_count; i++) {
                free(node->as.trait_decl.assoc_types[i]);
            }
            free(node->as.trait_decl.assoc_types);
            for (size_t i = 0; i < node->as.trait_decl.method_count; i++) {
                ast_free(node->as.trait_decl.methods[i]);
            }
            free(node->as.trait_decl.methods);
            break;

        case AST_IMPL_BLOCK:
            free(node->as.impl_block.trait_name);
            typedesc_free(node->as.impl_block.trait_type);
            free(node->as.impl_block.target_name);
            typedesc_free(node->as.impl_block.target_type);
            for (size_t i = 0; i < node->as.impl_block.type_param_count; i++) {
                free(node->as.impl_block.type_params[i]);
                if (node->as.impl_block.type_bounds) free(node->as.impl_block.type_bounds[i]);
            }
            free(node->as.impl_block.type_params);
            free(node->as.impl_block.type_bounds);
            for (size_t i = 0; i < node->as.impl_block.assoc_type_count; i++) {
                free(node->as.impl_block.assoc_types[i].name);
                typedesc_free(node->as.impl_block.assoc_types[i].type);
            }
            free(node->as.impl_block.assoc_types);
            for (size_t i = 0; i < node->as.impl_block.lifetime_param_count; i++) free(node->as.impl_block.lifetime_params[i]);
            free(node->as.impl_block.lifetime_params);
            for (size_t i = 0; i < node->as.impl_block.method_count; i++) {
                ast_free(node->as.impl_block.methods[i]);
            }
            free(node->as.impl_block.methods);
            break;

        case AST_EXTERN_BLOCK:
            free(node->as.extern_block.abi);
            for (size_t i = 0; i < node->as.extern_block.function_count; i++) {
                ast_free(node->as.extern_block.functions[i]);
            }
            free(node->as.extern_block.functions);
            break;

        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < node->as.block.stmt_count; i++) {
                ast_free(node->as.block.statements[i]);
            }
            free(node->as.block.statements);
            break;

        case AST_VAR_DECL:
            free(node->as.var_decl.name);
            free(node->as.var_decl.declared_struct_name);
            typedesc_free(node->as.var_decl.declared_type_desc);
            free(node->as.var_decl.section_name);
            ast_free(node->as.var_decl.init);
            for (size_t i = 0; i < node->as.var_decl.tuple_name_count; i++) {
                free(node->as.var_decl.tuple_names[i]);
            }
            free(node->as.var_decl.tuple_names);
            break;

        case AST_ASSIGN:
            free(node->as.assign.var_name);
            free(node->as.assign.target_prop);
            ast_free(node->as.assign.target_obj);
            ast_free(node->as.assign.target_index);
            ast_free(node->as.assign.expr);
            break;

        case AST_RETURN:
            ast_free(node->as.ret.expr);
            break;

        case AST_DEFER:
            ast_free(node->as.defer.statement);
            break;

        case AST_IF:
            ast_free(node->as.if_stmt.condition);
            ast_free(node->as.if_stmt.then_branch);
            ast_free(node->as.if_stmt.else_branch);
            break;

        case AST_WHILE:
            ast_free(node->as.while_stmt.condition);
            ast_free(node->as.while_stmt.body);
            break;

        case AST_FOR:
            ast_free(node->as.for_stmt.init);
            ast_free(node->as.for_stmt.condition);
            ast_free(node->as.for_stmt.update);
            ast_free(node->as.for_stmt.body);
            break;

        case AST_FOR_IN:
            free(node->as.for_in.variable);
            ast_free(node->as.for_in.iterable);
            ast_free(node->as.for_in.range_end);
            ast_free(node->as.for_in.body);
            break;

        case AST_SWITCH:
            ast_free(node->as.switch_stmt.discriminant);
            for (size_t i = 0; i < node->as.switch_stmt.case_count; i++) {
                ast_free(node->as.switch_stmt.cases[i].value);
                for (size_t j = 0; j < node->as.switch_stmt.cases[i].stmt_count; j++) {
                    ast_free(node->as.switch_stmt.cases[i].statements[j]);
                }
                free(node->as.switch_stmt.cases[i].statements);
            }
            free(node->as.switch_stmt.cases);
            break;

        case AST_MATCH:
            ast_free(node->as.match_stmt.discriminant);
            for (size_t i = 0; i < node->as.match_stmt.arm_count; i++) {
                ast_pattern_free(node->as.match_stmt.arms[i].pattern);
                ast_free(node->as.match_stmt.arms[i].guard);
                ast_free(node->as.match_stmt.arms[i].body);
            }
            free(node->as.match_stmt.arms);
            break;

        case AST_CALL:
            free(node->as.call.callee);
            free(node->as.call.resolved_callee);
            ast_free(node->as.call.callee_expr);
            for (size_t i = 0; i < node->as.call.arg_count; i++) {
                ast_free(node->as.call.args[i]);
            }
            free(node->as.call.args);
            for (size_t i = 0; i < node->as.call.type_arg_count; i++) {
                typedesc_free(node->as.call.type_args[i]);
            }
            free(node->as.call.type_args);
            break;

        case AST_CLOSURE:
            for (size_t i = 0; i < node->as.closure.param_count; i++) {
                free_param(&node->as.closure.params[i]);
            }
            free(node->as.closure.params);
            typedesc_free(node->as.closure.return_type_desc);
            ast_free(node->as.closure.body);
            for (size_t i = 0; i < node->as.closure.capture_count; i++) {
                free(node->as.closure.captures[i]);
                if (node->as.closure.capture_struct_names) free(node->as.closure.capture_struct_names[i]);
                if (node->as.closure.capture_type_descs) typedesc_free(node->as.closure.capture_type_descs[i]);
            }
            free(node->as.closure.captures);
            free(node->as.closure.capture_types);
            free(node->as.closure.capture_struct_names);
            free(node->as.closure.capture_type_descs);
            free(node->as.closure.lifted_fn_name);
            break;

        case AST_ARRAY_LIT:
            for (size_t i = 0; i < node->as.array_lit.element_count; i++) {
                ast_free(node->as.array_lit.elements[i]);
            }
            free(node->as.array_lit.elements);
            break;

        case AST_ARRAY_REPEAT:
            ast_free(node->as.array_repeat.value);
            ast_free(node->as.array_repeat.count_expr);
            break;

        case AST_TUPLE_LIT:
            for (size_t i = 0; i < node->as.tuple_lit.element_count; i++) {
                ast_free(node->as.tuple_lit.elements[i]);
            }
            free(node->as.tuple_lit.elements);
            break;

        case AST_INDEX_EXPR:
            ast_free(node->as.index_expr.object);
            ast_free(node->as.index_expr.index);
            break;

        case AST_STRUCT_LIT:
            free(node->as.struct_lit.struct_name);
            for (size_t i = 0; i < node->as.struct_lit.field_count; i++) {
                free(node->as.struct_lit.fields[i].name);
                ast_free(node->as.struct_lit.fields[i].value);
            }
            free(node->as.struct_lit.fields);
            for (size_t i = 0; i < node->as.struct_lit.type_arg_count; i++) {
                typedesc_free(node->as.struct_lit.type_args[i]);
            }
            free(node->as.struct_lit.type_args);
            break;

        case AST_MEMBER_EXPR:
            ast_free(node->as.member_expr.object);
            free(node->as.member_expr.property);
            for (size_t i = 0; i < node->as.member_expr.type_arg_count; i++) {
                typedesc_free(node->as.member_expr.type_args[i]);
            }
            free(node->as.member_expr.type_args);
            break;

        case AST_CAST:
            ast_free(node->as.cast_expr.expr);
            free(node->as.cast_expr.target_struct_name);
            typedesc_free(node->as.cast_expr.target_type_desc);
            break;

        case AST_BINARY_OP:
            ast_free(node->as.binary.left);
            ast_free(node->as.binary.right);
            break;

        case AST_STATIC_ASSERT:
            ast_free(node->as.static_assert.cond);
            free(node->as.static_assert.message);
            break;

        case AST_UNARY_OP:
            ast_free(node->as.unary.operand);
            break;

        case AST_STRING:
            free(node->as.str_lit.value);
            break;

        case AST_CHAR:
            free(node->as.char_lit.value);
            break;

        case AST_IDENTIFIER:
            free(node->as.ident.name);
            break;

        case AST_ASM:
            free(node->as.inline_asm.code);
            break;

        default:
            break;
    }

    free(node);
}

static void print_indent(int indent) {
    for (int i = 0; i < indent; i++) putchar(' ');
}

void ast_dump(const ASTNode *node, int indent) {
    if (!node) return;
    print_indent(indent);
    switch (node->kind) {
        case AST_PROGRAM:
            printf("Program (structs=%zu, enums=%zu, traits=%zu, impls=%zu, funcs=%zu, stmts=%zu)\n",
                   node->as.program.struct_count, node->as.program.enum_count,
                   node->as.program.trait_count, node->as.program.impl_count,
                   node->as.program.function_count, node->as.program.stmt_count);
            for (size_t i = 0; i < node->as.program.struct_count; i++)
                ast_dump(node->as.program.structs[i], indent + 2);
            for (size_t i = 0; i < node->as.program.enum_count; i++)
                ast_dump(node->as.program.enums[i], indent + 2);
            for (size_t i = 0; i < node->as.program.trait_count; i++)
                ast_dump(node->as.program.traits[i], indent + 2);
            for (size_t i = 0; i < node->as.program.impl_count; i++)
                ast_dump(node->as.program.impls[i], indent + 2);
            for (size_t i = 0; i < node->as.program.stmt_count; i++)
                ast_dump(node->as.program.statements[i], indent + 2);
            for (size_t i = 0; i < node->as.program.function_count; i++)
                ast_dump(node->as.program.functions[i], indent + 2);
            break;
        case AST_FUNCTION:
            printf("Function %s : %s\n", node->as.func.name, datatype_name(node->as.func.return_type));
            ast_dump(node->as.func.body, indent + 2);
            break;
        case AST_STRUCT_DECL:
            printf("StructDecl %s (fields=%zu)\n", node->as.struct_decl.name, node->as.struct_decl.field_count);
            break;
        case AST_ENUM_DECL:
            printf("EnumDecl %s (variants=%zu)\n", node->as.enum_decl.name, node->as.enum_decl.variant_count);
            break;
        case AST_TRAIT_DECL:
            printf("TraitDecl %s (methods=%zu)\n", node->as.trait_decl.name, node->as.trait_decl.method_count);
            break;
        case AST_IMPL_BLOCK:
            printf("ImplBlock %s for %s (methods=%zu)\n",
                   node->as.impl_block.trait_name ? node->as.impl_block.trait_name : "<inherent>",
                   node->as.impl_block.target_name ? node->as.impl_block.target_name : "?",
                   node->as.impl_block.method_count);
            break;
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            printf("%s (%zu)\n", node->kind == AST_UNSAFE_BLOCK ? "UnsafeBlock" : "Block", node->as.block.stmt_count);
            for (size_t i = 0; i < node->as.block.stmt_count; i++)
                ast_dump(node->as.block.statements[i], indent + 2);
            break;
        case AST_VAR_DECL:
            printf("%s %s\n", node->as.var_decl.is_mutable ? "VarDecl" : "ConstDecl", node->as.var_decl.name);
            if (node->as.var_decl.init) ast_dump(node->as.var_decl.init, indent + 2);
            break;
        case AST_ASSIGN:
            printf("Assign (%s)\n", token_type_name(node->as.assign.op));
            ast_dump(node->as.assign.expr, indent + 2);
            break;
        case AST_RETURN:
            printf("Return\n");
            if (node->as.ret.expr) ast_dump(node->as.ret.expr, indent + 2);
            break;
        case AST_DEFER:
            printf("Defer\n");
            ast_dump(node->as.defer.statement, indent + 2);
            break;
        case AST_IF:
            printf("If\n");
            ast_dump(node->as.if_stmt.condition, indent + 2);
            ast_dump(node->as.if_stmt.then_branch, indent + 2);
            if (node->as.if_stmt.else_branch) ast_dump(node->as.if_stmt.else_branch, indent + 2);
            break;
        case AST_WHILE:
            printf("While\n");
            ast_dump(node->as.while_stmt.condition, indent + 2);
            ast_dump(node->as.while_stmt.body, indent + 2);
            break;
        case AST_FOR:
            printf("For\n");
            if (node->as.for_stmt.init) ast_dump(node->as.for_stmt.init, indent + 2);
            if (node->as.for_stmt.condition) ast_dump(node->as.for_stmt.condition, indent + 2);
            if (node->as.for_stmt.update) ast_dump(node->as.for_stmt.update, indent + 2);
            ast_dump(node->as.for_stmt.body, indent + 2);
            break;
        case AST_FOR_IN:
            printf("ForIn %s\n", node->as.for_in.variable);
            ast_dump(node->as.for_in.iterable, indent + 2);
            if (node->as.for_in.range_end) ast_dump(node->as.for_in.range_end, indent + 2);
            ast_dump(node->as.for_in.body, indent + 2);
            break;
        case AST_SWITCH:
            printf("Switch (%zu cases)\n", node->as.switch_stmt.case_count);
            ast_dump(node->as.switch_stmt.discriminant, indent + 2);
            break;
        case AST_MATCH:
            printf("Match (%zu arms)\n", node->as.match_stmt.arm_count);
            ast_dump(node->as.match_stmt.discriminant, indent + 2);
            break;
        case AST_STATIC_ASSERT:
            printf("StaticAssert\n");
            ast_dump(node->as.static_assert.cond, indent + 2);
            break;
        case AST_BREAK: printf("Break\n"); break;
        case AST_CONTINUE: printf("Continue\n"); break;
        case AST_CALL:
            printf("Call %s (%zu args)\n", node->as.call.callee ? node->as.call.callee : "<expr>", node->as.call.arg_count);
            for (size_t i = 0; i < node->as.call.arg_count; i++)
                ast_dump(node->as.call.args[i], indent + 2);
            break;
        case AST_CLOSURE:
            printf("Closure (%zu params)\n", node->as.closure.param_count);
            ast_dump(node->as.closure.body, indent + 2);
            break;
        case AST_ARRAY_LIT:
            printf("ArrayLiteral (%zu)\n", node->as.array_lit.element_count);
            for (size_t i = 0; i < node->as.array_lit.element_count; i++)
                ast_dump(node->as.array_lit.elements[i], indent + 2);
            break;
        case AST_ARRAY_REPEAT:
            printf("ArrayRepeat\n");
            ast_dump(node->as.array_repeat.value, indent + 2);
            ast_dump(node->as.array_repeat.count_expr, indent + 2);
            break;
        case AST_TUPLE_LIT:
            printf("TupleLiteral (%zu)\n", node->as.tuple_lit.element_count);
            for (size_t i = 0; i < node->as.tuple_lit.element_count; i++)
                ast_dump(node->as.tuple_lit.elements[i], indent + 2);
            break;
        case AST_INDEX_EXPR:
            printf("IndexExpr\n");
            ast_dump(node->as.index_expr.object, indent + 2);
            ast_dump(node->as.index_expr.index, indent + 2);
            break;
        case AST_STRUCT_LIT:
            printf("StructLiteral %s\n", node->as.struct_lit.struct_name);
            break;
        case AST_MEMBER_EXPR:
            printf("MemberExpr .%s\n", node->as.member_expr.property);
            ast_dump(node->as.member_expr.object, indent + 2);
            break;
        case AST_CAST:
            printf("Cast -> %s\n", datatype_name(node->as.cast_expr.target_type));
            ast_dump(node->as.cast_expr.expr, indent + 2);
            break;
        case AST_BINARY_OP:
            printf("BinaryOp %s\n", token_type_name(node->as.binary.op));
            ast_dump(node->as.binary.left, indent + 2);
            ast_dump(node->as.binary.right, indent + 2);
            break;
        case AST_UNARY_OP:
            printf("UnaryOp %s\n", token_type_name(node->as.unary.op));
            ast_dump(node->as.unary.operand, indent + 2);
            break;
        case AST_INTEGER: printf("Integer %lld\n", (long long)node->as.int_lit.value); break;
        case AST_FLOAT: printf("Float %g\n", node->as.float_lit.value); break;
        case AST_STRING: printf("String \"%s\"\n", node->as.str_lit.value); break;
        case AST_CHAR: printf("Char '%s'\n", node->as.char_lit.value); break;
        case AST_BOOL: printf("Bool %s\n", node->as.bool_lit.value ? "true" : "false"); break;
        case AST_NULL: printf("Null\n"); break;
        case AST_IDENTIFIER: printf("Identifier %s\n", node->as.ident.name); break;
        case AST_ASM: printf("Asm \"%s\"\n", node->as.inline_asm.code ? node->as.inline_asm.code : ""); break;
        default: break;
    }
}
