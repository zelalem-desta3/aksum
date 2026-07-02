#include "codegen.h"
#include <stdlib.h>
#include <string.h>

// Forward declarations of architecture-specific emission functions
void codegen_x86_64_emit_header(CodeGenerator* gen);
void codegen_arm64_emit_header(CodeGenerator* gen);
void codegen_riscv64_emit_header(CodeGenerator* gen);

CodeGenerator* codegen_create(IRModule* module, const char* output_file) {
    if (!module) return NULL;
    
    CodeGenerator* gen = (CodeGenerator*)malloc(sizeof(CodeGenerator));
    if (!gen) return NULL;
    
    gen->module = module;
    gen->out_path = strdup(output_file);
    gen->output = NULL;
    
    return gen;
}

bool codegen_generate(CodeGenerator* codegen) {
    if (!codegen || !codegen->out_path) return false;
    
    // Open the output file for writing the assembly source
    codegen->output = fopen(codegen->out_path, "w");
    if (!codegen->output) {
        return false;
    }
    
    // For now, default to x86_64 header generation pass.
    // You can later expand this with a conditional switch based on a configuration flag!
    codegen_x86_64_emit_header(codegen);
    
    // Core instruction selection loop over IR blocks will go here.
    fprintf(codegen->output, "; Assembly generation placeholder for AKSUM\n");
    
    fclose(codegen->output);
    codegen->output = NULL;
    return true;
}

void codegen_destroy(CodeGenerator* codegen) {
    if (!codegen) return;
    if (codegen->out_path) {
        free((void*)codegen->out_path);
    }
    if (codegen->output) {
        fclose(codegen->output);
    }
    free(codegen);
}
