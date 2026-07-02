#include "codegen.h"
#include <stdlib.h>
#include <string.h>

static int get_stack_offset(CodeGenerator* gen, const char* name) {
    for (int i = 0; i < gen->var_count; i++) {
        if (strcmp(gen->vars[i].name, name) == 0) {
            return gen->vars[i].offset;
        }
    }
    // Allocate new local slot on the stack
    gen->current_stack_offset -= 8;
    gen->vars[gen->var_count].name = strdup(name);
    gen->vars[gen->var_count].offset = gen->current_stack_offset;
    gen->var_count++;
    return gen->current_stack_offset;
}

static void codegen_free_vars(CodeGenerator* gen) {
    for (int i = 0; i < gen->var_count; i++) {
        free(gen->vars[i].name);
    }
}

static void load_operand(CodeGenerator* gen, const char* operand, const char* reg) {
    if (!operand) return;
    
    // Check if operand is a numeric literal
    char* endptr;
    long long val = strtoll(operand, &endptr, 10);
    if (*endptr == '\0') {
        fprintf(gen->output, "        movq    $%lld, %s\n", val, reg);
    } else {
        // Resolve variable stack slot
        int offset = get_stack_offset(gen, operand);
        fprintf(gen->output, "        movq    %d(%%rbp), %s\n", offset, reg);
    }
}

void codegen_run(IRProgram* program, const char* output_filename) {
    CodeGenerator gen = {
        .output = fopen(output_filename, "w"),
        .var_count = 0,
        .current_stack_offset = 0
    };

    if (!gen.output) return;

    // Output Assembly Header
    fprintf(gen.output, "        .text\n");

    IRInstruction* ins = program->head;
    while (ins) {
        switch (ins->opcode) {
            case IR_FUNC_START:
                if (strcmp(ins->dest, "ዋና") == 0) {
                    fprintf(gen.output, "        .globl  main\n");
                    fprintf(gen.output, "main:\n");
                } else {
                    fprintf(gen.output, "        .globl  %s\n", ins->dest);
                    fprintf(gen.output, "%s:\n", ins->dest);
                }
                fprintf(gen.output, "        pushq   %%rbp\n");
                fprintf(gen.output, "        movq    %%rsp, %%rbp\n");
                // Pre-allocate a safe static 48-byte stack frame cushion for locals/temps
                fprintf(gen.output, "        subq    $48, %%rsp\n");
                break;

            case IR_FUNC_END:
                fprintf(gen.output, "        leave\n");
                fprintf(gen.output, "        ret\n\n");
                break;

            case IR_ASSIGN:
                load_operand(&gen, ins->arg1, "%%rax");
                int dest_offset = get_stack_offset(&gen, ins->dest);
                fprintf(gen.output, "        movq    %%rax, %d(%%rbp)\n", dest_offset);
                break;

            case IR_ADD:
                load_operand(&gen, ins->arg1, "%%rax");
                load_operand(&gen, ins->arg2, "%%rcx");
                fprintf(gen.output, "        addq    %%rcx, %%rax\n");
                int add_dest = get_stack_offset(&gen, ins->dest);
                fprintf(gen.output, "        movq    %%rax, %d(%%rbp)\n", add_dest);
                break;

            case IR_SUB:
                // Bug fix isolation logic applied here
                load_operand(&gen, ins->arg1, "%%rax"); // Load minuend (e.g., 150) into accumulator
                load_operand(&gen, ins->arg2, "%%rcx"); // Load subtrahend (e.g., 25) into temporary
                fprintf(gen.output, "        subq    %%rcx, %%rax\n"); // rax = rax - rcx
                int sub_dest = get_stack_offset(&gen, ins->dest);
                fprintf(gen.output, "        movq    %%rax, %d(%%rbp)\n", sub_dest);
                break;

            case IR_MUL:
                load_operand(&gen, ins->arg1, "%%rax");
                load_operand(&gen, ins->arg2, "%%rcx");
                fprintf(gen.output, "        imulq   %%rcx, %%rax\n");
                int mul_dest = get_stack_offset(&gen, ins->dest);
                fprintf(gen.output, "        movq    %%rax, %d(%%rbp)\n", mul_dest);
                break;

            case IR_RETURN:
                load_operand(&gen, ins->dest, "%%rax"); // Return value placed in standard SysV ABI return register
                fprintf(gen.output, "        leave\n");
                fprintf(gen.output, "        ret\n");
                break;

            default:
                break;
        }
        ins = ins->next;
    }

    codegen_free_vars(&gen);
    fclose(gen.output);
}
