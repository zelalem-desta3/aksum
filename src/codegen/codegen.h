#ifndef CODEGEN_H
#define CODEGEN_H

#include "ir/ir.h"
#include <stdbool.h>
#include <stdio.h>

typedef struct {
    IRModule* module;
    const char* out_path;
    FILE* output; // Added file descriptor handle for architecture backends
} CodeGenerator;

CodeGenerator* codegen_create(IRModule* module, const char* output_file);
bool codegen_generate(CodeGenerator* codegen);
void codegen_destroy(CodeGenerator* codegen);

#endif
