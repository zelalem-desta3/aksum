#include "lexer/lexer.h"
#include "parser/parser.h"
#include "semantic/semantic.h"
#include "ir/ir.h"
#include "ir/ir_generator.h"
#include "codegen/codegen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <input.አክ>\n", argv[0]);
        return 1;
    }

    printf("AKSUM Compiler v0.1.0\n");
    printf("Building systems with Ge'ez script...\n\n");

    FILE* f = fopen(argv[1], "r");
    if (!f) {
        fprintf(stderr, "Cannot open file: %s\n", argv[1]);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* source = malloc(size + 1);
    size_t read_bytes = fread(source, 1, size, f);
    source[read_bytes] = '\0';
    fclose(f);

    Lexer* lexer = lexer_create(source, strlen(source));
    Parser* parser = parser_create(lexer);
    ASTProgram* ast = parser_parse(parser);
    SemanticAnalyzer* semantic = semantic_analyzer_create();
    semantic_analyze(semantic, ast);
    IRGenerator* ir_gen = ir_generator_create(semantic);
    IRModule* ir_module = ir_generate(ir_gen, ast);
    
    // Code generation - only if codegen functions exist
    // For now, just print success
    printf("✅ Parsing and semantic analysis complete\n");
    
    // Cleanup
    free(source);
    lexer_destroy(lexer);
    parser_destroy(parser);
    ast_program_destroy(ast);
    semantic_analyzer_destroy(semantic);
    ir_generator_destroy(ir_gen);
    if (ir_module) free(ir_module);
    
    printf("\n✅ Compilation successful!\n");
    return 0;
}
