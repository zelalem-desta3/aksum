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
    size_t line;
} Symbol;

typedef struct Scope {
    struct Scope *parent;
    char *label;
    Symbol *symbols;
    size_t count;
    size_t capacity;
    bool is_closure_boundary;
} Scope;

Scope *scope_create(Scope *parent, const char *label);
void scope_free(Scope *scope);
bool scope_insert(Scope *scope, const Symbol *sym);
Symbol *scope_lookup_local(Scope *scope, const char *name);
Symbol *scope_lookup(Scope *scope, const char *name);
Symbol *scope_lookup_closure(Scope *scope, const char *name, bool *crossed_closure_boundary);

#endif
