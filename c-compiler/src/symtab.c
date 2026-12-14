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

void scope_release_borrows(Scope *scope, bool temp_only) {
    if (!scope) return;
    size_t keep = 0;
    for (size_t i = 0; i < scope->borrow_count; i++) {
        BorrowRecord *br = &scope->borrows[i];
        if (temp_only && !br->is_temp) {
            scope->borrows[keep++] = *br;
            continue;
        }
        Symbol *sym = scope_lookup_local(br->target_scope, br->target_name);
        if (sym) {
            if (br->is_mut) {
                sym->mut_borrowed = false;
            } else if (sym->shared_borrows > 0) {
                sym->shared_borrows--;
            }
        }
        free(br->target_name);
    }
    scope->borrow_count = keep;
}

void scope_add_borrow(Scope *scope, Scope *target_scope, const char *target_name, bool is_mut, bool is_temp) {
    if (!scope || !target_scope || !target_name) return;
    if (scope->borrow_count == scope->borrow_cap) {
        scope->borrow_cap = scope->borrow_cap == 0 ? 8 : scope->borrow_cap * 2;
        scope->borrows = (BorrowRecord *)ak_realloc(scope->borrows, scope->borrow_cap * sizeof(BorrowRecord));
    }
    BorrowRecord *br = &scope->borrows[scope->borrow_count++];
    br->target_scope = target_scope;
    br->target_name = ak_strdup(target_name);
    br->is_mut = is_mut;
    br->is_temp = is_temp;
}

void scope_promote_temp_borrows(Scope *scope, Scope *dest_scope) {
    if (!scope) return;
    if (!dest_scope) dest_scope = scope;
    size_t keep = 0;
    for (size_t i = 0; i < scope->borrow_count; i++) {
        BorrowRecord *br = &scope->borrows[i];
        if (br->is_temp) {
            if (dest_scope == scope) {
                br->is_temp = false;
                scope->borrows[keep++] = *br;
            } else {
                scope_add_borrow(dest_scope, br->target_scope, br->target_name, br->is_mut, false);
                free(br->target_name);
            }
        } else {
            scope->borrows[keep++] = *br;
        }
    }
    scope->borrow_count = keep;
}

void scope_free(Scope *scope) {
    if (!scope) return;
    scope_release_borrows(scope, false);
    free(scope->borrows);
    for (size_t i = 0; i < scope->count; i++) {
        free(scope->symbols[i].name);
        free(scope->symbols[i].struct_name);
        free(scope->symbols[i].lifetime);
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

Symbol *scope_lookup_with_scope(Scope *scope, const char *name, Scope **out_scope) {
    if (out_scope) *out_scope = NULL;
    for (Scope *cur = scope; cur != NULL; cur = cur->parent) {
        Symbol *found = scope_lookup_local(cur, name);
        if (found) {
            if (out_scope) *out_scope = cur;
            return found;
        }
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
    copy.lifetime = sym->lifetime ? ak_strdup(sym->lifetime) : NULL;
    copy.type_desc = typedesc_clone(sym->type_desc);
    scope->symbols[scope->count++] = copy;
    return true;
}
