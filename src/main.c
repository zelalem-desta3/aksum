#include "lexer/lexer.h"
#include "parser/parser.h"
#include "semantic/semantic.h"
#include "ir/ir.h"
#include "ir/ir_generator.h"
#include "ir/optimizer.h"
#include "codegen/codegen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <time.h>

typedef struct {
    const char* input_file;
    const char* output_file;
    const char* target;
    int optimize_level;
    bool emit_asm;
    bool emit_ir;
    bool debug_info;
    bool verbose;
    bool no_link;
    bool dump_ast;
    bool dump_tokens;
} CompilerOptions;

void print_usage(const char* program) {
    printf("AKSUM Compiler v0.1.0\n");
    printf("Usage: %s [options] <input.አክ>\n\n", program);
    printf("Options:\n");
    printf("  -o <file>       Output file name\n");
    printf("  -target <arch>  Target architecture (x86_64, arm64, riscv64)\n");
    printf("  -O0, -O1, -O2   Optimization level (default: O2)\n");
    printf("  -O3             Aggressive optimization\n");
    printf("  -S              Emit assembly\n");
    printf("  -emit-ir        Emit intermediate representation\n");
    printf("  -g              Generate debug information\n");
    printf("  -v              Verbose output\n");
    printf("  -c              Compile only, don't link\n");
    printf("  -dump-ast       Dump AST\n");
    printf("  -dump-tokens    Dump tokens\n");
    printf("  -h              Print this help\n");
}

bool parse_options(int argc, char** argv, CompilerOptions* options) {
    memset(options, 0, sizeof(CompilerOptions));
    options->target = "x86_64";
    options->optimize_level = 2;
    options->output_file = "a.out";
    
    int opt;
    while ((opt = getopt(argc, argv, "o:O:Sgvch")) != -1) {
        switch (opt) {
            case 'o':
                options->output_file = optarg;
                break;
            case 'O':
                if (optarg[0] >= '0' && optarg[0] <= '3') {
                    options->optimize_level = optarg[0] - '0';
                } else {
                    fprintf(stderr, "Invalid optimization level: %s\n", optarg);
                    return false;
                }
                break;
            case 'S':
                options->emit_asm = true;
                break;
            case 'g':
                options->debug_info = true;
                break;
            case 'v':
                options->verbose = true;
                break;
            case 'c':
                options->no_link = true;
                break;
            case 'h':
                print_usage(argv[0]);
                exit(0);
            default:
                print_usage(argv[0]);
                return false;
        }
    }
    
    if (optind >= argc) {
        fprintf(stderr, "No input file specified\n");
        return false;
    }
    
    options->input_file = argv[optind];
    return true;
}

char* read_source(const char* filename) {
    FILE* f = fopen(filename, "r");
    if (!f) {
        fprintf(stderr, "Cannot open input file: %s\n", filename);
        return NULL;
    }
    
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    char* source = malloc(size + 1);
    if (!source) {
        fclose(f);
        return NULL;
    }
    
    fread(source, 1, size, f);
    source[size] = '\0';
    fclose(f);
    
    return source;
}

