#include "codegen.h"

void codegen_x86_64_emit_header(CodeGenerator* gen) {
    fprintf(gen->output, "        .section __TEXT,__text,regular,pure_instructions\n");
    fprintf(gen->output, "        .globl _main\n");
    fprintf(gen->output, "        .p2align 2\n\n");
}
