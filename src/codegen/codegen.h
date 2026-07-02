#ifndef AKSUM_CODEGEN_H
#define AKSUM_CODEGEN_H

#include "../ir/ir.h"
#include <stdio.h>
#include <stdbool.h>

typedef enum {
    TARGET_X86_64,
    TARGET_ARM64,
    TARGET_RISCV64
} TargetArch;

typedef struct {
    IRModule* module;
    FILE* output;
    const char* filename;
    TargetArch arch;
    bool debug_info;
    bool optimize;
    IRFunction* current_function;
    IRBlock* current_block;
    int label_counter;
    int string_counter;
    int stack_size;
} CodeGenerator;

CodeGenerator* codegen_create(IRModule* module, const char* filename, TargetArch arch);
void codegen_destroy(CodeGenerator* gen);
bool codegen_generate(CodeGenerator* gen);

#endif
