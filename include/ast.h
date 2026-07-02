#ifndef AKSUM_AST_H
#define AKSUM_AST_H

#include "lexer.h"
#include <stdint.h>

typedef enum {
    NODE_PROGRAM,
    NODE_FUNCTION,
    NODE_VARIABLE_DECL,
    NODE_ASSIGN,
    NODE_BINARY_OP,
    NODE_INTEGER,
    NODE_IDENTIFIER,
    NODE_BLOCK,
    NODE_RETURN
} ASTNodeType;

typedef enum {
    TYPE_VOID,
    TYPE_I32
} DataType;

typedef struct ASTNode {
    ASTNodeType type;
    struct ASTNode* next; // Sibling nodes (e.g., statements in a block)
    
    union {
        // Literals and Identifiers
        struct {
            char* name;
            DataType data_type;
        } id;
        
        int64_t int_val;

        // Binary Operations (+, -, *, /)
        struct {
            struct ASTNode* left;
            struct ASTNode* right;
            TokenType op;
        } binary;

        // Variable Declarations (ለውጥ x = 10)
        struct {
            char* name;
            struct ASTNode* init;
            bool is_mutable;
        } var_decl;

        // Assignments (x = 20)
        struct {
            char* name;
            struct ASTNode* expr;
        } assign;

        // Functions (ተግባር ዋና())
        struct {
            char* name;
            struct ASTNode* body;
        } func;

        // Blocks or Compound Statements
        struct {
            struct ASTNode* statement;
        } block;

        // Return Statement
        struct {
            struct ASTNode* expr;
        } ret;
    };
} ASTNode;

ASTNode* ast_create_node(ASTNodeType type);
void ast_free(ASTNode* node);

#endif
