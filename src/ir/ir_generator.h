#ifndef AKSUM_IR_GENERATOR_H
#define AKSUM_IR_GENERATOR_H

#include "../semantic/semantic.h"
#include "ir.h"

typedef struct {
    SemanticAnalyzer* analyzer;
    IRModule* module;
} IRGenerator;

IRGenerator* ir_generator_create(SemanticAnalyzer* analyzer);
IRModule* ir_generate(IRGenerator* generator, ASTProgram* program);
void ir_generator_destroy(IRGenerator* generator);

#endif
