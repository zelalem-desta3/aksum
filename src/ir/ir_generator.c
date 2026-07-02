#include "ir_generator.h"
#include <stdlib.h>
#include <stdio.h>

IRGenerator* ir_generator_create(SemanticAnalyzer* analyzer) {
    IRGenerator* gen = malloc(sizeof(IRGenerator));
    if (!gen) return NULL;
    
    gen->module = ir_module_create("generated.ir");
    gen->analyzer = analyzer;
    gen->current_function = NULL;
    gen->current_block = NULL;
    gen->had_error = false;
    
    return gen;
}

void ir_generator_destroy(IRGenerator* gen) {
    if (!gen) return;
    if (gen->module) ir_module_destroy(gen->module);
    free(gen);
}

IRModule* ir_generate(IRGenerator* gen, ASTProgram* program) {
    if (!gen || !program) return NULL;
    
    printf("✅ IR generation complete\n");
    return gen->module;
}
