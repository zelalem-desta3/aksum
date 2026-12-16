#include "semantic.h"
#include "mem.h"
#include "symtab.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *trait_name;
    char *target_mangled;
} TraitImplRec;

typedef struct {
    char *owner_mangled;
    char *assoc_name;
    TypeDesc *concrete_td;
} AssocTypeRec;

typedef struct {
    ASTNode *closure_node;
    Scope *body_scope;
} ClosureFrame;

typedef struct {
    ASTNode *program;
    SemanticContext *ctx;
    DiagList *diags;
    Scope *scope;
    int loop_depth;
    DataType current_return_type;
    const TypeDesc *current_return_td;
    const ASTNode *current_fn;
    int current_stmt_mod_id;
    bool in_function;

    const ASTNode **struct_templates;
    size_t struct_template_count;
    const ASTNode **enum_templates;
    size_t enum_template_count;
    const ASTNode **func_templates;
    size_t func_template_count;
    const ASTNode **impl_templates;
    size_t impl_template_count;

    TraitImplRec *trait_impls;
    size_t trait_impl_count;
    AssocTypeRec *assoc_types;
    size_t assoc_type_count;

    ASTNode **pending_mono_fns;
    size_t pending_mono_count;

    ClosureFrame *closure_stack;
    size_t closure_depth;
    size_t closure_counter;
    int unsafe_depth;
    int in_addr_of;
    SemanticOpts opts;
} Analyzer;

static int current_caller_module_id(const Analyzer *a) {
    if (!a) return -1;
    if (a->current_fn) return a->current_fn->source_module_id;
    return a->current_stmt_mod_id;
}

static bool is_module_accessible(const Analyzer *a, int target_mod, bool is_pub, bool is_private) {
    int caller_mod = current_caller_module_id(a);
    if (caller_mod < 0 || target_mod < 0 || caller_mod == target_mod) return true;
    if (is_private) return false;
    bool mod_uses_vis = (a->program && (size_t)target_mod < a->program->as.program.module_count)
                            ? a->program->as.program.module_has_vis[target_mod]
                            : false;
    return is_pub || !mod_uses_vis;
}

static bool is_builtin_func(const char *name, DataType *out_ret, int *out_min_args, int *out_max_args) {
    if (!name) return false;
    if (strcmp(name, "print") == 0 || strcmp(name, "println") == 0 ||
        strcmp(name, "አትም") == 0 || strcmp(name, "aksum_print") == 0 ||
        strcmp(name, "aksum_println") == 0 || strcmp(name, "aksum_print_int") == 0) {
        if (out_ret) *out_ret = TYPE_VOID;
        if (out_min_args) *out_min_args = 0;
        if (out_max_args) *out_max_args = 32;
        return true;
    }
    if (strcmp(name, "len") == 0 || strcmp(name, "ርዝመት") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "push") == 0 || strcmp(name, "ጨምር_አካል") == 0) {
        if (out_ret) *out_ret = TYPE_VOID;
        if (out_min_args) *out_min_args = 2;
        if (out_max_args) *out_max_args = 2;
        return true;
    }
    if (strcmp(name, "abs") == 0 || strcmp(name, "ፍጹም") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 2;
        if (out_max_args) *out_max_args = 2;
        return true;
    }
    if (strcmp(name, "to_geez_num") == 0 || strcmp(name, "ወደ_ግዕዝ_ቁጥር") == 0) {
        if (out_ret) *out_ret = TYPE_STRING;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "read_line") == 0 || strcmp(name, "አንብብ") == 0) {
        if (out_ret) *out_ret = TYPE_STRING;
        if (out_min_args) *out_min_args = 0;
        if (out_max_args) *out_max_args = 0;
        return true;
    }
    if (strcmp(name, "file_read") == 0) {
        if (out_ret) *out_ret = TYPE_STRING;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "file_write") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 2;
        if (out_max_args) *out_max_args = 2;
        return true;
    }
    if (strcmp(name, "__ak_syscall6") == 0 || strcmp(name, "__ak_ccall") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 7;
        if (out_max_args) *out_max_args = 7;
        return true;
    }
    if (strcmp(name, "__ak_alloc") == 0 || strcmp(name, "__ak_str_ptr") == 0 ||
        strcmp(name, "__ak_str_byte_len") == 0 || strcmp(name, "__ak_thread_join") == 0 ||
        strcmp(name, "__ak_atomic_load") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "__ak_free") == 0) {
        if (out_ret) *out_ret = TYPE_VOID;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "__ak_mem_read8") == 0 || strcmp(name, "__ak_mem_read64") == 0 ||
        strcmp(name, "__ak_thread_spawn") == 0 || strcmp(name, "__ak_atomic_add") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 2;
        if (out_max_args) *out_max_args = 2;
        return true;
    }
    if (strcmp(name, "__ak_mem_write8") == 0 || strcmp(name, "__ak_mem_write64") == 0) {
        if (out_ret) *out_ret = TYPE_VOID;
        if (out_min_args) *out_min_args = 3;
        if (out_max_args) *out_max_args = 3;
        return true;
    }
    if (strcmp(name, "__ak_atomic_store") == 0) {
        if (out_ret) *out_ret = TYPE_VOID;
        if (out_min_args) *out_min_args = 2;
        if (out_max_args) *out_max_args = 2;
        return true;
    }
    if (strcmp(name, "__ak_atomic_cas") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 3;
        if (out_max_args) *out_max_args = 3;
        return true;
    }
    if (strcmp(name, "__ak_ptr_to_str") == 0 || strcmp(name, "__ak_argv") == 0 ||
        strcmp(name, "__ak_i_to_str") == 0 || strcmp(name, "__ak_f_to_str") == 0) {
        if (out_ret) *out_ret = TYPE_STRING;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "__ak_argc") == 0 ||
        strcmp(name, "__ak_mem_live_bytes") == 0 ||
        strcmp(name, "__ak_mem_peak_bytes") == 0 ||
        strcmp(name, "__ak_mem_alloc_count") == 0 ||
        strcmp(name, "__ak_mem_free_count") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 0;
        if (out_max_args) *out_max_args = 0;
        return true;
    }
    if (strcmp(name, "__ak_sqrt") == 0 || strcmp(name, "__ak_i_to_f") == 0) {
        if (out_ret) *out_ret = TYPE_F64;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    if (strcmp(name, "__ak_f_to_i") == 0) {
        if (out_ret) *out_ret = TYPE_I64;
        if (out_min_args) *out_min_args = 1;
        if (out_max_args) *out_max_args = 1;
        return true;
    }
    return false;
}

static bool is_host_only_builtin(const char *name) {
    if (!name) return false;
    return strcmp(name, "print") == 0 || strcmp(name, "println") == 0 ||
           strcmp(name, "አትም") == 0 || strcmp(name, "aksum_print") == 0 ||
           strcmp(name, "aksum_println") == 0 || strcmp(name, "aksum_print_int") == 0 ||
           strcmp(name, "read_line") == 0 || strcmp(name, "አንብብ") == 0 ||
           strcmp(name, "file_read") == 0 || strcmp(name, "file_write") == 0 ||
           strcmp(name, "__ak_syscall6") == 0 || strcmp(name, "__ak_ccall") == 0 ||
           strcmp(name, "__ak_thread_spawn") == 0 || strcmp(name, "__ak_thread_join") == 0 ||
           strcmp(name, "__ak_argc") == 0 || strcmp(name, "__ak_argv") == 0 ||
           strcmp(name, "__ak_alloc") == 0 || strcmp(name, "__ak_free") == 0 ||
           strcmp(name, "__ak_mem_live_bytes") == 0 || strcmp(name, "__ak_mem_peak_bytes") == 0 ||
           strcmp(name, "__ak_mem_alloc_count") == 0 || strcmp(name, "__ak_mem_free_count") == 0;
}

typedef enum {
    BM_ARG_ANY = 0,
    BM_ARG_PTR_OR_INT,
    BM_ARG_U8,
    BM_ARG_U16,
    BM_ARG_U32,
    BM_ARG_U64
} BMArgKind;

static bool is_baremetal_builtin(const char *name, DataType *out_ret, int *out_argc,
                                 BMArgKind out_args[3]) {
    if (!name) return false;
    for (int i = 0; i < 3; i++) out_args[i] = BM_ARG_ANY;
    if (strcmp(name, "volatile_read8") == 0 || strcmp(name, "volatile_read16") == 0 ||
        strcmp(name, "volatile_read32") == 0 || strcmp(name, "volatile_read64") == 0) {
        *out_argc = 1;
        out_args[0] = BM_ARG_PTR_OR_INT;
        if (strcmp(name, "volatile_read8") == 0) *out_ret = TYPE_U8;
        else if (strcmp(name, "volatile_read16") == 0) *out_ret = TYPE_U16;
        else if (strcmp(name, "volatile_read32") == 0) *out_ret = TYPE_U32;
        else *out_ret = TYPE_U64;
        return true;
    }
    if (strcmp(name, "volatile_write8") == 0 || strcmp(name, "volatile_write16") == 0 ||
        strcmp(name, "volatile_write32") == 0 || strcmp(name, "volatile_write64") == 0) {
        *out_argc = 2;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_PTR_OR_INT;
        if (strcmp(name, "volatile_write8") == 0) out_args[1] = BM_ARG_U8;
        else if (strcmp(name, "volatile_write16") == 0) out_args[1] = BM_ARG_U16;
        else if (strcmp(name, "volatile_write32") == 0) out_args[1] = BM_ARG_U32;
        else out_args[1] = BM_ARG_U64;
        return true;
    }
    if (strcmp(name, "inb") == 0 || strcmp(name, "inw") == 0 || strcmp(name, "inl") == 0) {
        *out_argc = 1;
        out_args[0] = BM_ARG_U16;
        *out_ret = strcmp(name, "inb") == 0 ? TYPE_U8 : (strcmp(name, "inw") == 0 ? TYPE_U16 : TYPE_U32);
        return true;
    }
    if (strcmp(name, "outb") == 0 || strcmp(name, "outw") == 0 || strcmp(name, "outl") == 0) {
        *out_argc = 2;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_U16;
        out_args[1] = strcmp(name, "outb") == 0 ? BM_ARG_U8 : (strcmp(name, "outw") == 0 ? BM_ARG_U16 : BM_ARG_U32);
        return true;
    }
    if (strcmp(name, "cli") == 0 || strcmp(name, "sti") == 0 || strcmp(name, "hlt") == 0 ||
        strcmp(name, "pause") == 0 || strcmp(name, "nop") == 0 || strcmp(name, "mfence") == 0 ||
        strcmp(name, "lfence") == 0 || strcmp(name, "sfence") == 0 || strcmp(name, "wbinvd") == 0 ||
        strcmp(name, "swapgs") == 0 || strcmp(name, "int3") == 0) {
        *out_argc = 0;
        *out_ret = TYPE_VOID;
        return true;
    }
    if (strcmp(name, "ud2") == 0 || strcmp(name, "iretq") == 0) {
        *out_argc = 0;
        *out_ret = TYPE_NEVER;
        return true;
    }
    if (strcmp(name, "cpu_int") == 0) {
        *out_argc = 1;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_U8;
        return true;
    }
    if (strcmp(name, "rdmsr") == 0) {
        *out_argc = 1;
        *out_ret = TYPE_U64;
        out_args[0] = BM_ARG_U32;
        return true;
    }
    if (strcmp(name, "wrmsr") == 0) {
        *out_argc = 2;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_U32;
        out_args[1] = BM_ARG_U64;
        return true;
    }
    if (strcmp(name, "read_cr0") == 0 || strcmp(name, "read_cr2") == 0 ||
        strcmp(name, "read_cr3") == 0 || strcmp(name, "read_cr4") == 0 ||
        strcmp(name, "rdtsc") == 0 || strcmp(name, "rflags_read") == 0) {
        *out_argc = 0;
        *out_ret = TYPE_U64;
        return true;
    }
    if (strcmp(name, "write_cr0") == 0 || strcmp(name, "write_cr3") == 0 || strcmp(name, "write_cr4") == 0) {
        *out_argc = 1;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_U64;
        return true;
    }
    if (strcmp(name, "invlpg") == 0 || strcmp(name, "lgdt") == 0 ||
        strcmp(name, "lidt") == 0 || strcmp(name, "sgdt") == 0 || strcmp(name, "sidt") == 0) {
        *out_argc = 1;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_PTR_OR_INT;
        return true;
    }
    if (strcmp(name, "ltr") == 0) {
        *out_argc = 1;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_U16;
        return true;
    }
    if (strcmp(name, "cpuid_eax") == 0 || strcmp(name, "cpuid_ebx") == 0 ||
        strcmp(name, "cpuid_ecx") == 0 || strcmp(name, "cpuid_edx") == 0) {
        *out_argc = 2;
        *out_ret = TYPE_U32;
        out_args[0] = BM_ARG_U32;
        out_args[1] = BM_ARG_U32;
        return true;
    }
    if (strcmp(name, "atomic_load64") == 0) {
        *out_argc = 1;
        *out_ret = TYPE_U64;
        out_args[0] = BM_ARG_PTR_OR_INT;
        return true;
    }
    if (strcmp(name, "atomic_store64") == 0) {
        *out_argc = 2;
        *out_ret = TYPE_VOID;
        out_args[0] = BM_ARG_PTR_OR_INT;
        out_args[1] = BM_ARG_U64;
        return true;
    }
    if (strcmp(name, "atomic_add64") == 0 || strcmp(name, "atomic_xchg64") == 0) {
        *out_argc = 2;
        *out_ret = TYPE_U64;
        out_args[0] = BM_ARG_PTR_OR_INT;
        out_args[1] = BM_ARG_U64;
        return true;
    }
    if (strcmp(name, "atomic_cas64") == 0) {
        *out_argc = 3;
        *out_ret = TYPE_U64;
        out_args[0] = BM_ARG_PTR_OR_INT;
        out_args[1] = BM_ARG_U64;
        out_args[2] = BM_ARG_U64;
        return true;
    }
    return false;
}

static bool validate_inline_asm(const char *code, bool *out_diverges, char *err_tok, size_t err_cap) {
    if (out_diverges) *out_diverges = false;
    if (err_tok && err_cap > 0) err_tok[0] = '\0';
    if (!code) return true;
    const char *p = code;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ';')) p++;
        if (!*p) break;
        const char *seg_end = p;
        while (*seg_end && *seg_end != ';' && *seg_end != '\n') seg_end++;
        const char *tok_end = p;
        while (tok_end < seg_end && !isspace((unsigned char)*tok_end)) tok_end++;
        size_t len = (size_t)(tok_end - p);
        char mnem[64];
        if (len >= sizeof(mnem)) len = sizeof(mnem) - 1;
        for (size_t i = 0; i < len; i++) mnem[i] = (char)tolower((unsigned char)p[i]);
        mnem[len] = '\0';

        const char *rest = tok_end;
        while (rest < seg_end && isspace((unsigned char)*rest)) rest++;

        if (strcmp(mnem, "cli") == 0 || strcmp(mnem, "sti") == 0 ||
            strcmp(mnem, "hlt") == 0 || strcmp(mnem, "pause") == 0 ||
            strcmp(mnem, "nop") == 0 || strcmp(mnem, "mfence") == 0 ||
            strcmp(mnem, "lfence") == 0 || strcmp(mnem, "sfence") == 0 ||
            strcmp(mnem, "wbinvd") == 0 || strcmp(mnem, "swapgs") == 0 ||
            strcmp(mnem, "ud2") == 0 || strcmp(mnem, "iretq") == 0 ||
            strcmp(mnem, "int3") == 0 || strcmp(mnem, "ret") == 0) {
            if (rest != seg_end) {
                if (err_tok && err_cap > 0) snprintf(err_tok, err_cap, "%s", mnem);
                return false;
            }
            if ((strcmp(mnem, "ud2") == 0 || strcmp(mnem, "iretq") == 0) && out_diverges) {
                *out_diverges = true;
            }
        } else if (strcmp(mnem, "int") == 0) {
            if (rest == seg_end) {
                if (err_tok && err_cap > 0) snprintf(err_tok, err_cap, "int");
                return false;
            }
            char *endp = NULL;
            long val = strtol(rest, &endp, 0);
            while (endp && endp < seg_end && isspace((unsigned char)*endp)) endp++;
            if (!endp || endp != seg_end || val < 0 || val > 255) {
                if (err_tok && err_cap > 0) snprintf(err_tok, err_cap, "int");
                return false;
            }
        } else {
            if (err_tok && err_cap > 0) snprintf(err_tok, err_cap, "%s", mnem);
            return false;
        }
        p = (*seg_end) ? (seg_end + 1) : seg_end;
    }
    return true;
}

const ASTNode *semantic_find_struct(const SemanticContext *ctx, const char *name) {
    if (!ctx || !name) return NULL;
    for (size_t i = 0; i < ctx->struct_count; i++) {
        if (strcmp(ctx->structs[i]->as.struct_decl.name, name) == 0) return ctx->structs[i];
    }
    return NULL;
}

int semantic_struct_field_index(const ASTNode *struct_decl, const char *field_name, DataType *out_type) {
    if (!struct_decl || struct_decl->kind != AST_STRUCT_DECL || !field_name) return -1;
    for (size_t i = 0; i < struct_decl->as.struct_decl.field_count; i++) {
        if (strcmp(struct_decl->as.struct_decl.fields[i].name, field_name) == 0) {
            if (out_type) *out_type = struct_decl->as.struct_decl.fields[i].type;
            return (int)i;
        }
    }
    return -1;
}

const ASTStructField *semantic_struct_field(const ASTNode *struct_decl, const char *field_name, int *out_idx) {
    if (!struct_decl || struct_decl->kind != AST_STRUCT_DECL || !field_name) return NULL;
    for (size_t i = 0; i < struct_decl->as.struct_decl.field_count; i++) {
        if (strcmp(struct_decl->as.struct_decl.fields[i].name, field_name) == 0) {
            if (out_idx) *out_idx = (int)i;
            return &struct_decl->as.struct_decl.fields[i];
        }
    }
    return NULL;
}

const ASTNode *semantic_find_enum(const SemanticContext *ctx, const char *name) {
    if (!ctx || !name) return NULL;
    for (size_t i = 0; i < ctx->enum_count; i++) {
        if (strcmp(ctx->enums[i]->as.enum_decl.name, name) == 0) return ctx->enums[i];
    }
    return NULL;
}

int semantic_enum_variant_index(const ASTNode *enum_decl, const char *variant_name) {
    if (!enum_decl || enum_decl->kind != AST_ENUM_DECL || !variant_name) return -1;
    for (size_t i = 0; i < enum_decl->as.enum_decl.variant_count; i++) {
        if (strcmp(enum_decl->as.enum_decl.variants[i], variant_name) == 0) return (int)i;
    }
    return -1;
}

bool semantic_enum_has_payload(const ASTNode *enum_decl) {
    if (!enum_decl || enum_decl->kind != AST_ENUM_DECL || !enum_decl->as.enum_decl.variant_payloads) {
        return false;
    }
    for (size_t i = 0; i < enum_decl->as.enum_decl.variant_count; i++) {
        if (enum_decl->as.enum_decl.variant_payloads[i].count > 0) return true;
    }
    return false;
}

const ASTNode *semantic_find_trait(const SemanticContext *ctx, const char *name) {
    if (!ctx || !name) return NULL;
    for (size_t i = 0; i < ctx->trait_count; i++) {
        if (strcmp(ctx->traits[i]->as.trait_decl.name, name) == 0) return ctx->traits[i];
    }
    return NULL;
}

const ASTNode *semantic_find_func(const SemanticContext *ctx, const char *name) {
    if (!ctx || !name) return NULL;
    for (size_t i = 0; i < ctx->function_count; i++) {
        const ASTNode *fn = ctx->functions[i];
        if (fn->as.func.mangled_override && strcmp(fn->as.func.mangled_override, name) == 0) {
            return fn;
        }
        if (strcmp(fn->as.func.name, name) == 0) return fn;
    }
    return NULL;
}

const ASTNode *semantic_find_extern(const SemanticContext *ctx, const char *name) {
    if (!ctx || !name) return NULL;
    for (size_t i = 0; i < ctx->extern_fn_count; i++) {
        const ASTNode *fn = ctx->extern_fns[i];
        if (strcmp(fn->as.func.name, name) == 0) return fn;
    }
    return NULL;
}

bool semantic_struct_is_c_layout(const ASTNode *struct_decl) {
    return struct_decl && struct_decl->kind == AST_STRUCT_DECL &&
           (struct_decl->as.struct_decl.is_repr_c || struct_decl->as.struct_decl.is_packed);
}

static size_t align_up_sz(size_t off, size_t align) {
    if (align <= 1) return off;
    return ((off + align - 1) / align) * align;
}

static void type_layout_rec(const SemanticContext *ctx, const TypeDesc *td, int depth,
                            size_t *out_size, size_t *out_align) {
    if (!td || depth > 32) {
        if (out_size) *out_size = 8;
        if (out_align) *out_align = 8;
        return;
    }
    switch (td->kind) {
        case TYPE_VOID:
        case TYPE_NEVER:
            if (out_size) *out_size = 0;
            if (out_align) *out_align = 1;
            return;
        case TYPE_I8:
        case TYPE_U8:
        case TYPE_BOOL:
            if (out_size) *out_size = 1;
            if (out_align) *out_align = 1;
            return;
        case TYPE_I16:
        case TYPE_U16:
            if (out_size) *out_size = 2;
            if (out_align) *out_align = 2;
            return;
        case TYPE_I32:
        case TYPE_U32:
        case TYPE_F32:
            if (out_size) *out_size = 4;
            if (out_align) *out_align = 4;
            return;
        case TYPE_USIZE:
            if (out_size) *out_size = 8;
            if (out_align) *out_align = 8;
            return;
        case TYPE_ARRAY:
            if (td->array_len > 0 && td->inner) {
                size_t es = 8, ea = 8;
                type_layout_rec(ctx, td->inner, depth + 1, &es, &ea);
                size_t stride = align_up_sz(es, ea);
                if (out_size) *out_size = stride * td->array_len;
                if (out_align) *out_align = ea;
                return;
            }
            if (out_size) *out_size = 8;
            if (out_align) *out_align = 8;
            return;
        case TYPE_STRUCT: {
            char *mangled = typedesc_mangle(td);
            const ASTNode *st = semantic_find_struct(ctx, mangled);
            if (!st && td->name) st = semantic_find_struct(ctx, td->name);
            free(mangled);
            if (st && semantic_struct_is_c_layout(st)) {
                size_t off = 0;
                size_t max_align = 1;
                bool packed = st->as.struct_decl.is_packed;
                for (size_t i = 0; i < st->as.struct_decl.field_count; i++) {
                    const ASTStructField *f = &st->as.struct_decl.fields[i];
                    size_t fs = 8, fa = 8;
                    if (f->type_desc) {
                        type_layout_rec(ctx, f->type_desc, depth + 1, &fs, &fa);
                    } else {
                        TypeDesc tmp = {0};
                        tmp.kind = f->type;
                        tmp.name = f->struct_name;
                        type_layout_rec(ctx, &tmp, depth + 1, &fs, &fa);
                    }
                    if (packed) fa = 1;
                    if (fa > max_align) max_align = fa;
                    off = align_up_sz(off, fa);
                    off += fs;
                }
                size_t eff_align = packed ? 1 : max_align;
                if (st->as.struct_decl.align_bytes > eff_align) {
                    eff_align = (size_t)st->as.struct_decl.align_bytes;
                }
                size_t total = align_up_sz(off, eff_align);
                if (out_size) *out_size = total;
                if (out_align) *out_align = eff_align;
                return;
            }
            if (st) {
                size_t sz = st->as.struct_decl.field_count * 8;
                size_t al = 8;
                if (st->as.struct_decl.align_bytes > al) {
                    al = (size_t)st->as.struct_decl.align_bytes;
                    sz = align_up_sz(sz, al);
                }
                if (out_size) *out_size = sz;
                if (out_align) *out_align = al;
                return;
            }
            if (out_size) *out_size = 8;
            if (out_align) *out_align = 8;
            return;
        }
        default:
            if (out_size) *out_size = 8;
            if (out_align) *out_align = 8;
            return;
    }
}

void semantic_type_layout(const SemanticContext *ctx, const TypeDesc *td, size_t *out_size, size_t *out_align) {
    type_layout_rec(ctx, td, 0, out_size, out_align);
}

bool semantic_struct_field_layout(const SemanticContext *ctx, const ASTNode *struct_decl,
                                  const char *field_name, size_t *out_offset,
                                  const ASTStructField **out_field) {
    if (!struct_decl || struct_decl->kind != AST_STRUCT_DECL || !field_name) return false;
    bool c_layout = semantic_struct_is_c_layout(struct_decl);
    bool packed = struct_decl->as.struct_decl.is_packed;
    size_t off = 0;
    for (size_t i = 0; i < struct_decl->as.struct_decl.field_count; i++) {
        const ASTStructField *f = &struct_decl->as.struct_decl.fields[i];
        if (!c_layout) {
            if (strcmp(f->name, field_name) == 0) {
                if (out_offset) *out_offset = i * 8;
                if (out_field) *out_field = f;
                return true;
            }
            continue;
        }
        size_t fs = 8, fa = 8;
        if (f->type_desc) {
            type_layout_rec(ctx, f->type_desc, 0, &fs, &fa);
        } else {
            TypeDesc tmp = {0};
            tmp.kind = f->type;
            tmp.name = f->struct_name;
            type_layout_rec(ctx, &tmp, 0, &fs, &fa);
        }
        if (packed) fa = 1;
        off = align_up_sz(off, fa);
        if (strcmp(f->name, field_name) == 0) {
            if (out_offset) *out_offset = off;
            if (out_field) *out_field = f;
            return true;
        }
        off += fs;
    }
    return false;
}

const ASTNode *semantic_find_drop_fn(const SemanticContext *ctx, const TypeDesc *td) {
    if (!ctx || !td || (td->kind != TYPE_STRUCT && td->kind != TYPE_ENUM)) return NULL;
    char *m = typedesc_mangle(td);
    const ASTNode *found = NULL;
    if (m) {
        size_t len = strlen(m) + 8;
        char *buf = (char *)ak_malloc(len);
        snprintf(buf, len, "%s__drop", m);
        const ASTNode *fn = semantic_find_func(ctx, buf);
        if (fn && fn->as.func.param_count == 1) found = fn;
        free(buf);
        free(m);
    }
    if (!found && td->name) {
        size_t len = strlen(td->name) + 8;
        char *buf = (char *)ak_malloc(len);
        snprintf(buf, len, "%s__drop", td->name);
        const ASTNode *fn = semantic_find_func(ctx, buf);
        if (fn && fn->as.func.param_count == 1) found = fn;
        free(buf);
    }
    return found;
}

static const ASTNode *find_struct_template(const Analyzer *a, const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < a->struct_template_count; i++) {
        if (strcmp(a->struct_templates[i]->as.struct_decl.name, name) == 0) return a->struct_templates[i];
    }
    return NULL;
}

static const ASTNode *find_enum_template(const Analyzer *a, const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < a->enum_template_count; i++) {
        if (strcmp(a->enum_templates[i]->as.enum_decl.name, name) == 0) return a->enum_templates[i];
    }
    return NULL;
}

static const ASTNode *find_func_template(const Analyzer *a, const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < a->func_template_count; i++) {
        if (strcmp(a->func_templates[i]->as.func.name, name) == 0) return a->func_templates[i];
    }
    return NULL;
}

static void add_owned_node(Analyzer *a, ASTNode *n) {
    a->ctx->owned_nodes = (ASTNode **)ak_realloc(
        a->ctx->owned_nodes, (a->ctx->owned_node_count + 1) * sizeof(ASTNode *));
    a->ctx->owned_nodes[a->ctx->owned_node_count++] = n;
}

static void add_lifted_closure(Analyzer *a, const ASTNode *cl) {
    for (size_t i = 0; i < a->ctx->lifted_closure_count; i++) {
        if (a->ctx->lifted_closures[i] == cl) return;
    }
    a->ctx->lifted_closures = (const ASTNode **)ak_realloc(
        a->ctx->lifted_closures, (a->ctx->lifted_closure_count + 1) * sizeof(ASTNode *));
    a->ctx->lifted_closures[a->ctx->lifted_closure_count++] = cl;
}

static void add_program_func(Analyzer *a, ASTNode *fn) {
    a->program->as.program.functions = (ASTNode **)ak_realloc(
        a->program->as.program.functions, (a->program->as.program.function_count + 1) * sizeof(ASTNode *));
    a->program->as.program.functions[a->program->as.program.function_count++] = fn;

    a->ctx->functions = (const ASTNode **)ak_realloc(
        a->ctx->functions, (a->ctx->function_count + 1) * sizeof(ASTNode *));
    a->ctx->functions[a->ctx->function_count++] = fn;
}

static void add_program_struct(Analyzer *a, ASTNode *st) {
    a->program->as.program.structs = (ASTNode **)ak_realloc(
        a->program->as.program.structs, (a->program->as.program.struct_count + 1) * sizeof(ASTNode *));
    a->program->as.program.structs[a->program->as.program.struct_count++] = st;

    a->ctx->structs = (const ASTNode **)ak_realloc(
        a->ctx->structs, (a->ctx->struct_count + 1) * sizeof(ASTNode *));
    a->ctx->structs[a->ctx->struct_count++] = st;
}

static void add_program_enum(Analyzer *a, ASTNode *en) {
    a->program->as.program.enums = (ASTNode **)ak_realloc(
        a->program->as.program.enums, (a->program->as.program.enum_count + 1) * sizeof(ASTNode *));
    a->program->as.program.enums[a->program->as.program.enum_count++] = en;

    a->ctx->enums = (const ASTNode **)ak_realloc(
        a->ctx->enums, (a->ctx->enum_count + 1) * sizeof(ASTNode *));
    a->ctx->enums[a->ctx->enum_count++] = en;
}

static void record_assoc_type(Analyzer *a, const char *owner_mangled, const char *assoc_name,
                              const TypeDesc *concrete_td) {
    if (!owner_mangled || !assoc_name || !concrete_td) return;
    for (size_t i = 0; i < a->assoc_type_count; i++) {
        if (strcmp(a->assoc_types[i].owner_mangled, owner_mangled) == 0 &&
            strcmp(a->assoc_types[i].assoc_name, assoc_name) == 0) {
            typedesc_free(a->assoc_types[i].concrete_td);
            a->assoc_types[i].concrete_td = typedesc_clone(concrete_td);
            return;
        }
    }
    a->assoc_types = (AssocTypeRec *)ak_realloc(
        a->assoc_types, (a->assoc_type_count + 1) * sizeof(AssocTypeRec));
    a->assoc_types[a->assoc_type_count].owner_mangled = ak_strdup(owner_mangled);
    a->assoc_types[a->assoc_type_count].assoc_name = ak_strdup(assoc_name);
    a->assoc_types[a->assoc_type_count].concrete_td = typedesc_clone(concrete_td);
    a->assoc_type_count++;
}

static const TypeDesc *find_assoc_type(const Analyzer *a, const char *owner_mangled, const char *assoc_name) {
    if (!owner_mangled || !assoc_name) return NULL;
    for (size_t i = 0; i < a->assoc_type_count; i++) {
        if (strcmp(a->assoc_types[i].owner_mangled, owner_mangled) == 0 &&
            strcmp(a->assoc_types[i].assoc_name, assoc_name) == 0) {
            return a->assoc_types[i].concrete_td;
        }
    }
    return NULL;
}

static void record_trait_impl(Analyzer *a, const char *trait_name, const char *target_mangled) {
    if (!trait_name || !target_mangled) return;
    for (size_t i = 0; i < a->trait_impl_count; i++) {
        if (strcmp(a->trait_impls[i].trait_name, trait_name) == 0 &&
            strcmp(a->trait_impls[i].target_mangled, target_mangled) == 0) {
            return;
        }
    }
    a->trait_impls = (TraitImplRec *)ak_realloc(
        a->trait_impls, (a->trait_impl_count + 1) * sizeof(TraitImplRec));
    a->trait_impls[a->trait_impl_count].trait_name = ak_strdup(trait_name);
    a->trait_impls[a->trait_impl_count].target_mangled = ak_strdup(target_mangled);
    a->trait_impl_count++;
}

static bool type_implements_trait(const Analyzer *a, const TypeDesc *td, const char *trait_name) {
    if (!td || !trait_name) return true;
    char *m = typedesc_mangle(td);
    bool ok = false;
    for (size_t i = 0; i < a->trait_impl_count; i++) {
        if (strcmp(a->trait_impls[i].trait_name, trait_name) == 0 &&
            strcmp(a->trait_impls[i].target_mangled, m) == 0) {
            ok = true;
            break;
        }
    }
    if (!ok && td->name) {
        for (size_t i = 0; i < a->trait_impl_count; i++) {
            if (strcmp(a->trait_impls[i].trait_name, trait_name) == 0 &&
                strcmp(a->trait_impls[i].target_mangled, td->name) == 0) {
                ok = true;
                break;
            }
        }
    }
    free(m);
    return ok;
}

static char *mangle_with_targs(const char *base, TypeDesc *const *targs, size_t count) {
    if (count == 0) return ak_strdup(base);
    TypeDesc tmp = {0};
    tmp.kind = TYPE_STRUCT;
    tmp.name = (char *)base;
    tmp.params = (TypeDesc **)targs;
    tmp.param_count = count;
    return typedesc_mangle(&tmp);
}

static char *ensure_mono_struct(Analyzer *a, const char *base_name, TypeDesc *const *targs,
                                size_t targ_count, size_t line, size_t col);
static char *ensure_mono_enum(Analyzer *a, const char *base_name, TypeDesc *const *targs,
                              size_t targ_count, size_t line, size_t col);

static bool td_contains_generic(const TypeDesc *td) {
    if (!td) return false;
    if (td->kind == TYPE_GENERIC) return true;
    if (td->inner && td_contains_generic(td->inner)) return true;
    for (size_t i = 0; i < td->param_count; i++) {
        if (td_contains_generic(td->params[i])) return true;
    }
    return false;
}

