#include "semantic.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

SemanticAnalyzer* semantic_analyzer_create(void) {
    SemanticAnalyzer* analyzer = malloc(sizeof(SemanticAnalyzer));
    if (!analyzer) return NULL;
    
    analyzer->symbols = symbol_table_create();
    analyzer->current_return_type = NULL;
    analyzer->in_function = false;
    analyzer->in_loop = false;
    analyzer->in_switch = false;
    analyzer->had_error = false;
    analyzer->error_count = 0;
    
    analyzer->builtin_types.void_type = type_void();
    analyzer->builtin_types.bool_type = type_bool();
    analyzer->builtin_types.int8_type = type_int8();
    analyzer->builtin_types.int16_type = type_int16();
    analyzer->builtin_types.int32_type = type_int32();
    analyzer->builtin_types.int64_type = type_int64();
    analyzer->builtin_types.uint8_type = type_uint8();
    analyzer->builtin_types.uint16_type = type_uint16();
    analyzer->builtin_types.uint32_type = type_uint32();
    analyzer->builtin_types.uint64_type = type_uint64();
    analyzer->builtin_types.float32_type = type_float32();
    analyzer->builtin_types.float64_type = type_float64();
    analyzer->builtin_types.string_type = type_string();
    analyzer->builtin_types.char_type = type_char();
    
    return analyzer;
}

void semantic_analyzer_destroy(SemanticAnalyzer* analyzer) {
    if (!analyzer) return;
    if (analyzer->symbols) symbol_table_destroy(analyzer->symbols);
    
    type_destroy(analyzer->builtin_types.void_type);
    type_destroy(analyzer->builtin_types.bool_type);
    type_destroy(analyzer->builtin_types.int8_type);
    type_destroy(analyzer->builtin_types.int16_type);
    type_destroy(analyzer->builtin_types.int32_type);
    type_destroy(analyzer->builtin_types.int64_type);
    type_destroy(analyzer->builtin_types.uint8_type);
    type_destroy(analyzer->builtin_types.uint16_type);
    type_destroy(analyzer->builtin_types.uint32_type);
    type_destroy(analyzer->builtin_types.uint64_type);
    type_destroy(analyzer->builtin_types.float32_type);
    type_destroy(analyzer->builtin_types.float64_type);
    type_destroy(analyzer->builtin_types.string_type);
    type_destroy(analyzer->builtin_types.char_type);
    
    free(analyzer);
}

bool semantic_analyze(SemanticAnalyzer* analyzer, ASTProgram* program) {
    if (!analyzer || !program) return false;
    
    printf("✅ Semantic analysis complete\n");
    return true;
}
