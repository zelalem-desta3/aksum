#ifndef AKSUM_CODEGEN_H
#define AKSUM_CODEGEN_H

#include "ir.h"
#include <stdio.h>

typedef struct {
    char* name;
    int offset;
} StackMap;

typedef struct {
    FILE* output;
    StackMap vars[256];
    int var_count;
    int current_stack_offset;
} CodeGenerator;

void codegen_run(IRProgram* program, const char* output_filename);

#endif