static bool normalize_td_rec(Analyzer *a, TypeDesc *td, char *const *tparams, size_t tp_count,
                             size_t line, size_t col) {
    if (!td) return false;
    bool changed = false;
    if (td->inner && normalize_td_rec(a, td->inner, tparams, tp_count, line, col)) changed = true;
    for (size_t i = 0; i < td->param_count; i++) {
        if (normalize_td_rec(a, td->params[i], tparams, tp_count, line, col)) changed = true;
    }
    if ((td->kind == TYPE_STRUCT || td->kind == TYPE_ENUM || td->kind == TYPE_GENERIC) && td->name) {
        const char *sep = strstr(td->name, "::");
        if (sep) {
            size_t olen = (size_t)(sep - td->name);
            char *owner = (char *)ak_malloc(olen + 1);
            memcpy(owner, td->name, olen);
            owner[olen] = '\0';
            const char *assoc = sep + 2;
            bool owner_is_tp = (strcmp(owner, "Self") == 0);
            for (size_t i = 0; !owner_is_tp && i < tp_count; i++) {
                if (strcmp(tparams[i], owner) == 0) owner_is_tp = true;
            }
            bool has_gen = false;
            for (size_t i = 0; i < td->param_count; i++) {
                if (td_contains_generic(td->params[i])) { has_gen = true; break; }
            }
            if (!owner_is_tp && !has_gen) {
                char *owner_m = NULL;
                if (td->param_count > 0) {
                    if (find_enum_template(a, owner)) {
                        owner_m = ensure_mono_enum(a, owner, td->params, td->param_count, line, col);
                    } else if (find_struct_template(a, owner)) {
                        owner_m = ensure_mono_struct(a, owner, td->params, td->param_count, line, col);
                    } else {
                        owner_m = mangle_with_targs(owner, td->params, td->param_count);
                    }
                } else {
                    owner_m = ak_strdup(owner);
                }
                const TypeDesc *resolved = find_assoc_type(a, owner_m, assoc);
                if (!resolved) resolved = find_assoc_type(a, owner, assoc);
                free(owner_m);
                if (resolved) {
                    TypeDesc *rep = typedesc_clone(resolved);
                    normalize_td_rec(a, rep, tparams, tp_count, line, col);
                    free(td->name);
                    free(td->lifetime);
                    for (size_t li = 0; li < td->lifetime_arg_count; li++) free(td->lifetime_args[li]);
                    free(td->lifetime_args);
                    typedesc_free(td->inner);
                    for (size_t pi = 0; pi < td->param_count; pi++) typedesc_free(td->params[pi]);
                    free(td->params);
                    *td = *rep;
                    free(rep);
                    free(owner);
                    return true;
                }
            }
            free(owner);
            return changed;
        }
        bool is_tp = false;
        for (size_t i = 0; i < tp_count; i++) {
            if (strcmp(tparams[i], td->name) == 0) {
                if (td->kind != TYPE_GENERIC) {
                    td->kind = TYPE_GENERIC;
                    changed = true;
                }
                is_tp = true;
                break;
            }
        }
        if (!is_tp) {
            if (find_enum_template(a, td->name) || semantic_find_enum(a->ctx, td->name)) {
                if (td->kind != TYPE_ENUM) {
                    td->kind = TYPE_ENUM;
                    changed = true;
                }
            } else if (find_struct_template(a, td->name) || semantic_find_struct(a->ctx, td->name)) {
                if (td->kind != TYPE_STRUCT) {
                    td->kind = TYPE_STRUCT;
                    changed = true;
                }
            }
        }
    }
    if (td->param_count > 0 && td->name && !strstr(td->name, "::")) {
        bool has_generic = false;
        for (size_t i = 0; i < td->param_count; i++) {
            if (td_contains_generic(td->params[i])) {
                has_generic = true;
                break;
            }
        }
        if (!has_generic) {
            if (td->kind == TYPE_STRUCT && find_struct_template(a, td->name)) {
                char *m = ensure_mono_struct(a, td->name, td->params, td->param_count, line, col);
                free(m);
            } else if (td->kind == TYPE_ENUM && find_enum_template(a, td->name)) {
                char *m = ensure_mono_enum(a, td->name, td->params, td->param_count, line, col);
                free(m);
            }
        }
    }
    return changed;
}

static TypeDesc *td_from_node_decl(DataType dt, const char *sname, const TypeDesc *td) {
    if (td) return typedesc_clone(td);
    return typedesc_named(dt, sname);
}

static void set_node_type_from_td(ASTNode *n, const TypeDesc *td) {
    if (!n) return;
    typedesc_free(n->inferred_type_desc);
    free(n->inferred_struct_name);
    if (!td) {
        n->inferred_type = TYPE_VOID;
        n->inferred_type_desc = NULL;
        n->inferred_struct_name = NULL;
        return;
    }
    n->inferred_type = td->kind;
    n->inferred_type_desc = typedesc_clone(td);
    if (td->kind == TYPE_STRUCT || td->kind == TYPE_ENUM) {
        n->inferred_struct_name = typedesc_mangle(td);
    } else {
        n->inferred_struct_name = td->name ? ak_strdup(td->name) : NULL;
    }
}

static void set_node_simple_type(ASTNode *n, DataType dt, const char *sname) {
    TypeDesc *td = typedesc_named(dt, sname);
    set_node_type_from_td(n, td);
    typedesc_free(td);
}

static TypeDesc *substitute_td(const TypeDesc *td, char *const *tparams, TypeDesc *const *targs, size_t count) {
    if (!td) return NULL;
    if ((td->kind == TYPE_GENERIC || td->kind == TYPE_STRUCT) && td->name) {
        const char *sep = strstr(td->name, "::");
        if (sep && td->param_count == 0) {
            size_t olen = (size_t)(sep - td->name);
            const char *assoc = sep + 2;
            for (size_t i = 0; i < count; i++) {
                if (strlen(tparams[i]) == olen && strncmp(tparams[i], td->name, olen) == 0) {
                    TypeDesc *c = (TypeDesc *)ak_calloc(1, sizeof(TypeDesc));
                    c->kind = TYPE_STRUCT;
                    if (targs[i]->param_count > 0 && targs[i]->name) {
                        size_t nl = strlen(targs[i]->name) + strlen(assoc) + 3;
                        c->name = (char *)ak_malloc(nl);
                        snprintf(c->name, nl, "%s::%s", targs[i]->name, assoc);
                        c->param_count = targs[i]->param_count;
                        c->params = (TypeDesc **)ak_calloc(c->param_count, sizeof(TypeDesc *));
                        for (size_t p = 0; p < c->param_count; p++) {
                            c->params[p] = typedesc_clone(targs[i]->params[p]);
                        }
                    } else {
                        char *m = typedesc_mangle(targs[i]);
                        size_t nl = strlen(m) + strlen(assoc) + 3;
                        c->name = (char *)ak_malloc(nl);
                        snprintf(c->name, nl, "%s::%s", m, assoc);
                        free(m);
                    }
                    return c;
                }
            }
        } else if (td->param_count == 0) {
            for (size_t i = 0; i < count; i++) {
                if (strcmp(tparams[i], td->name) == 0) {
                    return typedesc_clone(targs[i]);
                }
            }
        }
    }
    TypeDesc *c = (TypeDesc *)ak_calloc(1, sizeof(TypeDesc));
    c->kind = td->kind;
    c->name = td->name ? ak_strdup(td->name) : NULL;
    c->array_len = td->array_len;
    c->is_mut = td->is_mut;
    c->lifetime = td->lifetime ? ak_strdup(td->lifetime) : NULL;
    c->lifetime_arg_count = td->lifetime_arg_count;
    if (td->lifetime_arg_count > 0 && td->lifetime_args) {
        c->lifetime_args = (char **)ak_calloc(td->lifetime_arg_count, sizeof(char *));
        for (size_t i = 0; i < td->lifetime_arg_count; i++) {
            c->lifetime_args[i] = ak_strdup(td->lifetime_args[i]);
        }
    }
    c->inner = substitute_td(td->inner, tparams, targs, count);
    c->param_count = td->param_count;
    if (td->param_count > 0) {
        c->params = (TypeDesc **)ak_calloc(td->param_count, sizeof(TypeDesc *));
        for (size_t i = 0; i < td->param_count; i++) {
            c->params[i] = substitute_td(td->params[i], tparams, targs, count);
        }
    }
    return c;
}

static void substitute_type_fields(DataType *dt, char **sname, TypeDesc **td,
                                   char *const *tparams, TypeDesc *const *targs, size_t count) {
    TypeDesc *orig = *td ? *td : typedesc_named(*dt, *sname);
    TypeDesc *sub = substitute_td(orig, tparams, targs, count);
    if (*td) typedesc_free(*td);
    else typedesc_free(orig);
    *td = sub;
    if (sub) {
        *dt = sub->kind;
        free(*sname);
        *sname = (sub->kind == TYPE_STRUCT || sub->kind == TYPE_ENUM)
                     ? typedesc_mangle(sub)
                     : (sub->name ? ak_strdup(sub->name) : NULL);
    }
}

static void substitute_ast_types(ASTNode *n, char *const *tparams, TypeDesc *const *targs, size_t count) {
    if (!n) return;
    switch (n->kind) {
        case AST_FUNCTION:
            for (size_t i = 0; i < n->as.func.param_count; i++) {
                substitute_type_fields(&n->as.func.params[i].type, &n->as.func.params[i].struct_name,
                                       &n->as.func.params[i].type_desc, tparams, targs, count);
            }
            substitute_type_fields(&n->as.func.return_type, &n->as.func.return_struct_name,
                                   &n->as.func.return_type_desc, tparams, targs, count);
            substitute_ast_types(n->as.func.body, tparams, targs, count);
            break;
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                substitute_ast_types(n->as.block.statements[i], tparams, targs, count);
            }
            break;
        case AST_VAR_DECL:
            if (n->as.var_decl.has_declared_type) {
                substitute_type_fields(&n->as.var_decl.declared_type, &n->as.var_decl.declared_struct_name,
                                       &n->as.var_decl.declared_type_desc, tparams, targs, count);
            }
            substitute_ast_types(n->as.var_decl.init, tparams, targs, count);
            break;
        case AST_ASSIGN:
            substitute_ast_types(n->as.assign.target_obj, tparams, targs, count);
            substitute_ast_types(n->as.assign.target_index, tparams, targs, count);
            substitute_ast_types(n->as.assign.expr, tparams, targs, count);
            break;
        case AST_RETURN: substitute_ast_types(n->as.ret.expr, tparams, targs, count); break;
        case AST_DEFER: substitute_ast_types(n->as.defer.statement, tparams, targs, count); break;
        case AST_IF:
            substitute_ast_types(n->as.if_stmt.condition, tparams, targs, count);
            substitute_ast_types(n->as.if_stmt.then_branch, tparams, targs, count);
            substitute_ast_types(n->as.if_stmt.else_branch, tparams, targs, count);
            break;
        case AST_WHILE:
            substitute_ast_types(n->as.while_stmt.condition, tparams, targs, count);
            substitute_ast_types(n->as.while_stmt.body, tparams, targs, count);
            break;
        case AST_FOR:
            substitute_ast_types(n->as.for_stmt.init, tparams, targs, count);
            substitute_ast_types(n->as.for_stmt.condition, tparams, targs, count);
            substitute_ast_types(n->as.for_stmt.update, tparams, targs, count);
            substitute_ast_types(n->as.for_stmt.body, tparams, targs, count);
            break;
        case AST_FOR_IN:
            substitute_ast_types(n->as.for_in.iterable, tparams, targs, count);
            substitute_ast_types(n->as.for_in.range_end, tparams, targs, count);
            substitute_ast_types(n->as.for_in.body, tparams, targs, count);
            break;
        case AST_SWITCH:
            substitute_ast_types(n->as.switch_stmt.discriminant, tparams, targs, count);
            for (size_t i = 0; i < n->as.switch_stmt.case_count; i++) {
                substitute_ast_types(n->as.switch_stmt.cases[i].value, tparams, targs, count);
                for (size_t j = 0; j < n->as.switch_stmt.cases[i].stmt_count; j++) {
                    substitute_ast_types(n->as.switch_stmt.cases[i].statements[j], tparams, targs, count);
                }
            }
            break;
        case AST_MATCH:
            substitute_ast_types(n->as.match_stmt.discriminant, tparams, targs, count);
            for (size_t i = 0; i < n->as.match_stmt.arm_count; i++) {
                substitute_ast_types(n->as.match_stmt.arms[i].guard, tparams, targs, count);
                substitute_ast_types(n->as.match_stmt.arms[i].body, tparams, targs, count);
            }
            break;
        case AST_CALL:
            substitute_ast_types(n->as.call.callee_expr, tparams, targs, count);
            for (size_t i = 0; i < n->as.call.arg_count; i++) {
                substitute_ast_types(n->as.call.args[i], tparams, targs, count);
            }
            for (size_t i = 0; i < n->as.call.type_arg_count; i++) {
                TypeDesc *sub = substitute_td(n->as.call.type_args[i], tparams, targs, count);
                typedesc_free(n->as.call.type_args[i]);
                n->as.call.type_args[i] = sub;
            }
            break;
        case AST_CLOSURE:
            for (size_t i = 0; i < n->as.closure.param_count; i++) {
                substitute_type_fields(&n->as.closure.params[i].type, &n->as.closure.params[i].struct_name,
                                       &n->as.closure.params[i].type_desc, tparams, targs, count);
            }
            if (n->as.closure.return_type_desc) {
                char *dummy = NULL;
                substitute_type_fields(&n->as.closure.return_type, &dummy,
                                       &n->as.closure.return_type_desc, tparams, targs, count);
                free(dummy);
            }
            substitute_ast_types(n->as.closure.body, tparams, targs, count);
            break;
        case AST_ARRAY_LIT:
            for (size_t i = 0; i < n->as.array_lit.element_count; i++) {
                substitute_ast_types(n->as.array_lit.elements[i], tparams, targs, count);
            }
            break;
        case AST_ARRAY_REPEAT:
            substitute_ast_types(n->as.array_repeat.value, tparams, targs, count);
            substitute_ast_types(n->as.array_repeat.count_expr, tparams, targs, count);
            break;
        case AST_TUPLE_LIT:
            for (size_t i = 0; i < n->as.tuple_lit.element_count; i++) {
                substitute_ast_types(n->as.tuple_lit.elements[i], tparams, targs, count);
            }
            break;
        case AST_INDEX_EXPR:
            substitute_ast_types(n->as.index_expr.object, tparams, targs, count);
            substitute_ast_types(n->as.index_expr.index, tparams, targs, count);
            break;
        case AST_STRUCT_LIT:
            for (size_t i = 0; i < n->as.struct_lit.field_count; i++) {
                substitute_ast_types(n->as.struct_lit.fields[i].value, tparams, targs, count);
            }
            for (size_t i = 0; i < n->as.struct_lit.type_arg_count; i++) {
                TypeDesc *sub = substitute_td(n->as.struct_lit.type_args[i], tparams, targs, count);
                typedesc_free(n->as.struct_lit.type_args[i]);
                n->as.struct_lit.type_args[i] = sub;
            }
            break;
        case AST_MEMBER_EXPR:
            substitute_ast_types(n->as.member_expr.object, tparams, targs, count);
            for (size_t i = 0; i < n->as.member_expr.type_arg_count; i++) {
                TypeDesc *sub = substitute_td(n->as.member_expr.type_args[i], tparams, targs, count);
                typedesc_free(n->as.member_expr.type_args[i]);
                n->as.member_expr.type_args[i] = sub;
            }
            break;
        case AST_CAST:
            substitute_ast_types(n->as.cast_expr.expr, tparams, targs, count);
            substitute_type_fields(&n->as.cast_expr.target_type, &n->as.cast_expr.target_struct_name,
                                   &n->as.cast_expr.target_type_desc, tparams, targs, count);
            break;
        case AST_BINARY_OP:
            substitute_ast_types(n->as.binary.left, tparams, targs, count);
            substitute_ast_types(n->as.binary.right, tparams, targs, count);
            break;
        case AST_UNARY_OP:
            substitute_ast_types(n->as.unary.operand, tparams, targs, count);
            break;
        default:
            break;
    }
}

static void normalize_ast_types(Analyzer *a, ASTNode *n) {
    if (!n) return;
    switch (n->kind) {
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) normalize_ast_types(a, n->as.block.statements[i]);
            break;
        case AST_VAR_DECL:
            if (n->as.var_decl.declared_type_desc) {
                normalize_td_rec(a, n->as.var_decl.declared_type_desc, NULL, 0, n->line, n->column);
                n->as.var_decl.declared_type = n->as.var_decl.declared_type_desc->kind;
                free(n->as.var_decl.declared_struct_name);
                n->as.var_decl.declared_struct_name =
                    (n->as.var_decl.declared_type_desc->kind == TYPE_STRUCT ||
                     n->as.var_decl.declared_type_desc->kind == TYPE_ENUM)
                        ? typedesc_mangle(n->as.var_decl.declared_type_desc) : NULL;
            }
            normalize_ast_types(a, n->as.var_decl.init);
            break;
        case AST_ASSIGN:
            normalize_ast_types(a, n->as.assign.target_obj);
            normalize_ast_types(a, n->as.assign.target_index);
            normalize_ast_types(a, n->as.assign.expr);
            break;
        case AST_RETURN: normalize_ast_types(a, n->as.ret.expr); break;
        case AST_DEFER: normalize_ast_types(a, n->as.defer.statement); break;
        case AST_IF:
            normalize_ast_types(a, n->as.if_stmt.condition);
            normalize_ast_types(a, n->as.if_stmt.then_branch);
            normalize_ast_types(a, n->as.if_stmt.else_branch);
            break;
        case AST_WHILE:
            normalize_ast_types(a, n->as.while_stmt.condition);
            normalize_ast_types(a, n->as.while_stmt.body);
            break;
        case AST_FOR:
            normalize_ast_types(a, n->as.for_stmt.init);
            normalize_ast_types(a, n->as.for_stmt.condition);
            normalize_ast_types(a, n->as.for_stmt.update);
            normalize_ast_types(a, n->as.for_stmt.body);
            break;
        case AST_FOR_IN:
            normalize_ast_types(a, n->as.for_in.iterable);
            normalize_ast_types(a, n->as.for_in.range_end);
            normalize_ast_types(a, n->as.for_in.body);
            break;
        case AST_MATCH:
            normalize_ast_types(a, n->as.match_stmt.discriminant);
            for (size_t i = 0; i < n->as.match_stmt.arm_count; i++) {
                normalize_ast_types(a, n->as.match_stmt.arms[i].guard);
                normalize_ast_types(a, n->as.match_stmt.arms[i].body);
            }
            break;
        case AST_CALL:
            normalize_ast_types(a, n->as.call.callee_expr);
            for (size_t i = 0; i < n->as.call.arg_count; i++) normalize_ast_types(a, n->as.call.args[i]);
            for (size_t i = 0; i < n->as.call.type_arg_count; i++) {
                normalize_td_rec(a, n->as.call.type_args[i], NULL, 0, n->line, n->column);
            }
            break;
        case AST_CLOSURE:
            for (size_t i = 0; i < n->as.closure.param_count; i++) {
                if (n->as.closure.params[i].type_desc) {
                    normalize_td_rec(a, n->as.closure.params[i].type_desc, NULL, 0, n->line, n->column);
                    n->as.closure.params[i].type = n->as.closure.params[i].type_desc->kind;
                }
            }
            if (n->as.closure.return_type_desc) {
                normalize_td_rec(a, n->as.closure.return_type_desc, NULL, 0, n->line, n->column);
                n->as.closure.return_type = n->as.closure.return_type_desc->kind;
            }
            normalize_ast_types(a, n->as.closure.body);
            break;
        case AST_CAST:
            normalize_ast_types(a, n->as.cast_expr.expr);
            if (n->as.cast_expr.target_type_desc) {
                normalize_td_rec(a, n->as.cast_expr.target_type_desc, NULL, 0, n->line, n->column);
                n->as.cast_expr.target_type = n->as.cast_expr.target_type_desc->kind;
            }
            break;
        case AST_BINARY_OP:
            normalize_ast_types(a, n->as.binary.left);
            normalize_ast_types(a, n->as.binary.right);
            break;
        case AST_UNARY_OP:
            normalize_ast_types(a, n->as.unary.operand);
            break;
        default:
            break;
    }
}

static bool td_compatible(const TypeDesc *expected, const TypeDesc *actual, bool actual_is_untyped) {
    if (!expected || !actual) return true;
    if (expected->kind == TYPE_ERROR || actual->kind == TYPE_ERROR) return true;
    if (actual->kind == TYPE_NEVER) return true;
    if (actual_is_untyped) {
        if (actual->kind == TYPE_PTR && actual->inner && actual->inner->kind == TYPE_VOID &&
            expected->kind == TYPE_PTR) {
            return true;
        }
        if (datatype_is_int(actual->kind) && datatype_is_int(expected->kind)) return true;
        if (datatype_is_float(actual->kind) && datatype_is_float(expected->kind)) return true;
    }
    if (expected->kind == TYPE_I64 && actual->kind == TYPE_CHAR) return true;
    if (expected->kind != actual->kind) return false;

    if (expected->kind == TYPE_STRUCT || expected->kind == TYPE_ENUM) {
        char *em = typedesc_mangle(expected);
        char *am = typedesc_mangle(actual);
        bool eq = (strcmp(em, am) == 0);
        free(em);
        free(am);
        return eq;
    }
    if (expected->kind == TYPE_ARRAY) {
        if (expected->array_len > 0 && actual->array_len > 0 &&
            expected->array_len != actual->array_len) {
            return false;
        }
        if (expected->inner && actual->inner &&
            !td_compatible(expected->inner, actual->inner, false)) {
            return false;
        }
        return true;
    }
    if (expected->kind == TYPE_TUPLE) {
        if (expected->param_count != actual->param_count) return false;
        for (size_t i = 0; i < expected->param_count; i++) {
            if (!td_compatible(expected->params[i], actual->params[i], false)) return false;
        }
        return true;
    }
    if (expected->kind == TYPE_FN) {
        if (expected->param_count != actual->param_count) return false;
        for (size_t i = 0; i < expected->param_count; i++) {
            if (!td_compatible(expected->params[i], actual->params[i], false)) return false;
        }
        return td_compatible(expected->inner, actual->inner, false);
    }
    if (expected->kind == TYPE_REF || expected->kind == TYPE_PTR) {
        if (expected->is_mut && !actual->is_mut) return false;
        if (expected->kind == TYPE_PTR && expected->inner && expected->inner->kind == TYPE_VOID) return true;
        return td_compatible(expected->inner, actual->inner, false);
    }
    if (expected->kind == TYPE_FUTURE) {
        return td_compatible(expected->inner, actual->inner, false);
    }
    return true;
}

static bool unify_td(const TypeDesc *tmpl, const TypeDesc *concrete,
                     char *const *tparams, size_t tp_count, TypeDesc **out_bindings) {
    if (!tmpl || !concrete) return false;
    if ((tmpl->kind == TYPE_GENERIC || tmpl->kind == TYPE_STRUCT) && tmpl->name && tmpl->param_count == 0) {
        for (size_t i = 0; i < tp_count; i++) {
            if (strcmp(tparams[i], tmpl->name) == 0) {
                if (!out_bindings[i]) {
                    out_bindings[i] = typedesc_clone(concrete);
                    return true;
                }
                return td_compatible(out_bindings[i], concrete, false);
            }
        }
    }
    if (tmpl->kind != concrete->kind) return false;
    if (tmpl->name && concrete->name && strcmp(tmpl->name, concrete->name) != 0) return false;
    if (tmpl->inner && concrete->inner) {
        if (!unify_td(tmpl->inner, concrete->inner, tparams, tp_count, out_bindings)) return false;
    }
    if (tmpl->param_count != concrete->param_count) return false;
    for (size_t i = 0; i < tmpl->param_count; i++) {
        if (!unify_td(tmpl->params[i], concrete->params[i], tparams, tp_count, out_bindings)) return false;
    }
    return true;
}

static const char *skip_ws_str(const char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    return s;
}

static DataType primitive_kind_from_name(const char *s) {
    if (!s) return TYPE_STRUCT;
    if (strcmp(s, "i64") == 0 || strcmp(s, "ቁጥር") == 0) return TYPE_I64;
    if (strcmp(s, "i32") == 0) return TYPE_I32;
    if (strcmp(s, "i16") == 0) return TYPE_I16;
    if (strcmp(s, "i8") == 0) return TYPE_I8;
    if (strcmp(s, "u64") == 0) return TYPE_U64;
    if (strcmp(s, "usize") == 0) return TYPE_USIZE;
    if (strcmp(s, "u32") == 0) return TYPE_U32;
    if (strcmp(s, "u16") == 0) return TYPE_U16;
    if (strcmp(s, "u8") == 0) return TYPE_U8;
    if (strcmp(s, "f64") == 0 || strcmp(s, "አስርዮሽ") == 0) return TYPE_F64;
    if (strcmp(s, "f32") == 0) return TYPE_F32;
    if (strcmp(s, "bool") == 0 || strcmp(s, "ቦሌያን") == 0) return TYPE_BOOL;
    if (strcmp(s, "char") == 0 || strcmp(s, "ፊደል") == 0) return TYPE_CHAR;
    if (strcmp(s, "str") == 0 || strcmp(s, "ጽሑፍ") == 0) return TYPE_STRING;
    if (strcmp(s, "void") == 0 || strcmp(s, "ባዶ") == 0) return TYPE_VOID;
    if (strcmp(s, "never") == 0) return TYPE_NEVER;
    return TYPE_STRUCT;
}

static TypeDesc *parse_bound_type_arg(Analyzer *a, const char **p, char *const *tparams,
                                      TypeDesc *const *targs, size_t tp_cnt) {
    const char *s = skip_ws_str(*p);
    if (!*s) return NULL;
    const char *start = s;
    while (*s && !isspace((unsigned char)*s) && *s != '<' && *s != ',' && *s != '>') s++;
    size_t len = (size_t)(s - start);
    char *name = (char *)ak_malloc(len + 1);
    memcpy(name, start, len);
    name[len] = '\0';

    TypeDesc *res = NULL;
    for (size_t i = 0; i < tp_cnt; i++) {
        if (strcmp(tparams[i], name) == 0) {
            res = typedesc_clone(targs[i]);
            break;
        }
    }
    if (!res) {
        DataType pk = primitive_kind_from_name(name);
        res = (pk != TYPE_STRUCT) ? typedesc_new(pk) : typedesc_named(TYPE_STRUCT, name);
    }
    s = skip_ws_str(s);
    if (*s == '<') {
        s++;
        while (*s && *s != '>') {
            TypeDesc *sub = parse_bound_type_arg(a, &s, tparams, targs, tp_cnt);
            if (!sub) break;
            res->params = (TypeDesc **)ak_realloc(res->params, (res->param_count + 1) * sizeof(TypeDesc *));
            res->params[res->param_count++] = sub;
            s = skip_ws_str(s);
            if (*s == ',') s++;
        }
        if (*s == '>') s++;
    }
    free(name);
    normalize_td_rec(a, res, NULL, 0, 1, 1);
    *p = s;
    return res;
}

static char *mangle_bound_item(Analyzer *a, const char *seg, size_t len,
                               char *const *tparams, TypeDesc *const *targs, size_t tp_cnt) {
    while (len > 0 && isspace((unsigned char)*seg)) { seg++; len--; }
    while (len > 0 && isspace((unsigned char)seg[len - 1])) len--;
    char *copy = (char *)ak_malloc(len + 1);
    memcpy(copy, seg, len);
    copy[len] = '\0';
    char *lt = strchr(copy, '<');
    if (!lt) return copy;

    *lt = '\0';
    char *base = copy;
    const char *p = lt + 1;
    TypeDesc **args = NULL;
    size_t argc = 0;
    while (*p && *p != '>') {
        TypeDesc *sub = parse_bound_type_arg(a, &p, tparams, targs, tp_cnt);
        if (!sub) break;
        args = (TypeDesc **)ak_realloc(args, (argc + 1) * sizeof(TypeDesc *));
        args[argc++] = sub;
        p = skip_ws_str(p);
        if (*p == ',') p++;
    }
    char *m = mangle_with_targs(base, args, argc);
    for (size_t i = 0; i < argc; i++) typedesc_free(args[i]);
    free(args);
    free(copy);
    return m;
}

static bool satisfies_single_bound_list(Analyzer *a, const TypeDesc *targ, const char *bound_spec,
                                        char *const *tparams, TypeDesc *const *targs, size_t tp_cnt,
                                        char **out_failed_trait) {
    if (!bound_spec || !*bound_spec) return true;
    const char *p = bound_spec;
    int depth = 0;
    const char *seg_start = p;
    for (;;) {
        if (*p == '<') depth++;
        else if (*p == '>' && depth > 0) depth--;
        if (*p == '\0' || (*p == '+' && depth == 0)) {
            size_t slen = (size_t)(p - seg_start);
            char *req_trait = mangle_bound_item(a, seg_start, slen, tparams, targs, tp_cnt);
            bool ok = (*req_trait == '\0') || type_implements_trait(a, targ, req_trait);
            if (!ok) {
                if (out_failed_trait) *out_failed_trait = req_trait;
                else free(req_trait);
                return false;
            }
            free(req_trait);
            if (*p == '\0') break;
            p++;
            seg_start = p;
            continue;
        }
        p++;
    }
    return true;
}

static bool satisfies_trait_bounds(Analyzer *a, char *const *tparams, char *const *tbounds,
                                   TypeDesc *const *targs, size_t count) {
    if (!tbounds) return true;
    for (size_t i = 0; i < count; i++) {
        if (!tbounds[i] || !targs[i]) continue;
        if (!satisfies_single_bound_list(a, targs[i], tbounds[i], tparams, targs, count, NULL)) {
            return false;
        }
    }
    return true;
}

static void check_trait_bounds(Analyzer *a, char *const *tparams, char *const *tbounds,
                               TypeDesc *const *targs, size_t count, size_t line, size_t col) {
    if (!tbounds) return;
    for (size_t i = 0; i < count; i++) {
        if (!tbounds[i] || !targs[i]) continue;
        char *failed = NULL;
        if (!satisfies_single_bound_list(a, targs[i], tbounds[i], tparams, targs, count, &failed)) {
            char *ts = typedesc_to_string(targs[i]);
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "ስህተት: አይነት '%s' ለ'%s' የባህሪ ገደብ '%s' አይተገበርም (Type '%s' does not satisfy trait bound '%s' on '%s')",
                     ts, tparams[i], failed ? failed : tbounds[i], ts,
                     failed ? failed : tbounds[i], tparams[i]);
            free(ts);
            free(failed);
        }
    }
}

static void validate_and_lower_impl(Analyzer *a, const ASTNode *im, const TypeDesc *concrete_target) {
    char *target_mangled = concrete_target ? typedesc_mangle(concrete_target)
                                           : (im->as.impl_block.target_type
                                                  ? typedesc_mangle(im->as.impl_block.target_type)
                                                  : ak_strdup(im->as.impl_block.target_name));
    const TypeDesc *td_self = concrete_target ? concrete_target : im->as.impl_block.target_type;

    for (size_t j = 0; j < im->as.impl_block.assoc_type_count; j++) {
        TypeDesc *atd = typedesc_clone(im->as.impl_block.assoc_types[j].type);
        if (atd && td_self) {
            TypeDesc *self_arr[1] = {(TypeDesc *)td_self};
            char *self_name[1] = {"Self"};
            TypeDesc *sub = substitute_td(atd, self_name, self_arr, 1);
            typedesc_free(atd);
            atd = sub;
        }
        if (atd) {
            normalize_td_rec(a, atd, NULL, 0, im->as.impl_block.assoc_types[j].line,
                             im->as.impl_block.assoc_types[j].column);
            record_assoc_type(a, target_mangled, im->as.impl_block.assoc_types[j].name, atd);
            typedesc_free(atd);
        }
    }

    if (im->as.impl_block.trait_name) {
        const ASTNode *tr = semantic_find_trait(a->ctx, im->as.impl_block.trait_name);
        if (!tr) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, im->line, im->column,
                     "ስህተት: ያልታወቀ ባህሪ '%s' (Undeclared trait '%s')",
                     im->as.impl_block.trait_name, im->as.impl_block.trait_name);
        } else {
            char *trait_key = NULL;
            if (im->as.impl_block.trait_type && im->as.impl_block.trait_type->param_count > 0) {
                for (size_t tp = 0; tp < im->as.impl_block.trait_type->param_count; tp++) {
                    normalize_td_rec(a, im->as.impl_block.trait_type->params[tp], NULL, 0, im->line, im->column);
                }
                if (im->as.impl_block.trait_type->param_count != tr->as.trait_decl.type_param_count) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, im->line, im->column,
                             "Trait '%s' expects %zu type argument(s), got %zu",
                             tr->as.trait_decl.name, tr->as.trait_decl.type_param_count,
                             im->as.impl_block.trait_type->param_count);
                }
                trait_key = typedesc_mangle(im->as.impl_block.trait_type);
            } else {
                if (tr->as.trait_decl.type_param_count > 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, im->line, im->column,
                             "Generic trait '%s' requires %zu type argument(s)",
                             tr->as.trait_decl.name, tr->as.trait_decl.type_param_count);
                }
                trait_key = ak_strdup(im->as.impl_block.trait_name);
            }

            for (size_t ai = 0; ai < tr->as.trait_decl.assoc_type_count; ai++) {
                const char *req_assoc = tr->as.trait_decl.assoc_types[ai];
                bool has_assoc = false;
                for (size_t j = 0; j < im->as.impl_block.assoc_type_count; j++) {
                    if (strcmp(im->as.impl_block.assoc_types[j].name, req_assoc) == 0) {
                        has_assoc = true;
                        break;
                    }
                }
                if (!has_assoc) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, im->line, im->column,
                             "impl '%s' for '%s' is missing associated type '%s'",
                             tr->as.trait_decl.name, target_mangled, req_assoc);
                }
            }

            for (size_t m = 0; m < tr->as.trait_decl.method_count; m++) {
                const ASTNode *req = tr->as.trait_decl.methods[m];
                bool found = false;
                for (size_t k = 0; k < im->as.impl_block.method_count; k++) {
                    const ASTNode *imp = im->as.impl_block.methods[k];
                    if (strcmp(imp->as.func.name, req->as.func.name) == 0) {
                        found = true;
                        if (imp->as.func.param_count != req->as.func.param_count) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, imp->line, imp->column,
                                     "Method '%s' parameter count does not match trait '%s'",
                                     req->as.func.name, tr->as.trait_decl.name);
                        }
                        break;
                    }
                }
                if (!found) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, im->line, im->column,
                             "impl '%s' for '%s' is missing trait method '%s'",
                             tr->as.trait_decl.name, target_mangled, req->as.func.name);
                }
            }
            record_trait_impl(a, trait_key, target_mangled);
            free(trait_key);
        }
    }

    for (size_t k = 0; k < im->as.impl_block.method_count; k++) {
        ASTNode *m = ast_clone(im->as.impl_block.methods[k]);
        if (im->as.impl_block.trait_name) {
            m->is_pub = true;
            m->is_private = false;
        }
        size_t len = strlen(target_mangled) + strlen(m->as.func.name) + 4;
        char *full_name = (char *)ak_malloc(len);
        snprintf(full_name, len, "%s__%s", target_mangled, m->as.func.name);
        free(m->as.func.name);
        m->as.func.name = full_name;

        if (td_self) {
            TypeDesc *self_arr[1] = {(TypeDesc *)td_self};
            char *self_name[1] = {"Self"};
            substitute_ast_types(m->as.func.body, self_name, self_arr, 1);
        }
        normalize_ast_types(a, m->as.func.body);

        for (size_t p = 0; p < m->as.func.param_count; p++) {
            if (m->as.func.params[p].is_self && td_self) {
                bool is_ref_self = m->as.func.params[p].is_ref_self;
                bool ref_mut = m->as.func.params[p].is_mut ||
                               (m->as.func.params[p].type_desc && m->as.func.params[p].type_desc->is_mut);
                typedesc_free(m->as.func.params[p].type_desc);
                free(m->as.func.params[p].struct_name);
                if (is_ref_self) {
                    TypeDesc *rtd = typedesc_new(TYPE_REF);
                    rtd->is_mut = ref_mut;
                    rtd->inner = typedesc_clone(td_self);
                    m->as.func.params[p].type_desc = rtd;
                    m->as.func.params[p].type = TYPE_REF;
                    m->as.func.params[p].struct_name = NULL;
                } else {
                    m->as.func.params[p].type_desc = typedesc_clone(td_self);
                    m->as.func.params[p].type = td_self->kind;
                    m->as.func.params[p].struct_name = ak_strdup(target_mangled);
                }
            } else if (m->as.func.params[p].type_desc && td_self) {
                TypeDesc *self_arr[1] = {(TypeDesc *)td_self};
                char *self_name[1] = {"Self"};
                substitute_type_fields(&m->as.func.params[p].type,
                                       &m->as.func.params[p].struct_name,
                                       &m->as.func.params[p].type_desc,
                                       self_name, self_arr, 1);
            }
            if (m->as.func.params[p].type_desc) {
                normalize_td_rec(a, m->as.func.params[p].type_desc, NULL, 0, m->line, m->column);
                m->as.func.params[p].type = m->as.func.params[p].type_desc->kind;
            }
        }
        if (m->as.func.return_type_desc && td_self) {
            TypeDesc *self_arr[1] = {(TypeDesc *)td_self};
            char *self_name[1] = {"Self"};
            substitute_type_fields(&m->as.func.return_type,
                                   &m->as.func.return_struct_name,
                                   &m->as.func.return_type_desc,
                                   self_name, self_arr, 1);
        }
        if (m->as.func.return_type_desc) {
            normalize_td_rec(a, m->as.func.return_type_desc, NULL, 0, m->line, m->column);
            m->as.func.return_type = m->as.func.return_type_desc->kind;
        }

        if (!semantic_find_func(a->ctx, m->as.func.name)) {
            add_program_func(a, m);
            a->pending_mono_fns = (ASTNode **)ak_realloc(
                a->pending_mono_fns, (a->pending_mono_count + 1) * sizeof(ASTNode *));
            a->pending_mono_fns[a->pending_mono_count++] = m;
        } else {
            ast_free(m);
        }
    }

    free(target_mangled);
}

