#include "parser/parser.h"
#include "lexer/lexer.h"
#include "lexer/token.h"
#include <stdlib.h>
#include <stdio.h>

// FORCE DECLARATION (If the header file is failing to provide it)
Token lexer_next_token(Lexer* lexer); 

// Helper to advance the parser state
static void advance(Parser* parser) {
    parser->previous = parser->current;
    parser->current = lexer_next_token(parser->lexer);
}

Parser* parser_create(Lexer* lexer) {
    if (!lexer) return NULL;
    Parser* parser = (Parser*)malloc(sizeof(Parser));
    if (!parser) return NULL;
    parser->lexer = lexer;
    parser->has_error = false;
    
    // Explicitly initialize tokens
    parser->current = (Token){TOKEN_EOF, NULL, 0, 0, 0, 0};
    parser->previous = (Token){TOKEN_EOF, NULL, 0, 0, 0, 0};
    
    advance(parser); 
    return parser;
}

ASTProgram* parser_parse(Parser* parser) {
    if (!parser) return NULL;
    
    ASTProgram* prog = (ASTProgram*)malloc(sizeof(ASTProgram));
    if (!prog) return NULL;
    
    while (parser->current.type != TOKEN_EOF) {
        advance(parser);
    }
    
    return prog;
}

void parser_destroy(Parser* parser) {
    if (parser) free(parser);
}
