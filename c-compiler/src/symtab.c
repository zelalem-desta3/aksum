#include "symtab.h"
#include "mem.h"
#include <stdlib.h>
#include <string.h>

Scope *scope_create(Scope *parent, const char *label) {
    Scope *s = (Scope *)ak_calloc(1, sizeof(Scope));
    s->parent = parent;
    s->label = ak_strdup(label ? label : "block");
    return s;
}

void scope_free(Scope *scope) {
    if (!scope) return;
    for (size_t i = 0; i < scope->count; i++) {
        free(scope->symbols[i].name);
        free(scope->symbols[i].struct_name);
        typedesc_free(scope->symbols[i].type_desc);
    }
    free(scope->symbols);
    free(scope->label);
    free(scope);
}

Symbol *scope_lookup_local(Scope *scope, const char *name) {
    if (!scope || !name) return NULL;
    for (size_t i = 0; i < scope->count; i++) {
        if (strcmp(scope->symbols[i].name, name) == 0) {
            return &scope->symbols[i];
        }
    }
    return NULL;
}

Symbol *scope_lookup(Scope *scope, const char *name) {
    for (Scope *cur = scope; cur != NULL; cur = cur->parent) {
        Symbol *found = scope_lookup_local(cur, name);
        if (found) return found;
    }
    return NULL;
}

Symbol *scope_lookup_closure(Scope *scope, const char *name, bool *crossed_closure_boundary) {
    if (crossed_closure_boundary) *crossed_closure_boundary = false;
    bool crossed = false;
    for (Scope *cur = scope; cur != NULL; cur = cur->parent) {
        Symbol *found = scope_lookup_local(cur, name);
        if (found) {
            /* Do not capture global-scope symbols (functions/enums) across closure boundary */
            if (cur->parent == NULL) crossed = false;
            if (crossed_closure_boundary) *crossed_closure_boundary = crossed;
            return found;
        }
        if (cur->is_closure_boundary) crossed = true;
    }
    return NULL;
}

bool scope_insert(Scope *scope, const Symbol *sym) {
    if (!scope || !sym) return false;
    if (scope_lookup_local(scope, sym->name)) return false;
    if (scope->count == scope->capacity) {
        size_t nc = scope->capacity == 0 ? 16 : scope->capacity * 2;
        scope->symbols = (Symbol *)ak_realloc(scope->symbols, nc * sizeof(Symbol));
        scope->capacity = nc;
    }
    Symbol copy = *sym;
    copy.name = ak_strdup(sym->name);
    copy.struct_name = sym->struct_name ? ak_strdup(sym->struct_name) : NULL;
    copy.type_desc = typedesc_clone(sym->type_desc);
    scope->symbols[scope->count++] = copy;
    return true;
}
