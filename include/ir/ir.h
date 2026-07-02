#ifndef AKSUM_IR_H
#define AKSUM_IR_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum {
    IR_NOP,
    IR_ADD,
    IR_SUB,
    IR_MUL,
    IR_DIV,
    IR_MOD,
    IR_LOAD,
    IR_STORE,
    IR_MOVE,
    IR_CALL,
    IR_RETURN,
    IR_JMP,
    IR_BRANCH,
    IR_LABEL,
    IR_SWITCH,
    IR_INDIRECT_BRANCH,
    IR_UNREACHABLE
} IROpcode;

typedef struct Type {
    enum { TYPE_KIND_INT, TYPE_KIND_VOID } kind;
    int width;
} Type;

typedef struct IRValue {
    int kind; // 0 = Int constant, 2 = String, 4 = Temp/Variable Reference
    int64_t int_value;
    const char* string_value;
    char* temp_name;
    Type* type;
    bool is_const;
    uint32_t id;
} IRValue;

typedef struct IRInstruction {
    IROpcode opcode;
    uint32_t id;
    IRValue* dest;
    IRValue* arg1;
    IRValue* arg2;
    struct IRInstruction* prev;
    struct IRInstruction* next;
} IRInstruction;

typedef struct IRBlock {
    const char* name;
    uint32_t id;
    IRInstruction* head;
    IRInstruction* tail;
    size_t instruction_count;
    bool is_terminated;
    struct IRBlock* prev;
    struct IRBlock* next;
} IRBlock;

typedef struct IRFunction {
    const char* name;
    Type* type;
    uint32_t id;
    IRBlock* blocks;
    IRBlock* entry_block;
    size_t block_count;
} IRFunction;

typedef struct IRModule {
    const char* filename;
    IRFunction** functions;
    size_t function_count;
    size_t function_capacity;
    IRValue** strings;
    size_t string_count;
    size_t string_capacity;
    
    IRFunction* current_function;
    IRBlock* current_block;
    IRInstruction* current_instruction;
    
    uint32_t next_value_id;
    uint32_t next_block_id;
    uint32_t next_function_id;
    bool debug_mode;
} IRModule;

IRModule* ir_module_create(const char* filename);
void ir_module_destroy(IRModule* module);
IRFunction* ir_function_create(IRModule* module, const char* name, Type* type);
IRBlock* ir_block_create(IRModule* module, IRFunction* function, const char* name);
IRInstruction* ir_instruction_create(IRModule* module, IROpcode opcode);
IRValue* ir_value_create(IRModule* module, int kind);
IRValue* ir_value_int(IRModule* module, int64_t value, Type* type);
IRValue* ir_value_string(IRModule* module, const char* value);
IRValue* ir_value_temp(IRModule* module, Type* type);
const char* ir_opcode_to_string(IROpcode opcode);
void ir_print(IRModule* module);

#endif