static void instantiate_impls_for_target(Analyzer *a, const char *base_name,
                                         TypeDesc *const *targs, size_t targ_count) {
    for (size_t i = 0; i < a->impl_template_count; i++) {
        const ASTNode *im = a->impl_templates[i];
        if (!im->as.impl_block.target_type || !im->as.impl_block.target_type->name) continue;
        if (strcmp(im->as.impl_block.target_type->name, base_name) != 0) continue;
        if (im->as.impl_block.type_param_count != targ_count) continue;
        if (!satisfies_trait_bounds(a, im->as.impl_block.type_params, im->as.impl_block.type_bounds,
                                    targs, targ_count)) {
            continue;
        }

        ASTNode *inst = ast_clone(im);
        if (inst->as.impl_block.trait_type) {
            TypeDesc *sub_tt = substitute_td(inst->as.impl_block.trait_type,
                                             inst->as.impl_block.type_params, targs, targ_count);
            typedesc_free(inst->as.impl_block.trait_type);
            inst->as.impl_block.trait_type = sub_tt;
        }
        for (size_t j = 0; j < inst->as.impl_block.assoc_type_count; j++) {
            TypeDesc *sub_at = substitute_td(inst->as.impl_block.assoc_types[j].type,
                                             inst->as.impl_block.type_params, targs, targ_count);
            typedesc_free(inst->as.impl_block.assoc_types[j].type);
            inst->as.impl_block.assoc_types[j].type = sub_at;
        }
        for (size_t k = 0; k < inst->as.impl_block.method_count; k++) {
            substitute_ast_types(inst->as.impl_block.methods[k],
                                 inst->as.impl_block.type_params, targs, targ_count);
        }
        TypeDesc *concrete_td = substitute_td(inst->as.impl_block.target_type,
                                              inst->as.impl_block.type_params, targs, targ_count);
        normalize_td_rec(a, concrete_td, NULL, 0, im->line, im->column);
        validate_and_lower_impl(a, inst, concrete_td);
        typedesc_free(concrete_td);
        ast_free(inst);
    }
}

static char *ensure_mono_struct(Analyzer *a, const char *base_name, TypeDesc *const *targs,
                                size_t targ_count, size_t line, size_t col) {
    char *mangled = mangle_with_targs(base_name, targs, targ_count);
    if (semantic_find_struct(a->ctx, mangled)) return mangled;

    const ASTNode *tmpl = find_struct_template(a, base_name);
    if (!tmpl) return mangled;
    if (tmpl->as.struct_decl.type_param_count != targ_count) {
        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                 "Struct '%s' expects %zu type arguments, got %zu",
                 base_name, tmpl->as.struct_decl.type_param_count, targ_count);
        return mangled;
    }

    check_trait_bounds(a, tmpl->as.struct_decl.type_params, tmpl->as.struct_decl.type_bounds,
                       targs, targ_count, line, col);

    ASTNode *st = ast_clone(tmpl);
    free(st->as.struct_decl.name);
    st->as.struct_decl.name = ak_strdup(mangled);
    for (size_t i = 0; i < st->as.struct_decl.type_param_count; i++) {
        free(st->as.struct_decl.type_params[i]);
        if (st->as.struct_decl.type_bounds) free(st->as.struct_decl.type_bounds[i]);
    }
    free(st->as.struct_decl.type_params);
    free(st->as.struct_decl.type_bounds);
    st->as.struct_decl.type_params = NULL;
    st->as.struct_decl.type_bounds = NULL;
    st->as.struct_decl.type_param_count = 0;

    for (size_t i = 0; i < st->as.struct_decl.field_count; i++) {
        substitute_type_fields(&st->as.struct_decl.fields[i].type,
                               &st->as.struct_decl.fields[i].struct_name,
                               &st->as.struct_decl.fields[i].type_desc,
                               tmpl->as.struct_decl.type_params, targs, targ_count);
        normalize_td_rec(a, st->as.struct_decl.fields[i].type_desc, NULL, 0, line, col);
        if (st->as.struct_decl.fields[i].type_desc) {
            st->as.struct_decl.fields[i].type = st->as.struct_decl.fields[i].type_desc->kind;
        }
    }

    add_program_struct(a, st);
    instantiate_impls_for_target(a, base_name, targs, targ_count);
    return mangled;
}

static char *ensure_mono_enum(Analyzer *a, const char *base_name, TypeDesc *const *targs,
                              size_t targ_count, size_t line, size_t col) {
    char *mangled = mangle_with_targs(base_name, targs, targ_count);
    if (semantic_find_enum(a->ctx, mangled)) return mangled;

    const ASTNode *tmpl = find_enum_template(a, base_name);
    if (!tmpl) return mangled;
    if (tmpl->as.enum_decl.type_param_count != targ_count) {
        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                 "Enum '%s' expects %zu type arguments, got %zu",
                 base_name, tmpl->as.enum_decl.type_param_count, targ_count);
        return mangled;
    }

    check_trait_bounds(a, tmpl->as.enum_decl.type_params, tmpl->as.enum_decl.type_bounds,
                       targs, targ_count, line, col);

    ASTNode *en = ast_clone(tmpl);
    free(en->as.enum_decl.name);
    en->as.enum_decl.name = ak_strdup(mangled);
    for (size_t i = 0; i < en->as.enum_decl.type_param_count; i++) {
        free(en->as.enum_decl.type_params[i]);
        if (en->as.enum_decl.type_bounds) free(en->as.enum_decl.type_bounds[i]);
    }
    free(en->as.enum_decl.type_params);
    free(en->as.enum_decl.type_bounds);
    en->as.enum_decl.type_params = NULL;
    en->as.enum_decl.type_bounds = NULL;
    en->as.enum_decl.type_param_count = 0;

    for (size_t v = 0; v < en->as.enum_decl.variant_count; v++) {
        if (!en->as.enum_decl.variant_payloads) break;
        for (size_t p = 0; p < en->as.enum_decl.variant_payloads[v].count; p++) {
            TypeDesc *sub = substitute_td(en->as.enum_decl.variant_payloads[v].types[p],
                                          tmpl->as.enum_decl.type_params, targs, targ_count);
            typedesc_free(en->as.enum_decl.variant_payloads[v].types[p]);
            normalize_td_rec(a, sub, NULL, 0, line, col);
            en->as.enum_decl.variant_payloads[v].types[p] = sub;
        }
    }

    add_program_enum(a, en);
    instantiate_impls_for_target(a, base_name, targs, targ_count);
    return mangled;
}

static const ASTNode *ensure_mono_func(Analyzer *a, const ASTNode *tmpl, TypeDesc *const *targs,
                                       size_t targ_count, size_t line, size_t col) {
    char *mangled = mangle_with_targs(tmpl->as.func.name, targs, targ_count);
    const ASTNode *existing = semantic_find_func(a->ctx, mangled);
    if (existing) {
        free(mangled);
        return existing;
    }

    check_trait_bounds(a, tmpl->as.func.type_params, tmpl->as.func.type_bounds,
                       targs, targ_count, line, col);

    ASTNode *fn = ast_clone(tmpl);
    free(fn->as.func.name);
    fn->as.func.name = mangled;
    for (size_t i = 0; i < fn->as.func.type_param_count; i++) {
        free(fn->as.func.type_params[i]);
        if (fn->as.func.type_bounds) free(fn->as.func.type_bounds[i]);
    }
    free(fn->as.func.type_params);
    free(fn->as.func.type_bounds);
    fn->as.func.type_params = NULL;
    fn->as.func.type_bounds = NULL;
    fn->as.func.type_param_count = 0;

    substitute_ast_types(fn, tmpl->as.func.type_params, targs, targ_count);
    normalize_ast_types(a, fn->as.func.body);
    for (size_t p = 0; p < fn->as.func.param_count; p++) {
        if (fn->as.func.params[p].type_desc) {
            normalize_td_rec(a, fn->as.func.params[p].type_desc, NULL, 0, line, col);
            fn->as.func.params[p].type = fn->as.func.params[p].type_desc->kind;
        }
    }
    if (fn->as.func.return_type_desc) {
        normalize_td_rec(a, fn->as.func.return_type_desc, NULL, 0, line, col);
        fn->as.func.return_type = fn->as.func.return_type_desc->kind;
    }

    add_program_func(a, fn);
    a->pending_mono_fns = (ASTNode **)ak_realloc(
        a->pending_mono_fns, (a->pending_mono_count + 1) * sizeof(ASTNode *));
    a->pending_mono_fns[a->pending_mono_count++] = fn;
    return fn;
}

/* ---------------- Const Evaluator ---------------- */
typedef struct {
    const char *name;
    int64_t val;
} ConstVar;

static bool eval_const_expr_rec(const Analyzer *a, const ASTNode *n, ConstVar *env, size_t env_cnt,
                                int depth, int *steps, int64_t *out);
static bool eval_const_stmt_rec(const Analyzer *a, const ASTNode *n, ConstVar **env, size_t *env_cnt,
                                int depth, int *steps, bool *did_ret, int64_t *ret_val);

static bool eval_const_stmt_rec(const Analyzer *a, const ASTNode *n, ConstVar **env, size_t *env_cnt,
                                int depth, int *steps, bool *did_ret, int64_t *ret_val) {
    if (!n || *steps > 8192 || depth > 48) return false;
    (*steps)++;
    switch (n->kind) {
        case AST_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                if (!eval_const_stmt_rec(a, n->as.block.statements[i], env, env_cnt, depth + 1, steps, did_ret, ret_val)) {
                    return false;
                }
                if (*did_ret) return true;
            }
            return true;
        case AST_VAR_DECL: {
            int64_t v = 0;
            if (n->as.var_decl.init &&
                !eval_const_expr_rec(a, n->as.var_decl.init, *env, *env_cnt, depth + 1, steps, &v)) {
                return false;
            }
            *env = (ConstVar *)ak_realloc(*env, (*env_cnt + 1) * sizeof(ConstVar));
            (*env)[*env_cnt].name = n->as.var_decl.name;
            (*env)[*env_cnt].val = v;
            (*env_cnt)++;
            return true;
        }
        case AST_ASSIGN: {
            if (n->as.assign.target_kind != ASSIGN_TARGET_VAR) return false;
            int64_t rhs = 0;
            if (!eval_const_expr_rec(a, n->as.assign.expr, *env, *env_cnt, depth + 1, steps, &rhs)) return false;
            for (size_t i = *env_cnt; i > 0; i--) {
                if (strcmp((*env)[i - 1].name, n->as.assign.var_name) == 0) {
                    if (n->as.assign.op == TOKEN_EQUAL) (*env)[i - 1].val = rhs;
                    else if (n->as.assign.op == TOKEN_PLUS_EQUAL) (*env)[i - 1].val += rhs;
                    else if (n->as.assign.op == TOKEN_MINUS_EQUAL) (*env)[i - 1].val -= rhs;
                    else if (n->as.assign.op == TOKEN_STAR_EQUAL) (*env)[i - 1].val *= rhs;
                    else if (n->as.assign.op == TOKEN_SLASH_EQUAL && rhs != 0) (*env)[i - 1].val /= rhs;
                    else return false;
                    return true;
                }
            }
            return false;
        }
        case AST_RETURN: {
            int64_t v = 0;
            if (n->as.ret.expr &&
                !eval_const_expr_rec(a, n->as.ret.expr, *env, *env_cnt, depth + 1, steps, &v)) {
                return false;
            }
            *did_ret = true;
            *ret_val = v;
            return true;
        }
        case AST_IF: {
            int64_t cond = 0;
            if (!eval_const_expr_rec(a, n->as.if_stmt.condition, *env, *env_cnt, depth + 1, steps, &cond)) {
                return false;
            }
            if (cond != 0) {
                return eval_const_stmt_rec(a, n->as.if_stmt.then_branch, env, env_cnt, depth + 1, steps, did_ret, ret_val);
            } else if (n->as.if_stmt.else_branch) {
                return eval_const_stmt_rec(a, n->as.if_stmt.else_branch, env, env_cnt, depth + 1, steps, did_ret, ret_val);
            }
            return true;
        }
        case AST_WHILE: {
            for (;;) {
                if (*steps > 8192) return false;
                int64_t cond = 0;
                if (!eval_const_expr_rec(a, n->as.while_stmt.condition, *env, *env_cnt, depth + 1, steps, &cond)) {
                    return false;
                }
                if (cond == 0) break;
                if (!eval_const_stmt_rec(a, n->as.while_stmt.body, env, env_cnt, depth + 1, steps, did_ret, ret_val)) {
                    return false;
                }
                if (*did_ret) return true;
            }
            return true;
        }
        default:
            return false;
    }
}

static bool eval_const_expr_rec(const Analyzer *a, const ASTNode *n, ConstVar *env, size_t env_cnt,
                                int depth, int *steps, int64_t *out) {
    if (!n || *steps > 8192 || depth > 48) return false;
    (*steps)++;
    switch (n->kind) {
        case AST_INTEGER: *out = n->as.int_lit.value; return true;
        case AST_BOOL: *out = n->as.bool_lit.value ? 1 : 0; return true;
        case AST_CHAR: {
            const unsigned char *u = (const unsigned char *)n->as.char_lit.value;
            if (!u || !u[0]) { *out = 0; return true; }
            if (u[0] < 0x80) *out = (int64_t)u[0];
            else if ((u[0] & 0xE0) == 0xC0 && u[1]) *out = ((int64_t)(u[0] & 0x1F) << 6) | (u[1] & 0x3F);
            else if ((u[0] & 0xF0) == 0xE0 && u[1] && u[2]) {
                *out = ((int64_t)(u[0] & 0x0F) << 12) | ((int64_t)(u[1] & 0x3F) << 6) | (u[2] & 0x3F);
            } else if ((u[0] & 0xF8) == 0xF0 && u[1] && u[2] && u[3]) {
                *out = ((int64_t)(u[0] & 0x07) << 18) | ((int64_t)(u[1] & 0x3F) << 12) |
                       ((int64_t)(u[2] & 0x3F) << 6) | (u[3] & 0x3F);
            } else {
                *out = (int64_t)u[0];
            }
            return true;
        }
        case AST_CAST: {
            int64_t v = 0;
            if (!eval_const_expr_rec(a, n->as.cast_expr.expr, env, env_cnt, depth + 1, steps, &v)) return false;
            DataType dst = n->as.cast_expr.target_type_desc
                               ? n->as.cast_expr.target_type_desc->kind : n->as.cast_expr.target_type;
            switch (dst) {
                case TYPE_BOOL: *out = (v != 0) ? 1 : 0; return true;
                case TYPE_I8: *out = (int8_t)v; return true;
                case TYPE_U8: *out = (uint8_t)v; return true;
                case TYPE_I16: *out = (int16_t)v; return true;
                case TYPE_U16: *out = (uint16_t)v; return true;
                case TYPE_I32: *out = (int32_t)v; return true;
                case TYPE_U32: *out = (int64_t)(uint32_t)v; return true;
                case TYPE_I64:
                case TYPE_U64:
                case TYPE_CHAR:
                    *out = v;
                    return true;
                default:
                    return false;
            }
        }
        case AST_IDENTIFIER:
            for (size_t i = env_cnt; i > 0; i--) {
                if (strcmp(env[i - 1].name, n->as.ident.name) == 0) {
                    *out = env[i - 1].val;
                    return true;
                }
            }
            if (a->scope) {
                Symbol *sym = scope_lookup(a->scope, n->as.ident.name);
                if (sym && sym->is_const_val) {
                    *out = sym->const_int_val;
                    return true;
                }
            }
            return false;
        case AST_UNARY_OP: {
            int64_t v = 0;
            if (!eval_const_expr_rec(a, n->as.unary.operand, env, env_cnt, depth + 1, steps, &v)) return false;
            if (n->as.unary.op == TOKEN_MINUS) { *out = -v; return true; }
            if (n->as.unary.op == TOKEN_BANG) { *out = (v == 0) ? 1 : 0; return true; }
            if (n->as.unary.op == TOKEN_TILDE) { *out = ~v; return true; }
            return false;
        }
        case AST_BINARY_OP: {
            int64_t l = 0, r = 0;
            if (!eval_const_expr_rec(a, n->as.binary.left, env, env_cnt, depth + 1, steps, &l)) return false;
            if (!eval_const_expr_rec(a, n->as.binary.right, env, env_cnt, depth + 1, steps, &r)) return false;
            switch (n->as.binary.op) {
                case TOKEN_PLUS: *out = l + r; return true;
                case TOKEN_MINUS: *out = l - r; return true;
                case TOKEN_STAR: *out = l * r; return true;
                case TOKEN_SLASH: if (r == 0) return false; *out = l / r; return true;
                case TOKEN_PERCENT: if (r == 0) return false; *out = l % r; return true;
                case TOKEN_AMPERSAND: *out = l & r; return true;
                case TOKEN_PIPE: *out = l | r; return true;
                case TOKEN_CARET: *out = l ^ r; return true;
                case TOKEN_LESS_LESS: if (r < 0 || r >= 64) return false; *out = (int64_t)((uint64_t)l << r); return true;
                case TOKEN_GREATER_GREATER: if (r < 0 || r >= 64) return false; *out = l >> r; return true;
                case TOKEN_EQUAL_EQUAL: *out = l == r ? 1 : 0; return true;
                case TOKEN_BANG_EQUAL: *out = l != r ? 1 : 0; return true;
                case TOKEN_LESS: *out = l < r ? 1 : 0; return true;
                case TOKEN_LESS_EQUAL: *out = l <= r ? 1 : 0; return true;
                case TOKEN_GREATER: *out = l > r ? 1 : 0; return true;
                case TOKEN_GREATER_EQUAL: *out = l >= r ? 1 : 0; return true;
                case TOKEN_LOGICAL_AND: *out = (l && r) ? 1 : 0; return true;
                case TOKEN_LOGICAL_OR: *out = (l || r) ? 1 : 0; return true;
                default: return false;
            }
        }
        case AST_CALL: {
            const char *cname = n->as.call.resolved_callee ? n->as.call.resolved_callee : n->as.call.callee;
            if (cname && n->as.call.arg_count == 0 && n->as.call.type_arg_count == 1 &&
                (strcmp(cname, "sizeof") == 0 || strcmp(cname, "መጠን") == 0 ||
                 strcmp(cname, "alignof") == 0 || strcmp(cname, "አሰላለፍ") == 0)) {
                size_t sz = 0, al = 1;
                semantic_type_layout(a->ctx, n->as.call.type_args[0], &sz, &al);
                bool is_al = (strcmp(cname, "alignof") == 0 || strcmp(cname, "አሰላለፍ") == 0);
                *out = (int64_t)(is_al ? al : sz);
                return true;
            }
            const ASTNode *fn = semantic_find_func(a->ctx, cname);
            if (!fn || !fn->as.func.is_const || n->as.call.arg_count != fn->as.func.param_count) return false;
            if (!datatype_is_int(fn->as.func.return_type) && fn->as.func.return_type != TYPE_BOOL) return false;

            ConstVar *sub_env = NULL;
            size_t sub_cnt = fn->as.func.param_count;
            if (sub_cnt > 0) {
                sub_env = (ConstVar *)ak_malloc(sub_cnt * sizeof(ConstVar));
                for (size_t i = 0; i < sub_cnt; i++) {
                    int64_t av = 0;
                    if (!eval_const_expr_rec(a, n->as.call.args[i], env, env_cnt, depth + 1, steps, &av)) {
                        free(sub_env);
                        return false;
                    }
                    sub_env[i].name = fn->as.func.params[i].name;
                    sub_env[i].val = av;
                }
            }
            bool did_ret = false;
            int64_t rv = 0;
            bool ok = eval_const_stmt_rec(a, fn->as.func.body, &sub_env, &sub_cnt, depth + 1, steps, &did_ret, &rv);
            free(sub_env);
            if (!ok || !did_ret) return false;
            *out = rv;
            return true;
        }
        default:
            return false;
    }
}

static bool try_const_eval(const Analyzer *a, const ASTNode *n, int64_t *out) {
    int steps = 0;
    return eval_const_expr_rec(a, n, NULL, 0, 0, &steps, out);
}

static void fold_call_to_const_int_or_bool(ASTNode *node, int64_t val, DataType dt) {
    free(node->as.call.callee);
    free(node->as.call.resolved_callee);
    ast_free(node->as.call.callee_expr);
    for (size_t i = 0; i < node->as.call.arg_count; i++) ast_free(node->as.call.args[i]);
    free(node->as.call.args);
    for (size_t i = 0; i < node->as.call.type_arg_count; i++) typedesc_free(node->as.call.type_args[i]);
    free(node->as.call.type_args);
    memset(&node->as, 0, sizeof(node->as));
    if (dt == TYPE_BOOL) {
        node->kind = AST_BOOL;
        node->as.bool_lit.value = (val != 0);
    } else {
        node->kind = AST_INTEGER;
        node->as.int_lit.value = val;
    }
}

/* ---------------- Closure Capture Recording ---------------- */
static void add_capture_to_closure(ASTNode *cl, const char *name, DataType dt,
                                   const char *sname, const TypeDesc *td) {
    for (size_t i = 0; i < cl->as.closure.capture_count; i++) {
        if (strcmp(cl->as.closure.captures[i], name) == 0) return;
    }
    size_t idx = cl->as.closure.capture_count++;
    cl->as.closure.captures = (char **)ak_realloc(cl->as.closure.captures, cl->as.closure.capture_count * sizeof(char *));
    cl->as.closure.capture_types = (DataType *)ak_realloc(cl->as.closure.capture_types, cl->as.closure.capture_count * sizeof(DataType));
    cl->as.closure.capture_struct_names = (char **)ak_realloc(cl->as.closure.capture_struct_names, cl->as.closure.capture_count * sizeof(char *));
    cl->as.closure.capture_type_descs = (TypeDesc **)ak_realloc(cl->as.closure.capture_type_descs, cl->as.closure.capture_count * sizeof(TypeDesc *));
    cl->as.closure.captures[idx] = ak_strdup(name);
    cl->as.closure.capture_types[idx] = dt;
    cl->as.closure.capture_struct_names[idx] = sname ? ak_strdup(sname) : NULL;
    cl->as.closure.capture_type_descs[idx] = typedesc_clone(td);
}

static Symbol *lookup_and_capture(Analyzer *a, const char *name) {
    Scope *def_scope = NULL;
    Symbol *found = NULL;
    for (Scope *cur = a->scope; cur != NULL; cur = cur->parent) {
        found = scope_lookup_local(cur, name);
        if (found) {
            def_scope = cur;
            break;
        }
    }
    if (!found || !def_scope || def_scope->parent == NULL) return found;

    /* Propagate capture across every active closure whose body_scope is inside def_scope */
    for (size_t d = 0; d < a->closure_depth; d++) {
        bool inside = false;
        for (Scope *s = a->closure_stack[d].body_scope; s != NULL; s = s->parent) {
            if (s == def_scope) {
                inside = true;
                break;
            }
        }
        /* Wait: if def_scope is strictly outer than closure_stack[d].body_scope! */
        if (inside && a->closure_stack[d].body_scope != def_scope) {
            /* Check def_scope is actually an ancestor of body_scope */
            bool is_strict_ancestor = false;
            for (Scope *s = a->closure_stack[d].body_scope->parent; s != NULL; s = s->parent) {
                if (s == def_scope) { is_strict_ancestor = true; break; }
            }
            if (is_strict_ancestor) {
                add_capture_to_closure(a->closure_stack[d].closure_node, name,
                                       found->type, found->struct_name, found->type_desc);
            }
        }
    }
    return found;
}

static const ASTNode *make_fn_adapter_closure(Analyzer *a, const ASTNode *target_fn, size_t line, size_t col) {
    ASTNode *cl = ast_new(AST_CLOSURE, line, col);
    char buf[64];
    snprintf(buf, sizeof(buf), "__ak_fnwrap_%zu", a->closure_counter++);
    cl->as.closure.lifted_fn_name = ak_strdup(buf);
    cl->as.closure.param_count = target_fn->as.func.param_count;
    if (cl->as.closure.param_count > 0) {
        cl->as.closure.params = (ASTParam *)ak_calloc(cl->as.closure.param_count, sizeof(ASTParam));
        for (size_t i = 0; i < cl->as.closure.param_count; i++) {
            cl->as.closure.params[i].name = ak_strdup(target_fn->as.func.params[i].name);
            cl->as.closure.params[i].type = target_fn->as.func.params[i].type;
            cl->as.closure.params[i].struct_name = target_fn->as.func.params[i].struct_name
                                                       ? ak_strdup(target_fn->as.func.params[i].struct_name) : NULL;
            cl->as.closure.params[i].type_desc = typedesc_clone(target_fn->as.func.params[i].type_desc);
        }
    }
    cl->as.closure.return_type = target_fn->as.func.return_type;
    cl->as.closure.return_type_desc = typedesc_clone(target_fn->as.func.return_type_desc);

    ASTNode *call = ast_new(AST_CALL, line, col);
    const char *cname = target_fn->as.func.mangled_override ? target_fn->as.func.mangled_override
                                                            : target_fn->as.func.name;
    call->as.call.callee = ak_strdup(cname);
    call->as.call.resolved_callee = ak_strdup(cname);
    call->as.call.arg_count = cl->as.closure.param_count;
    if (call->as.call.arg_count > 0) {
        call->as.call.args = (ASTNode **)ak_calloc(call->as.call.arg_count, sizeof(ASTNode *));
        for (size_t i = 0; i < call->as.call.arg_count; i++) {
            ASTNode *id = ast_new(AST_IDENTIFIER, line, col);
            id->as.ident.name = ak_strdup(cl->as.closure.params[i].name);
            set_node_type_from_td(id, cl->as.closure.params[i].type_desc);
            call->as.call.args[i] = id;
        }
    }
    set_node_type_from_td(call, cl->as.closure.return_type_desc);

    ASTNode *ret = ast_new(AST_RETURN, line, col);
    ret->as.ret.expr = call;
    ASTNode *blk = ast_new(AST_BLOCK, line, col);
    blk->as.block.stmt_count = 1;
    blk->as.block.statements = (ASTNode **)ak_malloc(sizeof(ASTNode *));
    blk->as.block.statements[0] = ret;
    cl->as.closure.body = blk;

    add_owned_node(a, cl);
    add_lifted_closure(a, cl);
    return cl;
}

static const TypeDesc *find_closure_return_td_rec(const ASTNode *n) {
    if (!n) return NULL;
    if (n->kind == AST_RETURN && n->as.ret.expr && n->as.ret.expr->inferred_type_desc) {
        return n->as.ret.expr->inferred_type_desc;
    }
    if (n->kind == AST_BLOCK || n->kind == AST_UNSAFE_BLOCK) {
        for (size_t i = 0; i < n->as.block.stmt_count; i++) {
            const TypeDesc *r = find_closure_return_td_rec(n->as.block.statements[i]);
            if (r) return r;
        }
    } else if (n->kind == AST_IF) {
        const TypeDesc *r = find_closure_return_td_rec(n->as.if_stmt.then_branch);
        if (r) return r;
        return find_closure_return_td_rec(n->as.if_stmt.else_branch);
    }
    return NULL;
}

/* ---------------- Forward Decls ---------------- */
static DataType analyze_expr_ex(Analyzer *a, ASTNode *node, const TypeDesc *expected_td, char **out_struct_name);
static void analyze_stmt(Analyzer *a, ASTNode *node);

static DataType analyze_expr(Analyzer *a, ASTNode *node, char **out_struct_name) {
    return analyze_expr_ex(a, node, NULL, out_struct_name);
}

static bool is_stmt_only_kind(ASTNodeKind k) {
    return k == AST_VAR_DECL || k == AST_ASSIGN || k == AST_RETURN || k == AST_DEFER ||
           k == AST_IF || k == AST_WHILE || k == AST_FOR || k == AST_FOR_IN ||
           k == AST_SWITCH || k == AST_STATIC_ASSERT || k == AST_BREAK || k == AST_CONTINUE;
}

static bool is_non_copy_td_rec(const SemanticContext *ctx, const TypeDesc *td, int depth) {
    if (!td || depth > 16) return false;
    if (td->kind == TYPE_REF && td->is_mut) return true;
    if (td->kind == TYPE_ARRAY || td->kind == TYPE_FUTURE) {
        return td->inner && is_non_copy_td_rec(ctx, td->inner, depth + 1);
    }
    if (td->kind == TYPE_TUPLE) {
        for (size_t i = 0; i < td->param_count; i++) {
            if (is_non_copy_td_rec(ctx, td->params[i], depth + 1)) return true;
        }
        return false;
    }
    if (td->kind == TYPE_STRUCT) {
        if (semantic_find_drop_fn(ctx, td) != NULL) return true;
        char *m = typedesc_mangle(td);
        const ASTNode *st = semantic_find_struct(ctx, m);
        if (!st && td->name) st = semantic_find_struct(ctx, td->name);
        free(m);
        if (st) {
            for (size_t i = 0; i < st->as.struct_decl.field_count; i++) {
                if (is_non_copy_td_rec(ctx, st->as.struct_decl.fields[i].type_desc, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    }
    if (td->kind == TYPE_ENUM) {
        if (semantic_find_drop_fn(ctx, td) != NULL) return true;
        char *m = typedesc_mangle(td);
        const ASTNode *en = semantic_find_enum(ctx, m);
        if (!en && td->name) en = semantic_find_enum(ctx, td->name);
        free(m);
        if (en && en->as.enum_decl.variant_payloads) {
            for (size_t v = 0; v < en->as.enum_decl.variant_count; v++) {
                for (size_t p = 0; p < en->as.enum_decl.variant_payloads[v].count; p++) {
                    if (is_non_copy_td_rec(ctx, en->as.enum_decl.variant_payloads[v].types[p], depth + 1)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }
    return false;
}

static bool is_non_copy_td(const SemanticContext *ctx, const TypeDesc *td) {
    return is_non_copy_td_rec(ctx, td, 0);
}

static bool type_contains_ref_rec(const SemanticContext *ctx, const TypeDesc *td, int depth) {
    if (!td || depth > 16) return false;
    if (td->kind == TYPE_REF) return true;
    if (td->kind == TYPE_ARRAY || td->kind == TYPE_FUTURE) {
        return td->inner && type_contains_ref_rec(ctx, td->inner, depth + 1);
    }
    if (td->kind == TYPE_TUPLE) {
        for (size_t i = 0; i < td->param_count; i++) {
            if (type_contains_ref_rec(ctx, td->params[i], depth + 1)) return true;
        }
        return false;
    }
    if (td->kind == TYPE_STRUCT) {
        char *m = typedesc_mangle(td);
        const ASTNode *st = semantic_find_struct(ctx, m);
        if (!st && td->name) st = semantic_find_struct(ctx, td->name);
        free(m);
        if (st) {
            for (size_t i = 0; i < st->as.struct_decl.field_count; i++) {
                if (type_contains_ref_rec(ctx, st->as.struct_decl.fields[i].type_desc, depth + 1)) return true;
            }
        }
    }
    if (td->kind == TYPE_ENUM) {
        char *m = typedesc_mangle(td);
        const ASTNode *en = semantic_find_enum(ctx, m);
        if (!en && td->name) en = semantic_find_enum(ctx, td->name);
        free(m);
        if (en && en->as.enum_decl.variant_payloads) {
            for (size_t v = 0; v < en->as.enum_decl.variant_count; v++) {
                for (size_t p = 0; p < en->as.enum_decl.variant_payloads[v].count; p++) {
                    if (type_contains_ref_rec(ctx, en->as.enum_decl.variant_payloads[v].types[p], depth + 1)) return true;
                }
            }
        }
    }
    return false;
}

static void merge_borrow_meta(ASTNode *dst, const ASTNode *child) {
    if (!dst || !child) return;
    if (child->is_local_borrow) dst->is_local_borrow = true;
    if (!dst->borrow_lifetime && child->borrow_lifetime) {
        dst->borrow_lifetime = ak_strdup(child->borrow_lifetime);
    }
    if (dst->borrow_origin_param < 0 && child->borrow_origin_param >= 0) {
        dst->borrow_origin_param = child->borrow_origin_param;
    }
}

static bool expr_is_known_null(Analyzer *a, const ASTNode *e) {
    if (!e) return false;
    if (e->kind == AST_NULL) return true;
    if (e->kind == AST_INTEGER && e->as.int_lit.value == 0) return true;
    if (e->kind == AST_CAST && e->as.cast_expr.target_type == TYPE_PTR) {
        return expr_is_known_null(a, e->as.cast_expr.expr);
    }
    if (e->kind == AST_IDENTIFIER) {
        Symbol *sym = scope_lookup(a->scope, e->as.ident.name);
        return sym && sym->is_known_null;
    }
    return false;
}

static Symbol *find_nonnull_guarded_var(Analyzer *a, const ASTNode *cond) {
    if (!cond || cond->kind != AST_BINARY_OP || cond->as.binary.op != TOKEN_BANG_EQUAL) return NULL;
    const ASTNode *l = cond->as.binary.left;
    const ASTNode *r = cond->as.binary.right;
    if (l && l->kind == AST_IDENTIFIER && expr_is_known_null(a, r)) {
        return scope_lookup(a->scope, l->as.ident.name);
    }
    if (r && r->kind == AST_IDENTIFIER && expr_is_known_null(a, l)) {
        return scope_lookup(a->scope, r->as.ident.name);
    }
    return NULL;
}

typedef struct {
    Symbol *sym;
    bool was_moved;
    bool was_init;
    bool was_null;
} VarState;

static void collect_fn_var_states(Scope *top, VarState **out_arr, size_t *out_cnt) {
    size_t cap = 0;
    size_t cnt = 0;
    VarState *arr = NULL;
    for (Scope *cur = top; cur != NULL && cur->parent != NULL; cur = cur->parent) {
        for (size_t i = 0; i < cur->count; i++) {
            Symbol *sym = &cur->symbols[i];
            if (cnt == cap) {
                cap = cap == 0 ? 16 : cap * 2;
                arr = (VarState *)ak_realloc(arr, cap * sizeof(VarState));
            }
            arr[cnt].sym = sym;
            arr[cnt].was_moved = sym->is_moved;
            arr[cnt].was_init = sym->is_initialized;
            arr[cnt].was_null = sym->is_known_null;
            cnt++;
        }
    }
    *out_arr = arr;
    *out_cnt = cnt;
}

static bool stmt_can_break_outer(const ASTNode *n) {
    if (!n) return false;
    switch (n->kind) {
        case AST_BREAK: return true;
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                if (stmt_can_break_outer(n->as.block.statements[i])) return true;
            }
            return false;
        case AST_IF:
            return stmt_can_break_outer(n->as.if_stmt.then_branch) ||
                   stmt_can_break_outer(n->as.if_stmt.else_branch);
        default:
            return false;
    }
}

static bool stmt_always_diverges(const ASTNode *n) {
    if (!n) return false;
    switch (n->kind) {
        case AST_RETURN:
        case AST_BREAK:
        case AST_CONTINUE:
            return true;
        case AST_CALL:
            return n->inferred_type == TYPE_NEVER;
        case AST_ASM: {
            bool div = false;
            validate_inline_asm(n->as.inline_asm.code, &div, NULL, 0);
            return div;
        }
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                if (stmt_always_diverges(n->as.block.statements[i])) return true;
            }
            return false;
        case AST_IF:
            return n->as.if_stmt.then_branch && n->as.if_stmt.else_branch &&
                   stmt_always_diverges(n->as.if_stmt.then_branch) &&
                   stmt_always_diverges(n->as.if_stmt.else_branch);
        case AST_WHILE:
            return n->as.while_stmt.condition &&
                   n->as.while_stmt.condition->kind == AST_BOOL &&
                   n->as.while_stmt.condition->as.bool_lit.value == true &&
                   !stmt_can_break_outer(n->as.while_stmt.body);
        default:
            return false;
    }
}

static bool stmt_always_exits_loop(const ASTNode *n) {
    if (!n) return false;
    switch (n->kind) {
        case AST_RETURN:
        case AST_BREAK:
            return true;
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                if (stmt_always_exits_loop(n->as.block.statements[i])) return true;
            }
            return false;
        case AST_IF:
            return n->as.if_stmt.then_branch && n->as.if_stmt.else_branch &&
                   stmt_always_exits_loop(n->as.if_stmt.then_branch) &&
                   stmt_always_exits_loop(n->as.if_stmt.else_branch);
        default:
            return false;
    }
}

static bool lt_is_static(const char *lt) {
    return lt && (strcmp(lt, "'static") == 0 || strcmp(lt, "static") == 0);
}

static bool lt_is_wildcard(const char *lt) {
    return lt && (strcmp(lt, "'_") == 0 || strcmp(lt, "_") == 0);
}

static bool lifetime_param_exists(char *const *lps, size_t cnt, const char *lt) {
    if (!lt || lt_is_static(lt) || lt_is_wildcard(lt)) return true;
    for (size_t i = 0; i < cnt; i++) {
        if (lps && lps[i] && strcmp(lps[i], lt) == 0) return true;
    }
    return false;
}

static void validate_td_lifetimes(Analyzer *a, const TypeDesc *td, char *const *lps, size_t cnt,
                                  size_t line, size_t col) {
    if (!td) return;
    if (td->lifetime && !lifetime_param_exists(lps, cnt, td->lifetime)) {
        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                 "Undeclared lifetime '%s'", td->lifetime);
    }
    for (size_t i = 0; i < td->lifetime_arg_count; i++) {
        if (td->lifetime_args[i] && !lifetime_param_exists(lps, cnt, td->lifetime_args[i])) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Undeclared lifetime argument '%s'", td->lifetime_args[i]);
        }
    }
    if (td->inner) validate_td_lifetimes(a, td->inner, lps, cnt, line, col);
    for (size_t i = 0; i < td->param_count; i++) {
        validate_td_lifetimes(a, td->params[i], lps, cnt, line, col);
    }
}

static bool lifetimes_compatible(const char *expected_lt, const char *actual_lt) {
    if (!expected_lt) return true;
    if (!actual_lt) return !lt_is_static(expected_lt);
    if (lt_is_static(actual_lt)) return true;
    return strcmp(expected_lt, actual_lt) == 0;
}

static void validate_ffi_type(Analyzer *a, const TypeDesc *td, const char *fn_name, size_t line, size_t col) {
    if (!td) return;
    if (td->kind == TYPE_FN || td->kind == TYPE_FUTURE || td->kind == TYPE_TUPLE ||
        td->kind == TYPE_ENUM || td->kind == TYPE_REF) {
        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                 "Extern \"C\" function '%s' uses non-FFI-safe type '%s'",
                 fn_name, datatype_name(td->kind));
        return;
    }
    if (td->kind == TYPE_STRUCT) {
        char *m = typedesc_mangle(td);
        const ASTNode *st = semantic_find_struct(a->ctx, m);
        if (!st && td->name) st = semantic_find_struct(a->ctx, td->name);
        free(m);
        if (st && !semantic_struct_is_c_layout(st)) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Struct '%s' in extern \"C\" function '%s' must have @repr(C) or @packed",
                     st->as.struct_decl.name, fn_name);
        }
    }
}

