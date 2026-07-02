#include "ir_generator.h"
#include "../lexer/token.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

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

IRValue* ir_generate_expression(IRGenerator* gen, ASTNode* node);

IRValue* ir_gen_literal(IRGenerator* gen, ASTNode* node) {
    (void)gen;
    if (!node) return NULL;
    return ir_value_int(gen->module, node->literal.int_value,
                        gen->analyzer->builtin_types.int64_type);
}

IRValue* ir_gen_binary(IRGenerator* gen, ASTNode* node) {
    (void)gen;
    (void)node;
    return NULL;
}

IRValue* ir_gen_variable(IRGenerator* gen, ASTNode* node) {
    (void)gen;
    (void)node;
    return NULL;
}

void ir_gen_return(IRGenerator* gen, ASTNode* node) {
    if (!node) return;
    IRValue* ret_val = NULL;
    if (node->return_stmt.value) {
        ret_val = ir_generate_expression(gen, node->return_stmt.value);
    }
    IRInstruction* ret = ir_instruction_create(gen->module, IR_RETURN);
    ret->arg1 = ret_val;
    ret->is_terminator = true;
}

IRValue* ir_generate_expression(IRGenerator* gen, ASTNode* node) {
    if (!node) return NULL;
    switch (node->type) {
        case NODE_LITERAL:
            return ir_gen_literal(gen, node);
        case NODE_BINARY:
            return ir_gen_binary(gen, node);
        case NODE_VARIABLE:
            return ir_gen_variable(gen, node);
        case NODE_RETURN:
            ir_gen_return(gen, node);
            return NULL;
        default:
            return NULL;
    }
}

void ir_generate_block_ir(IRGenerator* gen, ASTBlock* block) {
    if (!block) return;
    for (size_t i = 0; i < block->count; i++) {
        ASTNode* stmt = block->statements[i];
        if (stmt) ir_generate_expression(gen, stmt);
    }
}

void ir_generate_function_ir(IRGenerator* gen, ASTNode* func) {
    if (!func) return;
    IRFunction* ir_func = ir_function_create(gen->module, func->func.name, NULL);
    gen->current_function = ir_func;
    IRBlock* entry = ir_block_create(gen->module, ir_func, "entry");
    gen->current_block = entry;

    if (func->func.body) {
        ir_generate_block_ir(gen, (ASTBlock*)func->func.body);
    }

    if (!entry->is_terminated) {
        IRInstruction* ret = ir_instruction_create(gen->module, IR_RETURN);
        ret->is_terminator = true;
    }

    gen->current_function = NULL;
    gen->current_block = NULL;
}

IRModule* ir_generate(IRGenerator* gen, ASTProgram* program) {
    if (!gen || !program) return NULL;
    for (size_t i = 0; i < program->function_count; i++) {
        ASTNode* func = program->functions[i];
        if (func) ir_generate_function_ir(gen, func);
    }
    return gen->module;
}
