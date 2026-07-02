#ifndef AKSUM_PARSER_H
#define AKSUM_PARSER_H

#include "lexer.h"
#include "ast.h"

typedef struct {
    Lexer* lexer;
    Token current;
    Token previous;
    bool had_error;
} Parser;

Parser parser_init(Lexer* lexer);
ASTNode* parse(Parser* parser);

#endif