static void maybe_move_expr(Analyzer *a, ASTNode *expr) {
    if (!expr || expr->kind != AST_IDENTIFIER) return;
    if (!is_non_copy_td(a->ctx, expr->inferred_type_desc)) return;
    Symbol *sym = scope_lookup(a->scope, expr->as.ident.name);
    if (!sym) return;
    if (sym->shared_borrows > 0 || sym->mut_borrowed) {
        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, expr->line, expr->column,
                 "Cannot move '%s' while it is borrowed", sym->name);
        return;
    }
    sym->is_moved = true;
    expr->is_move_out = true;
}

static void check_borrow_target(Analyzer *a, ASTNode *operand, bool is_mut,
                                size_t line, size_t col, bool *out_is_local_borrow,
                                int *out_origin_param, const char **out_lifetime) {
    if (out_is_local_borrow) *out_is_local_borrow = false;
    if (out_origin_param) *out_origin_param = -1;
    if (out_lifetime) *out_lifetime = NULL;
    ASTNode *cur = operand;
    while (cur) {
        if (cur->kind == AST_MEMBER_EXPR && cur->as.member_expr.object &&
            (cur->as.member_expr.object->inferred_type == TYPE_STRUCT ||
             cur->as.member_expr.object->inferred_type == TYPE_TUPLE)) {
            cur = cur->as.member_expr.object;
            continue;
        }
        if (cur->kind == AST_INDEX_EXPR && cur->as.index_expr.object) {
            cur = cur->as.index_expr.object;
            continue;
        }
        break;
    }
    if (cur && cur->kind == AST_IDENTIFIER) {
        Scope *def_sc = NULL;
        Symbol *sym = scope_lookup_with_scope(a->scope, cur->as.ident.name, &def_sc);
        if (!sym) return;
        if (sym->is_moved) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Cannot borrow moved value '%s'", sym->name);
            return;
        }
        if (is_mut && !sym->is_mutable) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Cannot borrow immutable variable '%s' as mutable", sym->name);
            return;
        }
        if (is_mut && (sym->shared_borrows > 0 || sym->mut_borrowed)) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Cannot borrow '%s' as mutable because it is already borrowed", sym->name);
            return;
        }
        if (!is_mut && sym->mut_borrowed) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Cannot borrow '%s' as immutable because it is already mutably borrowed", sym->name);
            return;
        }
        if (is_mut) {
            sym->mut_borrowed = true;
        } else {
            sym->shared_borrows++;
        }
        scope_add_borrow(a->scope, def_sc, sym->name, is_mut, true);
        if (out_is_local_borrow) {
            *out_is_local_borrow = (def_sc && def_sc->parent != NULL && sym->type != TYPE_REF) ||
                                   (sym->type == TYPE_REF && sym->borrowed_from_local);
        }
        if (sym->type == TYPE_REF) {
            if (out_origin_param) *out_origin_param = sym->origin_param;
            if (out_lifetime) *out_lifetime = sym->lifetime;
        }
        return;
    }
    if (cur && cur->kind == AST_UNARY_OP && cur->as.unary.op == TOKEN_STAR && cur->as.unary.operand) {
        const TypeDesc *ptd = cur->as.unary.operand->inferred_type_desc;
        if (is_mut && ptd && !ptd->is_mut) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, line, col,
                     "Cannot mutably borrow through immutable reference/pointer");
        }
        if (ptd && ptd->kind == TYPE_REF) {
            if (out_is_local_borrow) *out_is_local_borrow = cur->as.unary.operand->is_local_borrow;
            if (out_origin_param) *out_origin_param = cur->as.unary.operand->borrow_origin_param;
            if (out_lifetime) *out_lifetime = cur->as.unary.operand->borrow_lifetime;
        }
    }
}

static bool scope_is_strict_ancestor(const Scope *anc, const Scope *desc) {
    if (!anc || !desc || anc == desc) return false;
    for (const Scope *s = desc->parent; s != NULL; s = s->parent) {
        if (s == anc) return true;
    }
    return false;
}

static void analyze_block_with_opt_value(Analyzer *a, ASTNode *blk, const TypeDesc *expected_td) {
    Scope *prev = a->scope;
    bool is_unsafe = (blk->kind == AST_UNSAFE_BLOCK);
    a->scope = scope_create(prev, is_unsafe ? "unsafe" : "block");
    if (is_unsafe) a->unsafe_depth++;
    bool terminated = false;
    bool warned_unreach = false;
    size_t cnt = blk->as.block.stmt_count;
    for (size_t i = 0; i < cnt; i++) {
        ASTNode *st = blk->as.block.statements[i];
        if (terminated && !warned_unreach) {
            diag_add(a->diags, DIAG_WARNING, STAGE_SEMANTIC, st->line, st->column,
                     "ማስጠንቀቂያ: የማይደረስበት ኮድ (Unreachable code)");
            warned_unreach = true;
        }
        if (i + 1 == cnt && !is_stmt_only_kind(st->kind)) {
            analyze_expr_ex(a, st, expected_td, NULL);
            set_node_type_from_td(blk, st->inferred_type_desc);
            merge_borrow_meta(blk, st);
            if (st->inferred_type == TYPE_REF || st->is_local_borrow) {
                bool borrows_block_local = false;
                for (size_t b = 0; b < a->scope->borrow_count; b++) {
                    if (a->scope->borrows[b].is_temp && a->scope->borrows[b].target_scope == a->scope) {
                        borrows_block_local = true;
                        break;
                    }
                }
                if (borrows_block_local) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, st->line, st->column,
                             "Cannot return reference to local variable from block");
                } else {
                    scope_promote_temp_borrows(a->scope, prev);
                }
            }
            scope_release_borrows(a->scope, true);
        } else {
            analyze_stmt(a, st);
            scope_release_borrows(a->scope, true);
        }
        if (st->kind == AST_RETURN || st->kind == AST_BREAK || st->kind == AST_CONTINUE) {
            terminated = true;
        }
    }
    if (is_unsafe) a->unsafe_depth--;
    scope_free(a->scope);
    a->scope = prev;
}

static bool pattern_is_irrefutable(const ASTPattern *p) {
    if (!p) return true;
    if (p->kind == PAT_WILDCARD || p->kind == PAT_BIND) return true;
    if (p->kind == PAT_TUPLE) {
        for (size_t i = 0; i < p->subpattern_count; i++) {
            if (!pattern_is_irrefutable(p->subpatterns[i])) return false;
        }
        return true;
    }
    return false;
}

static void analyze_pattern_rec(Analyzer *a, ASTPattern *pat, const TypeDesc *disc_td,
                                bool *out_covers_all, bool *covered_variants, size_t var_cnt,
                                bool *cov_true, bool *cov_false, bool has_guard) {
    if (!pat) return;
    switch (pat->kind) {
        case PAT_WILDCARD:
            if (!has_guard && out_covers_all) *out_covers_all = true;
            break;

        case PAT_BIND: {
            /* Promote bare enum variant names (e.g. None, Red) parsed as PAT_BIND */
            if (disc_td && disc_td->kind == TYPE_ENUM) {
                char *ename = typedesc_mangle(disc_td);
                const ASTNode *en = semantic_find_enum(a->ctx, ename);
                if (!en && disc_td->name) en = semantic_find_enum(a->ctx, disc_td->name);
                if (en) {
                    int vidx = semantic_enum_variant_index(en, pat->name);
                    if (vidx >= 0) {
                        pat->kind = PAT_VARIANT;
                        pat->enum_name = ak_strdup(en->as.enum_decl.name);
                        pat->resolved_variant_idx = vidx;
                        pat->is_payload_variant = semantic_enum_has_payload(en);
                        if (!has_guard && covered_variants && (size_t)vidx < var_cnt) {
                            covered_variants[vidx] = true;
                        }
                        free(ename);
                        return;
                    }
                }
                free(ename);
            }
            if (!has_guard && out_covers_all) *out_covers_all = true;
            Symbol s = {0};
            s.name = pat->name;
            s.type = disc_td ? disc_td->kind : TYPE_I64;
            s.struct_name = (disc_td && (disc_td->kind == TYPE_STRUCT || disc_td->kind == TYPE_ENUM))
                                ? typedesc_mangle(disc_td) : NULL;
            s.type_desc = (TypeDesc *)disc_td;
            s.is_mutable = false;
            s.is_initialized = true;
            s.origin_param = -1;
            s.loop_depth_decl = a->loop_depth;
            s.line = pat->line;
            scope_insert(a->scope, &s);
            free(s.struct_name);
            break;
        }

        case PAT_LITERAL: {
            analyze_expr_ex(a, pat->lit_expr, disc_td, NULL);
            if (disc_td && !td_compatible(disc_td, pat->lit_expr->inferred_type_desc, pat->lit_expr->is_untyped_lit)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, pat->line, pat->column,
                         "Pattern literal type does not match match discriminant");
            }
            if (!has_guard && pat->lit_expr->kind == AST_BOOL) {
                if (pat->lit_expr->as.bool_lit.value && cov_true) *cov_true = true;
                if (!pat->lit_expr->as.bool_lit.value && cov_false) *cov_false = true;
            }
            break;
        }

        case PAT_RANGE:
            analyze_expr_ex(a, pat->lit_expr, disc_td, NULL);
            analyze_expr_ex(a, pat->range_end, disc_td, NULL);
            break;

        case PAT_TUPLE:
            if (!disc_td || disc_td->kind != TYPE_TUPLE || disc_td->param_count != pat->subpattern_count) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, pat->line, pat->column,
                         "Tuple pattern arity mismatch in match arm");
                return;
            }
            for (size_t i = 0; i < pat->subpattern_count; i++) {
                analyze_pattern_rec(a, pat->subpatterns[i], disc_td->params[i], NULL, NULL, 0, NULL, NULL, true);
            }
            if (!has_guard && out_covers_all && pattern_is_irrefutable(pat)) *out_covers_all = true;
            break;

        case PAT_VARIANT: {
            const ASTNode *en = NULL;
            if (disc_td && disc_td->kind == TYPE_ENUM) {
                char *ename = typedesc_mangle(disc_td);
                en = semantic_find_enum(a->ctx, ename);
                if (!en && disc_td->name) en = semantic_find_enum(a->ctx, disc_td->name);
                free(ename);
            }
            if (!en && pat->enum_name) {
                en = semantic_find_enum(a->ctx, pat->enum_name);
            }
            if (!en) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, pat->line, pat->column,
                         "Cannot resolve enum for variant pattern '%s'", pat->name);
                return;
            }
            int vidx = semantic_enum_variant_index(en, pat->name);
            if (vidx < 0) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, pat->line, pat->column,
                         "Enum '%s' has no variant '%s'", en->as.enum_decl.name, pat->name);
                return;
            }
            pat->resolved_variant_idx = vidx;
            pat->is_payload_variant = semantic_enum_has_payload(en);
            size_t expected_pc = en->as.enum_decl.variant_payloads
                                     ? en->as.enum_decl.variant_payloads[vidx].count : 0;
            if (pat->subpattern_count != expected_pc) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, pat->line, pat->column,
                         "Variant '%s' expects %zu payload binding(s), got %zu",
                         pat->name, expected_pc, pat->subpattern_count);
                return;
            }
            bool all_irref = true;
            for (size_t i = 0; i < pat->subpattern_count; i++) {
                TypeDesc *ptd = en->as.enum_decl.variant_payloads[vidx].types[i];
                if (!pattern_is_irrefutable(pat->subpatterns[i])) all_irref = false;
                analyze_pattern_rec(a, pat->subpatterns[i], ptd, NULL, NULL, 0, NULL, NULL, true);
            }
            if (!has_guard && all_irref && covered_variants && (size_t)vidx < var_cnt) {
                covered_variants[vidx] = true;
            }
            break;
        }
    }
}

static bool call_matches_candidate(const ASTNode *fn, ASTNode *const *args, size_t arg_count, bool exact_only) {
    if (arg_count > fn->as.func.param_count) return false;
    size_t min_args = fn->as.func.param_count;
    while (min_args > 0 && fn->as.func.params[min_args - 1].default_val != NULL) {
        min_args--;
    }
    if (arg_count < min_args) return false;

    for (size_t i = 0; i < arg_count; i++) {
        const TypeDesc *ptd = fn->as.func.params[i].type_desc;
        const TypeDesc *atd = args[i]->inferred_type_desc;
        if (exact_only) {
            if (!ptd || !atd) continue;
            if (args[i]->is_untyped_lit) {
                if (!td_compatible(ptd, atd, false)) return false;
            } else {
                if (!td_compatible(ptd, atd, false)) return false;
            }
        } else {
            if (!td_compatible(ptd, atd, args[i]->is_untyped_lit)) return false;
        }
    }
    return true;
}

static void fill_default_args(Analyzer *a, ASTNode *call_node, const ASTNode *fn) {
    if (call_node->as.call.arg_count >= fn->as.func.param_count) return;
    size_t old_cnt = call_node->as.call.arg_count;
    size_t new_cnt = fn->as.func.param_count;
    for (size_t i = old_cnt; i < new_cnt; i++) {
        if (!fn->as.func.params[i].default_val) return;
    }
    call_node->as.call.args = (ASTNode **)ak_realloc(call_node->as.call.args, new_cnt * sizeof(ASTNode *));
    for (size_t i = old_cnt; i < new_cnt; i++) {
        ASTNode *def_c = ast_clone(fn->as.func.params[i].default_val);
        analyze_expr_ex(a, def_c, fn->as.func.params[i].type_desc, NULL);
        call_node->as.call.args[i] = def_c;
    }
    call_node->as.call.arg_count = new_cnt;
}

static void check_and_propagate_call_lifetimes(Analyzer *a, ASTNode *call_node, const ASTNode *fn) {
    if (!call_node || !fn) return;
    for (size_t i = 0; i < fn->as.func.param_count && i < call_node->as.call.arg_count; i++) {
        const TypeDesc *ptd = fn->as.func.params[i].type_desc;
        const ASTNode *arg = call_node->as.call.args[i];
        if (!ptd || !arg) continue;
        if (ptd->kind == TYPE_REF && lt_is_static(ptd->lifetime)) {
            if (arg->is_local_borrow || (arg->borrow_lifetime && !lt_is_static(arg->borrow_lifetime))) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, arg->line, arg->column,
                         "Argument #%zu requires 'static lifetime", i + 1);
            }
        }
    }
    const TypeDesc *rtd = call_node->inferred_type_desc;
    if (!rtd || !type_contains_ref_rec(a->ctx, rtd, 0)) return;
    const ASTNode *fn_ret_td = NULL;
    (void)fn_ret_td;
    const TypeDesc *f_rtd = fn->as.func.return_type_desc;
    const char *ret_lt = NULL;
    if (f_rtd) {
        if (f_rtd->lifetime) ret_lt = f_rtd->lifetime;
        else if (f_rtd->lifetime_arg_count > 0 && f_rtd->lifetime_args) ret_lt = f_rtd->lifetime_args[0];
    }
    if (lt_is_static(ret_lt)) {
        call_node->is_local_borrow = false;
        free(call_node->borrow_lifetime);
        call_node->borrow_lifetime = ak_strdup("'static");
        call_node->borrow_origin_param = -1;
        return;
    }
    if (ret_lt) {
        bool matched = false;
        for (size_t i = 0; i < fn->as.func.param_count && i < call_node->as.call.arg_count; i++) {
            const TypeDesc *ptd = fn->as.func.params[i].type_desc;
            if (!ptd) continue;
            bool has_lt = (ptd->lifetime && strcmp(ptd->lifetime, ret_lt) == 0);
            for (size_t k = 0; !has_lt && k < ptd->lifetime_arg_count; k++) {
                if (ptd->lifetime_args[k] && strcmp(ptd->lifetime_args[k], ret_lt) == 0) has_lt = true;
            }
            if (has_lt) {
                merge_borrow_meta(call_node, call_node->as.call.args[i]);
                matched = true;
            }
        }
        if (!matched) {
            for (size_t i = 0; i < call_node->as.call.arg_count; i++) {
                const TypeDesc *ptd = (i < fn->as.func.param_count) ? fn->as.func.params[i].type_desc : NULL;
                if ((ptd && type_contains_ref_rec(a->ctx, ptd, 0)) ||
                    call_node->as.call.args[i]->is_local_borrow ||
                    call_node->as.call.args[i]->borrow_lifetime) {
                    merge_borrow_meta(call_node, call_node->as.call.args[i]);
                }
            }
        }
    } else {
        for (size_t i = 0; i < call_node->as.call.arg_count; i++) {
            const TypeDesc *ptd = (i < fn->as.func.param_count) ? fn->as.func.params[i].type_desc : NULL;
            if ((ptd && type_contains_ref_rec(a->ctx, ptd, 0)) ||
                call_node->as.call.args[i]->is_local_borrow ||
                call_node->as.call.args[i]->borrow_lifetime) {
                merge_borrow_meta(call_node, call_node->as.call.args[i]);
            }
        }
    }
}

typedef const ASTPattern *const *PatRow;

static bool pat_cell_is_wild(const ASTPattern *p) {
    return !p || p->kind == PAT_WILDCARD || p->kind == PAT_BIND;
}

static bool pat_extract_interval(const Analyzer *a, const ASTPattern *p, int64_t *lo, int64_t *hi) {
    if (!p) return false;
    if (p->kind == PAT_LITERAL && p->lit_expr) {
        if (!try_const_eval(a, p->lit_expr, lo)) return false;
        *hi = *lo;
        return true;
    }
    if (p->kind == PAT_RANGE && p->lit_expr && p->range_end) {
        int64_t a_v = 0, b_v = 0;
        if (!try_const_eval(a, p->lit_expr, &a_v) || !try_const_eval(a, p->range_end, &b_v)) return false;
        if (!p->inclusive) {
            if (b_v == INT64_MIN) return false;
            b_v--;
        }
        *lo = a_v;
        *hi = b_v;
        return true;
    }
    return false;
}

static void pat_domain_bounds(DataType k, int64_t *lo, int64_t *hi) {
    switch (k) {
        case TYPE_I8: *lo = -128; *hi = 127; break;
        case TYPE_U8: *lo = 0; *hi = 255; break;
        case TYPE_I16: *lo = -32768; *hi = 32767; break;
        case TYPE_U16: *lo = 0; *hi = 65535; break;
        case TYPE_I32: *lo = INT32_MIN; *hi = INT32_MAX; break;
        case TYPE_U32: *lo = 0; *hi = (int64_t)UINT32_MAX; break;
        case TYPE_CHAR: *lo = 0; *hi = 0x10FFFF; break;
        case TYPE_U64: *lo = 0; *hi = INT64_MAX; break;
        default: *lo = INT64_MIN; *hi = INT64_MAX; break;
    }
}

static int cmp_i64_asc(const void *a, const void *b) {
    int64_t va = *(const int64_t *)a;
    int64_t vb = *(const int64_t *)b;
    return (va > vb) - (va < vb);
}

static bool pat_matrix_useful(const Analyzer *a,
                              const PatRow *rows, size_t row_cnt,
                              const ASTPattern *const *q, const TypeDesc *const *col_tds,
                              size_t ncols, int depth, char *witness, size_t wcap) {
    if (row_cnt == 0) {
        if (witness && witness[0] == '\0') snprintf(witness, wcap, "_");
        return true;
    }
    if (ncols == 0 || depth > 24) return false;

    const TypeDesc *td0 = col_tds[0];
    if (td0 && td0->kind == TYPE_TUPLE && td0->param_count > 0) {
        size_t K = td0->param_count;
        size_t n2 = K + ncols - 1;
        const ASTPattern **q2 = (const ASTPattern **)ak_calloc(n2, sizeof(ASTPattern *));
        const TypeDesc **c2 = (const TypeDesc **)ak_calloc(n2, sizeof(TypeDesc *));
        for (size_t i = 0; i < K; i++) {
            q2[i] = (!pat_cell_is_wild(q[0]) && q[0]->kind == PAT_TUPLE && i < q[0]->subpattern_count)
                        ? q[0]->subpatterns[i] : NULL;
            c2[i] = td0->params[i];
        }
        for (size_t i = 1; i < ncols; i++) {
            q2[K + i - 1] = q[i];
            c2[K + i - 1] = col_tds[i];
        }
        PatRow *srows = (PatRow *)ak_malloc(row_cnt * sizeof(PatRow));
        const ASTPattern ***owned_rows = (const ASTPattern ***)ak_malloc(row_cnt * sizeof(ASTPattern **));
        size_t scnt = 0;
        for (size_t r = 0; r < row_cnt; r++) {
            const ASTPattern *c0 = rows[r][0];
            if (!pat_cell_is_wild(c0) && (c0->kind != PAT_TUPLE || c0->subpattern_count != K)) continue;
            const ASTPattern **nr = (const ASTPattern **)ak_calloc(n2, sizeof(ASTPattern *));
            for (size_t i = 0; i < K; i++) {
                nr[i] = (!pat_cell_is_wild(c0) && c0->kind == PAT_TUPLE) ? c0->subpatterns[i] : NULL;
            }
            for (size_t i = 1; i < ncols; i++) nr[K + i - 1] = rows[r][i];
            owned_rows[scnt] = nr;
            srows[scnt] = nr;
            scnt++;
        }
        bool res = pat_matrix_useful(a, srows, scnt, q2, c2, n2, depth + 1, witness, wcap);
        for (size_t r = 0; r < scnt; r++) free((void *)owned_rows[r]);
        free((void *)owned_rows);
        free((void *)srows);
        free((void *)q2);
        free((void *)c2);
        return res;
    }

    if (td0 && (td0->kind == TYPE_BOOL || td0->kind == TYPE_ENUM)) {
        const ASTNode *en = NULL;
        size_t ccnt = 2;
        if (td0->kind == TYPE_ENUM) {
            char *em = typedesc_mangle(td0);
            en = semantic_find_enum(a->ctx, em);
            if (!en && td0->name) en = semantic_find_enum(a->ctx, td0->name);
            free(em);
            if (!en || en->as.enum_decl.variant_count == 0) goto non_finite;
            ccnt = en->as.enum_decl.variant_count;
        }
        if (!pat_cell_is_wild(q[0])) {
            int qc = -1;
            if (td0->kind == TYPE_BOOL && q[0]->kind == PAT_LITERAL && q[0]->lit_expr &&
                q[0]->lit_expr->kind == AST_BOOL) {
                qc = q[0]->lit_expr->as.bool_lit.value ? 1 : 0;
            } else if (td0->kind == TYPE_ENUM && q[0]->kind == PAT_VARIANT) {
                qc = q[0]->resolved_variant_idx;
            }
            if (qc < 0 || (size_t)qc >= ccnt) goto non_finite;
            size_t K = (en && en->as.enum_decl.variant_payloads)
                           ? en->as.enum_decl.variant_payloads[qc].count : 0;
            size_t n2 = K + ncols - 1;
            const ASTPattern **q2 = n2 ? (const ASTPattern **)ak_calloc(n2, sizeof(ASTPattern *)) : NULL;
            const TypeDesc **c2 = n2 ? (const TypeDesc **)ak_calloc(n2, sizeof(TypeDesc *)) : NULL;
            for (size_t i = 0; i < K; i++) {
                q2[i] = (i < q[0]->subpattern_count) ? q[0]->subpatterns[i] : NULL;
                c2[i] = en->as.enum_decl.variant_payloads[qc].types[i];
            }
            for (size_t i = 1; i < ncols; i++) {
                q2[K + i - 1] = q[i];
                c2[K + i - 1] = col_tds[i];
            }
            PatRow *srows = (PatRow *)ak_malloc(row_cnt * sizeof(PatRow));
            const ASTPattern ***owned_rows = (const ASTPattern ***)ak_malloc(row_cnt * sizeof(ASTPattern **));
            size_t scnt = 0;
            for (size_t r = 0; r < row_cnt; r++) {
                const ASTPattern *c0 = rows[r][0];
                bool match = pat_cell_is_wild(c0);
                if (!match && td0->kind == TYPE_BOOL && c0->kind == PAT_LITERAL && c0->lit_expr &&
                    c0->lit_expr->kind == AST_BOOL && (c0->lit_expr->as.bool_lit.value ? 1 : 0) == qc) {
                    match = true;
                } else if (!match && td0->kind == TYPE_ENUM && c0->kind == PAT_VARIANT &&
                           c0->resolved_variant_idx == qc) {
                    match = true;
                }
                if (!match) continue;
                const ASTPattern **nr = n2 ? (const ASTPattern **)ak_calloc(n2, sizeof(ASTPattern *)) : NULL;
                for (size_t i = 0; i < K; i++) {
                    nr[i] = (!pat_cell_is_wild(c0) && i < c0->subpattern_count) ? c0->subpatterns[i] : NULL;
                }
                for (size_t i = 1; i < ncols; i++) nr[K + i - 1] = rows[r][i];
                owned_rows[scnt] = nr;
                srows[scnt] = nr;
                scnt++;
            }
            bool res = pat_matrix_useful(a, srows, scnt, q2, c2, n2, depth + 1, witness, wcap);
            for (size_t r = 0; r < scnt; r++) free((void *)owned_rows[r]);
            free((void *)owned_rows);
            free((void *)srows);
            free((void *)q2);
            free((void *)c2);
            return res;
        }
        for (size_t c = 0; c < ccnt; c++) {
            size_t K = (en && en->as.enum_decl.variant_payloads)
                           ? en->as.enum_decl.variant_payloads[c].count : 0;
            size_t n2 = K + ncols - 1;
            const ASTPattern **q2 = n2 ? (const ASTPattern **)ak_calloc(n2, sizeof(ASTPattern *)) : NULL;
            const TypeDesc **c2 = n2 ? (const TypeDesc **)ak_calloc(n2, sizeof(TypeDesc *)) : NULL;
            for (size_t i = 0; i < K; i++) {
                q2[i] = NULL;
                c2[i] = en->as.enum_decl.variant_payloads[c].types[i];
            }
            for (size_t i = 1; i < ncols; i++) {
                q2[K + i - 1] = q[i];
                c2[K + i - 1] = col_tds[i];
            }
            PatRow *srows = (PatRow *)ak_malloc(row_cnt * sizeof(PatRow));
            const ASTPattern ***owned_rows = (const ASTPattern ***)ak_malloc(row_cnt * sizeof(ASTPattern **));
            size_t scnt = 0;
            for (size_t r = 0; r < row_cnt; r++) {
                const ASTPattern *c0 = rows[r][0];
                bool match = pat_cell_is_wild(c0);
                if (!match && td0->kind == TYPE_BOOL && c0->kind == PAT_LITERAL && c0->lit_expr &&
                    c0->lit_expr->kind == AST_BOOL && (size_t)(c0->lit_expr->as.bool_lit.value ? 1 : 0) == c) {
                    match = true;
                } else if (!match && td0->kind == TYPE_ENUM && c0->kind == PAT_VARIANT &&
                           (size_t)c0->resolved_variant_idx == c) {
                    match = true;
                }
                if (!match) continue;
                const ASTPattern **nr = n2 ? (const ASTPattern **)ak_calloc(n2, sizeof(ASTPattern *)) : NULL;
                for (size_t i = 0; i < K; i++) {
                    nr[i] = (!pat_cell_is_wild(c0) && i < c0->subpattern_count) ? c0->subpatterns[i] : NULL;
                }
                for (size_t i = 1; i < ncols; i++) nr[K + i - 1] = rows[r][i];
                owned_rows[scnt] = nr;
                srows[scnt] = nr;
                scnt++;
            }
            bool res = pat_matrix_useful(a, srows, scnt, q2, c2, n2, depth + 1, witness, wcap);
            for (size_t r = 0; r < scnt; r++) free((void *)owned_rows[r]);
            free((void *)owned_rows);
            free((void *)srows);
            free((void *)q2);
            free((void *)c2);
            if (res) {
                if (witness && witness[0] == '\0') {
                    snprintf(witness, wcap, "%s",
                             en ? en->as.enum_decl.variants[c] : (c ? "true" : "false"));
                }
                return true;
            }
        }
        return false;
    }

    if (td0 && (datatype_is_int(td0->kind) || td0->kind == TYPE_CHAR)) {
        int64_t qlo = 0, qhi = 0;
        if (pat_cell_is_wild(q[0])) {
            pat_domain_bounds(td0->kind, &qlo, &qhi);
        } else if (!pat_extract_interval(a, q[0], &qlo, &qhi)) {
            goto non_finite;
        }
        if (qlo > qhi) return false;

        size_t pt_cap = row_cnt * 2 + 4;
        int64_t *pts = (int64_t *)ak_malloc(pt_cap * sizeof(int64_t));
        size_t pt_cnt = 0;
        pts[pt_cnt++] = qlo;
        for (size_t r = 0; r < row_cnt; r++) {
            int64_t rlo = 0, rhi = 0;
            if (!pat_extract_interval(a, rows[r][0], &rlo, &rhi) || rlo > rhi) continue;
            if (rlo > qlo && rlo <= qhi) pts[pt_cnt++] = rlo;
            if (rhi >= qlo && rhi < qhi) pts[pt_cnt++] = rhi + 1;
        }
        qsort(pts, pt_cnt, sizeof(int64_t), cmp_i64_asc);
        size_t ucnt = 0;
        for (size_t i = 0; i < pt_cnt; i++) {
            if (i == 0 || pts[i] != pts[i - 1]) pts[ucnt++] = pts[i];
        }

        PatRow *srows = (PatRow *)ak_malloc(row_cnt * sizeof(PatRow));
        bool any_useful = false;
        for (size_t si = 0; si < ucnt && !any_useful; si++) {
            int64_t slo = pts[si];
            int64_t shi = (si + 1 < ucnt) ? (pts[si + 1] - 1) : qhi;
            if (slo > shi) continue;
            size_t scnt = 0;
            for (size_t r = 0; r < row_cnt; r++) {
                if (pat_cell_is_wild(rows[r][0])) {
                    srows[scnt++] = &rows[r][1];
                } else {
                    int64_t rlo = 0, rhi = 0;
                    if (pat_extract_interval(a, rows[r][0], &rlo, &rhi) && rlo <= slo && rhi >= shi) {
                        srows[scnt++] = &rows[r][1];
                    }
                }
            }
            if (pat_matrix_useful(a, srows, scnt, q + 1, col_tds + 1, ncols - 1, depth + 1, NULL, 0)) {
                if (witness && witness[0] == '\0') snprintf(witness, wcap, "%lld", (long long)slo);
                any_useful = true;
            }
        }
        free((void *)srows);
        free(pts);
        return any_useful;
    }

non_finite:
    {
        PatRow *drows = (PatRow *)ak_malloc(row_cnt * sizeof(PatRow));
        size_t dcnt = 0;
        for (size_t r = 0; r < row_cnt; r++) {
            if (pat_cell_is_wild(rows[r][0])) {
                drows[dcnt++] = &rows[r][1];
            } else if (!pat_cell_is_wild(q[0]) && q[0]->kind == PAT_LITERAL && rows[r][0]->kind == PAT_LITERAL &&
                       q[0]->lit_expr && rows[r][0]->lit_expr &&
                       q[0]->lit_expr->kind == AST_STRING && rows[r][0]->lit_expr->kind == AST_STRING &&
                       strcmp(q[0]->lit_expr->as.str_lit.value, rows[r][0]->lit_expr->as.str_lit.value) == 0) {
                drows[dcnt++] = &rows[r][1];
            }
        }
        bool res = pat_matrix_useful(a, drows, dcnt, q + 1, col_tds + 1, ncols - 1, depth + 1, witness, wcap);
        free((void *)drows);
        return res;
    }
}

