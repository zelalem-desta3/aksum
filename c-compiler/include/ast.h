#ifndef AKSUM_AST_H
#define AKSUM_AST_H

#include "token.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    TYPE_VOID = 0,
    TYPE_I8,
    TYPE_I16,
    TYPE_I32,
    TYPE_I64,
    TYPE_U8,
    TYPE_U16,
    TYPE_U32,
    TYPE_U64,
    TYPE_USIZE,
    TYPE_F32,
    TYPE_F64,
    TYPE_STRING,
    TYPE_CHAR,
    TYPE_BOOL,
    TYPE_ARRAY,
    TYPE_STRUCT,
    TYPE_ENUM,
    TYPE_TUPLE,
    TYPE_FN,
    TYPE_REF,
    TYPE_PTR,
    TYPE_FUTURE,
    TYPE_NEVER,
    TYPE_GENERIC,
    TYPE_ERROR
} DataType;

typedef struct TypeDesc TypeDesc;
struct TypeDesc {
    DataType kind;
    char *name;
    TypeDesc **params;
    size_t param_count;
    TypeDesc *inner;
    size_t array_len;
    bool is_fixed_size;
    bool is_mut;
    char *lifetime;
    char **lifetime_args;
    size_t lifetime_arg_count;
};

const char *datatype_name(DataType t);
bool datatype_is_int(DataType t);
bool datatype_is_signed_int(DataType t);
bool datatype_is_unsigned_int(DataType t);
bool datatype_is_float(DataType t);
int datatype_bit_width(DataType t);

TypeDesc *typedesc_new(DataType kind);
TypeDesc *typedesc_named(DataType kind, const char *name);
TypeDesc *typedesc_clone(const TypeDesc *t);
void typedesc_free(TypeDesc *t);
bool typedesc_equals(const TypeDesc *a, const TypeDesc *b);
char *typedesc_mangle(const TypeDesc *t);
char *typedesc_to_string(const TypeDesc *t);

typedef enum {
    AST_PROGRAM = 0,
    AST_FUNCTION,
    AST_STRUCT_DECL,
    AST_ENUM_DECL,
    AST_TRAIT_DECL,
    AST_IMPL_BLOCK,
    AST_BLOCK,
    AST_VAR_DECL,
    AST_ASSIGN,
    AST_RETURN,
    AST_DEFER,
    AST_IF,
    AST_WHILE,
    AST_FOR,
    AST_FOR_IN,
    AST_SWITCH,
    AST_MATCH,
    AST_UNSAFE_BLOCK,
    AST_EXTERN_BLOCK,
    AST_STATIC_ASSERT,
    AST_BREAK,
    AST_CONTINUE,
    AST_CALL,
    AST_CLOSURE,
    AST_ARRAY_LIT,
    AST_ARRAY_REPEAT,
    AST_TUPLE_LIT,
    AST_INDEX_EXPR,
    AST_STRUCT_LIT,
    AST_MEMBER_EXPR,
    AST_CAST,
    AST_BINARY_OP,
    AST_UNARY_OP,
    AST_INTEGER,
    AST_FLOAT,
    AST_STRING,
    AST_CHAR,
    AST_BOOL,
    AST_NULL,
    AST_IDENTIFIER,
    AST_ASM
} ASTNodeKind;

typedef struct ASTNode ASTNode;

typedef struct {
    char *name;
    DataType type;
    char *struct_name;
    TypeDesc *type_desc;
    ASTNode *default_val;
    bool is_mut;
    bool is_self;
    bool is_ref_self;
    bool type_inferred;
    size_t line;
    size_t column;
} ASTParam;

typedef struct {
    char *name;
    DataType type;
    char *struct_name;
    TypeDesc *type_desc;
    bool is_pub;
    bool is_private;
    size_t line;
    size_t column;
} ASTStructField;

typedef struct {
    char *name;
    TypeDesc *type;
    size_t line;
    size_t column;
} ASTAssocType;

typedef struct {
    TypeDesc **types;
    size_t count;
} ASTEnumPayload;

typedef struct {
    char *name;
    ASTNode *value;
} ASTStructInitField;

