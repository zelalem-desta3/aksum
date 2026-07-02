#ifndef AKSUM_PARSER_H
#define AKSUM_PARSER_H

#include "../lexer/lexer.h"
#include "ast.h"
#include <stdbool.h>

typedef struct {
    Lexer* lexer;
    Token current;
    Token previous;
    ASTProgram* program;
    bool had_error;
    bool panic_mode;
    bool in_loop;
    bool in_switch;
    size_t loop_depth;
    size_t error_count;
} Parser;

Parser* parser_create(Lexer* lexer);
void parser_destroy(Parser* parser);
ASTProgram* parser_parse(Parser* parser);

#endif
