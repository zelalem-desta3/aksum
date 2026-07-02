#ifndef PARSER_H
#define PARSER_H

#include <stdbool.h>
#include "../lexer/lexer.h"
#include "ast.h"

typedef struct {
    Lexer* lexer;
    Token current;
    Token previous;
    bool has_error;
} Parser;

Parser* parser_create(Lexer* lexer);
ASTProgram* parser_parse(Parser* parser);
void parser_destroy(Parser* parser);

#endif
