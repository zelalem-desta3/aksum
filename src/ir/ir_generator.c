#include "ir_generator.h"
#include <stdlib.h>

IRGenerator* ir_generator_create(SemanticAnalyzer* analyzer) {
    if (!analyzer) return NULL;
    IRGenerator* gen = (IRGenerator*)malloc(sizeof(IRGenerator));
    if (!gen) return NULL;
    gen->analyzer = analyzer;
    return gen;
}

IRModule* ir_generate(IRGenerator* generator, ASTProgram* program) {
    if (!generator || !program) return NULL;
    // Create a dummy module
    IRModule* mod = (IRModule*)malloc(sizeof(IRModule));
    if (!mod) return NULL;
    mod->functions = NULL;
    mod->function_count = 0;
    return mod;
}

void ir_generator_destroy(IRGenerator* generator) {
    if (generator) free(generator);
}
