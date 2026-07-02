#ifndef AKSUM_AST_H
#define AKSUM_AST_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    NODE_PROGRAM,
    NODE_FUNCTION,
    NODE_BLOCK,
    NODE_STATEMENT,
    NODE_BINARY,
    NODE_LITERAL,
    NODE_IDENTIFIER,
    NODE_CALL,
    NODE_IF,
    NODE_WHILE,
    NODE_RETURN,
    NODE_VARIABLE
} NodeType;

typedef struct ASTNode {
    NodeType type;
    struct ASTNode* next;
    struct ASTNode* parent;
    size_t line;
    size_t column;
    union {
        struct {
            const char* name;
            size_t name_len;
        } identifier;
        struct {
            int64_t int_value;
            double float_value;
            char* string_value;
            bool bool_value;
        } literal;
        struct {
            struct ASTNode* left;
            struct ASTNode* right;
            int op;
        } binary;
        struct {
            struct ASTNode* condition;
            struct ASTNode* then_block;
            struct ASTNode* else_block;
        } if_stmt;
        struct {
            struct ASTNode* condition;
            struct ASTNode* body;
        } while_stmt;
        struct {
            struct ASTNode* value;
        } return_stmt;
        struct {
            const char* name;
            size_t name_len;
            struct ASTNode* type;
            struct ASTNode* init;
        } var_decl;
        struct {
            const char* name;
            size_t name_len;
            struct ASTNode** params;
            size_t param_count;
            struct ASTNode* return_type;
            struct ASTNode* body;
            bool is_void;
        } func;
    };
} ASTNode;

typedef struct {
    struct ASTNode** statements;
    size_t count;
    size_t capacity;
} ASTBlock;

typedef struct {
    const char* filename;
    struct ASTNode** functions;
    size_t function_count;
    size_t function_capacity;
    bool has_errors;
} ASTProgram;

ASTProgram* ast_program_create(void);
void ast_program_destroy(ASTProgram* program);
void ast_program_add_function(ASTProgram* program, ASTNode* func);
ASTNode* ast_node_create(NodeType type);
void ast_node_destroy(ASTNode* node);
ASTBlock* ast_block_create(void);
void ast_block_destroy(ASTBlock* block);
void ast_block_add_statement(ASTBlock* block, ASTNode* stmt);
ASTNode* ast_literal_int(int64_t value, size_t line, size_t column);
ASTNode* ast_literal_string(const char* value, size_t len, size_t line, size_t column);
ASTNode* ast_identifier(const char* name, size_t len, size_t line, size_t column);

#endif
