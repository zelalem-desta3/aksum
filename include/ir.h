#ifndef AKSUM_IR_H
#define AKSUM_IR_H

#include "ast.h"

typedef enum {
    IR_ASSIGN,
    IR_ADD,
    IR_SUB,
    IR_MUL,
    IR_DIV,
    IR_RETURN,
    IR_LABEL,
    IR_FUNC_START,
    IR_FUNC_END
} IROpcode;

typedef struct IRInstruction {
    IROpcode opcode;
    char* dest;
    char* arg1;
    char* arg2;
    struct IRInstruction* next;
} IRInstruction;

typedef struct {
    IRInstruction* head;
    IRInstruction* tail;
    int temp_counter;
} IRProgram;

IRProgram* ir_program_init(void);
void ir_generate(IRProgram* program, ASTNode* node);
void ir_program_print(IRProgram* program);
void ir_program_free(IRProgram* program);

#endif
