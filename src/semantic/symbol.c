#include "symbol.h"
#include <stdlib.h>
#include <string.h>

SymbolTable* symbol_table_create(void) {
    SymbolTable* table = malloc(sizeof(SymbolTable));
    if (!table) return NULL;
    
    table->global_scope = scope_create(NULL, true);
    table->current_scope = table->global_scope;
    
    return table;
}

void symbol_table_destroy(SymbolTable* table) {
    if (!table) return;
    if (table->global_scope) scope_destroy(table->global_scope);
    free(table);
}

Scope* scope_create(Scope* parent, bool is_global) {
    Scope* scope = malloc(sizeof(Scope));
    if (!scope) return NULL;
    
    scope->parent = parent;
    scope->symbols = NULL;
    scope->count = 0;
    scope->capacity = 0;
    scope->is_global = is_global;
    scope->is_function = false;
    scope->is_block = false;
    scope->is_loop = false;
    scope->is_switch = false;
    
    return scope;
}

void scope_destroy(Scope* scope) {
    if (!scope) return;
    
    for (size_t i = 0; i < scope->count; i++) {
        free(scope->symbols[i]);
    }
    free(scope->symbols);
    free(scope);
}

void scope_add_symbol(Scope* scope, Symbol* sym) {
    if (!scope || !sym) return;
    
    if (scope->count >= scope->capacity) {
        scope->capacity = scope->capacity == 0 ? 8 : scope->capacity * 2;
        scope->symbols = realloc(scope->symbols, scope->capacity * sizeof(Symbol*));
    }
    
    scope->symbols[scope->count++] = sym;
}

Symbol* scope_lookup(Scope* scope, const char* name, size_t len) {
    while (scope) {
        for (size_t i = 0; i < scope->count; i++) {
            Symbol* sym = scope->symbols[i];
            if (sym->name_len == len && strncmp(sym->name, name, len) == 0) {
                return sym;
            }
        }
        scope = scope->parent;
    }
    return NULL;
}

Symbol* scope_lookup_current(Scope* scope, const char* name, size_t len) {
    if (!scope) return NULL;
    
    for (size_t i = 0; i < scope->count; i++) {
        Symbol* sym = scope->symbols[i];
        if (sym->name_len == len && strncmp(sym->name, name, len) == 0) {
            return sym;
        }
    }
    return NULL;
}

void symbol_table_push_scope(SymbolTable* table, Scope* scope) {
    if (!table || !scope) return;
    table->current_scope = scope;
}

void symbol_table_pop_scope(SymbolTable* table) {
    if (!table || !table->current_scope) return;
    if (table->current_scope->parent) {
        table->current_scope = table->current_scope->parent;
    }
}
