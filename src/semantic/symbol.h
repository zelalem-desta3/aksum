#ifndef AKSUM_SYMBOL_H
#define AKSUM_SYMBOL_H

#include <stddef.h>
#include <stdbool.h>

typedef struct Type Type;

typedef enum {
    SYMBOL_VARIABLE,
    SYMBOL_FUNCTION,
    SYMBOL_PARAMETER,
    SYMBOL_STRUCT,
    SYMBOL_ENUM,
    SYMBOL_UNION,
    SYMBOL_TYPE_ALIAS,
    SYMBOL_CONSTANT,
    SYMBOL_FIELD,
    SYMBOL_VARIANT,
    SYMBOL_IMPORT
} SymbolKind;

typedef struct Symbol {
    const char* name;
    size_t name_len;
    SymbolKind kind;
    Type* type;
    void* declaration;
    struct Symbol* next;
    bool is_mutable;
    bool is_const;
    bool is_global;
    bool is_initialized;
    bool is_used;
} Symbol;

typedef struct Scope {
    struct Scope* parent;
    Symbol** symbols;
    size_t count;
    size_t capacity;
    bool is_global;
    bool is_function;
    bool is_block;
    bool is_loop;
    bool is_switch;
} Scope;

typedef struct {
    Scope* global_scope;
    Scope* current_scope;
} SymbolTable;

SymbolTable* symbol_table_create(void);
void symbol_table_destroy(SymbolTable* table);
Scope* scope_create(Scope* parent, bool is_global);
void scope_destroy(Scope* scope);
void scope_add_symbol(Scope* scope, Symbol* sym);
Symbol* scope_lookup(Scope* scope, const char* name, size_t len);
Symbol* scope_lookup_current(Scope* scope, const char* name, size_t len);
void symbol_table_push_scope(SymbolTable* table, Scope* scope);
void symbol_table_pop_scope(SymbolTable* table);

#endif
