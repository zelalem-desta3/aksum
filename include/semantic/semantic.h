#ifndef AKSUM_SEMANTIC_H
#define AKSUM_SEMANTIC_H

#include "parser/parser.h"
#include <stdbool.h>

typedef struct SemanticAnalyzer {
    int error_count;
} SemanticAnalyzer;

SemanticAnalyzer* semantic_analyzer_create(void);
void semantic_analyzer_destroy(SemanticAnalyzer* analyzer);
bool semantic_analyze(SemanticAnalyzer* analyzer, ASTProgram* program);

#endif
