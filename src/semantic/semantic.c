#include "semantic.h"
#include <stdlib.h>

SemanticAnalyzer* semantic_analyzer_create(void) {
    SemanticAnalyzer* analyzer = (SemanticAnalyzer*)malloc(sizeof(SemanticAnalyzer));
    if (!analyzer) return NULL;
    analyzer->symbols = NULL;
    analyzer->current_return_type = NULL;
    analyzer->in_function = false;
    analyzer->in_loop = false;
    analyzer->in_switch = false;
    analyzer->had_error = false;
    analyzer->error_count = 0;
    return analyzer;
}

bool semantic_analyze(SemanticAnalyzer* analyzer, ASTProgram* program) {
    if (!analyzer || !program) return false;
    return true;
}

void semantic_analyzer_destroy(SemanticAnalyzer* analyzer) {
    if (analyzer) free(analyzer);
}
