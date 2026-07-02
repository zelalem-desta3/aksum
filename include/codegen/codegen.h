#ifndef AKSUM_CODEGEN_H
#define AKSUM_CODEGEN_H

#include "ir/ir.h"
#include <stdbool.h>

typedef enum {
    TARGET_X86_64,
    TARGET_ARM64,
    TARGET_RISCV64
} TargetArch;

typedef struct CodeGenerator {
    IRModule* ir_module;
    const char* output_file;
    TargetArch arch;
    bool debug_info;
    bool optimize;
} CodeGenerator;

CodeGenerator* codegen_create(IRModule* module, const char* output_file, TargetArch arch);
void codegen_destroy(CodeGenerator* codegen);
bool codegen_generate(CodeGenerator* codegen);

#endif