static DataType analyze_expr_ex(Analyzer *a, ASTNode *node, const TypeDesc *expected_td, char **out_struct_name) {
    if (out_struct_name) *out_struct_name = NULL;
    if (!node) return TYPE_VOID;

    switch (node->kind) {
        case AST_INTEGER: {
            DataType dt = TYPE_I64;
            if (node->as.int_lit.explicit_type != TYPE_VOID) {
                dt = node->as.int_lit.explicit_type;
                node->is_untyped_lit = false;
            } else if (expected_td && datatype_is_int(expected_td->kind)) {
                dt = expected_td->kind;
            }
            set_node_simple_type(node, dt, NULL);
            return dt;
        }

        case AST_FLOAT: {
            DataType dt = TYPE_F64;
            if (node->as.float_lit.explicit_type != TYPE_VOID) {
                dt = node->as.float_lit.explicit_type;
                node->is_untyped_lit = false;
            } else if (expected_td && datatype_is_float(expected_td->kind)) {
                dt = expected_td->kind;
            }
            set_node_simple_type(node, dt, NULL);
            return dt;
        }

        case AST_STRING:
            set_node_simple_type(node, TYPE_STRING, NULL);
            return TYPE_STRING;

        case AST_CHAR:
            set_node_simple_type(node, TYPE_CHAR, NULL);
            return TYPE_CHAR;

        case AST_BOOL:
            set_node_simple_type(node, TYPE_BOOL, NULL);
            return TYPE_BOOL;

        case AST_NULL: {
            TypeDesc *ntd = typedesc_new(TYPE_PTR);
            ntd->is_mut = true;
            ntd->inner = typedesc_new(TYPE_VOID);
            set_node_type_from_td(node, ntd);
            typedesc_free(ntd);
            node->is_untyped_lit = true;
            return TYPE_PTR;
        }

        case AST_IDENTIFIER: {
            Symbol *sym = lookup_and_capture(a, node->as.ident.name);
            if (!sym) {
                if (strcmp(node->as.ident.name, "None") == 0) {
                    if (expected_td && expected_td->kind == TYPE_ENUM && expected_td->name &&
                        strcmp(expected_td->name, "Option") == 0 && expected_td->param_count == 1) {
                        char *m = ensure_mono_enum(a, "Option", expected_td->params, 1, node->line, node->column);
                        node->is_enum_variant = true;
                        node->resolved_variant_idx = 1;
                        set_node_type_from_td(node, expected_td);
                        if (out_struct_name) *out_struct_name = ak_strdup(m);
                        free(m);
                        return TYPE_ENUM;
                    }
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot infer type parameter for 'None'; use Option<T>::None or add type annotation");
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                const ASTNode *fn = semantic_find_func(a->ctx, node->as.ident.name);
                if (fn) {
                    if (expected_td && expected_td->kind == TYPE_FN) {
                        const ASTNode *wrap = make_fn_adapter_closure(a, fn, node->line, node->column);
                        set_node_type_from_td(node, expected_td);
                        free(node->inferred_struct_name);
                        node->inferred_struct_name = ak_strdup(wrap->as.closure.lifted_fn_name);
                        if (out_struct_name) *out_struct_name = ak_strdup(node->inferred_struct_name);
                        return TYPE_FN;
                    }
                    set_node_simple_type(node, TYPE_I64, NULL);
                    return TYPE_I64;
                }
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: ያልታወቀ ተለዋዋጭ '%s' (Undeclared variable '%s')",
                         node->as.ident.name, node->as.ident.name);
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }
            if (!sym->is_initialized) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: ተለዋዋጭ '%s' ዋጋ አልተሰጠውም (Variable '%s' used before initialization)",
                         node->as.ident.name, node->as.ident.name);
            }
            if (sym->is_moved) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Use of moved value '%s'", node->as.ident.name);
            }
            if (sym->mut_borrowed) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Cannot use '%s' because it is mutably borrowed", node->as.ident.name);
            }
            if (sym->is_module_global &&
                !is_module_accessible(a, sym->source_module_id, sym->is_pub, sym->is_private)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Global '%s' is private to its module", node->as.ident.name);
            }
            TypeDesc *td = td_from_node_decl(sym->type, sym->struct_name, sym->type_desc);
            set_node_type_from_td(node, td);
            typedesc_free(td);
            node->is_local_borrow = sym->borrowed_from_local;
            node->borrow_origin_param = sym->origin_param;
            free(node->borrow_lifetime);
            node->borrow_lifetime = sym->lifetime ? ak_strdup(sym->lifetime) : NULL;
            if (out_struct_name && node->inferred_struct_name) {
                *out_struct_name = ak_strdup(node->inferred_struct_name);
            }
            if (sym->is_const_val && !sym->is_mutable && a->in_addr_of == 0 &&
                (datatype_is_int(sym->type) || sym->type == TYPE_BOOL)) {
                int64_t cval = sym->const_int_val;
                DataType cdt = sym->type;
                free(node->as.ident.name);
                memset(&node->as, 0, sizeof(node->as));
                if (cdt == TYPE_BOOL) {
                    node->kind = AST_BOOL;
                    node->as.bool_lit.value = (cval != 0);
                } else {
                    node->kind = AST_INTEGER;
                    node->as.int_lit.value = cval;
                }
            }
            return node->inferred_type;
        }

        case AST_ARRAY_LIT: {
            const TypeDesc *elem_exp = (expected_td && expected_td->kind == TYPE_ARRAY) ? expected_td->inner : NULL;
            TypeDesc *elem_td = NULL;
            for (size_t i = 0; i < node->as.array_lit.element_count; i++) {
                const TypeDesc *cur_exp = elem_exp ? elem_exp : elem_td;
                analyze_expr_ex(a, node->as.array_lit.elements[i], cur_exp, NULL);
                maybe_move_expr(a, node->as.array_lit.elements[i]);
                merge_borrow_meta(node, node->as.array_lit.elements[i]);
                if (!elem_td && node->as.array_lit.elements[i]->inferred_type_desc &&
                    !node->as.array_lit.elements[i]->is_untyped_lit) {
                    elem_td = typedesc_clone(node->as.array_lit.elements[i]->inferred_type_desc);
                }
            }
            if (!elem_td && node->as.array_lit.element_count > 0 &&
                node->as.array_lit.elements[0]->inferred_type_desc) {
                elem_td = typedesc_clone(node->as.array_lit.elements[0]->inferred_type_desc);
            }
            if (!elem_exp && elem_td) {
                for (size_t i = 0; i < node->as.array_lit.element_count; i++) {
                    ASTNode *el = node->as.array_lit.elements[i];
                    if (el->is_untyped_lit && td_compatible(elem_td, el->inferred_type_desc, true)) {
                        set_node_type_from_td(el, elem_td);
                    }
                }
            }
            TypeDesc *arr_td = typedesc_new(TYPE_ARRAY);
            arr_td->inner = elem_td ? elem_td : typedesc_clone(elem_exp);
            if (expected_td && expected_td->kind == TYPE_ARRAY && expected_td->array_len > 0) {
                if (node->as.array_lit.element_count != expected_td->array_len) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Fixed array expects %zu elements, got %zu",
                             expected_td->array_len, node->as.array_lit.element_count);
                }
                arr_td->array_len = expected_td->array_len;
            } else {
                arr_td->array_len = 0;
            }
            set_node_type_from_td(node, arr_td);
            typedesc_free(arr_td);
            return TYPE_ARRAY;
        }

        case AST_ARRAY_REPEAT: {
            const TypeDesc *elem_exp = (expected_td && expected_td->kind == TYPE_ARRAY) ? expected_td->inner : NULL;
            analyze_expr_ex(a, node->as.array_repeat.value, elem_exp, NULL);
            analyze_expr(a, node->as.array_repeat.count_expr, NULL);
            int64_t cnt = 0;
            if (!try_const_eval(a, node->as.array_repeat.count_expr, &cnt) || cnt < 0) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Fixed-size array repeat count must be a non-negative compile-time constant");
                cnt = 0;
            }
            if (cnt > 1 && is_non_copy_td(a->ctx, node->as.array_repeat.value->inferred_type_desc)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Cannot repeat non-Copy value in fixed-size array literal");
            } else if (cnt == 1) {
                maybe_move_expr(a, node->as.array_repeat.value);
            }
            merge_borrow_meta(node, node->as.array_repeat.value);
            node->as.array_repeat.resolved_count = (size_t)cnt;
            TypeDesc *arr_td = typedesc_new(TYPE_ARRAY);
            arr_td->inner = typedesc_clone(node->as.array_repeat.value->inferred_type_desc);
            arr_td->array_len = (size_t)cnt;
            set_node_type_from_td(node, arr_td);
            typedesc_free(arr_td);
            return TYPE_ARRAY;
        }

        case AST_TUPLE_LIT: {
            TypeDesc *tup = typedesc_new(TYPE_TUPLE);
            tup->param_count = node->as.tuple_lit.element_count;
            if (tup->param_count > 0) {
                tup->params = (TypeDesc **)ak_calloc(tup->param_count, sizeof(TypeDesc *));
                for (size_t i = 0; i < tup->param_count; i++) {
                    const TypeDesc *sub_exp = (expected_td && expected_td->kind == TYPE_TUPLE &&
                                               i < expected_td->param_count) ? expected_td->params[i] : NULL;
                    analyze_expr_ex(a, node->as.tuple_lit.elements[i], sub_exp, NULL);
                    maybe_move_expr(a, node->as.tuple_lit.elements[i]);
                    merge_borrow_meta(node, node->as.tuple_lit.elements[i]);
                    tup->params[i] = node->as.tuple_lit.elements[i]->inferred_type_desc
                                         ? typedesc_clone(node->as.tuple_lit.elements[i]->inferred_type_desc)
                                         : typedesc_new(TYPE_I64);
                }
            }
            set_node_type_from_td(node, tup);
            typedesc_free(tup);
            return TYPE_TUPLE;
        }

        case AST_INDEX_EXPR: {
            DataType obj_t = analyze_expr(a, node->as.index_expr.object, NULL);
            DataType idx_t = analyze_expr(a, node->as.index_expr.index, NULL);
            const TypeDesc *obj_td = node->as.index_expr.object->inferred_type_desc;
            const TypeDesc *arr_td = obj_td;
            if (obj_t == TYPE_REF && obj_td && obj_td->inner && obj_td->inner->kind == TYPE_ARRAY) {
                arr_td = obj_td->inner;
                obj_t = TYPE_ARRAY;
            }
            if (obj_t == TYPE_PTR) {
                if (a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Indexing raw pointer requires an 'unsafe' block");
                }
                if (expr_is_known_null(a, node->as.index_expr.object)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Null pointer dereference detected in indexing");
                }
            } else if (obj_t != TYPE_ARRAY && obj_t != TYPE_STRING && obj_t != TYPE_ERROR) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: ኢንዴክስ በድርድር ወይም ጽሑፍ ላይ ብቻ ይሰራል (Indexing requires array, pointer, or string)");
            }
            if (!datatype_is_int(idx_t) && idx_t != TYPE_ERROR) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: የድርድር ኢንዴክስ ቁጥር መሆን አለበት");
            }
            int64_t cidx = 0;
            if (obj_t != TYPE_PTR && try_const_eval(a, node->as.index_expr.index, &cidx)) {
                if (cidx < 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Array/string index %lld cannot be negative", (long long)cidx);
                } else if (arr_td && arr_td->kind == TYPE_ARRAY && arr_td->array_len > 0 &&
                           (size_t)cidx >= arr_td->array_len) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Array index %lld out of bounds for fixed array of length %zu",
                             (long long)cidx, arr_td->array_len);
                }
            }
            if (obj_t == TYPE_STRING) {
                set_node_simple_type(node, TYPE_CHAR, NULL);
                return TYPE_CHAR;
            }
            if (obj_t == TYPE_PTR) {
                if (!obj_td || !obj_td->inner || obj_td->inner->kind == TYPE_VOID) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot index raw '*void' pointer");
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                set_node_type_from_td(node, obj_td->inner);
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return obj_td->inner->kind;
            }
            if (arr_td && arr_td->kind == TYPE_ARRAY && arr_td->inner) {
                set_node_type_from_td(node, arr_td->inner);
                if (type_contains_ref_rec(a->ctx, arr_td->inner, 0)) {
                    merge_borrow_meta(node, node->as.index_expr.object);
                }
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return arr_td->inner->kind;
            }
            set_node_simple_type(node, TYPE_I64, NULL);
            return TYPE_I64;
        }

        case AST_STRUCT_LIT: {
            char *target_name = NULL;
            TypeDesc *std_desc = NULL;
            if (node->as.struct_lit.type_arg_count > 0) {
                for (size_t i = 0; i < node->as.struct_lit.type_arg_count; i++) {
                    normalize_td_rec(a, node->as.struct_lit.type_args[i], NULL, 0, node->line, node->column);
                }
                target_name = ensure_mono_struct(a, node->as.struct_lit.struct_name,
                                                 node->as.struct_lit.type_args,
                                                 node->as.struct_lit.type_arg_count,
                                                 node->line, node->column);
                std_desc = typedesc_named(TYPE_STRUCT, node->as.struct_lit.struct_name);
                std_desc->param_count = node->as.struct_lit.type_arg_count;
                std_desc->params = (TypeDesc **)ak_calloc(std_desc->param_count, sizeof(TypeDesc *));
                for (size_t i = 0; i < std_desc->param_count; i++) {
                    std_desc->params[i] = typedesc_clone(node->as.struct_lit.type_args[i]);
                }
            } else if (find_struct_template(a, node->as.struct_lit.struct_name)) {
                const ASTNode *tmpl = find_struct_template(a, node->as.struct_lit.struct_name);
                size_t tp_cnt = tmpl->as.struct_decl.type_param_count;
                TypeDesc **bindings = (TypeDesc **)ak_calloc(tp_cnt, sizeof(TypeDesc *));
                if (expected_td && expected_td->kind == TYPE_STRUCT && expected_td->name &&
                    strcmp(expected_td->name, node->as.struct_lit.struct_name) == 0 &&
                    expected_td->param_count == tp_cnt) {
                    for (size_t i = 0; i < tp_cnt; i++) bindings[i] = typedesc_clone(expected_td->params[i]);
                } else {
                    for (size_t f = 0; f < node->as.struct_lit.field_count; f++) {
                        analyze_expr(a, node->as.struct_lit.fields[f].value, NULL);
                        int fidx = semantic_struct_field_index(tmpl, node->as.struct_lit.fields[f].name, NULL);
                        if (fidx >= 0 && tmpl->as.struct_decl.fields[fidx].type_desc &&
                            node->as.struct_lit.fields[f].value->inferred_type_desc) {
                            unify_td(tmpl->as.struct_decl.fields[fidx].type_desc,
                                     node->as.struct_lit.fields[f].value->inferred_type_desc,
                                     tmpl->as.struct_decl.type_params, tp_cnt, bindings);
                        }
                    }
                }
                bool all_bound = true;
                for (size_t i = 0; i < tp_cnt; i++) if (!bindings[i]) all_bound = false;
                if (all_bound) {
                    target_name = ensure_mono_struct(a, node->as.struct_lit.struct_name, bindings, tp_cnt,
                                                     node->line, node->column);
                    std_desc = typedesc_named(TYPE_STRUCT, node->as.struct_lit.struct_name);
                    std_desc->param_count = tp_cnt;
                    std_desc->params = bindings;
                } else {
                    for (size_t i = 0; i < tp_cnt; i++) typedesc_free(bindings[i]);
                    free(bindings);
                    target_name = ak_strdup(node->as.struct_lit.struct_name);
                }
            } else {
                target_name = ak_strdup(node->as.struct_lit.struct_name);
                std_desc = typedesc_named(TYPE_STRUCT, target_name);
            }

            const ASTNode *st = semantic_find_struct(a->ctx, target_name);
            if (!st) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: ያልታወቀ መዋቅር '%s' (Undeclared struct '%s')",
                         node->as.struct_lit.struct_name, node->as.struct_lit.struct_name);
                free(target_name);
                typedesc_free(std_desc);
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }
            if (!is_module_accessible(a, st->source_module_id, st->is_pub, st->is_private)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Struct '%s' is private to its module", st->as.struct_decl.name);
            }
            for (size_t i = 0; i < node->as.struct_lit.field_count; i++) {
                int fidx = -1;
                const ASTStructField *sf = semantic_struct_field(st, node->as.struct_lit.fields[i].name, &fidx);
                analyze_expr_ex(a, node->as.struct_lit.fields[i].value, sf ? sf->type_desc : NULL, NULL);
                if (!sf) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: መዋቅር '%s' '%s' የሚባል መስክ የለውም",
                             st->as.struct_decl.name, node->as.struct_lit.fields[i].name);
                } else {
                    if (!is_module_accessible(a, st->source_module_id, sf->is_pub, sf->is_private)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Field '%s' of struct '%s' is private",
                                 sf->name, st->as.struct_decl.name);
                    }
                    if (!td_compatible(sf->type_desc,
                                      node->as.struct_lit.fields[i].value->inferred_type_desc,
                                      node->as.struct_lit.fields[i].value->is_untyped_lit)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "ስህተት: የመስክ '%s' አይነት አይዛመድም",
                                 node->as.struct_lit.fields[i].name);
                    } else {
                    maybe_move_expr(a, node->as.struct_lit.fields[i].value);
                    merge_borrow_meta(node, node->as.struct_lit.fields[i].value);
                    if (sf->type_desc && sf->type_desc->lifetime &&
                        node->as.struct_lit.fields[i].value->borrow_lifetime) {
                        const char *exp_lt = sf->type_desc->lifetime;
                        if (expected_td && expected_td->kind == TYPE_STRUCT &&
                            expected_td->lifetime_arg_count > 0 && st->as.struct_decl.lifetime_param_count > 0) {
                            for (size_t lp = 0; lp < st->as.struct_decl.lifetime_param_count &&
                                                 lp < expected_td->lifetime_arg_count; lp++) {
                                if (st->as.struct_decl.lifetime_params[lp] &&
                                    strcmp(st->as.struct_decl.lifetime_params[lp], exp_lt) == 0 &&
                                    expected_td->lifetime_args[lp]) {
                                    exp_lt = expected_td->lifetime_args[lp];
                                    break;
                                }
                            }
                        }
                        if (!lifetimes_compatible(exp_lt, node->as.struct_lit.fields[i].value->borrow_lifetime)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Lifetime mismatch in struct field '%s': expected '%s', got '%s'",
                                     sf->name, exp_lt, node->as.struct_lit.fields[i].value->borrow_lifetime);
                        }
                    }
                }
                }
            }
            free(node->as.struct_lit.struct_name);
            node->as.struct_lit.struct_name = ak_strdup(st->as.struct_decl.name);
            if (!std_desc) std_desc = typedesc_named(TYPE_STRUCT, st->as.struct_decl.name);
            if (expected_td && expected_td->kind == TYPE_STRUCT && expected_td->lifetime_arg_count > 0 &&
                std_desc->lifetime_arg_count == 0) {
                std_desc->lifetime_arg_count = expected_td->lifetime_arg_count;
                std_desc->lifetime_args = (char **)ak_calloc(expected_td->lifetime_arg_count, sizeof(char *));
                for (size_t li = 0; li < expected_td->lifetime_arg_count; li++) {
                    std_desc->lifetime_args[li] = ak_strdup(expected_td->lifetime_args[li]);
                }
            }
            set_node_type_from_td(node, std_desc);
            free(node->inferred_struct_name);
            node->inferred_struct_name = ak_strdup(st->as.struct_decl.name);
            typedesc_free(std_desc);
            free(target_name);
            if (out_struct_name) *out_struct_name = ak_strdup(st->as.struct_decl.name);
            return TYPE_STRUCT;
        }

        case AST_MEMBER_EXPR: {
            if (node->as.member_expr.object->kind == AST_IDENTIFIER) {
                const char *obj_name = node->as.member_expr.object->as.ident.name;
                const ASTNode *en = NULL;
                TypeDesc *enum_td = NULL;
                if (node->as.member_expr.type_arg_count > 0 && find_enum_template(a, obj_name)) {
                    for (size_t i = 0; i < node->as.member_expr.type_arg_count; i++) {
                        normalize_td_rec(a, node->as.member_expr.type_args[i], NULL, 0, node->line, node->column);
                    }
                    char *m = ensure_mono_enum(a, obj_name, node->as.member_expr.type_args,
                                               node->as.member_expr.type_arg_count, node->line, node->column);
                    en = semantic_find_enum(a->ctx, m);
                    enum_td = typedesc_named(TYPE_ENUM, obj_name);
                    enum_td->param_count = node->as.member_expr.type_arg_count;
                    enum_td->params = (TypeDesc **)ak_calloc(enum_td->param_count, sizeof(TypeDesc *));
                    for (size_t i = 0; i < enum_td->param_count; i++) {
                        enum_td->params[i] = typedesc_clone(node->as.member_expr.type_args[i]);
                    }
                    free(m);
                } else {
                    en = semantic_find_enum(a->ctx, obj_name);
                    if (!en && find_enum_template(a, obj_name) && expected_td &&
                        expected_td->kind == TYPE_ENUM && expected_td->name &&
                        strcmp(expected_td->name, obj_name) == 0) {
                        char *m = ensure_mono_enum(a, obj_name, expected_td->params, expected_td->param_count,
                                                   node->line, node->column);
                        en = semantic_find_enum(a->ctx, m);
                        enum_td = typedesc_clone(expected_td);
                        free(m);
                    }
                }
                if (en) {
                    if (!is_module_accessible(a, en->source_module_id, en->is_pub, en->is_private)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Enum '%s' is private to its module", en->as.enum_decl.name);
                    }
                    int vidx = semantic_enum_variant_index(en, node->as.member_expr.property);
                    if (vidx < 0) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "ስህተት: መረጃ '%s' '%s' የሚባል አባል የለውም",
                                 en->as.enum_decl.name, node->as.member_expr.property);
                    }
                    node->is_enum_variant = true;
                    node->resolved_variant_idx = vidx;
                    if (semantic_enum_has_payload(en)) {
                        if (!enum_td) enum_td = typedesc_named(TYPE_ENUM, en->as.enum_decl.name);
                        set_node_type_from_td(node, enum_td);
                        typedesc_free(enum_td);
                        if (out_struct_name) *out_struct_name = ak_strdup(node->inferred_struct_name);
                        return TYPE_ENUM;
                    }
                    typedesc_free(enum_td);
                    set_node_simple_type(node, TYPE_I64, NULL);
                    return TYPE_I64;
                }
                typedesc_free(enum_td);
            }

            char *sname = NULL;
            DataType ot = analyze_expr(a, node->as.member_expr.object, &sname);
            const TypeDesc *otd = node->as.member_expr.object->inferred_type_desc;
            bool peeled_ptr = false;
            while (otd && (otd->kind == TYPE_REF || otd->kind == TYPE_PTR)) {
                if (otd->kind == TYPE_PTR) peeled_ptr = true;
                otd = otd->inner;
            }
            if (peeled_ptr && a->unsafe_depth == 0) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Dereferencing raw pointer in field access requires an 'unsafe' block");
            }
            if (peeled_ptr && expr_is_known_null(a, node->as.member_expr.object)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Null pointer dereference detected in field access");
            }
            if (otd && otd != node->as.member_expr.object->inferred_type_desc) {
                ot = otd->kind;
                free(sname);
                sname = (ot == TYPE_STRUCT || ot == TYPE_ENUM) ? typedesc_mangle(otd) : NULL;
            }
            if (node->as.member_expr.tuple_index >= 0) {
                free(sname);
                if (ot != TYPE_TUPLE || !otd) {
                    if (ot != TYPE_ERROR) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Tuple index '.%d' used on non-tuple expression",
                                 node->as.member_expr.tuple_index);
                    }
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if ((size_t)node->as.member_expr.tuple_index >= otd->param_count) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Tuple index '.%d' out of range for %zu-tuple",
                             node->as.member_expr.tuple_index, otd->param_count);
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                const TypeDesc *etd = otd->params[node->as.member_expr.tuple_index];
                set_node_type_from_td(node, etd);
                if (type_contains_ref_rec(a->ctx, etd, 0)) {
                    merge_borrow_meta(node, node->as.member_expr.object);
                }
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return etd->kind;
            }

            if (ot != TYPE_STRUCT && ot != TYPE_ERROR) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: የመስክ ጥሪ በመዋቅር ላይ ብቻ ይሰራል");
                free(sname);
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }
            if (sname) {
                const ASTNode *st = semantic_find_struct(a->ctx, sname);
                const ASTStructField *sf = st ? semantic_struct_field(st, node->as.member_expr.property, NULL) : NULL;
                if (st && !sf) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: መዋቅር '%s' '%s' የሚባል መስክ የለውም",
                             st->as.struct_decl.name, node->as.member_expr.property);
                } else if (st && sf &&
                           !is_module_accessible(a, st->source_module_id, sf->is_pub, sf->is_private)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Field '%s' of struct '%s' is private",
                             sf->name, st->as.struct_decl.name);
                }
                free(sname);
                if (sf) {
                    TypeDesc *ftd = td_from_node_decl(sf->type, sf->struct_name, sf->type_desc);
                    set_node_type_from_td(node, ftd);
                    if (type_contains_ref_rec(a->ctx, ftd, 0)) {
                        merge_borrow_meta(node, node->as.member_expr.object);
                    }
                    typedesc_free(ftd);
                    if (out_struct_name && node->inferred_struct_name) {
                        *out_struct_name = ak_strdup(node->inferred_struct_name);
                    }
                    return node->inferred_type;
                }
            }
            set_node_simple_type(node, TYPE_I64, NULL);
            return TYPE_I64;
        }

        case AST_CAST: {
            analyze_expr(a, node->as.cast_expr.expr, NULL);
            if (node->as.cast_expr.target_type_desc) {
                normalize_td_rec(a, node->as.cast_expr.target_type_desc, NULL, 0, node->line, node->column);
                node->as.cast_expr.target_type = node->as.cast_expr.target_type_desc->kind;
            }
            DataType src = node->as.cast_expr.expr->inferred_type;
            DataType dst = node->as.cast_expr.target_type;
            bool src_ok = (datatype_is_int(src) || datatype_is_float(src) || src == TYPE_BOOL ||
                           src == TYPE_CHAR || src == TYPE_PTR || src == TYPE_REF ||
                           (src == TYPE_STRING && dst == TYPE_PTR) || src == TYPE_ERROR);
            bool dst_ok = (datatype_is_int(dst) || datatype_is_float(dst) || dst == TYPE_BOOL ||
                           dst == TYPE_CHAR || dst == TYPE_PTR ||
                           (dst == TYPE_REF && (src == TYPE_REF || (src == TYPE_PTR && a->unsafe_depth > 0))) ||
                           dst == TYPE_ERROR);
            if (src == TYPE_REF && dst != TYPE_PTR && !datatype_is_int(dst) && dst != TYPE_REF && dst != TYPE_ERROR) {
                src_ok = false;
            }
            if (!src_ok || !dst_ok) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: የ'%s' ወደ '%s' አይነት ለውጥ አይፈቀድም (Invalid cast from '%s' to '%s')",
                         datatype_name(src), datatype_name(dst), datatype_name(src), datatype_name(dst));
            }
            TypeDesc *td = td_from_node_decl(dst, node->as.cast_expr.target_struct_name,
                                             node->as.cast_expr.target_type_desc);
            set_node_type_from_td(node, td);
            typedesc_free(td);
            return dst;
        }

        case AST_BLOCK:
        case AST_UNSAFE_BLOCK: {
            analyze_block_with_opt_value(a, node, expected_td);
            if (out_struct_name && node->inferred_struct_name) {
                *out_struct_name = ak_strdup(node->inferred_struct_name);
            }
            return node->inferred_type;
        }

        case AST_UNARY_OP: {
            if (node->as.unary.is_try) {
                DataType ot = analyze_expr(a, node->as.unary.operand, NULL);
                const TypeDesc *otd = node->as.unary.operand->inferred_type_desc;
                if (ot == TYPE_ERROR) {
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                bool is_opt = (ot == TYPE_ENUM && otd && otd->name &&
                               strcmp(otd->name, "Option") == 0 && otd->param_count == 1);
                bool is_res = (ot == TYPE_ENUM && otd && otd->name &&
                               strcmp(otd->name, "Result") == 0 && otd->param_count == 2);
                if (!is_opt && !is_res) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "'?' operator requires Option<T> or Result<T, E>, got '%s'", datatype_name(ot));
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if (!a->in_function || !a->current_return_td ||
                    a->current_return_td->kind != TYPE_ENUM || !a->current_return_td->name) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "'?' operator can only be used inside a function returning Option or Result");
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if (is_opt) {
                    if (strcmp(a->current_return_td->name, "Option") != 0) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot apply '?' to Option in function returning '%s'",
                                 a->current_return_td->name);
                    }
                } else {
                    if (strcmp(a->current_return_td->name, "Result") != 0 ||
                        a->current_return_td->param_count != 2 ||
                        !td_compatible(a->current_return_td->params[1], otd->params[1], false)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Incompatible error type for '?' in function returning Result");
                    }
                }
                maybe_move_expr(a, node->as.unary.operand);
                merge_borrow_meta(node, node->as.unary.operand);
                set_node_type_from_td(node, otd->params[0]);
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return node->inferred_type;
            }
            if (node->as.unary.is_await) {
                DataType ot = analyze_expr(a, node->as.unary.operand, NULL);
                const TypeDesc *otd = node->as.unary.operand->inferred_type_desc;
                if (ot == TYPE_ERROR) {
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if (ot != TYPE_FUTURE || !otd || !otd->inner) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "'await' requires a Future<T> value, got '%s'", datatype_name(ot));
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                set_node_type_from_td(node, otd->inner);
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return node->inferred_type;
            }
            if (node->as.unary.op == TOKEN_AMPERSAND) {
                ASTNode *opnd = node->as.unary.operand;
                /* Suppress redundant AST_IDENTIFIER mut_borrowed error if check_borrow_target will check it */
                if (opnd && opnd->kind == AST_IDENTIFIER) a->in_addr_of++;
                analyze_expr(a, opnd, NULL);
                if (opnd && opnd->kind == AST_IDENTIFIER) a->in_addr_of--;
                if (opnd->inferred_type == TYPE_ERROR) {
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if (node->as.unary.is_raw_addr) {
                    if (node->as.unary.is_mut_ref && opnd->kind == AST_IDENTIFIER) {
                        Symbol *sym = scope_lookup(a->scope, opnd->as.ident.name);
                        if (sym && !sym->is_mutable) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Cannot take '&raw mut' of immutable variable '%s'", sym->name);
                        }
                    }
                    TypeDesc *ptd = typedesc_new(TYPE_PTR);
                    ptd->is_mut = node->as.unary.is_mut_ref;
                    ptd->inner = typedesc_clone(opnd->inferred_type_desc);
                    set_node_type_from_td(node, ptd);
                    typedesc_free(ptd);
                    return TYPE_PTR;
                }
                bool is_loc = false;
                int orig_p = -1;
                const char *orig_lt = NULL;
                check_borrow_target(a, opnd, node->as.unary.is_mut_ref, node->line, node->column,
                                    &is_loc, &orig_p, &orig_lt);
                node->is_local_borrow = is_loc;
                node->borrow_origin_param = orig_p;
                free(node->borrow_lifetime);
                node->borrow_lifetime = orig_lt ? ak_strdup(orig_lt) : NULL;
                TypeDesc *rtd = typedesc_new(TYPE_REF);
                rtd->is_mut = node->as.unary.is_mut_ref;
                rtd->inner = typedesc_clone(opnd->inferred_type_desc);
                set_node_type_from_td(node, rtd);
                typedesc_free(rtd);
                return TYPE_REF;
            }
            if (node->as.unary.op == TOKEN_STAR) {
                DataType ot = analyze_expr(a, node->as.unary.operand, NULL);
                const TypeDesc *otd = node->as.unary.operand->inferred_type_desc;
                if (ot == TYPE_ERROR) {
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if (ot == TYPE_PTR) {
                    if (a->unsafe_depth == 0) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Dereferencing raw pointer requires an 'unsafe' block");
                    }
                    if (expr_is_known_null(a, node->as.unary.operand)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Null pointer dereference detected at compile time");
                    }
                } else if (ot != TYPE_REF) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot dereference non-pointer type '%s'", datatype_name(ot));
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                const TypeDesc *inner = otd ? otd->inner : NULL;
                if (inner) {
                    set_node_type_from_td(node, inner);
                } else {
                    set_node_simple_type(node, TYPE_I64, NULL);
                }
                if (node->inferred_type == TYPE_REF || type_contains_ref_rec(a->ctx, node->inferred_type_desc, 0)) {
                    merge_borrow_meta(node, node->as.unary.operand);
                }
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return node->inferred_type;
            }

            const TypeDesc *sub_exp = (node->as.unary.op == TOKEN_MINUS) ? expected_td : NULL;
            DataType ot = analyze_expr_ex(a, node->as.unary.operand, sub_exp, NULL);
            if (node->as.unary.op == TOKEN_BANG) {
                if (ot != TYPE_BOOL && !datatype_is_int(ot) && ot != TYPE_ERROR) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: '!' በቦሌያን ወይም ቁጥር ላይ ብቻ ይሰራል");
                }
                set_node_simple_type(node, TYPE_BOOL, NULL);
                return TYPE_BOOL;
            } else if (node->as.unary.op == TOKEN_TILDE) {
                if (!datatype_is_int(ot) && ot != TYPE_ERROR) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: '~' በቁጥር ላይ ብቻ ይሰራል");
                }
                set_node_type_from_td(node, node->as.unary.operand->inferred_type_desc);
                node->is_untyped_lit = node->as.unary.operand->is_untyped_lit;
                return ot;
            } else {
                if (!datatype_is_int(ot) && !datatype_is_float(ot) && ot != TYPE_ERROR) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: የአሀድ ስሌት ስሌት ስህተት (Invalid unary operand)");
                }
                set_node_type_from_td(node, node->as.unary.operand->inferred_type_desc);
                node->is_untyped_lit = node->as.unary.operand->is_untyped_lit;
                return ot;
            }
        }

        case AST_BINARY_OP: {
            TokenType op = node->as.binary.op;
            bool is_cmp = (op == TOKEN_EQUAL_EQUAL || op == TOKEN_BANG_EQUAL ||
                           op == TOKEN_LESS || op == TOKEN_LESS_EQUAL ||
                           op == TOKEN_GREATER || op == TOKEN_GREATER_EQUAL);
            bool is_logic = (op == TOKEN_LOGICAL_AND || op == TOKEN_LOGICAL_OR);
            const TypeDesc *side_exp = (!is_cmp && !is_logic) ? expected_td : NULL;

            DataType lt = analyze_expr_ex(a, node->as.binary.left, side_exp, NULL);
            DataType rt = analyze_expr_ex(a, node->as.binary.right,
                                          (!node->as.binary.left->is_untyped_lit &&
                                           (datatype_is_int(lt) || datatype_is_float(lt)))
                                              ? node->as.binary.left->inferred_type_desc
                                              : side_exp,
                                          NULL);
            /* Re-coerce untyped left side if right side gave a concrete numeric type */
            if (node->as.binary.left->is_untyped_lit && !node->as.binary.right->is_untyped_lit &&
                ((datatype_is_int(lt) && datatype_is_int(rt)) ||
                 (datatype_is_float(lt) && datatype_is_float(rt)))) {
                analyze_expr_ex(a, node->as.binary.left, node->as.binary.right->inferred_type_desc, NULL);
                lt = node->as.binary.left->inferred_type;
            }

            if (is_logic || is_cmp) {
                bool ptr_cmp = (is_cmp && lt == TYPE_PTR && rt == TYPE_PTR);
                if (is_cmp && !ptr_cmp && lt != TYPE_ERROR && rt != TYPE_ERROR &&
                    !td_compatible(node->as.binary.left->inferred_type_desc,
                                   node->as.binary.right->inferred_type_desc,
                                   node->as.binary.left->is_untyped_lit || node->as.binary.right->is_untyped_lit)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: የ'%s' እና '%s' አይነት ማወዳደር አይቻልም (Cannot compare %s and %s)",
                             datatype_name(lt), datatype_name(rt), datatype_name(lt), datatype_name(rt));
                }
                set_node_simple_type(node, TYPE_BOOL, NULL);
                return TYPE_BOOL;
            }
            if ((lt == TYPE_PTR && datatype_is_int(rt) && (op == TOKEN_PLUS || op == TOKEN_MINUS)) ||
                (datatype_is_int(lt) && rt == TYPE_PTR && op == TOKEN_PLUS)) {
                if (a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Pointer arithmetic requires an 'unsafe' block");
                }
                const TypeDesc *ptd = (lt == TYPE_PTR) ? node->as.binary.left->inferred_type_desc
                                                     : node->as.binary.right->inferred_type_desc;
                set_node_type_from_td(node, ptd);
                return TYPE_PTR;
            }
            if (lt == TYPE_PTR && rt == TYPE_PTR && op == TOKEN_MINUS) {
                if (a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Pointer arithmetic requires an 'unsafe' block");
                }
                set_node_simple_type(node, TYPE_I64, NULL);
                return TYPE_I64;
            }
            if (op == TOKEN_PLUS && (lt == TYPE_STRING || rt == TYPE_STRING)) {
                set_node_simple_type(node, TYPE_STRING, NULL);
                return TYPE_STRING;
            }
            if (lt == TYPE_ERROR || rt == TYPE_ERROR) {
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }
            if ((!datatype_is_int(lt) && !datatype_is_float(lt)) ||
                (!datatype_is_int(rt) && !datatype_is_float(rt))) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: የአይነት አለመመሳሰል በሂሳብ ስሌት ላይ (Type mismatch in arithmetic expression)");
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }
            if (lt != rt) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: በሂሳብ ስሌት '%s' እና '%s' አይነቶች አይመሳሰሉም; 'as' ይጠቀሙ (Mixed types %s and %s; use 'as')",
                         datatype_name(lt), datatype_name(rt), datatype_name(lt), datatype_name(rt));
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }
            set_node_simple_type(node, lt, NULL);
            node->is_untyped_lit = (node->as.binary.left->is_untyped_lit && node->as.binary.right->is_untyped_lit);
            return lt;
        }

        case AST_MATCH: {
            char *dsname = NULL;
            analyze_expr(a, node->as.match_stmt.discriminant, &dsname);
            free(dsname);
            const TypeDesc *disc_td = node->as.match_stmt.discriminant->inferred_type_desc;

            const ASTNode *en = NULL;
            size_t var_cnt = 0;
            bool *cov_vars = NULL;
            if (disc_td && disc_td->kind == TYPE_ENUM) {
                char *ename = typedesc_mangle(disc_td);
                en = semantic_find_enum(a->ctx, ename);
                free(ename);
                if (en) {
                    var_cnt = en->as.enum_decl.variant_count;
                    if (var_cnt > 0) cov_vars = (bool *)ak_calloc(var_cnt, sizeof(bool));
                }
            }
            bool covers_all = false;
            bool cov_true = false, cov_false = false;
            TypeDesc *res_td = NULL;

            VarState *m_pre = NULL;
            size_t m_pre_cnt = 0;
            collect_fn_var_states(a->scope, &m_pre, &m_pre_cnt);
            bool *arm_moved_any = m_pre_cnt > 0 ? (bool *)ak_calloc(m_pre_cnt, sizeof(bool)) : NULL;
            bool *arm_null_any = m_pre_cnt > 0 ? (bool *)ak_calloc(m_pre_cnt, sizeof(bool)) : NULL;
            bool *arm_init_all = m_pre_cnt > 0 ? (bool *)ak_malloc(m_pre_cnt * sizeof(bool)) : NULL;
            for (size_t k = 0; k < m_pre_cnt; k++) arm_init_all[k] = true;

            for (size_t i = 0; i < node->as.match_stmt.arm_count; i++) {
                for (size_t k = 0; k < m_pre_cnt; k++) {
                    m_pre[k].sym->is_moved = m_pre[k].was_moved;
                    m_pre[k].sym->is_initialized = m_pre[k].was_init;
                    m_pre[k].sym->is_known_null = m_pre[k].was_null;
                }
                ASTMatchArm *arm = &node->as.match_stmt.arms[i];
                Scope *prev = a->scope;
                a->scope = scope_create(prev, "match_arm");

                analyze_pattern_rec(a, arm->pattern, disc_td, &covers_all, cov_vars, var_cnt,
                                    &cov_true, &cov_false, arm->guard != NULL);
                if (arm->guard) {
                    DataType gt = analyze_expr_ex(a, arm->guard, NULL, NULL);
                    if (gt != TYPE_BOOL && gt != TYPE_ERROR) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, arm->guard->line, arm->guard->column,
                                 "Match guard must be a boolean expression");
                    }
                }
                if (arm->body) {
                    const TypeDesc *arm_exp = expected_td ? expected_td : res_td;
                    if (arm->body->kind == AST_BLOCK) {
                        analyze_block_with_opt_value(a, arm->body, arm_exp);
                    } else if (is_stmt_only_kind(arm->body->kind)) {
                        analyze_stmt(a, arm->body);
                    } else {
                        analyze_expr_ex(a, arm->body, arm_exp, NULL);
                    }
                    if (!res_td && arm->body->inferred_type_desc &&
                        arm->body->inferred_type != TYPE_VOID &&
                        arm->body->inferred_type != TYPE_NEVER) {
                        res_td = typedesc_clone(arm->body->inferred_type_desc);
                    }
                }
                scope_free(a->scope);
                a->scope = prev;

                if (!stmt_always_diverges(arm->body)) {
                    for (size_t k = 0; k < m_pre_cnt; k++) {
                        if (m_pre[k].sym->is_moved) arm_moved_any[k] = true;
                        if (m_pre[k].sym->is_known_null) arm_null_any[k] = true;
                        if (!m_pre[k].sym->is_initialized) arm_init_all[k] = false;
                    }
                }
            }
            for (size_t k = 0; k < m_pre_cnt; k++) {
                m_pre[k].sym->is_moved = m_pre[k].was_moved || arm_moved_any[k];
                m_pre[k].sym->is_known_null = arm_null_any[k];
                m_pre[k].sym->is_initialized = m_pre[k].was_init && arm_init_all[k];
            }
            free(m_pre);
            free(arm_moved_any);
            free(arm_null_any);
            free(arm_init_all);

            /* Maranget pattern-matrix usefulness (unreachable arms) & exhaustiveness */
            if (disc_td && disc_td->kind != TYPE_ERROR) {
                size_t arm_cnt = node->as.match_stmt.arm_count;
                PatRow *ug_rows = arm_cnt ? (PatRow *)ak_calloc(arm_cnt, sizeof(PatRow)) : NULL;
                const ASTPattern **ug_cells = arm_cnt ? (const ASTPattern **)ak_calloc(arm_cnt, sizeof(ASTPattern *)) : NULL;
                size_t ug_cnt = 0;
                for (size_t i = 0; i < arm_cnt; i++) {
                    ASTMatchArm *arm = &node->as.match_stmt.arms[i];
                    const ASTPattern *q_pat[1] = {arm->pattern};
                    if (!pat_matrix_useful(a, ug_rows, ug_cnt, q_pat, &disc_td, 1, 0, NULL, 0)) {
                        diag_add(a->diags, DIAG_WARNING, STAGE_SEMANTIC, arm->line, arm->column,
                                 "Unreachable match arm pattern");
                    }
                    if (!arm->guard) {
                        ug_cells[ug_cnt] = arm->pattern;
                        ug_rows[ug_cnt] = &ug_cells[ug_cnt];
                        ug_cnt++;
                    }
                }
                const ASTPattern *wild_q[1] = {NULL};
                char witness[128] = {0};
                if (pat_matrix_useful(a, ug_rows, ug_cnt, wild_q, &disc_td, 1, 0, witness, sizeof(witness))) {
                    if (en) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Non-exhaustive match on enum '%s': missing variant '%s'",
                                 en->as.enum_decl.name, witness[0] ? witness : "_");
                    } else if (disc_td->kind == TYPE_BOOL) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Non-exhaustive match on bool: cover both true and false or add '_'");
                    } else {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Non-exhaustive match: add '_' wildcard arm");
                    }
                }
                free((void *)ug_rows);
                free((void *)ug_cells);
            } else {
                (void)covers_all;
                (void)cov_true;
                (void)cov_false;
            }
            free(cov_vars);
            if (!res_td && expected_td) res_td = typedesc_clone(expected_td);
            if (res_td) {
                set_node_type_from_td(node, res_td);
                DataType dt = res_td->kind;
                typedesc_free(res_td);
                return dt;
            }
            set_node_simple_type(node, TYPE_VOID, NULL);
            return TYPE_VOID;
        }

        case AST_CLOSURE: {
            char buf[64];
            snprintf(buf, sizeof(buf), "__ak_closure_%zu", a->closure_counter++);
            free(node->as.closure.lifted_fn_name);
            node->as.closure.lifted_fn_name = ak_strdup(buf);

            for (size_t i = 0; i < node->as.closure.param_count; i++) {
                if (node->as.closure.params[i].type_inferred &&
                    expected_td && expected_td->kind == TYPE_FN &&
                    i < expected_td->param_count && expected_td->params[i]) {
                    typedesc_free(node->as.closure.params[i].type_desc);
                    free(node->as.closure.params[i].struct_name);
                    node->as.closure.params[i].type_desc = typedesc_clone(expected_td->params[i]);
                    node->as.closure.params[i].type = expected_td->params[i]->kind;
                    node->as.closure.params[i].struct_name =
                        (expected_td->params[i]->kind == TYPE_STRUCT || expected_td->params[i]->kind == TYPE_ENUM)
                            ? typedesc_mangle(expected_td->params[i]) : NULL;
                } else if (node->as.closure.params[i].type_desc) {
                    normalize_td_rec(a, node->as.closure.params[i].type_desc, NULL, 0,
                                     node->as.closure.params[i].line, node->as.closure.params[i].column);
                    node->as.closure.params[i].type = node->as.closure.params[i].type_desc->kind;
                }
            }
            if (node->as.closure.return_type_desc) {
                normalize_td_rec(a, node->as.closure.return_type_desc, NULL, 0, node->line, node->column);
                node->as.closure.return_type = node->as.closure.return_type_desc->kind;
            } else if (expected_td && expected_td->kind == TYPE_FN && expected_td->inner) {
                node->as.closure.return_type_desc = typedesc_clone(expected_td->inner);
                node->as.closure.return_type = expected_td->inner->kind;
            }

            Scope *prev_scope = a->scope;
            DataType prev_ret = a->current_return_type;
            const TypeDesc *prev_ret_td = a->current_return_td;
            bool prev_in_fn = a->in_function;

            Scope *cl_scope = scope_create(prev_scope, buf);
            cl_scope->is_closure_boundary = true;
            a->scope = cl_scope;
            a->in_function = true;
            a->current_return_td = node->as.closure.return_type_desc;
            a->current_return_type = node->as.closure.return_type_desc
                                         ? node->as.closure.return_type_desc->kind
                                         : TYPE_I64;

            for (size_t i = 0; i < node->as.closure.param_count; i++) {
                Symbol ps = {0};
                ps.name = node->as.closure.params[i].name;
                ps.type = node->as.closure.params[i].type;
                ps.struct_name = node->as.closure.params[i].struct_name;
                ps.type_desc = node->as.closure.params[i].type_desc;
                ps.is_mutable = true;
                ps.is_initialized = true;
                ps.origin_param = -1;
                ps.loop_depth_decl = a->loop_depth;
                ps.line = node->as.closure.params[i].line;
                scope_insert(cl_scope, &ps);
            }

            a->closure_stack = (ClosureFrame *)ak_realloc(
                a->closure_stack, (a->closure_depth + 1) * sizeof(ClosureFrame));
            a->closure_stack[a->closure_depth].closure_node = node;
            a->closure_stack[a->closure_depth].body_scope = cl_scope;
            a->closure_depth++;

            if (node->as.closure.body && node->as.closure.body->kind == AST_BLOCK) {
                for (size_t s = 0; s < node->as.closure.body->as.block.stmt_count; s++) {
                    analyze_stmt(a, node->as.closure.body->as.block.statements[s]);
                }
            }

            if (!node->as.closure.return_type_desc) {
                const TypeDesc *inf_r = find_closure_return_td_rec(node->as.closure.body);
                if (inf_r) {
                    node->as.closure.return_type_desc = typedesc_clone(inf_r);
                    node->as.closure.return_type = inf_r->kind;
                } else {
                    node->as.closure.return_type_desc = typedesc_new(TYPE_VOID);
                    node->as.closure.return_type = TYPE_VOID;
                }
            }

            a->closure_depth--;
            scope_free(cl_scope);
            a->scope = prev_scope;
            a->current_return_type = prev_ret;
            a->current_return_td = prev_ret_td;
            a->in_function = prev_in_fn;

            for (size_t ci = 0; ci < node->as.closure.capture_count; ci++) {
                Symbol *csym = scope_lookup(a->scope, node->as.closure.captures[ci]);
                if (csym) {
                    if (csym->borrowed_from_local) node->is_local_borrow = true;
                    if (!node->borrow_lifetime && csym->lifetime) {
                        node->borrow_lifetime = ak_strdup(csym->lifetime);
                    }
                    if (node->borrow_origin_param < 0 && csym->origin_param >= 0) {
                        node->borrow_origin_param = csym->origin_param;
                    }
                }
            }

            add_lifted_closure(a, node);

            TypeDesc *fn_td = typedesc_new(TYPE_FN);
            fn_td->param_count = node->as.closure.param_count;
            if (fn_td->param_count > 0) {
                fn_td->params = (TypeDesc **)ak_calloc(fn_td->param_count, sizeof(TypeDesc *));
                for (size_t i = 0; i < fn_td->param_count; i++) {
                    fn_td->params[i] = node->as.closure.params[i].type_desc
                                           ? typedesc_clone(node->as.closure.params[i].type_desc)
                                           : typedesc_new(TYPE_I64);
                }
            }
            fn_td->inner = node->as.closure.return_type_desc
                               ? typedesc_clone(node->as.closure.return_type_desc)
                               : typedesc_new(TYPE_VOID);
            set_node_type_from_td(node, fn_td);
            free(node->inferred_struct_name);
            node->inferred_struct_name = ak_strdup(node->as.closure.lifted_fn_name);
            typedesc_free(fn_td);
            if (out_struct_name) *out_struct_name = ak_strdup(node->inferred_struct_name);
            return TYPE_FN;
        }

        case AST_CALL: {
            for (size_t i = 0; i < node->as.call.type_arg_count; i++) {
                normalize_td_rec(a, node->as.call.type_args[i], NULL, 0, node->line, node->column);
            }

            /* Case A: callee_expr (methods, Type::fn, Enum::Variant(args), or indirect call expr) */
            if (!node->as.call.callee && node->as.call.callee_expr) {
                ASTNode *ce = node->as.call.callee_expr;
                if (ce->kind == AST_MEMBER_EXPR) {
                    if (ce->as.member_expr.is_static_path && ce->as.member_expr.object->kind == AST_IDENTIFIER) {
                        const char *owner = ce->as.member_expr.object->as.ident.name;
                        /* Enum variant constructor: EnumName::Variant(args) or Option<i64>::Some(x) */
                        const ASTNode *en = NULL;
                        TypeDesc *enum_td = NULL;
                        if (node->as.call.type_arg_count > 0 && find_enum_template(a, owner)) {
                            char *m = ensure_mono_enum(a, owner, node->as.call.type_args,
                                                       node->as.call.type_arg_count, node->line, node->column);
                            en = semantic_find_enum(a->ctx, m);
                            enum_td = typedesc_named(TYPE_ENUM, owner);
                            enum_td->param_count = node->as.call.type_arg_count;
                            enum_td->params = (TypeDesc **)ak_calloc(enum_td->param_count, sizeof(TypeDesc *));
                            for (size_t i = 0; i < enum_td->param_count; i++) {
                                enum_td->params[i] = typedesc_clone(node->as.call.type_args[i]);
                            }
                            free(m);
                        } else if (find_enum_template(a, owner)) {
                            const ASTNode *etmpl = find_enum_template(a, owner);
                            size_t tp_cnt = etmpl->as.enum_decl.type_param_count;
                            TypeDesc **binds = (TypeDesc **)ak_calloc(tp_cnt, sizeof(TypeDesc *));
                            if (expected_td && expected_td->kind == TYPE_ENUM && expected_td->name &&
                                strcmp(expected_td->name, owner) == 0 && expected_td->param_count == tp_cnt) {
                                for (size_t i = 0; i < tp_cnt; i++) binds[i] = typedesc_clone(expected_td->params[i]);
                            }
                            int vidx_t = semantic_enum_variant_index(etmpl, ce->as.member_expr.property);
                            for (size_t i = 0; i < node->as.call.arg_count; i++) {
                                analyze_expr(a, node->as.call.args[i], NULL);
                                if (vidx_t >= 0 && etmpl->as.enum_decl.variant_payloads &&
                                    i < etmpl->as.enum_decl.variant_payloads[vidx_t].count) {
                                    unify_td(etmpl->as.enum_decl.variant_payloads[vidx_t].types[i],
                                             node->as.call.args[i]->inferred_type_desc,
                                             etmpl->as.enum_decl.type_params, tp_cnt, binds);
                                }
                            }
                            bool ok = true;
                            for (size_t i = 0; i < tp_cnt; i++) if (!binds[i]) ok = false;
                            if (ok) {
                                char *m = ensure_mono_enum(a, owner, binds, tp_cnt, node->line, node->column);
                                en = semantic_find_enum(a->ctx, m);
                                enum_td = typedesc_named(TYPE_ENUM, owner);
                                enum_td->param_count = tp_cnt;
                                enum_td->params = binds;
                                free(m);
                            } else {
                                for (size_t i = 0; i < tp_cnt; i++) typedesc_free(binds[i]);
                                free(binds);
                            }
                        } else {
                            en = semantic_find_enum(a->ctx, owner);
                            if (en) enum_td = typedesc_named(TYPE_ENUM, owner);
                        }

                        if (en) {
                            if (!is_module_accessible(a, en->source_module_id, en->is_pub, en->is_private)) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Enum '%s' is private to its module", en->as.enum_decl.name);
                            }
                            int vidx = semantic_enum_variant_index(en, ce->as.member_expr.property);
                            if (vidx < 0) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Enum '%s' has no variant '%s'", en->as.enum_decl.name, ce->as.member_expr.property);
                                typedesc_free(enum_td);
                                set_node_simple_type(node, TYPE_ERROR, NULL);
                                return TYPE_ERROR;
                            }
                            size_t pc = en->as.enum_decl.variant_payloads
                                            ? en->as.enum_decl.variant_payloads[vidx].count : 0;
                            if (node->as.call.arg_count != pc) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Variant '%s::%s' expects %zu argument(s), got %zu",
                                         en->as.enum_decl.name, ce->as.member_expr.property, pc, node->as.call.arg_count);
                            } else {
                                for (size_t i = 0; i < pc; i++) {
                                    TypeDesc *ptd = en->as.enum_decl.variant_payloads[vidx].types[i];
                                    analyze_expr_ex(a, node->as.call.args[i], ptd, NULL);
                                    if (!td_compatible(ptd, node->as.call.args[i]->inferred_type_desc,
                                                       node->as.call.args[i]->is_untyped_lit)) {
                                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                                 "Argument #%zu type mismatch for enum variant '%s'",
                                                 i + 1, ce->as.member_expr.property);
                                    } else {
                                        maybe_move_expr(a, node->as.call.args[i]);
                                        merge_borrow_meta(node, node->as.call.args[i]);
                                    }
                                }
                            }
                            node->is_enum_variant = true;
                            node->resolved_variant_idx = vidx;
                            set_node_type_from_td(node, enum_td);
                            free(node->inferred_struct_name);
                            node->inferred_struct_name = ak_strdup(en->as.enum_decl.name);
                            typedesc_free(enum_td);
                            if (out_struct_name) *out_struct_name = ak_strdup(node->inferred_struct_name);
                            return TYPE_ENUM;
                        }

                        /* Static associated function: StructName::new(...) or Box<i64>::new(...) */
                        char *tname = NULL;
                        if (node->as.call.type_arg_count > 0 && find_struct_template(a, owner)) {
                            tname = ensure_mono_struct(a, owner, node->as.call.type_args,
                                                       node->as.call.type_arg_count, node->line, node->column);
                        } else {
                            tname = ak_strdup(owner);
                        }
                        size_t flen = strlen(tname) + strlen(ce->as.member_expr.property) + 4;
                        char *full = (char *)ak_malloc(flen);
                        snprintf(full, flen, "%s__%s", tname, ce->as.member_expr.property);
                        free(tname);
                        const ASTNode *sfn = semantic_find_func(a->ctx, full);
                        if (!sfn) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Undeclared associated function '%s::%s'", owner, ce->as.member_expr.property);
                            free(full);
                            set_node_simple_type(node, TYPE_ERROR, NULL);
                            return TYPE_ERROR;
                        }
                        if (!is_module_accessible(a, sfn->source_module_id, sfn->is_pub, sfn->is_private)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Associated function '%s::%s' is private to its module",
                                     owner, ce->as.member_expr.property);
                        }
                        if ((sfn->as.func.is_unsafe || sfn->as.func.is_extern) && a->unsafe_depth == 0) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Call to unsafe function '%s::%s' requires an 'unsafe' block",
                                     owner, ce->as.member_expr.property);
                        }
                        for (size_t i = 0; i < node->as.call.arg_count; i++) {
                            const TypeDesc *exp = i < sfn->as.func.param_count ? sfn->as.func.params[i].type_desc : NULL;
                            analyze_expr_ex(a, node->as.call.args[i], exp, NULL);
                        }
                        fill_default_args(a, node, sfn);
                        if (sfn->as.func.param_count != node->as.call.arg_count) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Function '%s::%s' expects %zu arguments, got %zu",
                                     owner, ce->as.member_expr.property, sfn->as.func.param_count, node->as.call.arg_count);
                        } else {
                            for (size_t i = 0; i < sfn->as.func.param_count; i++) {
                                if (!td_compatible(sfn->as.func.params[i].type_desc,
                                                   node->as.call.args[i]->inferred_type_desc,
                                                   node->as.call.args[i]->is_untyped_lit)) {
                                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                             "Argument #%zu type mismatch in '%s::%s'",
                                             i + 1, owner, ce->as.member_expr.property);
                                } else {
                                    maybe_move_expr(a, node->as.call.args[i]);
                                }
                            }
                        }
                        free(node->as.call.resolved_callee);
                        node->as.call.resolved_callee = full;
                        TypeDesc *rtd = td_from_node_decl(sfn->as.func.return_type, sfn->as.func.return_struct_name,
                                                          sfn->as.func.return_type_desc);
                        set_node_type_from_td(node, rtd);
                        typedesc_free(rtd);
                        check_and_propagate_call_lifetimes(a, node, sfn);
                        if (out_struct_name && node->inferred_struct_name) {
                            *out_struct_name = ak_strdup(node->inferred_struct_name);
                        }
                        return node->inferred_type;
                    }

                    /* Instance method call: obj.method(args) */
                    char *obj_sname = NULL;
                    DataType ot = analyze_expr(a, ce->as.member_expr.object, &obj_sname);
                    const TypeDesc *otd = ce->as.member_expr.object->inferred_type_desc;
                    const char *mname = ce->as.member_expr.property;

                    const TypeDesc *base_td = otd;
                    bool peeled_ptr = false;
                    while (base_td && (base_td->kind == TYPE_REF || base_td->kind == TYPE_PTR)) {
                        if (base_td->kind == TYPE_PTR) peeled_ptr = true;
                        base_td = base_td->inner;
                    }
                    char *peeled_sname = base_td && (base_td->kind == TYPE_STRUCT || base_td->kind == TYPE_ENUM)
                                             ? typedesc_mangle(base_td) : NULL;
                    const char *type_prefix = peeled_sname ? peeled_sname
                                                           : (base_td ? datatype_name(base_td->kind)
                                                                      : (obj_sname ? obj_sname : datatype_name(ot)));

                    /* Look up impl method first: MangledType__method or PrimName__method */
                    size_t mlen = strlen(type_prefix) + strlen(mname) + 4;
                    char *full = (char *)ak_malloc(mlen);
                    snprintf(full, mlen, "%s__%s", type_prefix, mname);
                    const ASTNode *mfn = semantic_find_func(a->ctx, full);

                    if (mfn) {
                        if (!is_module_accessible(a, mfn->source_module_id, mfn->is_pub, mfn->is_private)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Method '%s' on '%s' is private to its module", mname, type_prefix);
                        }
                        if (peeled_ptr && a->unsafe_depth == 0) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Method call through raw pointer requires an 'unsafe' block");
                        }
                        if ((mfn->as.func.is_unsafe || mfn->as.func.is_extern) && a->unsafe_depth == 0) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Call to unsafe method '%s' requires an 'unsafe' block", mname);
                        }
                        /* Auto-borrow receiver if method takes &self / &mut self and receiver is value */
                        ASTNode *recv = ce->as.member_expr.object;
                        if (mfn->as.func.param_count > 0 && mfn->as.func.params[0].type == TYPE_REF &&
                            ot != TYPE_REF && ot != TYPE_PTR) {
                            bool need_mut = mfn->as.func.params[0].type_desc &&
                                            mfn->as.func.params[0].type_desc->is_mut;
                            bool is_loc = false;
                            int orig_p = -1;
                            const char *orig_lt = NULL;
                            check_borrow_target(a, recv, need_mut, node->line, node->column,
                                                &is_loc, &orig_p, &orig_lt);
                            ASTNode *borrow_node = ast_new(AST_UNARY_OP, recv->line, recv->column);
                            borrow_node->as.unary.op = TOKEN_AMPERSAND;
                            borrow_node->as.unary.operand = recv;
                            borrow_node->as.unary.is_mut_ref = need_mut;
                            borrow_node->as.unary.is_raw_addr = false;
                            borrow_node->is_local_borrow = is_loc;
                            borrow_node->borrow_origin_param = orig_p;
                            borrow_node->borrow_lifetime = orig_lt ? ak_strdup(orig_lt) : NULL;
                            TypeDesc *rtd = typedesc_new(TYPE_REF);
                            rtd->is_mut = need_mut;
                            rtd->inner = typedesc_clone(recv->inferred_type_desc);
                            set_node_type_from_td(borrow_node, rtd);
                            typedesc_free(rtd);
                            recv = borrow_node;
                        }
                        /* Prepend receiver as args[0] */
                        size_t old_cnt = node->as.call.arg_count;
                        ASTNode **new_args = (ASTNode **)ak_malloc((old_cnt + 1) * sizeof(ASTNode *));
                        new_args[0] = recv;
                        ce->as.member_expr.object = NULL;
                        for (size_t i = 0; i < old_cnt; i++) new_args[i + 1] = node->as.call.args[i];
                        free(node->as.call.args);
                        node->as.call.args = new_args;
                        node->as.call.arg_count = old_cnt + 1;
                        node->as.call.is_method_call = true;
                        free(node->as.call.resolved_callee);
                        node->as.call.resolved_callee = full;

                        for (size_t i = 1; i < node->as.call.arg_count; i++) {
                            const TypeDesc *exp = i < mfn->as.func.param_count ? mfn->as.func.params[i].type_desc : NULL;
                            analyze_expr_ex(a, node->as.call.args[i], exp, NULL);
                        }
                        fill_default_args(a, node, mfn);
                        if (mfn->as.func.param_count != node->as.call.arg_count) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Method '%s' expects %zu arguments, got %zu",
                                     mname, mfn->as.func.param_count - 1, node->as.call.arg_count - 1);
                        } else {
                            for (size_t i = 0; i < mfn->as.func.param_count; i++) {
                                if (!td_compatible(mfn->as.func.params[i].type_desc,
                                                   node->as.call.args[i]->inferred_type_desc,
                                                   node->as.call.args[i]->is_untyped_lit)) {
                                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                             "Argument #%zu type mismatch in method '%s'", i, mname);
                                } else {
                                    maybe_move_expr(a, node->as.call.args[i]);
                                }
                            }
                        }
                        free(peeled_sname);
                        free(obj_sname);
                        TypeDesc *rtd = td_from_node_decl(mfn->as.func.return_type, mfn->as.func.return_struct_name,
                                                          mfn->as.func.return_type_desc);
                        if (mfn->as.func.is_async) {
                            node->as.call.is_async_call = true;
                            TypeDesc *ftd = typedesc_new(TYPE_FUTURE);
                            ftd->inner = rtd;
                            set_node_type_from_td(node, ftd);
                            typedesc_free(ftd);
                        } else {
                            set_node_type_from_td(node, rtd);
                            typedesc_free(rtd);
                        }
                        check_and_propagate_call_lifetimes(a, node, mfn);
                        if (out_struct_name && node->inferred_struct_name) {
                            *out_struct_name = ak_strdup(node->inferred_struct_name);
                        }
                        return node->inferred_type;
                    }
                    free(full);
                    if (peeled_sname) {
                        free(obj_sname);
                        obj_sname = peeled_sname;
                        ot = base_td ? base_td->kind : ot;
                        otd = base_td;
                    }

                    /* Built-in Option<T> & Result<T, E> helper methods */
                    if (ot == TYPE_ENUM && otd && otd->name &&
                        (strcmp(otd->name, "Option") == 0 || strcmp(otd->name, "Result") == 0)) {
                        bool is_opt = (strcmp(otd->name, "Option") == 0);
                        TypeDesc *inner_t = (otd->param_count > 0) ? otd->params[0] : NULL;
                        if ((is_opt && (strcmp(mname, "is_some") == 0 || strcmp(mname, "is_none") == 0)) ||
                            (!is_opt && (strcmp(mname, "is_ok") == 0 || strcmp(mname, "is_err") == 0))) {
                            if (node->as.call.arg_count != 0) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Method '%s' takes 0 arguments", mname);
                            }
                            node->as.call.resolved_callee = ak_strdup(
                                strcmp(mname, "is_some") == 0 ? "__ak_opt_is_some"
                                : strcmp(mname, "is_none") == 0 ? "__ak_opt_is_none"
                                : strcmp(mname, "is_ok") == 0 ? "__ak_res_is_ok" : "__ak_res_is_err");
                            free(obj_sname);
                            set_node_simple_type(node, TYPE_BOOL, NULL);
                            return TYPE_BOOL;
                        }
                        if (strcmp(mname, "unwrap") == 0) {
                            if (node->as.call.arg_count != 0) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Method 'unwrap' takes 0 arguments");
                            }
                            node->as.call.resolved_callee = ak_strdup("__ak_opt_unwrap");
                            free(obj_sname);
                            set_node_type_from_td(node, inner_t);
                            if (out_struct_name && node->inferred_struct_name) {
                                *out_struct_name = ak_strdup(node->inferred_struct_name);
                            }
                            return inner_t ? inner_t->kind : TYPE_I64;
                        }
                        if (strcmp(mname, "unwrap_or") == 0) {
                            if (node->as.call.arg_count != 1) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Method 'unwrap_or' expects 1 argument");
                            } else {
                                analyze_expr_ex(a, node->as.call.args[0], inner_t, NULL);
                                if (inner_t && !td_compatible(inner_t, node->as.call.args[0]->inferred_type_desc,
                                                              node->as.call.args[0]->is_untyped_lit)) {
                                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                             "Argument to 'unwrap_or' does not match inner type");
                                }
                            }
                            node->as.call.resolved_callee = ak_strdup("__ak_opt_unwrap_or");
                            free(obj_sname);
                            set_node_type_from_td(node, inner_t);
                            if (out_struct_name && node->inferred_struct_name) {
                                *out_struct_name = ak_strdup(node->inferred_struct_name);
                            }
                            return inner_t ? inner_t->kind : TYPE_I64;
                        }
                    }

                    /* Struct field holding a TYPE_FN closure? */
                    if (ot == TYPE_STRUCT && obj_sname) {
                        const ASTNode *st = semantic_find_struct(a->ctx, obj_sname);
                        const ASTStructField *sf = st ? semantic_struct_field(st, mname, NULL) : NULL;
                        if (sf && sf->type_desc && sf->type_desc->kind == TYPE_FN) {
                            free(obj_sname);
                            set_node_type_from_td(ce, sf->type_desc);
                            node->as.call.is_indirect_fn = true;
                            for (size_t i = 0; i < node->as.call.arg_count; i++) {
                                const TypeDesc *pexp = i < sf->type_desc->param_count ? sf->type_desc->params[i] : NULL;
                                analyze_expr_ex(a, node->as.call.args[i], pexp, NULL);
                                maybe_move_expr(a, node->as.call.args[i]);
                            }
                            set_node_type_from_td(node, sf->type_desc->inner);
                            return node->inferred_type;
                        }
                    }
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Undeclared method '%s' on type '%s'", mname, type_prefix);
                    free(obj_sname);
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }

                /* Arbitrary callable expression: (fn_expr)(args) */
                DataType ft = analyze_expr(a, ce, NULL);
                const TypeDesc *ftd = ce->inferred_type_desc;
                if (ft != TYPE_FN || !ftd) {
                    if (ft != TYPE_ERROR) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Called expression is not a function");
                    }
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                node->as.call.is_indirect_fn = true;
                for (size_t i = 0; i < node->as.call.arg_count; i++) {
                    const TypeDesc *pexp = i < ftd->param_count ? ftd->params[i] : NULL;
                    analyze_expr_ex(a, node->as.call.args[i], pexp, NULL);
                }
                if (node->as.call.arg_count != ftd->param_count) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Function value expects %zu arguments, got %zu",
                             ftd->param_count, node->as.call.arg_count);
                } else {
                    for (size_t i = 0; i < ftd->param_count; i++) {
                        if (!td_compatible(ftd->params[i], node->as.call.args[i]->inferred_type_desc,
                                           node->as.call.args[i]->is_untyped_lit)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Argument #%zu type mismatch in indirect call", i + 1);
                        } else {
                            maybe_move_expr(a, node->as.call.args[i]);
                        }
                    }
                }
                set_node_type_from_td(node, ftd->inner);
                return node->inferred_type;
            }

            /* Case B: Direct named callee `c(args)` */
            const char *callee = node->as.call.callee ? node->as.call.callee : "";

            /* Compile-time layout intrinsics: sizeof<T>(), alignof<T>() */
            if (node->as.call.arg_count == 0 && node->as.call.type_arg_count == 1 &&
                (strcmp(callee, "sizeof") == 0 || strcmp(callee, "መጠን") == 0 ||
                 strcmp(callee, "alignof") == 0 || strcmp(callee, "አሰላለፍ") == 0)) {
                size_t sz = 0, al = 1;
                semantic_type_layout(a->ctx, node->as.call.type_args[0], &sz, &al);
                bool is_al = (strcmp(callee, "alignof") == 0 || strcmp(callee, "አሰላለፍ") == 0);
                int64_t val = (int64_t)(is_al ? al : sz);
                DataType dt = (expected_td && datatype_is_int(expected_td->kind)) ? expected_td->kind : TYPE_I64;
                fold_call_to_const_int_or_bool(node, val, dt);
                set_node_simple_type(node, dt, NULL);
                node->is_untyped_lit = true;
                return dt;
            }

            /* Check local/captured closure variable before builtins/global funcs */
            Symbol *csym = lookup_and_capture(a, callee);
            if (csym && csym->type == TYPE_FN && csym->type_desc) {
                node->as.call.is_indirect_fn = true;
                const TypeDesc *ftd = csym->type_desc;
                for (size_t i = 0; i < node->as.call.arg_count; i++) {
                    const TypeDesc *pexp = i < ftd->param_count ? ftd->params[i] : NULL;
                    analyze_expr_ex(a, node->as.call.args[i], pexp, NULL);
                }
                if (node->as.call.arg_count != ftd->param_count) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Closure '%s' expects %zu arguments, got %zu",
                             callee, ftd->param_count, node->as.call.arg_count);
                } else {
                    for (size_t i = 0; i < ftd->param_count; i++) {
                        if (!td_compatible(ftd->params[i], node->as.call.args[i]->inferred_type_desc,
                                           node->as.call.args[i]->is_untyped_lit)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Argument #%zu type mismatch calling '%s'", i + 1, callee);
                        } else {
                            maybe_move_expr(a, node->as.call.args[i]);
                        }
                    }
                }
                set_node_type_from_td(node, ftd->inner);
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return node->inferred_type;
            }

            /* Bare-metal & volatile/MMIO/CPU builtins */
            DataType bm_ret = TYPE_VOID;
            int bm_argc = 0;
            BMArgKind bm_args[3] = {BM_ARG_ANY, BM_ARG_ANY, BM_ARG_ANY};
            if (is_baremetal_builtin(callee, &bm_ret, &bm_argc, bm_args)) {
                if (a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Call to bare-metal hardware builtin '%s' requires an 'unsafe' block", callee);
                }
                for (size_t i = 0; i < node->as.call.arg_count; i++) {
                    const TypeDesc *exp = NULL;
                    TypeDesc *tmp_td = NULL;
                    if ((int)i < bm_argc) {
                        if (bm_args[i] == BM_ARG_U8) tmp_td = typedesc_new(TYPE_U8);
                        else if (bm_args[i] == BM_ARG_U16) tmp_td = typedesc_new(TYPE_U16);
                        else if (bm_args[i] == BM_ARG_U32) tmp_td = typedesc_new(TYPE_U32);
                        else if (bm_args[i] == BM_ARG_U64) tmp_td = typedesc_new(TYPE_U64);
                        exp = tmp_td;
                    }
                    DataType at = analyze_expr_ex(a, node->as.call.args[i], exp, NULL);
                    if ((int)i < bm_argc && at != TYPE_ERROR) {
                        if (bm_args[i] == BM_ARG_PTR_OR_INT) {
                            if (at != TYPE_PTR && !datatype_is_int(at)) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Argument #%zu of '%s' expects a pointer or integer address", i + 1, callee);
                            }
                        } else if (tmp_td && !td_compatible(tmp_td, node->as.call.args[i]->inferred_type_desc,
                                                            node->as.call.args[i]->is_untyped_lit)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Argument #%zu type mismatch in '%s'", i + 1, callee);
                        }
                    }
                    typedesc_free(tmp_td);
                }
                if ((int)node->as.call.arg_count != bm_argc) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Builtin '%s' expects %d argument(s), got %zu",
                             callee, bm_argc, node->as.call.arg_count);
                }
                set_node_simple_type(node, bm_ret, NULL);
                return bm_ret;
            }

            /* Builtins */
            DataType bret = TYPE_VOID;
            int min_a = 0, max_a = 0;
            if (is_builtin_func(callee, &bret, &min_a, &max_a)) {
                if (a->opts.is_bare_metal && is_host_only_builtin(callee)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Host runtime builtin '%s' is not available on bare-metal target", callee);
                }
                for (size_t i = 0; i < node->as.call.arg_count; i++) {
                    analyze_expr(a, node->as.call.args[i], NULL);
                }
                int argc = (int)node->as.call.arg_count;
                if (argc < min_a || argc > max_a) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: '%s' ትክክለኛ የግቤት ብዛት የለውም", callee);
                }
                set_node_simple_type(node, bret, NULL);
                return bret;
            }

            /* Prelude Option/Result unqualified constructors: Some(x), Ok(x), Err(e) */
            if (!semantic_find_func(a->ctx, callee) && !find_func_template(a, callee) &&
                (strcmp(callee, "Some") == 0 || strcmp(callee, "Ok") == 0 || strcmp(callee, "Err") == 0)) {
                bool is_some = (strcmp(callee, "Some") == 0);
                bool is_ok = (strcmp(callee, "Ok") == 0);
                if (node->as.call.arg_count != 1) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "'%s' expects 1 argument", callee);
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                if (is_some) {
                    const TypeDesc *exp_inner =
                        (node->as.call.type_arg_count == 1) ? node->as.call.type_args[0]
                        : (expected_td && expected_td->kind == TYPE_ENUM && expected_td->name &&
                           strcmp(expected_td->name, "Option") == 0 && expected_td->param_count == 1)
                              ? expected_td->params[0] : NULL;
                    analyze_expr_ex(a, node->as.call.args[0], exp_inner, NULL);
                    maybe_move_expr(a, node->as.call.args[0]);
                    merge_borrow_meta(node, node->as.call.args[0]);
                    TypeDesc *t_arg = exp_inner ? typedesc_clone(exp_inner)
                                                : typedesc_clone(node->as.call.args[0]->inferred_type_desc);
                    char *m = ensure_mono_enum(a, "Option", &t_arg, 1, node->line, node->column);
                    TypeDesc *opt_td = typedesc_named(TYPE_ENUM, "Option");
                    opt_td->param_count = 1;
                    opt_td->params = (TypeDesc **)ak_malloc(sizeof(TypeDesc *));
                    opt_td->params[0] = t_arg;
                    node->is_enum_variant = true;
                    node->resolved_variant_idx = 0;
                    set_node_type_from_td(node, opt_td);
                    free(node->inferred_struct_name);
                    node->inferred_struct_name = m;
                    typedesc_free(opt_td);
                    if (out_struct_name) *out_struct_name = ak_strdup(node->inferred_struct_name);
                    return TYPE_ENUM;
                } else {
                    const TypeDesc *exp_t = NULL, *exp_e = NULL;
                    if (expected_td && expected_td->kind == TYPE_ENUM && expected_td->name &&
                        strcmp(expected_td->name, "Result") == 0 && expected_td->param_count == 2) {
                        exp_t = expected_td->params[0];
                        exp_e = expected_td->params[1];
                    } else if (node->as.call.type_arg_count == 2) {
                        exp_t = node->as.call.type_args[0];
                        exp_e = node->as.call.type_args[1];
                    }
                    analyze_expr_ex(a, node->as.call.args[0], is_ok ? exp_t : exp_e, NULL);
                    maybe_move_expr(a, node->as.call.args[0]);
                    merge_borrow_meta(node, node->as.call.args[0]);
                    TypeDesc *t_td = is_ok
                        ? typedesc_clone(exp_t ? exp_t : node->as.call.args[0]->inferred_type_desc)
                        : (exp_t ? typedesc_clone(exp_t) : typedesc_new(TYPE_I64));
                    TypeDesc *e_td = is_ok
                        ? (exp_e ? typedesc_clone(exp_e) : typedesc_new(TYPE_STRING))
                        : typedesc_clone(exp_e ? exp_e : node->as.call.args[0]->inferred_type_desc);
                    TypeDesc *pair[2] = {t_td, e_td};
                    char *m = ensure_mono_enum(a, "Result", pair, 2, node->line, node->column);
                    TypeDesc *res_td = typedesc_named(TYPE_ENUM, "Result");
                    res_td->param_count = 2;
                    res_td->params = (TypeDesc **)ak_malloc(2 * sizeof(TypeDesc *));
                    res_td->params[0] = t_td;
                    res_td->params[1] = e_td;
                    node->is_enum_variant = true;
                    node->resolved_variant_idx = is_ok ? 0 : 1;
                    set_node_type_from_td(node, res_td);
                    free(node->inferred_struct_name);
                    node->inferred_struct_name = m;
                    typedesc_free(res_td);
                    if (out_struct_name) *out_struct_name = ak_strdup(node->inferred_struct_name);
                    return TYPE_ENUM;
                }
            }

            /* Generic function template? */
            const ASTNode *ftmpl = find_func_template(a, callee);
            if (ftmpl && (node->as.call.type_arg_count > 0 || !semantic_find_func(a->ctx, callee))) {
                if (!is_module_accessible(a, ftmpl->source_module_id, ftmpl->is_pub, ftmpl->is_private)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Function '%s' is private to its module", callee);
                }
                for (size_t i = 0; i < node->as.call.arg_count; i++) {
                    analyze_expr(a, node->as.call.args[i], NULL);
                }
                size_t tp_cnt = ftmpl->as.func.type_param_count;
                TypeDesc **targs = (TypeDesc **)ak_calloc(tp_cnt, sizeof(TypeDesc *));
                if (node->as.call.type_arg_count > 0) {
                    if (node->as.call.type_arg_count != tp_cnt) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Generic function '%s' expects %zu type argument(s), got %zu",
                                 callee, tp_cnt, node->as.call.type_arg_count);
                        free(targs);
                        set_node_simple_type(node, TYPE_ERROR, NULL);
                        return TYPE_ERROR;
                    }
                    for (size_t i = 0; i < tp_cnt; i++) targs[i] = typedesc_clone(node->as.call.type_args[i]);
                } else {
                    for (size_t i = 0; i < node->as.call.arg_count && i < ftmpl->as.func.param_count; i++) {
                        unify_td(ftmpl->as.func.params[i].type_desc,
                                 node->as.call.args[i]->inferred_type_desc,
                                 ftmpl->as.func.type_params, tp_cnt, targs);
                    }
                    if (expected_td && ftmpl->as.func.return_type_desc) {
                        unify_td(ftmpl->as.func.return_type_desc, expected_td,
                                 ftmpl->as.func.type_params, tp_cnt, targs);
                    }
                    for (size_t i = 0; i < tp_cnt; i++) {
                        if (!targs[i]) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Could not infer type argument '%s' for generic function '%s'",
                                     ftmpl->as.func.type_params[i], callee);
                            for (size_t j = 0; j < tp_cnt; j++) typedesc_free(targs[j]);
                            free(targs);
                            set_node_simple_type(node, TYPE_ERROR, NULL);
                            return TYPE_ERROR;
                        }
                    }
                }
                const ASTNode *inst = ensure_mono_func(a, ftmpl, targs, tp_cnt, node->line, node->column);
                for (size_t i = 0; i < tp_cnt; i++) typedesc_free(targs[i]);
                free(targs);
                if ((inst->as.func.is_unsafe || inst->as.func.is_extern) && a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Call to unsafe function '%s' requires an 'unsafe' block", callee);
                }
                fill_default_args(a, node, inst);
                if (inst->as.func.param_count != node->as.call.arg_count) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Function '%s' expects %zu arguments, got %zu",
                             callee, inst->as.func.param_count, node->as.call.arg_count);
                } else {
                    for (size_t i = 0; i < inst->as.func.param_count; i++) {
                        if (!td_compatible(inst->as.func.params[i].type_desc,
                                           node->as.call.args[i]->inferred_type_desc,
                                           node->as.call.args[i]->is_untyped_lit)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Argument #%zu type mismatch in '%s'", i + 1, callee);
                        } else {
                            maybe_move_expr(a, node->as.call.args[i]);
                        }
                    }
                }
                free(node->as.call.resolved_callee);
                node->as.call.resolved_callee = ak_strdup(inst->as.func.name);
                TypeDesc *rtd = td_from_node_decl(inst->as.func.return_type, inst->as.func.return_struct_name,
                                                  inst->as.func.return_type_desc);
                if (inst->as.func.is_async) {
                    node->as.call.is_async_call = true;
                    TypeDesc *ftd = typedesc_new(TYPE_FUTURE);
                    ftd->inner = rtd;
                    set_node_type_from_td(node, ftd);
                    typedesc_free(ftd);
                } else {
                    set_node_type_from_td(node, rtd);
                    typedesc_free(rtd);
                }
                check_and_propagate_call_lifetimes(a, node, inst);
                if (out_struct_name && node->inferred_struct_name) {
                    *out_struct_name = ak_strdup(node->inferred_struct_name);
                }
                return node->inferred_type;
            }

            /* Concrete functions (possibly overloaded) */
            const ASTNode **cands = NULL;
            size_t cand_cnt = 0;
            for (size_t i = 0; i < a->ctx->function_count; i++) {
                const ASTNode *f = a->ctx->functions[i];
                if (strcmp(f->as.func.name, callee) == 0) {
                    cands = (const ASTNode **)ak_realloc(cands, (cand_cnt + 1) * sizeof(ASTNode *));
                    cands[cand_cnt++] = f;
                }
            }
            if (cand_cnt == 0) {
                const ASTNode *xfn = semantic_find_extern(a->ctx, callee);
                if (xfn) {
                    for (size_t i = 0; i < node->as.call.arg_count; i++) {
                        const TypeDesc *exp = (i < xfn->as.func.param_count)
                                                  ? xfn->as.func.params[i].type_desc : NULL;
                        analyze_expr_ex(a, node->as.call.args[i], exp, NULL);
                    }
                    if (a->unsafe_depth == 0) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Call to extern function '%s' requires an 'unsafe' block", callee);
                    }
                    bool argc_ok = xfn->as.func.is_variadic
                                       ? (node->as.call.arg_count >= xfn->as.func.param_count)
                                       : (node->as.call.arg_count == xfn->as.func.param_count);
                    if (!argc_ok) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Extern function '%s' expects %s%zu arguments, got %zu",
                                 callee, xfn->as.func.is_variadic ? "at least " : "",
                                 xfn->as.func.param_count, node->as.call.arg_count);
                    } else {
                        for (size_t i = 0; i < xfn->as.func.param_count; i++) {
                            const TypeDesc *pt = xfn->as.func.params[i].type_desc;
                            const TypeDesc *at = node->as.call.args[i]->inferred_type_desc;
                            bool str_to_u8 = (at && at->kind == TYPE_STRING &&
                                              pt && pt->kind == TYPE_PTR && pt->inner &&
                                              (pt->inner->kind == TYPE_U8 || pt->inner->kind == TYPE_I8 || pt->inner->kind == TYPE_VOID));
                            if (!str_to_u8 && !td_compatible(pt, at, node->as.call.args[i]->is_untyped_lit)) {
                                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                         "Argument #%zu type mismatch in extern call '%s'", i + 1, callee);
                            }
                        }
                    }
                    free(node->as.call.resolved_callee);
                    node->as.call.resolved_callee = ak_strdup(xfn->as.func.name);
                    TypeDesc *rtd = td_from_node_decl(xfn->as.func.return_type,
                                                      xfn->as.func.return_struct_name,
                                                      xfn->as.func.return_type_desc);
                    set_node_type_from_td(node, rtd);
                    typedesc_free(rtd);
                    if (out_struct_name && node->inferred_struct_name) {
                        *out_struct_name = ak_strdup(node->inferred_struct_name);
                    }
                    return node->inferred_type;
                }
                for (size_t i = 0; i < node->as.call.arg_count; i++) analyze_expr(a, node->as.call.args[i], NULL);
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: ያልታወቀ ተግባር '%s' (Undeclared function '%s')", callee, callee);
                set_node_simple_type(node, TYPE_ERROR, NULL);
                return TYPE_ERROR;
            }

            const ASTNode *single = (cand_cnt == 1) ? cands[0] : NULL;
            for (size_t i = 0; i < node->as.call.arg_count; i++) {
                const TypeDesc *exp = (single && i < single->as.func.param_count)
                                          ? single->as.func.params[i].type_desc : NULL;
                analyze_expr_ex(a, node->as.call.args[i], exp, NULL);
            }

            const ASTNode *chosen = NULL;
            if (cand_cnt == 1) {
                chosen = cands[0];
                fill_default_args(a, node, chosen);
                if (chosen->as.func.param_count != node->as.call.arg_count) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: ተግባር '%s' %zu ግቤቶችን ይፈልጋል፣ ግን %zu ተሰጥቷል",
                             callee, chosen->as.func.param_count, node->as.call.arg_count);
                } else {
                    for (size_t i = 0; i < chosen->as.func.param_count; i++) {
                        if (!td_compatible(chosen->as.func.params[i].type_desc,
                                           node->as.call.args[i]->inferred_type_desc,
                                           node->as.call.args[i]->is_untyped_lit)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "ስህተት: በተግባር '%s' ግቤት #%zu ላይ የአይነት አለመመሳሰል",
                                     callee, i + 1);
                        } else {
                            maybe_move_expr(a, node->as.call.args[i]);
                        }
                    }
                }
            } else {
                for (size_t c = 0; c < cand_cnt; c++) {
                    if (call_matches_candidate(cands[c], node->as.call.args, node->as.call.arg_count, false)) {
                        chosen = cands[c];
                        break;
                    }
                }
                if (!chosen) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "No overload of '%s' matches provided arguments", callee);
                    free(cands);
                    set_node_simple_type(node, TYPE_ERROR, NULL);
                    return TYPE_ERROR;
                }
                fill_default_args(a, node, chosen);
                for (size_t i = 0; i < chosen->as.func.param_count && i < node->as.call.arg_count; i++) {
                    maybe_move_expr(a, node->as.call.args[i]);
                }
            }
            free(cands);

            if (!is_module_accessible(a, chosen->source_module_id, chosen->is_pub, chosen->is_private)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Function '%s' is private to its module", callee);
            }
            if ((chosen->as.func.is_unsafe || chosen->as.func.is_extern) && a->unsafe_depth == 0) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Call to unsafe function '%s' requires an 'unsafe' block", callee);
            }

            const char *resolved = chosen->as.func.mangled_override
                                       ? chosen->as.func.mangled_override : chosen->as.func.name;
            free(node->as.call.resolved_callee);
            node->as.call.resolved_callee = ak_strdup(resolved);

            TypeDesc *rtd = td_from_node_decl(chosen->as.func.return_type, chosen->as.func.return_struct_name,
                                              chosen->as.func.return_type_desc);
            if (chosen->as.func.is_async) {
                node->as.call.is_async_call = true;
                TypeDesc *ftd = typedesc_new(TYPE_FUTURE);
                ftd->inner = rtd;
                set_node_type_from_td(node, ftd);
                typedesc_free(ftd);
            } else {
                set_node_type_from_td(node, rtd);
                typedesc_free(rtd);
            }
            check_and_propagate_call_lifetimes(a, node, chosen);
            if (out_struct_name && node->inferred_struct_name) {
                *out_struct_name = ak_strdup(node->inferred_struct_name);
            }

            /* Compile-time evaluation of `const func` calls */
            if (chosen->as.func.is_const && !chosen->as.func.is_async &&
                (datatype_is_int(node->inferred_type) || node->inferred_type == TYPE_BOOL)) {
                int64_t cv = 0;
                if (try_const_eval(a, node, &cv)) {
                    DataType dt = node->inferred_type;
                    fold_call_to_const_int_or_bool(node, cv, dt);
                    return dt;
                }
            }
            return node->inferred_type;
        }

        case AST_ASM: {
            if (a->unsafe_depth == 0) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Inline assembly 'asm(...)' requires an 'unsafe' block");
            }
            bool asm_div = false;
            char bad_tok[64] = {0};
            if (!validate_inline_asm(node->as.inline_asm.code, &asm_div, bad_tok, sizeof(bad_tok))) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Unsupported inline assembly instruction '%s'", bad_tok);
            }
            DataType rdt = asm_div ? TYPE_NEVER : TYPE_VOID;
            set_node_simple_type(node, rdt, NULL);
            return rdt;
        }

        default:
            set_node_simple_type(node, TYPE_VOID, NULL);
            return TYPE_VOID;
    }
}

