#ifndef AKSUM_PARSER_H
#define AKSUM_PARSER_H

#include "lexer/lexer.h"
#include <stddef.h>

typedef struct ASTProgram {
    size_t function_count;
} ASTProgram;

typedef struct Parser {
    Lexer* lexer;
} Parser;

Parser* parser_create(Lexer* lexer);
void parser_destroy(Parser* parser);
ASTProgram* parser_parse(Parser* parser);
void ast_program_destroy(ASTProgram* program);

#endif