typedef struct {
    ASTNode *value; /* NULL => default */
    ASTNode **statements;
    size_t stmt_count;
    size_t line;
    size_t column;
} ASTSwitchCase;

typedef enum {
    PAT_WILDCARD = 0,
    PAT_BIND,
    PAT_LITERAL,
    PAT_RANGE,
    PAT_TUPLE,
    PAT_VARIANT
} PatternKind;

typedef struct ASTPattern ASTPattern;
struct ASTPattern {
    PatternKind kind;
    size_t line;
    size_t column;
    char *name;
    char *enum_name;
    ASTNode *lit_expr;
    ASTNode *range_end;
    bool inclusive;
    ASTPattern **subpatterns;
    size_t subpattern_count;
    int resolved_variant_idx;
    bool is_payload_variant;
};

typedef struct {
    ASTPattern *pattern;
    ASTNode *guard;
    ASTNode *body;
    size_t line;
    size_t column;
} ASTMatchArm;

typedef enum {
    ASSIGN_TARGET_VAR = 0,
    ASSIGN_TARGET_INDEX,
    ASSIGN_TARGET_MEMBER,
    ASSIGN_TARGET_DEREF
} AssignTargetKind;

struct ASTNode {
    ASTNodeKind kind;
    size_t line;
    size_t column;
    DataType inferred_type;
    char *inferred_struct_name;
    TypeDesc *inferred_type_desc;
    bool is_untyped_lit;
    bool is_enum_variant;
    int resolved_variant_idx;
    bool is_move_out;
    bool is_local_borrow;
    int borrow_origin_param;
    char *borrow_lifetime;
    bool is_pub;
    bool is_private;
    int source_module_id;

    union {
        struct {
            char **imports;
            size_t import_count;
            char **module_paths;
            bool *module_has_vis;
            size_t module_count;
            ASTNode **structs;
            size_t struct_count;
            ASTNode **enums;
            size_t enum_count;
            ASTNode **traits;
            size_t trait_count;
            ASTNode **impls;
            size_t impl_count;
            ASTNode **functions;
            size_t function_count;
            ASTNode **extern_fns;
            size_t extern_fn_count;
            ASTNode **statements;
            size_t stmt_count;
        } program;

        struct {
            char *name;
            ASTParam *params;
            size_t param_count;
            DataType return_type;
            char *return_struct_name;
            TypeDesc *return_type_desc;
            ASTNode *body;
            char **type_params;
            char **type_bounds;
            size_t type_param_count;
            char **lifetime_params;
            size_t lifetime_param_count;
            bool is_const;
            bool is_inline;
            bool is_unsafe;
            bool is_async;
            bool is_extern;
            bool is_variadic;
            bool is_no_mangle;
            bool is_entry;
            bool is_naked;
            char *section_name;
            uint64_t align_bytes;
            char *export_name;
            char *mangled_override;
        } func;

        struct {
            char *name;
            ASTStructField *fields;
            size_t field_count;
            char **type_params;
            char **type_bounds;
            size_t type_param_count;
            char **lifetime_params;
            size_t lifetime_param_count;
            bool is_packed;
            bool is_repr_c;
            uint64_t align_bytes;
        } struct_decl;

        struct {
            char *name;
            char **variants;
            ASTEnumPayload *variant_payloads;
            size_t variant_count;
            char **type_params;
            char **type_bounds;
            size_t type_param_count;
            char **lifetime_params;
            size_t lifetime_param_count;
        } enum_decl;

        struct {
            char *name;
            char **type_params;
            size_t type_param_count;
            char **assoc_types;
            size_t assoc_type_count;
            ASTNode **methods;
            size_t method_count;
        } trait_decl;

        struct {
            char *trait_name;
            TypeDesc *trait_type;
            char *target_name;
            TypeDesc *target_type;
            char **type_params;
            char **type_bounds;
            size_t type_param_count;
            char **lifetime_params;
            size_t lifetime_param_count;
            ASTAssocType *assoc_types;
            size_t assoc_type_count;
            ASTNode **methods;
            size_t method_count;
        } impl_block;

        struct {
            ASTNode **statements;
            size_t stmt_count;
        } block;

