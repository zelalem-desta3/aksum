#include "codegen.h"

void codegen_riscv64_emit_header(CodeGenerator* gen) {
    fprintf(gen->output, "        .section .text\n");
    fprintf(gen->output, "        .globl main\n");
    fprintf(gen->output, "        .align 2\n\n");
}
