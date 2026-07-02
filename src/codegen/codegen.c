#include "codegen.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

CodeGenerator* codegen_create(IRModule* module, const char* filename, TargetArch arch) {
    CodeGenerator* gen = malloc(sizeof(CodeGenerator));
    if (!gen) return NULL;
    memset(gen, 0, sizeof(CodeGenerator));
    gen->module = module;
    gen->filename = filename;
    gen->arch = arch;
    gen->debug_info = true;
    gen->optimize = true;
    gen->output = fopen(filename, "w");
    if (!gen->output) {
        fprintf(stderr, "Cannot open output file: %s\n", filename);
        free(gen);
        return NULL;
    }
    return gen;
}

void codegen_destroy(CodeGenerator* gen) {
    if (!gen) return;
    if (gen->output) fclose(gen->output);
    free(gen);
}

static const char* get_value_string(IRValue* val) {
    if (!val) return "0";
    if (val->kind == 0) { // INT
        static char buf[32];
        snprintf(buf, sizeof(buf), "$%ld", val->int_value);
        return buf;
    }
    if (val->kind == 4) { // TEMP
        return val->temp_name ? val->temp_name : "tmp";
    }
    return "0";
}

static void emit_instruction(CodeGenerator* gen, IRInstruction* ins) {
    if (!ins) return;
    switch (ins->opcode) {
        case IR_MOVE: {
            const char* dest = get_value_string(ins->dest);
            const char* src = get_value_string(ins->arg1);
            fprintf(gen->output, "        movq    %s, %s\n", src, dest);
            break;
        }
        case IR_RETURN: {
            if (ins->arg1) {
                if (ins->arg1->kind == 0) {
                    fprintf(gen->output, "        movq    $%ld, %%rax\n", ins->arg1->int_value);
                } else {
                    const char* val = get_value_string(ins->arg1);
                    fprintf(gen->output, "        movq    %s, %%rax\n", val);
                }
            } else {
                fprintf(gen->output, "        movl    $0, %%eax\n");
            }
            fprintf(gen->output, "        leave\n");
            fprintf(gen->output, "        retq\n");
            break;
        }
        default:
            break;
    }
}

bool codegen_generate(CodeGenerator* gen) {
    if (!gen || !gen->output) return false;

    fprintf(gen->output, "        .text\n");
    fprintf(gen->output, "        .globl main\n");
    fprintf(gen->output, "        .globl aksum_main\n");
    fprintf(gen->output, "        .globl aksum_print\n");
    fprintf(gen->output, "        .globl aksum_println\n\n");

    fprintf(gen->output, "main:\n");
    fprintf(gen->output, "        pushq   %%rbp\n");
    fprintf(gen->output, "        movq    %%rsp, %%rbp\n");
    fprintf(gen->output, "        callq   aksum_main\n");
    fprintf(gen->output, "        movl    $0, %%eax\n");
    fprintf(gen->output, "        popq    %%rbp\n");
    fprintf(gen->output, "        retq\n\n");

    fprintf(gen->output, "aksum_main:\n");
    fprintf(gen->output, "        pushq   %%rbp\n");
    fprintf(gen->output, "        movq    %%rsp, %%rbp\n");
    fprintf(gen->output, "        subq    $32, %%rsp\n");

    int emitted = 0;
    if (gen->module && gen->module->function_count > 0) {
        IRFunction* func = gen->module->functions[0];
        if (func) {
            IRBlock* block = func->blocks;
            while (block) {
                IRInstruction* ins = block->head;
                while (ins) {
                    emit_instruction(gen, ins);
                    emitted++;
                    ins = ins->next;
                }
                block = block->next;
            }
        }
    }

    // Only emit fallback if NO instructions were emitted
    if (emitted == 0) {
        fprintf(gen->output, "        movl    $0, %%eax\n");
        fprintf(gen->output, "        leave\n");
        fprintf(gen->output, "        retq\n");
    }

    fflush(gen->output);
    printf("✅ Code generation complete: %s\n", gen->filename);
    printf("   Emitted %d IR instructions\n", emitted);
    return true;
}
