#ifndef AKSUM_IR_GENERATOR_H
#define AKSUM_IR_GENERATOR_H

#include "ir/ir.h"
#include "semantic/semantic.h"
#include "parser/parser.h"

// Note: Assuming ASTProgram matches your system's top-level parser node layout
typedef struct IRGenerator {
    SemanticAnalyzer* semantic;
    IRModule* module;
} IRGenerator;

IRGenerator* ir_generator_create(SemanticAnalyzer* semantic);
void ir_generator_destroy(IRGenerator* generator);
IRModule* ir_generate(IRGenerator* generator, ASTProgram* program);

#endif
