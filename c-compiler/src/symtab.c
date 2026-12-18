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

int scope_depth(const Scope *scope) {
    int d = 0;
    for (const Scope *cur = scope; cur != NULL && cur->parent != NULL; cur = cur->parent) {
        d++;
    }
    return d;
}

ScopeChainSnapshot scope_snapshot_take(Scope *cur) {
    ScopeChainSnapshot snap = {0};
    size_t total = 0;
    for (Scope *s = cur; s != NULL && s->parent != NULL; s = s->parent) {
        total += s->count;
    }
    if (total == 0) return snap;
    snap.entries = (SymbolStateSnap *)ak_calloc(total, sizeof(SymbolStateSnap));
    size_t idx = 0;
    for (Scope *s = cur; s != NULL && s->parent != NULL; s = s->parent) {
        for (size_t i = 0; i < s->count; i++) {
            Symbol *sym = &s->symbols[i];
            snap.entries[idx].scope = s;
            snap.entries[idx].sym_idx = i;
            snap.entries[idx].is_moved = sym->is_moved;
            snap.entries[idx].is_initialized = sym->is_initialized;
            snap.entries[idx].borrowed_from_local = sym->borrowed_from_local;
            snap.entries[idx].borrow_origin_depth = sym->borrow_origin_depth;
            idx++;
        }
    }
    snap.count = idx;
    return snap;
}

void scope_snapshot_restore(const ScopeChainSnapshot *snap) {
    if (!snap || !snap->entries) return;
    for (size_t i = 0; i < snap->count; i++) {
        const SymbolStateSnap *e = &snap->entries[i];
        if (e->scope && e->sym_idx < e->scope->count) {
            Symbol *sym = &e->scope->symbols[e->sym_idx];
            sym->is_moved = e->is_moved;
            sym->is_initialized = e->is_initialized;
            sym->borrowed_from_local = e->borrowed_from_local;
            sym->borrow_origin_depth = e->borrow_origin_depth;
        }
    }
}

void scope_snapshot_merge_into(ScopeChainSnapshot *acc, const ScopeChainSnapshot *branch, bool *acc_has_reachable) {
    if (!acc || !branch || !acc_has_reachable) return;
    if (!*acc_has_reachable) {
        scope_snapshot_free(acc);
        acc->count = branch->count;
        if (branch->count > 0 && branch->entries) {
            acc->entries = (SymbolStateSnap *)ak_calloc(branch->count, sizeof(SymbolStateSnap));
            memcpy(acc->entries, branch->entries, branch->count * sizeof(SymbolStateSnap));
        }
        *acc_has_reachable = true;
        return;
    }
    size_t n = acc->count < branch->count ? acc->count : branch->count;
    for (size_t i = 0; i < n; i++) {
        SymbolStateSnap *a = &acc->entries[i];
        const SymbolStateSnap *b = &branch->entries[i];
        if (a->scope != b->scope || a->sym_idx != b->sym_idx) continue;
        a->is_moved = a->is_moved || b->is_moved;
        a->is_initialized = a->is_initialized && b->is_initialized;
        a->borrowed_from_local = a->borrowed_from_local || b->borrowed_from_local;
        if (b->borrow_origin_depth > a->borrow_origin_depth) {
            a->borrow_origin_depth = b->borrow_origin_depth;
        }
    }
}

void scope_snapshot_free(ScopeChainSnapshot *snap) {
    if (!snap) return;
    free(snap->entries);
    snap->entries = NULL;
    snap->count = 0;
}
