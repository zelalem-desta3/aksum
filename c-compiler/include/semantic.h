#ifndef AKSUM_SEMANTIC_H
#define AKSUM_SEMANTIC_H

#include "ast.h"
#include "diag.h"
#include <stdbool.h>

typedef struct {
    bool freestanding;
    bool no_stdlib;
    bool is_bare_metal;
} SemanticOpts;

typedef struct {
    const ASTNode **structs;
    size_t struct_count;
    const ASTNode **enums;
    size_t enum_count;
    const ASTNode **traits;
    size_t trait_count;
    const ASTNode **impls;
    size_t impl_count;
    const ASTNode **functions;
    size_t function_count;
    const ASTNode **extern_fns;
    size_t extern_fn_count;
    const ASTNode **lifted_closures;
    size_t lifted_closure_count;
    ASTNode **owned_nodes;
    size_t owned_node_count;
    SemanticOpts opts;
} SemanticContext;

bool semantic_analyze(ASTNode *program, SemanticContext *out_ctx, DiagList *diags);
bool semantic_analyze_with_opts(ASTNode *program, SemanticContext *out_ctx,
                                const SemanticOpts *opts, DiagList *diags);
void semantic_context_free(SemanticContext *ctx);

const ASTNode *semantic_find_struct(const SemanticContext *ctx, const char *name);
int semantic_struct_field_index(const ASTNode *struct_decl, const char *field_name, DataType *out_type);
const ASTStructField *semantic_struct_field(const ASTNode *struct_decl, const char *field_name, int *out_idx);
const ASTNode *semantic_find_enum(const SemanticContext *ctx, const char *name);
int semantic_enum_variant_index(const ASTNode *enum_decl, const char *variant_name);
bool semantic_enum_has_payload(const ASTNode *enum_decl);
const ASTNode *semantic_find_trait(const SemanticContext *ctx, const char *name);
const ASTNode *semantic_find_func(const SemanticContext *ctx, const char *name);
const ASTNode *semantic_find_extern(const SemanticContext *ctx, const char *name);

bool semantic_struct_is_c_layout(const ASTNode *struct_decl);
void semantic_type_layout(const SemanticContext *ctx, const TypeDesc *td, size_t *out_size, size_t *out_align);
bool semantic_struct_field_layout(const SemanticContext *ctx, const ASTNode *struct_decl,
                                  const char *field_name, size_t *out_offset,
                                  const ASTStructField **out_field);
const ASTNode *semantic_find_drop_fn(const SemanticContext *ctx, const TypeDesc *td);

#endif