static void analyze_stmt(Analyzer *a, ASTNode *node) {
    if (!node) return;
    switch (node->kind) {
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK: {
            Scope *prev = a->scope;
            bool is_unsafe = (node->kind == AST_UNSAFE_BLOCK);
            a->scope = scope_create(prev, is_unsafe ? "unsafe" : "block");
            if (is_unsafe) a->unsafe_depth++;
            bool terminated = false;
            bool warned_unreach = false;
            for (size_t i = 0; i < node->as.block.stmt_count; i++) {
                ASTNode *st = node->as.block.statements[i];
                if (terminated && !warned_unreach) {
                    diag_add(a->diags, DIAG_WARNING, STAGE_SEMANTIC, st->line, st->column,
                             "ማስጠንቀቂያ: የማይደረስበት ኮድ (Unreachable code)");
                    warned_unreach = true;
                }
                analyze_stmt(a, st);
                scope_release_borrows(a->scope, true);
                if (st->kind == AST_RETURN || st->kind == AST_BREAK || st->kind == AST_CONTINUE) {
                    terminated = true;
                }
            }
            if (is_unsafe) a->unsafe_depth--;
            scope_free(a->scope);
            a->scope = prev;
            break;
        }

        case AST_VAR_DECL: {
            /* Tuple destructuring declaration: let (a, b) = expr */
            if (node->as.var_decl.tuple_name_count > 0) {
                if (!node->as.var_decl.init) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Tuple destructuring requires an initializer expression");
                    break;
                }
                DataType it = analyze_expr(a, node->as.var_decl.init, NULL);
                const TypeDesc *itd = node->as.var_decl.init->inferred_type_desc;
                if (it != TYPE_TUPLE || !itd || itd->param_count != node->as.var_decl.tuple_name_count) {
                    if (it != TYPE_ERROR) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Tuple destructuring arity or type mismatch");
                    }
                    break;
                }
                set_node_type_from_td(node, itd);
                for (size_t i = 0; i < node->as.var_decl.tuple_name_count; i++) {
                    const char *tname = node->as.var_decl.tuple_names[i];
                    if (scope_lookup_local(a->scope, tname)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Variable '%s' already declared", tname);
                        continue;
                    }
                    const TypeDesc *etd = itd->params[i];
                    Symbol sym = {0};
                    sym.name = (char *)tname;
                    sym.type = etd->kind;
                    sym.struct_name = (etd->kind == TYPE_STRUCT || etd->kind == TYPE_ENUM)
                                          ? typedesc_mangle(etd) : NULL;
                    sym.type_desc = (TypeDesc *)etd;
                    sym.is_mutable = node->as.var_decl.is_mutable;
                    sym.is_initialized = true;
                    sym.origin_param = -1;
                    sym.loop_depth_decl = a->loop_depth;
                    sym.line = node->line;
                    scope_insert(a->scope, &sym);
                    free(sym.struct_name);
                }
                maybe_move_expr(a, node->as.var_decl.init);
                break;
            }

            if (scope_lookup_local(a->scope, node->as.var_decl.name)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: ተለዋዋጭ '%s' እንደገና ተደንግጓል (Variable '%s' already declared)",
                         node->as.var_decl.name, node->as.var_decl.name);
                break;
            }
            if (node->as.var_decl.has_declared_type && node->as.var_decl.declared_type_desc) {
                normalize_td_rec(a, node->as.var_decl.declared_type_desc, NULL, 0, node->line, node->column);
                if (a->current_fn) {
                    validate_td_lifetimes(a, node->as.var_decl.declared_type_desc,
                                          a->current_fn->as.func.lifetime_params,
                                          a->current_fn->as.func.lifetime_param_count,
                                          node->line, node->column);
                }
                node->as.var_decl.declared_type = node->as.var_decl.declared_type_desc->kind;
                free(node->as.var_decl.declared_struct_name);
                node->as.var_decl.declared_struct_name =
                    (node->as.var_decl.declared_type_desc->kind == TYPE_STRUCT ||
                     node->as.var_decl.declared_type_desc->kind == TYPE_ENUM)
                        ? typedesc_mangle(node->as.var_decl.declared_type_desc) : NULL;
            }

            TypeDesc *decl_td = node->as.var_decl.has_declared_type
                                    ? td_from_node_decl(node->as.var_decl.declared_type,
                                                        node->as.var_decl.declared_struct_name,
                                                        node->as.var_decl.declared_type_desc)
                                    : NULL;
            bool has_init = (node->as.var_decl.init != NULL);
            if (has_init) {
                char *init_sname = NULL;
                DataType init_t = analyze_expr_ex(a, node->as.var_decl.init, decl_td, &init_sname);
                if (node->as.var_decl.has_declared_type) {
                    if (!td_compatible(decl_td, node->as.var_decl.init->inferred_type_desc,
                                       node->as.var_decl.init->is_untyped_lit)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "ስህተት: የአይነት አለመመሳሰል ተለዋዋጭ '%s' ሲደነገግ (Expected %s, got %s)",
                                 node->as.var_decl.name, datatype_name(decl_td->kind), datatype_name(init_t));
                    } else if (decl_td->lifetime) {
                        if (lt_is_static(decl_td->lifetime) && node->as.var_decl.init->is_local_borrow) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Cannot initialize 'static reference '%s' with local borrow",
                                     node->as.var_decl.name);
                        } else if (node->as.var_decl.init->borrow_lifetime &&
                                   !lifetimes_compatible(decl_td->lifetime, node->as.var_decl.init->borrow_lifetime)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Lifetime mismatch initializing '%s': expected '%s', got '%s'",
                                     node->as.var_decl.name, decl_td->lifetime, node->as.var_decl.init->borrow_lifetime);
                        }
                    }
                } else if (init_t != TYPE_VOID && init_t != TYPE_ERROR) {
                    typedesc_free(decl_td);
                    decl_td = typedesc_clone(node->as.var_decl.init->inferred_type_desc);
                    if (!decl_td) decl_td = typedesc_named(init_t, init_sname);
                }
                maybe_move_expr(a, node->as.var_decl.init);
                free(init_sname);
            }
            if (!decl_td) decl_td = typedesc_new(TYPE_I64);

            Symbol sym = {0};
            sym.name = node->as.var_decl.name;
            sym.type = decl_td->kind;
            sym.struct_name = (decl_td->kind == TYPE_STRUCT || decl_td->kind == TYPE_ENUM || decl_td->kind == TYPE_FN)
                                  ? (node->as.var_decl.init && node->as.var_decl.init->inferred_struct_name
                                         ? ak_strdup(node->as.var_decl.init->inferred_struct_name)
                                         : typedesc_mangle(decl_td))
                                  : NULL;
            sym.type_desc = decl_td;
            sym.is_mutable = node->as.var_decl.is_mutable;
            sym.is_initialized = has_init;
            sym.origin_param = has_init ? node->as.var_decl.init->borrow_origin_param : -1;
            sym.loop_depth_decl = a->loop_depth;
            sym.is_known_null = has_init && decl_td->kind == TYPE_PTR && expr_is_known_null(a, node->as.var_decl.init);
            if (decl_td->lifetime) {
                sym.lifetime = (char *)decl_td->lifetime;
            } else if (has_init && node->as.var_decl.init->borrow_lifetime) {
                sym.lifetime = node->as.var_decl.init->borrow_lifetime;
            }
            if (decl_td->kind == TYPE_REF || (has_init && node->as.var_decl.init->is_local_borrow)) {
                scope_promote_temp_borrows(a->scope, a->scope);
                sym.borrowed_from_local = has_init && node->as.var_decl.init->is_local_borrow;
            }
            scope_release_borrows(a->scope, true);
            sym.line = node->line;
            if (!a->in_function) {
                sym.is_module_global = true;
                sym.is_pub = node->is_pub;
                sym.is_private = node->is_private;
                sym.source_module_id = node->source_module_id;
            }
            if (!node->as.var_decl.is_mutable && has_init && datatype_is_int(decl_td->kind)) {
                int64_t cv = 0;
                if (try_const_eval(a, node->as.var_decl.init, &cv)) {
                    sym.is_const_val = true;
                    sym.const_int_val = cv;
                }
            }
            if (node->as.var_decl.section_name && node->as.var_decl.section_name[0] == '\0') {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "@section name cannot be empty");
            }
            if (a->in_function &&
                (node->as.var_decl.section_name || node->as.var_decl.is_no_mangle ||
                 node->as.var_decl.align_bytes > 0)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "@section/@no_mangle/@align on variables are only valid at module top level");
            }
            scope_insert(a->scope, &sym);
            set_node_type_from_td(node, decl_td);
            free(sym.struct_name);
            typedesc_free(decl_td);
            break;
        }

        case AST_ASSIGN: {
            if (node->as.assign.target_kind == ASSIGN_TARGET_VAR) {
                Scope *def_sc = NULL;
                Symbol *sym = scope_lookup_with_scope(a->scope, node->as.assign.var_name, &def_sc);
                (void)lookup_and_capture(a, node->as.assign.var_name);
                if (!sym) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: ያልታወቀ ተለዋዋጭ '%s' በዋጋ ምደባ ላይ (Undeclared variable '%s')",
                             node->as.assign.var_name, node->as.assign.var_name);
                    break;
                }
                if (!sym->is_mutable) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: ቋሚ '%s' ሊቀየር አይችልም (Cannot reassign const '%s')",
                             node->as.assign.var_name, node->as.assign.var_name);
                }
                if (node->as.assign.op == TOKEN_EQUAL && (sym->shared_borrows > 0 || sym->mut_borrowed)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot assign to '%s' while it is borrowed", node->as.assign.var_name);
                } else if (node->as.assign.op != TOKEN_EQUAL && sym->is_moved) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Use of moved value '%s'", node->as.assign.var_name);
                }
                analyze_expr_ex(a, node->as.assign.expr, sym->type_desc, NULL);
                if (!td_compatible(sym->type_desc, node->as.assign.expr->inferred_type_desc,
                                   node->as.assign.expr->is_untyped_lit)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: የአይነት አለመመሳሰል በምደባ ላይ ለ'%s'",
                             node->as.assign.var_name);
                } else {
                    if (sym->lifetime && node->as.assign.expr->borrow_lifetime &&
                        !lifetimes_compatible(sym->lifetime, node->as.assign.expr->borrow_lifetime)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Lifetime mismatch assigning to '%s': expected '%s', got '%s'",
                                 node->as.assign.var_name, sym->lifetime, node->as.assign.expr->borrow_lifetime);
                    }
                    maybe_move_expr(a, node->as.assign.expr);
                }
                if (sym->type == TYPE_REF || node->as.assign.expr->is_local_borrow) {
                    bool dangling = false;
                    for (size_t b = 0; b < a->scope->borrow_count; b++) {
                        if (a->scope->borrows[b].is_temp &&
                            scope_is_strict_ancestor(def_sc, a->scope->borrows[b].target_scope)) {
                            dangling = true;
                            break;
                        }
                    }
                    if (dangling) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Borrowed value does not live long enough for '%s'",
                                 node->as.assign.var_name);
                    } else if (def_sc) {
                        scope_promote_temp_borrows(a->scope, def_sc);
                    }
                    sym->borrowed_from_local = node->as.assign.expr->is_local_borrow;
                    sym->origin_param = node->as.assign.expr->borrow_origin_param;
                    if (!sym->lifetime && node->as.assign.expr->borrow_lifetime) {
                        sym->lifetime = ak_strdup(node->as.assign.expr->borrow_lifetime);
                    }
                }
                if (node->as.assign.op == TOKEN_EQUAL) {
                    sym->is_moved = false;
                    sym->is_known_null = (sym->type == TYPE_PTR && expr_is_known_null(a, node->as.assign.expr));
                }
                sym->is_initialized = true;
            } else if (node->as.assign.target_kind == ASSIGN_TARGET_INDEX) {
                analyze_expr(a, node->as.assign.target_obj, NULL);
                DataType idx_t = analyze_expr(a, node->as.assign.target_index, NULL);
                if (!datatype_is_int(idx_t) && idx_t != TYPE_ERROR) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Array index in assignment must be an integer");
                }
                if (node->as.assign.target_obj->kind == AST_IDENTIFIER) {
                    Symbol *bsym = scope_lookup(a->scope, node->as.assign.target_obj->as.ident.name);
                    if (bsym && (bsym->shared_borrows > 0 || bsym->mut_borrowed)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot mutate element of '%s' while it is borrowed", bsym->name);
                    }
                }
                const TypeDesc *obj_td = node->as.assign.target_obj->inferred_type_desc;
                const TypeDesc *arr_td = obj_td;
                const TypeDesc *elem_exp = NULL;
                if (obj_td && obj_td->kind == TYPE_REF && obj_td->inner && obj_td->inner->kind == TYPE_ARRAY) {
                    if (!obj_td->is_mut) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot assign through immutable array reference");
                    }
                    arr_td = obj_td->inner;
                    elem_exp = arr_td->inner;
                } else if (obj_td && obj_td->kind == TYPE_PTR) {
                    if (a->unsafe_depth == 0) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Assigning through indexed raw pointer requires an 'unsafe' block");
                    }
                    if (expr_is_known_null(a, node->as.assign.target_obj)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Null pointer dereference detected in indexed assignment");
                    }
                    if (!obj_td->inner || obj_td->inner->kind == TYPE_VOID) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot assign through indexed '*void' pointer");
                    } else {
                        elem_exp = obj_td->inner;
                    }
                } else if (arr_td) {
                    elem_exp = arr_td->inner;
                }
                int64_t cidx = 0;
                if (arr_td && arr_td->kind != TYPE_PTR &&
                    try_const_eval(a, node->as.assign.target_index, &cidx)) {
                    if (cidx < 0) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Array index %lld cannot be negative", (long long)cidx);
                    } else if (arr_td->kind == TYPE_ARRAY && arr_td->array_len > 0 &&
                               (size_t)cidx >= arr_td->array_len) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Array index %lld out of bounds for fixed array of length %zu",
                                 (long long)cidx, arr_td->array_len);
                    }
                }
                analyze_expr_ex(a, node->as.assign.expr, elem_exp, NULL);
                if (elem_exp && !td_compatible(elem_exp, node->as.assign.expr->inferred_type_desc,
                                                 node->as.assign.expr->is_untyped_lit)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Type mismatch in indexed assignment");
                }
                maybe_move_expr(a, node->as.assign.expr);
            } else if (node->as.assign.target_kind == ASSIGN_TARGET_DEREF) {
                DataType tt = analyze_expr(a, node->as.assign.target_obj, NULL);
                if (tt == TYPE_PTR && a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Assigning through raw pointer requires an 'unsafe' block");
                } else if (tt != TYPE_PTR && tt != TYPE_REF && tt != TYPE_ERROR) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Dereference assignment target must be a pointer or reference");
                }
                if (tt == TYPE_PTR && expr_is_known_null(a, node->as.assign.target_obj)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Null pointer dereference detected in assignment");
                }
                const TypeDesc *ptd = node->as.assign.target_obj->inferred_type_desc;
                if (ptd && (tt == TYPE_PTR || tt == TYPE_REF) && !ptd->is_mut) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot assign through immutable %s", tt == TYPE_PTR ? "pointer" : "reference");
                }
                const TypeDesc *inner = ptd ? ptd->inner : NULL;
                analyze_expr_ex(a, node->as.assign.expr, inner, NULL);
                if (inner && !td_compatible(inner, node->as.assign.expr->inferred_type_desc,
                                            node->as.assign.expr->is_untyped_lit)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Type mismatch in dereference assignment");
                }
                maybe_move_expr(a, node->as.assign.expr);
            } else {
                char *sname = NULL;
                analyze_expr(a, node->as.assign.target_obj, &sname);
                if (node->as.assign.target_obj->kind == AST_IDENTIFIER) {
                    Symbol *bsym = scope_lookup(a->scope, node->as.assign.target_obj->as.ident.name);
                    if (bsym && (bsym->shared_borrows > 0 || bsym->mut_borrowed)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot mutate field of '%s' while it is borrowed", bsym->name);
                    }
                }
                const TypeDesc *obj_td = node->as.assign.target_obj->inferred_type_desc;
                bool peeled_ptr = false;
                bool peeled_immut = false;
                while (obj_td && (obj_td->kind == TYPE_REF || obj_td->kind == TYPE_PTR)) {
                    if (obj_td->kind == TYPE_PTR) peeled_ptr = true;
                    if (!obj_td->is_mut) peeled_immut = true;
                    obj_td = obj_td->inner;
                }
                if (peeled_ptr && a->unsafe_depth == 0) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Mutating field through raw pointer requires an 'unsafe' block");
                }
                if (peeled_ptr && expr_is_known_null(a, node->as.assign.target_obj)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Null pointer dereference detected in field assignment");
                }
                if (peeled_immut) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot mutate field through immutable reference or pointer");
                }
                if (obj_td && obj_td != node->as.assign.target_obj->inferred_type_desc &&
                    (obj_td->kind == TYPE_STRUCT || obj_td->kind == TYPE_ENUM)) {
                    free(sname);
                    sname = typedesc_mangle(obj_td);
                }
                const TypeDesc *ftd = NULL;
                if (sname) {
                    const ASTNode *st = semantic_find_struct(a->ctx, sname);
                    const ASTStructField *sf = st ? semantic_struct_field(st, node->as.assign.target_prop, NULL) : NULL;
                    if (st && !sf) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "ስህተት: መዋቅር '%s' '%s' የሚባል መስክ የለውም",
                                 st->as.struct_decl.name, node->as.assign.target_prop);
                    } else if (sf) {
                        if (!is_module_accessible(a, st->source_module_id, sf->is_pub, sf->is_private)) {
                            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                     "Field '%s' of struct '%s' is private",
                                     sf->name, st->as.struct_decl.name);
                        }
                        ftd = sf->type_desc;
                    }
                    free(sname);
                }
                analyze_expr_ex(a, node->as.assign.expr, ftd, NULL);
                if (ftd && !td_compatible(ftd, node->as.assign.expr->inferred_type_desc,
                                          node->as.assign.expr->is_untyped_lit)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Type mismatch in field assignment");
                }
                maybe_move_expr(a, node->as.assign.expr);
            }
            scope_release_borrows(a->scope, true);
            break;
        }

        case AST_RETURN: {
            if (node->as.ret.expr) {
                DataType rt = analyze_expr_ex(a, node->as.ret.expr, a->current_return_td, NULL);
                if (a->in_function && a->current_return_type == TYPE_VOID && rt != TYPE_VOID &&
                    a->current_return_td != NULL) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: ባዶ (void) ተግባር እሴት መመለስ አይችልም");
                } else if (a->in_function && a->current_return_type == TYPE_NEVER &&
                           rt != TYPE_NEVER && rt != TYPE_ERROR) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Function returning 'never' cannot return a value");
                } else if (a->in_function && a->current_return_td &&
                           !td_compatible(a->current_return_td, node->as.ret.expr->inferred_type_desc,
                                          node->as.ret.expr->is_untyped_lit)) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "ስህተት: የተመለሰው አይነት '%s' ከተግባሩ '%s' ጋር አይዛመድም (Return type mismatch)",
                             datatype_name(rt), datatype_name(a->current_return_type));
                }
                if (node->as.ret.expr->is_local_borrow) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "Cannot return reference to local variable");
                }
                if (a->current_return_td) {
                    const char *ret_lt = a->current_return_td->lifetime;
                    if (!ret_lt && a->current_return_td->lifetime_arg_count > 0 && a->current_return_td->lifetime_args) {
                        ret_lt = a->current_return_td->lifetime_args[0];
                    }
                    if (ret_lt && node->as.ret.expr->borrow_lifetime &&
                        !lifetimes_compatible(ret_lt, node->as.ret.expr->borrow_lifetime)) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Lifetime mismatch in return value: expected '%s', got '%s'",
                                 ret_lt, node->as.ret.expr->borrow_lifetime);
                    }
                }
                maybe_move_expr(a, node->as.ret.expr);
            } else if (a->in_function && a->current_return_type == TYPE_NEVER) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "Function returning 'never' cannot execute 'return'");
            }
            scope_release_borrows(a->scope, true);
            break;
        }

        case AST_DEFER:
            analyze_stmt(a, node->as.defer.statement);
            break;

        case AST_IF: {
            analyze_expr(a, node->as.if_stmt.condition, NULL);
            VarState *pre = NULL;
            size_t pre_cnt = 0;
            collect_fn_var_states(a->scope, &pre, &pre_cnt);

            Symbol *guarded = find_nonnull_guarded_var(a, node->as.if_stmt.condition);
            bool guarded_prev_null = guarded ? guarded->is_known_null : false;
            if (guarded) guarded->is_known_null = false;

            analyze_stmt(a, node->as.if_stmt.then_branch);

            bool *then_moved = pre_cnt > 0 ? (bool *)ak_malloc(pre_cnt * sizeof(bool)) : NULL;
            bool *then_null = pre_cnt > 0 ? (bool *)ak_malloc(pre_cnt * sizeof(bool)) : NULL;
            bool *then_init = pre_cnt > 0 ? (bool *)ak_malloc(pre_cnt * sizeof(bool)) : NULL;
            for (size_t i = 0; i < pre_cnt; i++) {
                then_moved[i] = pre[i].sym->is_moved;
                then_null[i] = pre[i].sym->is_known_null;
                then_init[i] = pre[i].sym->is_initialized;
            }

            if (node->as.if_stmt.else_branch) {
                for (size_t i = 0; i < pre_cnt; i++) {
                    pre[i].sym->is_moved = pre[i].was_moved;
                    pre[i].sym->is_known_null = pre[i].was_null;
                    pre[i].sym->is_initialized = pre[i].was_init;
                }
                if (guarded) guarded->is_known_null = guarded_prev_null;
                analyze_stmt(a, node->as.if_stmt.else_branch);
                bool t_div = stmt_always_diverges(node->as.if_stmt.then_branch);
                bool e_div = stmt_always_diverges(node->as.if_stmt.else_branch);
                for (size_t i = 0; i < pre_cnt; i++) {
                    bool em = pre[i].sym->is_moved;
                    bool enull = pre[i].sym->is_known_null;
                    bool ei = pre[i].sym->is_initialized;
                    if (t_div && !e_div) {
                        pre[i].sym->is_moved = em;
                        pre[i].sym->is_known_null = enull;
                        pre[i].sym->is_initialized = ei;
                    } else if (!t_div && e_div) {
                        pre[i].sym->is_moved = then_moved[i];
                        pre[i].sym->is_known_null = then_null[i];
                        pre[i].sym->is_initialized = then_init[i];
                    } else {
                        pre[i].sym->is_moved = then_moved[i] || em;
                        pre[i].sym->is_known_null = then_null[i] || enull;
                        pre[i].sym->is_initialized = then_init[i] && ei;
                    }
                }
            } else {
                bool t_div = stmt_always_diverges(node->as.if_stmt.then_branch);
                if (guarded && t_div) guarded->is_known_null = guarded_prev_null;
                for (size_t i = 0; i < pre_cnt; i++) {
                    if (t_div) {
                        pre[i].sym->is_moved = pre[i].was_moved;
                        pre[i].sym->is_known_null = (pre[i].sym == guarded) ? guarded_prev_null : pre[i].was_null;
                        pre[i].sym->is_initialized = pre[i].was_init;
                    } else {
                        pre[i].sym->is_moved = pre[i].was_moved || then_moved[i];
                        pre[i].sym->is_known_null = pre[i].was_null || then_null[i];
                        pre[i].sym->is_initialized = pre[i].was_init;
                    }
                }
            }
            free(pre);
            free(then_moved);
            free(then_null);
            free(then_init);
            break;
        }

        case AST_WHILE: {
            analyze_expr(a, node->as.while_stmt.condition, NULL);
            int outer_ld = a->loop_depth;
            VarState *pre = NULL;
            size_t pre_cnt = 0;
            collect_fn_var_states(a->scope, &pre, &pre_cnt);
            a->loop_depth++;
            analyze_stmt(a, node->as.while_stmt.body);
            a->loop_depth--;
            if (!stmt_always_exits_loop(node->as.while_stmt.body)) {
                for (size_t i = 0; i < pre_cnt; i++) {
                    if (pre[i].sym->loop_depth_decl <= outer_ld && !pre[i].was_moved && pre[i].sym->is_moved) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot move '%s' inside loop: value would be used after move on subsequent iteration",
                                 pre[i].sym->name);
                    }
                }
            }
            free(pre);
            break;
        }

        case AST_FOR: {
            Scope *prev = a->scope;
            a->scope = scope_create(prev, "for");
            if (node->as.for_stmt.init) analyze_stmt(a, node->as.for_stmt.init);
            if (node->as.for_stmt.condition) analyze_expr(a, node->as.for_stmt.condition, NULL);
            if (node->as.for_stmt.update) analyze_stmt(a, node->as.for_stmt.update);
            int outer_ld = a->loop_depth;
            VarState *pre = NULL;
            size_t pre_cnt = 0;
            collect_fn_var_states(a->scope, &pre, &pre_cnt);
            a->loop_depth++;
            analyze_stmt(a, node->as.for_stmt.body);
            a->loop_depth--;
            if (!stmt_always_exits_loop(node->as.for_stmt.body)) {
                for (size_t i = 0; i < pre_cnt; i++) {
                    if (pre[i].sym->loop_depth_decl <= outer_ld && !pre[i].was_moved && pre[i].sym->is_moved) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot move '%s' inside loop: value would be used after move on subsequent iteration",
                                 pre[i].sym->name);
                    }
                }
            }
            free(pre);
            scope_free(a->scope);
            a->scope = prev;
            break;
        }

        case AST_FOR_IN: {
            analyze_expr(a, node->as.for_in.iterable, NULL);
            if (node->as.for_in.range_end) analyze_expr(a, node->as.for_in.range_end, NULL);
            Scope *prev = a->scope;
            a->scope = scope_create(prev, "for_in");
            Symbol loop_var = {0};
            loop_var.name = node->as.for_in.variable;
            const TypeDesc *iter_td = node->as.for_in.iterable->inferred_type_desc;
            TypeDesc *var_td = (!node->as.for_in.range_end && iter_td && iter_td->kind == TYPE_ARRAY && iter_td->inner)
                                   ? typedesc_clone(iter_td->inner) : typedesc_new(TYPE_I64);
            loop_var.type = var_td->kind;
            loop_var.struct_name = (var_td->kind == TYPE_STRUCT || var_td->kind == TYPE_ENUM)
                                       ? typedesc_mangle(var_td) : NULL;
            loop_var.type_desc = var_td;
            loop_var.is_mutable = false;
            loop_var.is_initialized = true;
            loop_var.origin_param = -1;
            loop_var.loop_depth_decl = a->loop_depth + 1;
            loop_var.line = node->line;
            scope_insert(a->scope, &loop_var);
            free(loop_var.struct_name);
            typedesc_free(var_td);
            int outer_ld = a->loop_depth;
            VarState *pre = NULL;
            size_t pre_cnt = 0;
            collect_fn_var_states(a->scope, &pre, &pre_cnt);
            a->loop_depth++;
            analyze_stmt(a, node->as.for_in.body);
            a->loop_depth--;
            if (!stmt_always_exits_loop(node->as.for_in.body)) {
                for (size_t i = 0; i < pre_cnt; i++) {
                    if (pre[i].sym->loop_depth_decl <= outer_ld && !pre[i].was_moved && pre[i].sym->is_moved) {
                        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                                 "Cannot move '%s' inside loop: value would be used after move on subsequent iteration",
                                 pre[i].sym->name);
                    }
                }
            }
            free(pre);
            scope_free(a->scope);
            a->scope = prev;
            break;
        }

        case AST_SWITCH: {
            analyze_expr(a, node->as.switch_stmt.discriminant, NULL);
            for (size_t i = 0; i < node->as.switch_stmt.case_count; i++) {
                if (node->as.switch_stmt.cases[i].value) {
                    analyze_expr(a, node->as.switch_stmt.cases[i].value, NULL);
                }
                for (size_t j = 0; j < node->as.switch_stmt.cases[i].stmt_count; j++) {
                    analyze_stmt(a, node->as.switch_stmt.cases[i].statements[j]);
                }
            }
            break;
        }

        case AST_BREAK:
        case AST_CONTINUE:
            if (a->loop_depth == 0) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "ስህተት: '%s' ከዑደት (loop) ውጭ መጠቀም አይቻልም",
                         node->kind == AST_BREAK ? "ሰብስብ/break" : "ቀጥል/continue");
            }
            break;

        case AST_STATIC_ASSERT: {
            DataType ct = analyze_expr(a, node->as.static_assert.cond, NULL);
            if (ct != TYPE_BOOL && !datatype_is_int(ct) && ct != TYPE_ERROR) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "static_assert condition must be a boolean or integer expression");
                break;
            }
            int64_t cv = 0;
            if (!try_const_eval(a, node->as.static_assert.cond, &cv)) {
                diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                         "static_assert condition must be a compile-time constant expression");
            } else if (cv == 0) {
                if (node->as.static_assert.message) {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "static_assert failed: %s", node->as.static_assert.message);
                } else {
                    diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, node->line, node->column,
                             "static_assert condition evaluated to false");
                }
            }
            break;
        }

        default:
            analyze_expr(a, node, NULL);
            scope_release_borrows(a->scope, true);
            break;
    }
}

