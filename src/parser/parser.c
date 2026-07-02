#include "parser.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

Parser* parser_create(Lexer* lexer) {
    Parser* parser = malloc(sizeof(Parser));
    if (!parser) return NULL;
    
    parser->lexer = lexer;
    parser->program = ast_program_create();
    parser->had_error = false;
    parser->panic_mode = false;
    parser->in_loop = false;
    parser->in_switch = false;
    parser->loop_depth = 0;
    parser->error_count = 0;
    
    parser->current.type = TOKEN_EOF;
    parser->previous.type = TOKEN_EOF;
    
    return parser;
}

void parser_destroy(Parser* parser) {
    if (!parser) return;
    if (parser->program) ast_program_destroy(parser->program);
    free(parser);
}

void parser_advance(Parser* parser) {
    parser->previous = parser->current;
    if (!lexer_next_token(parser->lexer, &parser->current)) {
        parser->current.type = TOKEN_EOF;
    }
}

bool parser_match(Parser* parser, TokenType type) {
    if (parser->current.type == type) {
        parser_advance(parser);
        return true;
    }
    return false;
}

bool parser_check(Parser* parser, TokenType type) {
    return parser->current.type == type;
}

void parser_consume(Parser* parser, TokenType type, const char* message) {
    if (parser->current.type == type) {
        parser_advance(parser);
        return;
    }
    fprintf(stderr, "ስህተት: %s\n", message);
    parser->had_error = true;
    parser->panic_mode = true;
}

void parser_synchronize(Parser* parser) {
    parser->panic_mode = false;
    
    while (parser->current.type != TOKEN_EOF) {
        if (parser->current.type == TOKEN_SEMICOLON) {
            parser_advance(parser);
            return;
        }
        
        switch (parser->current.type) {
            case TOKEN_KW_FUNC:
            case TOKEN_KW_STRUCT:
            case TOKEN_KW_ENUM:
            case TOKEN_KW_VAR:
            case TOKEN_KW_CONST:
            case TOKEN_KW_IF:
            case TOKEN_KW_WHILE:
            case TOKEN_KW_FOR:
            case TOKEN_KW_RETURN:
            case TOKEN_KW_SWITCH:
                return;
            default:
                break;
        }
        parser_advance(parser);
    }
}

// Forward declaration
ASTBlock* parser_parse_block(Parser* parser);

ASTProgram* parser_parse(Parser* parser) {
    if (!parser) return NULL;
    
    parser_advance(parser);
    
    while (parser->current.type != TOKEN_EOF) {
        // Parse function definition
        if (parser_match(parser, TOKEN_KW_FUNC)) {
            ASTNode* func = ast_node_create(NODE_FUNCTION);
            
            // Function name
            parser_consume(parser, TOKEN_IDENTIFIER, "Expected function name");
            func->func.name = parser->previous.start;
            func->func.name_len = parser->previous.length;
            func->line = parser->previous.line;
            func->column = parser->previous.column;
            
            // Parameters
            parser_consume(parser, TOKEN_LPAREN, "Expected '('");
            while (parser->current.type != TOKEN_RPAREN && parser->current.type != TOKEN_EOF) {
                // Skip parameters for simplicity
                if (parser_match(parser, TOKEN_IDENTIFIER)) {
                    parser_consume(parser, TOKEN_COLON, "Expected ':'");
                    parser_consume(parser, TOKEN_IDENTIFIER, "Expected type");
                }
                if (!parser_match(parser, TOKEN_COMMA)) break;
            }
            parser_consume(parser, TOKEN_RPAREN, "Expected ')'");
            
            // Optional return type
            if (parser_match(parser, TOKEN_COLON)) {
                parser_consume(parser, TOKEN_IDENTIFIER, "Expected return type");
                func->func.return_type = ast_identifier(parser->previous.start,
                                                       parser->previous.length,
                                                       parser->previous.line,
                                                       parser->previous.column);
            }
            
            // Function body
            parser_consume(parser, TOKEN_LBRACE, "Expected '{'");
            func->func.body = (ASTNode*)parser_parse_block(parser);
            parser_consume(parser, TOKEN_RBRACE, "Expected '}'");
            
            ast_program_add_function(parser->program, func);
            continue;
        }
        
        parser_advance(parser);
    }
    
    parser->program->has_errors = parser->had_error;
    printf("✅ Parsed %zu functions\n", parser->program->function_count);
    return parser->program;
}

ASTBlock* parser_parse_block(Parser* parser) {
    ASTBlock* block = ast_block_create();
    
    while (parser->current.type != TOKEN_RBRACE && parser->current.type != TOKEN_EOF) {
        // Parse return statement
        if (parser_match(parser, TOKEN_KW_RETURN)) {
            ASTNode* ret = ast_node_create(NODE_RETURN);
            
            if (parser->current.type != TOKEN_SEMICOLON) {
                // Parse return value (simplified)
                if (parser_match(parser, TOKEN_INTEGER)) {
                    ret->return_stmt.value = ast_literal_int(parser->previous.int_value,
                                                            parser->previous.line,
                                                            parser->previous.column);
                } else if (parser_match(parser, TOKEN_STRING)) {
                    ret->return_stmt.value = ast_literal_string(parser->previous.string_value,
                                                               parser->previous.length,
                                                               parser->previous.line,
                                                               parser->previous.column);
                } else if (parser_match(parser, TOKEN_IDENTIFIER)) {
                    ret->return_stmt.value = ast_identifier(parser->previous.start,
                                                           parser->previous.length,
                                                           parser->previous.line,
                                                           parser->previous.column);
                }
            }
            parser_consume(parser, TOKEN_SEMICOLON, "Expected ';'");
            ast_block_add_statement(block, (ASTNode*)ret);
        } else {
            // Skip other statements for now
            parser_advance(parser);
        }
    }
    
    return block;
}
