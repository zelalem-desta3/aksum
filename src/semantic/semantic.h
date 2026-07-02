#ifndef AKSUM_SEMANTIC_H
#define AKSUM_SEMANTIC_H

#include "../parser/ast.h"
#include "symbol.h"
#include "type.h"
#include <stdbool.h>

typedef struct {
    SymbolTable* symbols;
    Type* current_return_type;
    bool in_function;
    bool in_loop;
    bool in_switch;
    bool had_error;
    size_t error_count;
    
    struct {
        Type* void_type;
        Type* bool_type;
        Type* int8_type;
        Type* int16_type;
        Type* int32_type;
        Type* int64_type;
        Type* uint8_type;
        Type* uint16_type;
        Type* uint32_type;
        Type* uint64_type;
        Type* float32_type;
        Type* float64_type;
        Type* string_type;
        Type* char_type;
    } builtin_types;
} SemanticAnalyzer;

SemanticAnalyzer* semantic_analyzer_create(void);
void semantic_analyzer_destroy(SemanticAnalyzer* analyzer);
bool semantic_analyze(SemanticAnalyzer* analyzer, ASTProgram* program);

#endif