static const char *push_diag_file(Analyzer *a, int mod_id) {
    if (!a || !a->diags) return NULL;
    const char *prev = a->diags->default_file;
    if (a->program && mod_id >= 0 &&
        (size_t)mod_id < a->program->as.program.module_count &&
        a->program->as.program.module_paths &&
        a->program->as.program.module_paths[mod_id] &&
        a->program->as.program.module_paths[mod_id][0]) {
        a->diags->default_file = a->program->as.program.module_paths[mod_id];
    }
    return prev;
}

static void analyze_concrete_function(Analyzer *a, ASTNode *fn) {
    const char *prev_diag_file = push_diag_file(a, fn->source_module_id);
    Scope *prev = a->scope;
    int prev_unsafe = a->unsafe_depth;
    const ASTNode *prev_fn = a->current_fn;
    a->current_fn = fn;
    if (fn->as.func.is_unsafe || fn->as.func.is_extern) a->unsafe_depth++;
    a->scope = scope_create(prev, fn->as.func.name);
    a->in_function = true;
    a->current_return_type = fn->as.func.return_type;
    a->current_return_td = fn->as.func.return_type_desc;

    for (size_t p = 0; p < fn->as.func.param_count; p++) {
        if (fn->as.func.params[p].type_desc) {
            normalize_td_rec(a, fn->as.func.params[p].type_desc, NULL, 0,
                             fn->as.func.params[p].line, fn->as.func.params[p].column);
            validate_td_lifetimes(a, fn->as.func.params[p].type_desc,
                                  fn->as.func.lifetime_params, fn->as.func.lifetime_param_count,
                                  fn->as.func.params[p].line, fn->as.func.params[p].column);
            fn->as.func.params[p].type = fn->as.func.params[p].type_desc->kind;
        }
        Symbol ps = {0};
        ps.name = fn->as.func.params[p].name;
        ps.type = fn->as.func.params[p].type;
        ps.struct_name = fn->as.func.params[p].struct_name;
        ps.type_desc = fn->as.func.params[p].type_desc;
        ps.is_mutable = true;
        ps.is_initialized = true;
        ps.borrowed_from_local = false;
        ps.origin_param = (int)p;
        ps.loop_depth_decl = a->loop_depth;
        if (fn->as.func.params[p].type_desc) {
            if (fn->as.func.params[p].type_desc->lifetime) {
                ps.lifetime = fn->as.func.params[p].type_desc->lifetime;
            } else if (fn->as.func.params[p].type_desc->lifetime_arg_count > 0 &&
                       fn->as.func.params[p].type_desc->lifetime_args) {
                ps.lifetime = fn->as.func.params[p].type_desc->lifetime_args[0];
            }
        }
        ps.line = fn->as.func.params[p].line;
        if (!scope_insert(a->scope, &ps)) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, ps.line, 1,
                     "ስህተት: ተደጋጋሚ ግቤት '%s'", ps.name);
        }
        if (fn->as.func.params[p].default_val) {
            analyze_expr_ex(a, fn->as.func.params[p].default_val, fn->as.func.params[p].type_desc, NULL);
        }
    }

    if (fn->as.func.return_type_desc) {
        normalize_td_rec(a, fn->as.func.return_type_desc, NULL, 0, fn->line, fn->column);
        validate_td_lifetimes(a, fn->as.func.return_type_desc,
                              fn->as.func.lifetime_params, fn->as.func.lifetime_param_count,
                              fn->line, fn->column);
        fn->as.func.return_type = fn->as.func.return_type_desc->kind;
        a->current_return_type = fn->as.func.return_type;
    }

    if (fn->as.func.section_name && fn->as.func.section_name[0] == '\0') {
        diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, fn->line, fn->column,
                 "@section name on function '%s' cannot be empty", fn->as.func.name);
    }

    ASTNode *body = fn->as.func.body;
    if (body && (body->kind == AST_BLOCK || body->kind == AST_UNSAFE_BLOCK)) {
        bool body_unsafe = (body->kind == AST_UNSAFE_BLOCK);
        if (body_unsafe) a->unsafe_depth++;
        for (size_t s = 0; s < body->as.block.stmt_count; s++) {
            analyze_stmt(a, body->as.block.statements[s]);
            scope_release_borrows(a->scope, true);
        }
        if (body_unsafe) a->unsafe_depth--;
        if (fn->as.func.return_type == TYPE_NEVER && !stmt_always_diverges(body)) {
            diag_add(a->diags, DIAG_ERROR, STAGE_SEMANTIC, fn->line, fn->column,
                     "Function '%s' returning 'never' can fall off the end without diverging",
                     fn->as.func.name);
        }
    }

    a->unsafe_depth = prev_unsafe;
    a->in_function = false;
    a->current_fn = prev_fn;
    scope_free(a->scope);
    a->scope = prev;
    if (a->diags) a->diags->default_file = prev_diag_file;
}

