#include "ast.h"
#include <stdlib.h>
#include <string.h>

ASTProgram* ast_program_create(void) {
    ASTProgram* program = malloc(sizeof(ASTProgram));
    if (!program) return NULL;
    memset(program, 0, sizeof(ASTProgram));
    return program;
}

void ast_program_destroy(ASTProgram* program) {
    if (!program) return;
    free(program);
}

void ast_program_add_function(ASTProgram* program, ASTNode* func) {
    // Stub
}

ASTNode* ast_node_create(NodeType type) {
    ASTNode* node = malloc(sizeof(ASTNode));
    if (!node) return NULL;
    memset(node, 0, sizeof(ASTNode));
    node->type = type;
    return node;
}

void ast_node_destroy(ASTNode* node) {
    if (node) free(node);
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
    if (block) free(block);
}

void ast_block_add_statement(ASTBlock* block, ASTNode* stmt) {
    // Stub
}

ASTNode* ast_literal_int(int64_t value, size_t line, size_t column) {
    ASTNode* node = ast_node_create(NODE_LITERAL);
    if (!node) return NULL;
    node->literal.int_value = value;
    node->line = line;
    node->column = column;
    return node;
}

ASTNode* ast_literal_string(const char* value, size_t len, size_t line, size_t column) {
    ASTNode* node = ast_node_create(NODE_LITERAL);
    if (!node) return NULL;
    node->literal.string_value = value ? strdup(value) : NULL;
    node->line = line;
    node->column = column;
    return node;
}

ASTNode* ast_identifier(const char* name, size_t len, size_t line, size_t column) {
    ASTNode* node = ast_node_create(NODE_IDENTIFIER);
    if (!node) return NULL;
    node->identifier.name = name;
    node->identifier.name_len = len;
    node->line = line;
    node->column = column;
    return node;
}
