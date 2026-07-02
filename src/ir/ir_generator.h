#ifndef AKSUM_IR_GENERATOR_H
#define AKSUM_IR_GENERATOR_H

#include "ir.h"
#include "../semantic/semantic.h"

typedef struct {
    IRModule* module;
    SemanticAnalyzer* analyzer;
    IRFunction* current_function;
    IRBlock* current_block;
    bool had_error;
} IRGenerator;

IRGenerator* ir_generator_create(SemanticAnalyzer* analyzer);
void ir_generator_destroy(IRGenerator* gen);
IRModule* ir_generate(IRGenerator* gen, ASTProgram* program);

#endif