static bool func_signatures_same(const ASTNode *a, const ASTNode *b) {
    if (a->as.func.param_count != b->as.func.param_count) return false;
    for (size_t i = 0; i < a->as.func.param_count; i++) {
        if (!typedesc_equals(a->as.func.params[i].type_desc, b->as.func.params[i].type_desc)) return false;
    }
    return true;
}

static void inject_prelude_enums(ASTNode *program) {
    bool has_opt = false, has_res = false, has_drop = false;
    for (size_t i = 0; i < program->as.program.enum_count; i++) {
        const char *n = program->as.program.enums[i]->as.enum_decl.name;
        if (strcmp(n, "Option") == 0) has_opt = true;
        if (strcmp(n, "Result") == 0) has_res = true;
    }
    for (size_t i = 0; i < program->as.program.trait_count; i++) {
        if (strcmp(program->as.program.traits[i]->as.trait_decl.name, "Drop") == 0) {
            has_drop = true;
            break;
        }
    }
    if (!has_opt) {
        ASTNode *opt = ast_new(AST_ENUM_DECL, 0, 0);
        opt->as.enum_decl.name = ak_strdup("Option");
        opt->as.enum_decl.type_param_count = 1;
        opt->as.enum_decl.type_params = (char **)ak_malloc(sizeof(char *));
        opt->as.enum_decl.type_params[0] = ak_strdup("T");
        opt->as.enum_decl.type_bounds = (char **)ak_calloc(1, sizeof(char *));
        opt->as.enum_decl.variant_count = 2;
        opt->as.enum_decl.variants = (char **)ak_malloc(2 * sizeof(char *));
        opt->as.enum_decl.variants[0] = ak_strdup("Some");
        opt->as.enum_decl.variants[1] = ak_strdup("None");
        opt->as.enum_decl.variant_payloads = (ASTEnumPayload *)ak_calloc(2, sizeof(ASTEnumPayload));
        opt->as.enum_decl.variant_payloads[0].count = 1;
        opt->as.enum_decl.variant_payloads[0].types = (TypeDesc **)ak_malloc(sizeof(TypeDesc *));
        opt->as.enum_decl.variant_payloads[0].types[0] = typedesc_named(TYPE_GENERIC, "T");

        program->as.program.enums = (ASTNode **)ak_realloc(
            program->as.program.enums, (program->as.program.enum_count + 1) * sizeof(ASTNode *));
        program->as.program.enums[program->as.program.enum_count++] = opt;
    }
    if (!has_res) {
        ASTNode *res = ast_new(AST_ENUM_DECL, 0, 0);
        res->as.enum_decl.name = ak_strdup("Result");
        res->as.enum_decl.type_param_count = 2;
        res->as.enum_decl.type_params = (char **)ak_malloc(2 * sizeof(char *));
        res->as.enum_decl.type_params[0] = ak_strdup("T");
        res->as.enum_decl.type_params[1] = ak_strdup("E");
        res->as.enum_decl.type_bounds = (char **)ak_calloc(2, sizeof(char *));
        res->as.enum_decl.variant_count = 2;
        res->as.enum_decl.variants = (char **)ak_malloc(2 * sizeof(char *));
        res->as.enum_decl.variants[0] = ak_strdup("Ok");
        res->as.enum_decl.variants[1] = ak_strdup("Err");
        res->as.enum_decl.variant_payloads = (ASTEnumPayload *)ak_calloc(2, sizeof(ASTEnumPayload));
        res->as.enum_decl.variant_payloads[0].count = 1;
        res->as.enum_decl.variant_payloads[0].types = (TypeDesc **)ak_malloc(sizeof(TypeDesc *));
        res->as.enum_decl.variant_payloads[0].types[0] = typedesc_named(TYPE_GENERIC, "T");
        res->as.enum_decl.variant_payloads[1].count = 1;
        res->as.enum_decl.variant_payloads[1].types = (TypeDesc **)ak_malloc(sizeof(TypeDesc *));
        res->as.enum_decl.variant_payloads[1].types[0] = typedesc_named(TYPE_GENERIC, "E");

        program->as.program.enums = (ASTNode **)ak_realloc(
            program->as.program.enums, (program->as.program.enum_count + 1) * sizeof(ASTNode *));
        program->as.program.enums[program->as.program.enum_count++] = res;
    }
    if (!has_drop) {
        ASTNode *tr = ast_new(AST_TRAIT_DECL, 0, 0);
        tr->as.trait_decl.name = ak_strdup("Drop");
        ASTNode *fn = ast_new(AST_FUNCTION, 0, 0);
        fn->as.func.name = ak_strdup("drop");
        fn->as.func.return_type = TYPE_VOID;
        fn->as.func.return_type_desc = typedesc_new(TYPE_VOID);
        fn->as.func.param_count = 1;
        fn->as.func.params = (ASTParam *)ak_calloc(1, sizeof(ASTParam));
        fn->as.func.params[0].name = ak_strdup("self");
        fn->as.func.params[0].is_self = true;
        fn->as.func.params[0].is_ref_self = true;
        fn->as.func.params[0].is_mut = true;
        fn->as.func.params[0].type = TYPE_REF;
        TypeDesc *rtd = typedesc_new(TYPE_REF);
        rtd->is_mut = true;
        rtd->inner = typedesc_named(TYPE_STRUCT, "Self");
        fn->as.func.params[0].type_desc = rtd;
        tr->as.trait_decl.method_count = 1;
        tr->as.trait_decl.methods = (ASTNode **)ak_malloc(sizeof(ASTNode *));
        tr->as.trait_decl.methods[0] = fn;

        program->as.program.traits = (ASTNode **)ak_realloc(
            program->as.program.traits, (program->as.program.trait_count + 1) * sizeof(ASTNode *));
        program->as.program.traits[program->as.program.trait_count++] = tr;
    }
}

bool semantic_analyze_with_opts(ASTNode *program, SemanticContext *out_ctx,
                                const SemanticOpts *opts, DiagList *diags) {
    memset(out_ctx, 0, sizeof(*out_ctx));
    if (!program || program->kind != AST_PROGRAM) return false;

    inject_prelude_enums(program);

    Analyzer a = {0};
    a.program = program;
    a.ctx = out_ctx;
    a.diags = diags;
    a.scope = scope_create(NULL, "global");
    if (opts) a.opts = *opts;
    out_ctx->opts = a.opts;

    /* Partition structs, enums, traits, impls, functions into concrete vs generic templates */
    for (size_t i = 0; i < program->as.program.struct_count; i++) {
        const ASTNode *st = program->as.program.structs[i];
        const char *pf = push_diag_file(&a, st->source_module_id);
        if (st->as.struct_decl.type_param_count > 0) {
            a.struct_templates = (const ASTNode **)ak_realloc(
                a.struct_templates, (a.struct_template_count + 1) * sizeof(ASTNode *));
            a.struct_templates[a.struct_template_count++] = st;
        } else if (semantic_find_struct(out_ctx, st->as.struct_decl.name)) {
            diag_add(diags, DIAG_ERROR, STAGE_SEMANTIC, st->line, st->column,
                     "መዋቅር '%s' እንደገና ተደንግጓል", st->as.struct_decl.name);
        } else {
            out_ctx->structs = (const ASTNode **)ak_realloc(
                out_ctx->structs, (out_ctx->struct_count + 1) * sizeof(ASTNode *));
            out_ctx->structs[out_ctx->struct_count++] = st;
        }
        if (diags) diags->default_file = pf;
    }

    for (size_t i = 0; i < program->as.program.enum_count; i++) {
        const ASTNode *en = program->as.program.enums[i];
        const char *pf = push_diag_file(&a, en->source_module_id);
        if (en->as.enum_decl.type_param_count > 0) {
            a.enum_templates = (const ASTNode **)ak_realloc(
                a.enum_templates, (a.enum_template_count + 1) * sizeof(ASTNode *));
            a.enum_templates[a.enum_template_count++] = en;
        } else if (semantic_find_enum(out_ctx, en->as.enum_decl.name)) {
            diag_add(diags, DIAG_ERROR, STAGE_SEMANTIC, en->line, en->column,
                     "መረጃ '%s' እንደገና ተደንግጓል", en->as.enum_decl.name);
        } else {
            out_ctx->enums = (const ASTNode **)ak_realloc(
                out_ctx->enums, (out_ctx->enum_count + 1) * sizeof(ASTNode *));
            out_ctx->enums[out_ctx->enum_count++] = en;
        }
        if (diags) diags->default_file = pf;
    }

    for (size_t i = 0; i < program->as.program.trait_count; i++) {
        const ASTNode *tr = program->as.program.traits[i];
        out_ctx->traits = (const ASTNode **)ak_realloc(
            out_ctx->traits, (out_ctx->trait_count + 1) * sizeof(ASTNode *));
        out_ctx->traits[out_ctx->trait_count++] = tr;
    }

    for (size_t i = 0; i < program->as.program.impl_count; i++) {
        const ASTNode *im = program->as.program.impls[i];
        out_ctx->impls = (const ASTNode **)ak_realloc(
            out_ctx->impls, (out_ctx->impl_count + 1) * sizeof(ASTNode *));
        out_ctx->impls[out_ctx->impl_count++] = im;
        if (im->as.impl_block.type_param_count > 0) {
            a.impl_templates = (const ASTNode **)ak_realloc(
                a.impl_templates, (a.impl_template_count + 1) * sizeof(ASTNode *));
            a.impl_templates[a.impl_template_count++] = im;
        }
    }

    /* Normalize non-generic struct fields and enum payloads */
    size_t init_st_cnt = out_ctx->struct_count;
    for (size_t i = 0; i < init_st_cnt; i++) {
        const ASTNode *st = out_ctx->structs[i];
        const char *pf = push_diag_file(&a, st->source_module_id);
        for (size_t f = 0; f < st->as.struct_decl.field_count; f++) {
            if (st->as.struct_decl.fields[f].type_desc) {
                normalize_td_rec(&a, st->as.struct_decl.fields[f].type_desc, NULL, 0,
                                 st->as.struct_decl.fields[f].line, st->as.struct_decl.fields[f].column);
                validate_td_lifetimes(&a, st->as.struct_decl.fields[f].type_desc,
                                      st->as.struct_decl.lifetime_params,
                                      st->as.struct_decl.lifetime_param_count,
                                      st->as.struct_decl.fields[f].line, st->as.struct_decl.fields[f].column);
                ((ASTNode *)st)->as.struct_decl.fields[f].type =
                    st->as.struct_decl.fields[f].type_desc->kind;
            }
        }
        if (diags) diags->default_file = pf;
    }
    size_t init_en_cnt = out_ctx->enum_count;
    for (size_t i = 0; i < init_en_cnt; i++) {
        const ASTNode *en = out_ctx->enums[i];
        if (!en->as.enum_decl.variant_payloads) continue;
        const char *pf = push_diag_file(&a, en->source_module_id);
        for (size_t v = 0; v < en->as.enum_decl.variant_count; v++) {
            for (size_t p = 0; p < en->as.enum_decl.variant_payloads[v].count; p++) {
                normalize_td_rec(&a, en->as.enum_decl.variant_payloads[v].types[p], NULL, 0, en->line, en->column);
                validate_td_lifetimes(&a, en->as.enum_decl.variant_payloads[v].types[p],
                                      en->as.enum_decl.lifetime_params,
                                      en->as.enum_decl.lifetime_param_count,
                                      en->line, en->column);
            }
        }
        if (diags) diags->default_file = pf;
    }

    /* Collect functions (handling overloading cleanly!) */
    size_t orig_fn_cnt = program->as.program.function_count;
    for (size_t i = 0; i < orig_fn_cnt; i++) {
        ASTNode *fn = program->as.program.functions[i];
        const char *pf = push_diag_file(&a, fn->source_module_id);
        if (fn->as.func.type_param_count > 0) {
            for (size_t p = 0; p < fn->as.func.param_count; p++) {
                normalize_td_rec(&a, fn->as.func.params[p].type_desc,
                                 fn->as.func.type_params, fn->as.func.type_param_count, fn->line, fn->column);
                validate_td_lifetimes(&a, fn->as.func.params[p].type_desc,
                                      fn->as.func.lifetime_params, fn->as.func.lifetime_param_count,
                                      fn->line, fn->column);
            }
            normalize_td_rec(&a, fn->as.func.return_type_desc,
                             fn->as.func.type_params, fn->as.func.type_param_count, fn->line, fn->column);
            validate_td_lifetimes(&a, fn->as.func.return_type_desc,
                                  fn->as.func.lifetime_params, fn->as.func.lifetime_param_count,
                                  fn->line, fn->column);
            a.func_templates = (const ASTNode **)ak_realloc(
                a.func_templates, (a.func_template_count + 1) * sizeof(ASTNode *));
            a.func_templates[a.func_template_count++] = fn;
            if (diags) diags->default_file = pf;
            continue;
        }

        /* Check existing concrete functions with same name */
        size_t same_name_cnt = 0;
        bool exact_dup = false;
        for (size_t j = 0; j < out_ctx->function_count; j++) {
            const ASTNode *ex = out_ctx->functions[j];
            if (strcmp(ex->as.func.name, fn->as.func.name) == 0) {
                same_name_cnt++;
                if (func_signatures_same(ex, fn)) exact_dup = true;
            }
        }
        if (exact_dup) {
            diag_add(diags, DIAG_ERROR, STAGE_SEMANTIC, fn->line, fn->column,
                     "ተግባር '%s' እንደገና ተደንግጓል", fn->as.func.name);
        } else {
            if (same_name_cnt > 0) {
                /* Assign mangled_override to earlier overload if it didn't have one, and to this one */
                if (same_name_cnt == 1) {
                    for (size_t j = 0; j < out_ctx->function_count; j++) {
                        ASTNode *ex = (ASTNode *)out_ctx->functions[j];
                        if (strcmp(ex->as.func.name, fn->as.func.name) == 0 && !ex->as.func.mangled_override) {
                            size_t ml = strlen(ex->as.func.name) + 16;
                            ex->as.func.mangled_override = (char *)ak_malloc(ml);
                            snprintf(ex->as.func.mangled_override, ml, "%s__ov0", ex->as.func.name);
                            break;
                        }
                    }
                }
                size_t ml = strlen(fn->as.func.name) + 16;
                fn->as.func.mangled_override = (char *)ak_malloc(ml);
                snprintf(fn->as.func.mangled_override, ml, "%s__ov%zu", fn->as.func.name, same_name_cnt);
            }
            out_ctx->functions = (const ASTNode **)ak_realloc(
                out_ctx->functions, (out_ctx->function_count + 1) * sizeof(ASTNode *));
            out_ctx->functions[out_ctx->function_count++] = fn;
        }
        if (diags) diags->default_file = pf;
    }

    /* Register, normalize, and FFI-validate extern "C" function declarations */
    for (size_t i = 0; i < program->as.program.extern_fn_count; i++) {
        ASTNode *xfn = program->as.program.extern_fns[i];
        const char *pf = push_diag_file(&a, xfn->source_module_id);
        for (size_t p = 0; p < xfn->as.func.param_count; p++) {
            if (xfn->as.func.params[p].type_desc) {
                normalize_td_rec(&a, xfn->as.func.params[p].type_desc, NULL, 0,
                                 xfn->as.func.params[p].line, xfn->as.func.params[p].column);
                xfn->as.func.params[p].type = xfn->as.func.params[p].type_desc->kind;
                validate_ffi_type(&a, xfn->as.func.params[p].type_desc, xfn->as.func.name,
                                  xfn->as.func.params[p].line, xfn->as.func.params[p].column);
            }
        }
        if (xfn->as.func.return_type_desc) {
            normalize_td_rec(&a, xfn->as.func.return_type_desc, NULL, 0, xfn->line, xfn->column);
            xfn->as.func.return_type = xfn->as.func.return_type_desc->kind;
            validate_ffi_type(&a, xfn->as.func.return_type_desc, xfn->as.func.name,
                              xfn->line, xfn->column);
        }
        if (!semantic_find_extern(out_ctx, xfn->as.func.name)) {
            out_ctx->extern_fns = (const ASTNode **)ak_realloc(
                out_ctx->extern_fns, (out_ctx->extern_fn_count + 1) * sizeof(ASTNode *));
            out_ctx->extern_fns[out_ctx->extern_fn_count++] = xfn;
        }
        if (diags) diags->default_file = pf;
    }

    /* Validate and lower non-generic impl blocks before function analysis */
    for (size_t i = 0; i < out_ctx->impl_count; i++) {
        const ASTNode *im = out_ctx->impls[i];
        if (im->as.impl_block.type_param_count == 0) {
            const char *pf = push_diag_file(&a, im->source_module_id);
            if (im->as.impl_block.target_type) {
                normalize_td_rec(&a, im->as.impl_block.target_type, NULL, 0, im->line, im->column);
            }
            validate_and_lower_impl(&a, im, im->as.impl_block.target_type);
            if (diags) diags->default_file = pf;
        }
    }

    /* Register enum names in global scope for Enum.Variant lookups */
    for (size_t i = 0; i < out_ctx->enum_count; i++) {
        Symbol esym = {0};
        esym.name = out_ctx->enums[i]->as.enum_decl.name;
        esym.type = TYPE_I64;
        esym.is_mutable = false;
        esym.is_initialized = true;
        esym.line = out_ctx->enums[i]->line;
        scope_insert(a.scope, &esym);
    }

    /* Analyze top-level statements */
    a.current_stmt_mod_id = -1;
    for (size_t i = 0; i < program->as.program.stmt_count; i++) {
        a.current_stmt_mod_id = program->as.program.statements[i]->source_module_id;
        const char *pf = push_diag_file(&a, a.current_stmt_mod_id);
        analyze_stmt(&a, program->as.program.statements[i]);
        if (diags) diags->default_file = pf;
    }
    a.current_stmt_mod_id = -1;

    /* Analyze original concrete functions */
    for (size_t i = 0; i < orig_fn_cnt; i++) {
        ASTNode *fn = program->as.program.functions[i];
        if (fn->as.func.type_param_count == 0) {
            analyze_concrete_function(&a, fn);
        }
    }

    /* Fixed-point worklist for lowered impl methods and monomorphized generic functions */
    size_t work_idx = 0;
    while (work_idx < a.pending_mono_count) {
        ASTNode *mfn = a.pending_mono_fns[work_idx++];
        analyze_concrete_function(&a, mfn);
    }

    bool has_export_or_start = false;
    for (size_t i = 0; i < out_ctx->function_count; i++) {
        const ASTNode *fn = out_ctx->functions[i];
        if (fn->as.func.export_name || fn->as.func.is_entry || fn->as.func.is_no_mangle ||
            strcmp(fn->as.func.name, "_start") == 0) {
            has_export_or_start = true;
            break;
        }
    }
    if (program->as.program.function_count > 0 &&
        !has_export_or_start &&
        !a.opts.freestanding &&
        !a.opts.is_bare_metal &&
        !semantic_find_func(out_ctx, "main") &&
        !semantic_find_func(out_ctx, "ዋና")) {
        diag_add(diags, DIAG_WARNING, STAGE_SEMANTIC, 1, 1,
                 "ማስጠንቀቂያ: 'ዋና' ወይም 'main' ተግባር አልተገኘም (No entry point found)");
    }

    scope_free(a.scope);
    free(a.struct_templates);
    free(a.enum_templates);
    free(a.func_templates);
    free(a.impl_templates);
    for (size_t i = 0; i < a.trait_impl_count; i++) {
        free(a.trait_impls[i].trait_name);
        free(a.trait_impls[i].target_mangled);
    }
    free(a.trait_impls);
    for (size_t i = 0; i < a.assoc_type_count; i++) {
        free(a.assoc_types[i].owner_mangled);
        free(a.assoc_types[i].assoc_name);
        typedesc_free(a.assoc_types[i].concrete_td);
    }
    free(a.assoc_types);
    free(a.pending_mono_fns);
    free(a.closure_stack);
    return !diag_has_errors(diags);
}

bool semantic_analyze(ASTNode *program, SemanticContext *out_ctx, DiagList *diags) {
    return semantic_analyze_with_opts(program, out_ctx, NULL, diags);
}

void semantic_context_free(SemanticContext *ctx) {
    if (!ctx) return;
    for (size_t i = 0; i < ctx->owned_node_count; i++) {
        ast_free(ctx->owned_nodes[i]);
    }
    free(ctx->owned_nodes);
    free(ctx->structs);
    free(ctx->enums);
    free(ctx->traits);
    free(ctx->impls);
    free(ctx->functions);
    free(ctx->extern_fns);
    free(ctx->lifted_closures);
    memset(ctx, 0, sizeof(*ctx));
}
