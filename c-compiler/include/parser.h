#ifndef AKSUM_PARSER_H
#define AKSUM_PARSER_H

#include "ast.h"
#include "diag.h"
#include "token.h"
#include <stdbool.h>

ASTNode *parser_parse(const TokenList *tokens, DiagList *diags);
char *aksum_format_ast(const ASTNode *program);

#endif
