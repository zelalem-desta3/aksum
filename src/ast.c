#include "ast.h"
#include <stdlib.h>
#include <string.h>

ASTNode* ast_create_node(ASTNodeType type) {
    ASTNode* node = calloc(1, sizeof(ASTNode));
    if (node) {
        node->type = type;
    }
    return node;
}

void ast_free(ASTNode* node) {
    if (!node) return;
    
    // Free sub-trees depending on types
    switch (node->type) {
        case NODE_PROGRAM:
        case NODE_BLOCK:
            ast_free(node->block.statement);
            break;
        case NODE_FUNCTION:
            free(node->func.name);
            ast_free(node->func.body);
            break;
        case NODE_VARIABLE_DECL:
            free(node->var_decl.name);
            ast_free(node->var_decl.init);
            break;
        case NODE_ASSIGN:
            free(node->assign.name);
            ast_free(node->assign.expr);
            break;
        case NODE_BINARY_OP:
            ast_free(node->binary.left);
            ast_free(node->binary.right);
            break;
        case NODE_IDENTIFIER:
            free(node->id.name);
            break;
        case NODE_RETURN:
            ast_free(node->ret.expr);
            break;
        default:
            break;
    }
    
    ast_free(node->next);
    free(node);
}
