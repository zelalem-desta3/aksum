#include "ast.h"
#include <stdlib.h>
#include <string.h>

ASTProgram* ast_program_create(void) {
    ASTProgram* program = malloc(sizeof(ASTProgram));
    if (!program) return NULL;
    
    memset(program, 0, sizeof(ASTProgram));
    program->filename = NULL;
    
    return program;
}

void ast_program_destroy(ASTProgram* program) {
    if (!program) return;
    
    for (size_t i = 0; i < program->function_count; i++) {
        ast_node_destroy(program->functions[i]);
    }
    free(program->functions);
    
    for (size_t i = 0; i < program->global_count; i++) {
        ast_node_destroy(program->globals[i]);
    }
    free(program->globals);
    
    for (size_t i = 0; i < program->import_count; i++) {
        ast_node_destroy(program->imports[i]);
    }
    free(program->imports);
    
    for (size_t i = 0; i < program->type_count; i++) {
        ast_node_destroy(program->types[i]);
    }
    free(program->types);
    
    free(program);
}

ASTNode* ast_node_create(NodeType type) {
    ASTNode* node = malloc(sizeof(ASTNode));
    if (!node) return NULL;
    
    memset(node, 0, sizeof(ASTNode));
    node->type = type;
    
    return node;
}

void ast_node_destroy(ASTNode* node) {
    if (!node) return;
    
    switch (node->type) {
        case NODE_BINARY:
            if (node->binary.left) ast_node_destroy(node->binary.left);
            if (node->binary.right) ast_node_destroy(node->binary.right);
            break;
        case NODE_UNARY:
            if (node->unary.operand) ast_node_destroy(node->unary.operand);
            break;
        case NODE_ASSIGNMENT:
            if (node->assignment.left) ast_node_destroy(node->assignment.left);
            if (node->assignment.right) ast_node_destroy(node->assignment.right);
            break;
        case NODE_CALL:
            if (node->call.callee) ast_node_destroy(node->call.callee);
            for (size_t i = 0; i < node->call.arg_count; i++) {
                if (node->call.args[i]) ast_node_destroy(node->call.args[i]);
            }
            free(node->call.args);
            break;
        case NODE_FUNCTION:
            for (size_t i = 0; i < node->func.param_count; i++) {
                if (node->func.params[i]) ast_node_destroy(node->func.params[i]);
            }
            free(node->func.params);
            if (node->func.return_type) ast_node_destroy(node->func.return_type);
            if (node->func.body) ast_block_destroy((ASTBlock*)node->func.body);
            break;
        case NODE_STRUCT:
            for (size_t i = 0; i < node->struct_def.field_count; i++) {
                if (node->struct_def.fields[i]) ast_node_destroy(node->struct_def.fields[i]);
            }
            free(node->struct_def.fields);
            break;
        case NODE_ENUM:
            for (size_t i = 0; i < node->enum_def.variant_count; i++) {
                if (node->enum_def.variants[i]) ast_node_destroy(node->enum_def.variants[i]);
            }
            free(node->enum_def.variants);
            break;
        case NODE_IF:
            if (node->if_stmt.condition) ast_node_destroy(node->if_stmt.condition);
            if (node->if_stmt.then_block) ast_node_destroy(node->if_stmt.then_block);
            if (node->if_stmt.else_block) ast_node_destroy(node->if_stmt.else_block);
            break;
        case NODE_WHILE:
            if (node->while_stmt.condition) ast_node_destroy(node->while_stmt.condition);
            if (node->while_stmt.body) ast_node_destroy(node->while_stmt.body);
            break;
        case NODE_FOR:
            if (node->for_stmt.init) ast_node_destroy(node->for_stmt.init);
            if (node->for_stmt.condition) ast_node_destroy(node->for_stmt.condition);
            if (node->for_stmt.increment) ast_node_destroy(node->for_stmt.increment);
            if (node->for_stmt.body) ast_node_destroy(node->for_stmt.body);
            break;
        case NODE_SWITCH:
            if (node->switch_stmt.value) ast_node_destroy(node->switch_stmt.value);
            for (size_t i = 0; i < node->switch_stmt.case_count; i++) {
                if (node->switch_stmt.cases[i]) ast_node_destroy(node->switch_stmt.cases[i]);
            }
            free(node->switch_stmt.cases);
            if (node->switch_stmt.default_case) ast_node_destroy(node->switch_stmt.default_case);
            break;
        default:
            break;
    }
    
    free(node);
}

ASTBlock* ast_block_create(void) {
    ASTBlock* block = malloc(sizeof(ASTBlock));
    if (!block) return NULL;
    
    block->statements = NULL;
    block->count = 0;
    block->capacity = 0;
    
    return block;
}

void ast_block_destroy(ASTBlock* block) {
    if (!block) return;
    
    for (size_t i = 0; i < block->count; i++) {
        if (block->statements[i]) ast_node_destroy(block->statements[i]);
    }
    free(block->statements);
    free(block);
}