        struct {
            char *name;
            bool has_declared_type;
            DataType declared_type;
            char *declared_struct_name;
            TypeDesc *declared_type_desc;
            ASTNode *init;
            bool is_mutable;
            bool is_no_mangle;
            char *section_name;
            uint64_t align_bytes;
            char **tuple_names;
            size_t tuple_name_count;
        } var_decl;

        struct {
            AssignTargetKind target_kind;
            char *var_name;
            ASTNode *target_obj;
            ASTNode *target_index;
            char *target_prop;
            TokenType op;
            ASTNode *expr;
        } assign;

        struct {
            ASTNode *expr;
        } ret;

        struct {
            ASTNode *statement;
        } defer;

        struct {
            ASTNode *condition;
            ASTNode *then_branch;
            ASTNode *else_branch;
        } if_stmt;

        struct {
            ASTNode *condition;
            ASTNode *body;
        } while_stmt;

        struct {
            ASTNode *init;
            ASTNode *condition;
            ASTNode *update;
            ASTNode *body;
        } for_stmt;

        struct {
            char *variable;
            ASTNode *iterable;
            ASTNode *range_end;
            bool inclusive;
            ASTNode *body;
        } for_in;

        struct {
            ASTNode *discriminant;
            ASTSwitchCase *cases;
            size_t case_count;
        } switch_stmt;

        struct {
            ASTNode *discriminant;
            ASTMatchArm *arms;
            size_t arm_count;
        } match_stmt;

        struct {
            char *abi;
            ASTNode **functions;
            size_t function_count;
        } extern_block;

        struct {
            ASTNode *cond;
            char *message;
        } static_assert;

        struct {
            char *callee;
            ASTNode *callee_expr;
            ASTNode **args;
            size_t arg_count;
            TypeDesc **type_args;
            size_t type_arg_count;
            char *resolved_callee;
            bool is_indirect_fn;
            bool is_method_call;
            bool is_async_call;
        } call;

        struct {
            ASTParam *params;
            size_t param_count;
            DataType return_type;
            TypeDesc *return_type_desc;
            ASTNode *body;
            char **captures;
            DataType *capture_types;
            char **capture_struct_names;
            TypeDesc **capture_type_descs;
            size_t capture_count;
            char *lifted_fn_name;
        } closure;

        struct {
            ASTNode **elements;
            size_t element_count;
        } array_lit;

        struct {
            ASTNode *value;
            ASTNode *count_expr;
            size_t resolved_count;
        } array_repeat;

        struct {
            ASTNode **elements;
            size_t element_count;
        } tuple_lit;

        struct {
            ASTNode *object;
            ASTNode *index;
        } index_expr;

        struct {
            char *struct_name;
            ASTStructInitField *fields;
            size_t field_count;
            TypeDesc **type_args;
            size_t type_arg_count;
        } struct_lit;

        struct {
            ASTNode *object;
            char *property;
            int tuple_index;
            bool is_static_path;
            TypeDesc **type_args;
            size_t type_arg_count;
        } member_expr;

        struct {
            ASTNode *expr;
            DataType target_type;
            char *target_struct_name;
            TypeDesc *target_type_desc;
        } cast_expr;

        struct {
            TokenType op;
            ASTNode *left;
            ASTNode *right;
        } binary;

        struct {
            TokenType op;
            ASTNode *operand;
            bool is_mut_ref;
            bool is_raw_addr;
            bool is_await;
            bool is_try;
        } unary;

        struct {
            int64_t value;
            DataType explicit_type;
        } int_lit;

        struct {
            double value;
            DataType explicit_type;
        } float_lit;

        struct {
            char *value;
        } str_lit;

        struct {
            char *value;
        } char_lit;

        struct {
            bool value;
        } bool_lit;

        struct {
            char *name;
        } ident;

        struct {
            char *code;
        } inline_asm;
    } as;
};

ASTNode *ast_new(ASTNodeKind kind, size_t line, size_t column);
ASTPattern *ast_pattern_new(PatternKind kind, size_t line, size_t column);
ASTPattern *ast_pattern_clone(const ASTPattern *pat);
void ast_pattern_free(ASTPattern *pat);
ASTNode *ast_clone(const ASTNode *node);
void ast_free(ASTNode *node);
void ast_dump(const ASTNode *node, int indent);

#endif
