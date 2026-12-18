#ifndef AKSUM_SYMTAB_H
#define AKSUM_SYMTAB_H

#include "ast.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *name;
    DataType type;
    char *struct_name;
    TypeDesc *type_desc;
    bool is_mutable;
    bool is_initialized;
    bool is_func;
    bool is_const_val;
    int64_t const_int_val;
    int shared_borrows;
    bool mut_borrowed;
    bool is_moved;
    bool borrowed_from_local;
    bool is_known_null;
    int origin_param;
    int loop_depth_decl;
    int borrow_origin_depth;
    char *lifetime;
    size_t line;
    bool is_pub;
    bool is_private;
    bool is_module_global;
    int source_module_id;
} Symbol;

typedef struct Scope Scope;

typedef struct {
    Scope *target_scope;
    char *target_name;
    bool is_mut;
    bool is_temp;
} BorrowRecord;

struct Scope {
    Scope *parent;
    char *label;
    Symbol *symbols;
    size_t count;
    size_t capacity;
    bool is_closure_boundary;
    BorrowRecord *borrows;
    size_t borrow_count;
    size_t borrow_cap;
};

Scope *scope_create(Scope *parent, const char *label);
void scope_free(Scope *scope);
bool scope_insert(Scope *scope, const Symbol *sym);
Symbol *scope_lookup_local(Scope *scope, const char *name);
Symbol *scope_lookup(Scope *scope, const char *name);
Symbol *scope_lookup_with_scope(Scope *scope, const char *name, Scope **out_scope);
Symbol *scope_lookup_closure(Scope *scope, const char *name, bool *crossed_closure_boundary);
void scope_add_borrow(Scope *scope, Scope *target_scope, const char *target_name, bool is_mut, bool is_temp);
void scope_release_borrows(Scope *scope, bool temp_only);
void scope_promote_temp_borrows(Scope *scope, Scope *dest_scope);

typedef struct {
    Scope *scope;
    size_t sym_idx;
    bool is_moved;
    bool is_initialized;
    bool borrowed_from_local;
    int borrow_origin_depth;
} SymbolStateSnap;

typedef struct {
    SymbolStateSnap *entries;
    size_t count;
} ScopeChainSnapshot;

int scope_depth(const Scope *scope);
ScopeChainSnapshot scope_snapshot_take(Scope *cur);
void scope_snapshot_restore(const ScopeChainSnapshot *snap);
void scope_snapshot_merge_into(ScopeChainSnapshot *acc, const ScopeChainSnapshot *branch, bool *acc_has_reachable);
void scope_snapshot_free(ScopeChainSnapshot *snap);

#endif