int main(int argc, char** argv) {
    printf("AKSUM Compiler v0.1.0\n");
    printf("Copyright (c) 2026 ZLX + ChatGPT\n");
    printf("Building the future of systems programming with Ge'ez script\n\n");
    
    clock_t start_time = clock();
    
    CompilerOptions options;
    if (!parse_options(argc, argv, &options)) {
        return 1;
    }
    
    if (options.verbose) {
        printf("Input file: %s\n", options.input_file);
        printf("Output file: %s\n", options.output_file);
        printf("Target: %s\n", options.target);
        printf("Optimization level: %d\n", options.optimize_level);
        printf("Debug info: %s\n", options.debug_info ? "yes" : "no");
        printf("\n");
    }
    
    char* source = read_source(options.input_file);
    if (!source) {
        return 1;
    }
    
    Lexer* lexer = lexer_create(source, strlen(source));
    if (!lexer) {
        free(source);
        fprintf(stderr, "Failed to create lexer\n");
        return 1;
    }
    
    Parser* parser = parser_create(lexer);
    if (!parser) {
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "Failed to create parser\n");
        return 1;
    }
    
    ASTProgram* ast = parser_parse(parser);
    if (!ast) {
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "Parsing failed\n");
        return 1;
    }
    
    SemanticAnalyzer* semantic = semantic_analyzer_create();
    if (!semantic) {
        ast_program_destroy(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "Failed to create semantic analyzer\n");
        return 1;
    }
    
    bool semantic_ok = semantic_analyze(semantic, ast);
    if (options.verbose) {
        printf("Semantic analysis: %s\n", semantic_ok ? "SUCCESS" : "FAILED");
    }
    
    if (!semantic_ok) {
        semantic_analyzer_destroy(semantic);
        ast_program_destroy(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        return 1;
    }
    
    IRGenerator* ir_gen = ir_generator_create(semantic);
    if (!ir_gen) {
        semantic_analyzer_destroy(semantic);
        ast_program_destroy(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "Failed to create IR generator\n");
        return 1;
    }
    
    IRModule* ir_module = ir_generate(ir_gen, ast);
    if (!ir_module) {
        ir_generator_destroy(ir_gen);
        semantic_analyzer_destroy(semantic);
        ast_program_destroy(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "IR generation failed\n");
        return 1;
    }
    
    if (options.optimize_level > 0) {
        OptimizationFlags flags = {
            .constant_folding = true,
            .dead_code_elimination = true,
            .strength_reduction = true,
            .copy_propagation = true,
            .algebraic_simplification = true,
            .peephole_optimization = true
        };
        ir_optimize(ir_module, &flags);
    }
    
    if (options.emit_ir) {
        ir_print(ir_module);
    }
    
    TargetArch arch = TARGET_X86_64;
    if (strcmp(options.target, "x86_64") == 0) {
        arch = TARGET_X86_64;
    } else if (strcmp(options.target, "arm64") == 0) {
        arch = TARGET_ARM64;
    } else if (strcmp(options.target, "riscv64") == 0) {
        arch = TARGET_RISCV64;
    } else {
        fprintf(stderr, "Unknown target: %s\n", options.target);
        return 1;
    }
    
    CodeGenerator* codegen = codegen_create(ir_module, options.output_file, arch);
    if (!codegen) {
        ir_module_destroy(ir_module);
        ir_generator_destroy(ir_gen);
        semantic_analyzer_destroy(semantic);
        ast_program_destroy(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "Failed to create code generator\n");
        return 1;
    }
    
    codegen->debug_info = options.debug_info;
    codegen->optimize = options.optimize_level > 0;
    
    bool codegen_ok = codegen_generate(codegen);
    if (!codegen_ok) {
        codegen_destroy(codegen);
        ir_module_destroy(ir_module);
        ir_generator_destroy(ir_gen);
        semantic_analyzer_destroy(semantic);
        ast_program_destroy(ast);
        parser_destroy(parser);
        lexer_destroy(lexer);
        free(source);
        fprintf(stderr, "Code generation failed\n");
        return 1;
    }
    
    clock_t end_time = clock();
    double elapsed = (double)(end_time - start_time) / CLOCKS_PER_SEC;
    
    codegen_destroy(codegen);
    ir_module_destroy(ir_module);
    ir_generator_destroy(ir_gen);
    semantic_analyzer_destroy(semantic);
    ast_program_destroy(ast);
    parser_destroy(parser);
    lexer_destroy(lexer);
    free(source);
    
    printf("\n✅ Compilation successful!\n");
    printf("   Output: %s\n", options.output_file);
    printf("   Time: %.3f seconds\n", elapsed);
    
    return 0;
}
