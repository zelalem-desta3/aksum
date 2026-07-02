#include "parser.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void advance(Parser* parser) {
    parser->previous = parser->current;
    while (true) {
        if (lexer_next_token(parser->lexer, &parser->current)) {
            if (parser->current.type != TOKEN_ERROR) break;
            fprintf(stderr, "[%zu:%zu] ስህተት: ያልታወቀ ምልክት\n", parser->current.line, parser->current.column);
            parser->had_error = true;
        }
    }
}

static bool check(Parser* parser, TokenType type) {
    return parser->current.type == type;
}

static bool match(Parser* parser, TokenType type) {
    if (!check(parser, type)) return false;
    advance(parser);
    return true;
}

static void consume(Parser* parser, TokenType type, const char* message) {
    if (parser->current.type == type) {
        advance(parser);
        return;
    }
    fprintf(stderr, "[%zu:%zu] ስህተት: %s\n", parser->current.line, parser->current.column, message);
    parser->had_error = true;
}

static ASTNode* expression(Parser* parser);

static ASTNode* primary(Parser* parser) {
    if (match(parser, TOKEN_INTEGER)) {
        ASTNode* node = ast_create_node(NODE_INTEGER);
        char* token_str = strndup(parser->previous.start, parser->previous.length);
        node->int_val = strtoll(token_str, NULL, 10);
        free(token_str);
        return node;
    }

    if (match(parser, TOKEN_IDENTIFIER)) {
        ASTNode* node = ast_create_node(NODE_IDENTIFIER);
        node->id.name = strndup(parser->previous.start, parser->previous.length);
        return node;
    }

    if (match(parser, TOKEN_LPAREN)) {
        ASTNode* node = expression(parser);
        consume(parser, TOKEN_RPAREN, "')' ተጠበቀ");
        return node;
    }

    return NULL;
}

static ASTNode* multiplication(Parser* parser) {
    ASTNode* expr = primary(parser);
    while (match(parser, TOKEN_STAR) || match(parser, TOKEN_SLASH)) {
        TokenType op = parser->previous.type;
        ASTNode* right = primary(parser);
        ASTNode* binary = ast_create_node(NODE_BINARY_OP);
        binary->binary.left = expr;
        binary->binary.right = right;
        binary->binary.op = op;
        expr = binary;
    }
    return expr;
}

static ASTNode* addition(Parser* parser) {
    ASTNode* expr = multiplication(parser);
    while (match(parser, TOKEN_PLUS) || match(parser, TOKEN_MINUS)) {
        TokenType op = parser->previous.type;
        ASTNode* right = multiplication(parser);
        ASTNode* binary = ast_create_node(NODE_BINARY_OP);
        binary->binary.left = expr;
        binary->binary.right = right;
        binary->binary.op = op;
        expr = binary;
    }
    return expr;
}

static ASTNode* expression(Parser* parser) {
    return addition(parser);
}

static ASTNode* statement(Parser* parser) {
    if (match(parser, TOKEN_KW_VAR)) { // ለውጥ
        consume(parser, TOKEN_IDENTIFIER, "የተለዋዋጭ ስም ተጠበቀ");
        char* name = strndup(parser->previous.start, parser->previous.length);
        
        ASTNode* init = NULL;
        if (match(parser, TOKEN_EQUAL)) {
            init = expression(parser);
        }
        
        ASTNode* node = ast_create_node(NODE_VARIABLE_DECL);
        node->var_decl.name = name;
        node->var_decl.init = init;
        node->var_decl.is_mutable = true;
        return node;
    }

    if (match(parser, TOKEN_KW_RETURN)) { // ተመለስ
        ASTNode* node = ast_create_node(NODE_RETURN);
        node->ret.expr = expression(parser);
        return node;
    }

    // Fallback expression assignment check
    ASTNode* expr = expression(parser);
    if (expr && expr->type == NODE_IDENTIFIER && match(parser, TOKEN_EQUAL)) {
        ASTNode* node = ast_create_node(NODE_ASSIGN);
        node->assign.name = strdup(expr->id.name);
        node->assign.expr = expression(parser);
        ast_free(expr);
        return node;
    }
    return expr;
}

static ASTNode* block(Parser* parser) {
    ASTNode* head = NULL;
    ASTNode* tail = NULL;
    
    while (!check(parser, TOKEN_RBRACE) && !check(parser, TOKEN_EOF)) {
        ASTNode* stmt = statement(parser);
        if (stmt) {
            if (!head) {
                head = stmt;
                tail = stmt;
            } else {
                tail->next = stmt;
                tail = stmt;
            }
        }
    }
    consume(parser, TOKEN_RBRACE, "'}' ተጠበቀ");
    
    ASTNode* node = ast_create_node(NODE_BLOCK);
    node->block.statement = head;
    return node;
}

Parser parser_init(Lexer* lexer) {
    Parser parser = {.lexer = lexer, .had_error = false};
    advance(&parser);
    return parser;
}

ASTNode* parse(Parser* parser) {
    ASTNode* program = ast_create_node(NODE_PROGRAM);
    ASTNode* head = NULL;
    ASTNode* tail = NULL;

    while (!check(parser, TOKEN_EOF)) {
        if (match(parser, TOKEN_KW_FUNC)) { // ተግባር
            consume(parser, TOKEN_IDENTIFIER, "የተግባር ስም ተጠበቀ");
            char* name = strndup(parser->previous.start, parser->previous.length);
            
            consume(parser, TOKEN_LPAREN, "'(' ተጠበቀ");
            consume(parser, TOKEN_RPAREN, "')' ተጠበቀ");
            consume(parser, TOKEN_LBRACE, "'{' ተጠበቀ");
            
            ASTNode* body = block(parser);
            ASTNode* func_node = ast_create_node(NODE_FUNCTION);
            func_node->func.name = name;
            func_node->func.body = body;
            
            if (!head) {
                head = func_node;
                tail = func_node;
            } else {
                tail->next = func_node;
                tail = func_node;
            }
        } else {
            advance(parser); // Skip unexpected tokens at top level safely
        }
    }
    program->block.statement = head;
    return program;
}
