#ifndef AKSUM_SEMANTIC_H
#define AKSUM_SEMANTIC_H

#include "ast.h"
#include <stdbool.h>

typedef struct Symbol {
    char* name;
    DataType type;
    bool is_initialized;
    struct Symbol* next;
} Symbol;

typedef struct SymbolTable {
    Symbol* head;
    struct SymbolTable* parent;
} SymbolTable;

typedef struct {
    SymbolTable* current_scope;
    bool had_error;
} SemanticAnalyzer;

SemanticAnalyzer semantic_analyzer_init(void);
void semantic_analyze(SemanticAnalyzer* analyzer, ASTNode* node);
void semantic_analyzer_free(SemanticAnalyzer* analyzer);

#endif
