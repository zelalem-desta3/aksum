#ifndef IR_H
#define IR_H

#include <stddef.h>
#include <stdbool.h>
#include "semantic/type.h" // Reuse your existing Type and TypeKind structures

typedef enum {
    IR_ADD,
    IR_SUB,
    IR_MUL,
    IR_DIV,
    IR_RETURN,
    IR_SWITCH,
    IR_INDIRECT_BRANCH,
    IR_UNREACHABLE
} IROpcode;

typedef enum {
    IR_VALUE_CONST,
    IR_VALUE_VAR,
    IR_VALUE_TEMP
} IRValueKind;

typedef struct {
    IRValueKind kind;
    int int_val;
    const char* temp_name;
    Type* type;
} IRValue;

typedef struct IRInstruction {
    IROpcode opcode;
    IRValue* dest;
    IRValue* arg1;
    IRValue* arg2;
    struct IRInstruction* next;
} IRInstruction;

typedef struct IRBlock {
    const char* label;
    IRInstruction* head;
    IRInstruction* tail;
    struct IRBlock* next;
} IRBlock;

typedef struct {
    const char* name;
    Type* return_type;
    IRBlock* entry_block;
    struct IRBlock* blocks_head;
} IRFunction;

typedef struct {
    const char* filename;
    IRFunction** functions;
    size_t function_count;
} IRModule;

IRModule* ir_module_create(const char* filename);
void ir_module_destroy(IRModule* module);

IRFunction* ir_function_create(IRModule* module, const char* name, Type* return_type);
IRBlock* ir_block_create(IRModule* module, IRFunction* func, const char* label);

IRInstruction* ir_instruction_create(IRModule* module, IROpcode opcode);
IRValue* ir_value_int(IRModule* module, int value, Type* type);

const char* ir_opcode_to_string(IROpcode opcode);

#endif
