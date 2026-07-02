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

ASTProgram* parser_parse(Parser* parser) {
    if (!parser) return NULL;
    
    parser_advance(parser);
    
    while (parser->current.type != TOKEN_EOF) {
        if (parser_match(parser, TOKEN_KW_IMPORT)) {
            parser_advance(parser);
            parser_consume(parser, TOKEN_SEMICOLON, "Expected ';'");
            continue;
        }
        
        if (parser_match(parser, TOKEN_KW_FUNC)) {
            parser_consume(parser, TOKEN_IDENTIFIER, "Expected function name");
            parser_consume(parser, TOKEN_LPAREN, "Expected '('");
            
            while (parser->current.type != TOKEN_RPAREN) {
                if (parser_match(parser, TOKEN_IDENTIFIER)) {
                    parser_consume(parser, TOKEN_COLON, "Expected ':'");
                    parser_consume(parser, TOKEN_IDENTIFIER, "Expected type");
                }
                if (!parser_match(parser, TOKEN_COMMA)) break;
            }
            parser_consume(parser, TOKEN_RPAREN, "Expected ')'");
            
            if (parser_match(parser, TOKEN_COLON)) {
                parser_consume(parser, TOKEN_IDENTIFIER, "Expected return type");
            }
            
            parser_consume(parser, TOKEN_LBRACE, "Expected '{'");
            
            while (parser->current.type != TOKEN_RBRACE && parser->current.type != TOKEN_EOF) {
                if (parser_match(parser, TOKEN_KW_RETURN)) {
                    if (parser->current.type != TOKEN_SEMICOLON) {
                        parser_advance(parser);
                    }
                    parser_consume(parser, TOKEN_SEMICOLON, "Expected ';'");
                } else {
                    parser_advance(parser);
                }
            }
            
            parser_consume(parser, TOKEN_RBRACE, "Expected '}'");
            continue;
        }
        
        parser_advance(parser);
    }
    
    parser->program->has_errors = parser->had_error;
    return parser->program;
}#include "parser.h"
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

ASTProgram* parser_parse(Parser* parser) {
    if (!parser) return NULL;
    
    parser_advance(parser);
    
    while (parser->current.type != TOKEN_EOF) {
        if (parser_match(parser, TOKEN_KW_IMPORT)) {
            parser_advance(parser);
            parser_consume(parser, TOKEN_SEMICOLON, "Expected ';'");
            continue;
        }
        
        if (parser_match(parser, TOKEN_KW_FUNC)) {
            parser_consume(parser, TOKEN_IDENTIFIER, "Expected function name");
            parser_consume(parser, TOKEN_LPAREN, "Expected '('");
            
            while (parser->current.type != TOKEN_RPAREN) {
                if (parser_match(parser, TOKEN_IDENTIFIER)) {
                    parser_consume(parser, TOKEN_COLON, "Expected ':'");
                    parser_consume(parser, TOKEN_IDENTIFIER, "Expected type");
                }
                if (!parser_match(parser, TOKEN_COMMA)) break;
            }
            parser_consume(parser, TOKEN_RPAREN, "Expected ')'");
            
            if (parser_match(parser, TOKEN_COLON)) {
                parser_consume(parser, TOKEN_IDENTIFIER, "Expected return type");
            }
            
            parser_consume(parser, TOKEN_LBRACE, "Expected '{'");
            
            while (parser->current.type != TOKEN_RBRACE && parser->current.type != TOKEN_EOF) {
                if (parser_match(parser, TOKEN_KW_RETURN)) {
                    if (parser->current.type != TOKEN_SEMICOLON) {
                        parser_advance(parser);
                    }
                    parser_consume(parser, TOKEN_SEMICOLON, "Expected ';'");
                } else {
                    parser_advance(parser);
                }
            }
            
            parser_consume(parser, TOKEN_RBRACE, "Expected '}'");
            continue;
        }
        
        parser_advance(parser);
    }
    
    parser->program->has_errors = parser->had_error;
    return parser->program;
}
