#ifndef AKSUM_IR_H
#define AKSUM_IR_H

#include "../semantic/semantic.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    IR_NOP,
    IR_ADD, IR_SUB, IR_MUL, IR_DIV, IR_MOD,
    IR_AND, IR_OR, IR_XOR, IR_SHL, IR_SHR,
    IR_NEG, IR_NOT,
    IR_CMP_EQ, IR_CMP_NE, IR_CMP_LT, IR_CMP_GT, IR_CMP_LE, IR_CMP_GE,
    IR_LOAD, IR_STORE, IR_MOVE,
    IR_PTR_ADD, IR_PTR_SUB,
    IR_ALLOCA,
    IR_CALL, IR_RETURN,
    IR_JMP, IR_BRANCH,
    IR_LABEL,
    IR_GLOBAL, IR_STRING,
    IR_PHI, IR_SELECT,
    IR_CAST, IR_SIZEOF, IR_ALIGNOF,
    IR_MEMCPY, IR_MEMMOVE, IR_FREE,
    IR_DEBUG, IR_COMMENT
} IROpcode;

typedef struct IRValue {
    int kind;
    union {
        int64_t int_value;
        double float_value;
        const char* string_value;
        const char* label_name;
        const char* temp_name;
        const char* global_name;
        const char* param_name;
    };
    struct Type* type;
    bool is_const;
    uint32_t id;
} IRValue;

typedef struct IRInstruction {
    IROpcode opcode;
    IRValue* dest;
    IRValue* arg1;
    IRValue* arg2;
    IRValue* arg3;
    struct IRInstruction* next;
    struct IRInstruction* prev;
    bool is_terminator;
    bool has_side_effects;
    size_t line;
    size_t column;
    const char* filename;
    uint32_t id;
    
    union {
        struct {
            IRValue** args;
            size_t arg_count;
            size_t arg_capacity;
        } call;
        struct {
            IRValue** operands;
            size_t operand_count;
            size_t operand_capacity;
        } phi;
        struct {
            IRValue* condition;
            IRValue* true_value;
            IRValue* false_value;
        } select;
        struct {
            size_t size;
            size_t align;
        } alloca;
        struct {
            IRValue* dest_ptr;
            IRValue* src_ptr;
            size_t size;
        } memcpy_data;
        struct {
            const char* message;
        } debug;
        struct {
            const char* text;
        } comment;
    };
} IRInstruction;

typedef struct IRBlock {
    IRInstruction* head;
    IRInstruction* tail;
    struct IRBlock* next;
    struct IRBlock* prev;
    const char* name;
    size_t instruction_count;
    bool is_terminated;
    uint32_t id;
} IRBlock;

typedef struct IRFunction {
    const char* name;
    struct Type* type;
    IRBlock* entry_block;
    IRBlock* blocks;
    size_t block_count;
    size_t param_count;
    IRValue** params;
    bool is_defined;
    uint32_t id;
} IRFunction;

typedef struct IRModule {
    IRFunction** functions;
    size_t function_count;
    size_t function_capacity;
    
    IRValue** globals;
    size_t global_count;
    size_t global_capacity;
    
    IRValue** constants;
    size_t constant_count;
    size_t constant_capacity;
    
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
    const char* filename;
} IRModule;

IRModule* ir_module_create(const char* filename);
void ir_module_destroy(IRModule* module);

IRFunction* ir_function_create(IRModule* module, const char* name, Type* type);
IRBlock* ir_block_create(IRModule* module, IRFunction* function, const char* name);
IRInstruction* ir_instruction_create(IRModule* module, IROpcode opcode);
IRValue* ir_value_create(IRModule* module, int kind);

IRValue* ir_value_int(IRModule* module, int64_t value, Type* type);
IRValue* ir_value_float(IRModule* module, double value, Type* type);
IRValue* ir_value_string(IRModule* module, const char* value);
IRValue* ir_value_label(IRModule* module, const char* name);
IRValue* ir_value_temp(IRModule* module, Type* type);
IRValue* ir_value_global(IRModule* module, const char* name, Type* type);

void ir_print(IRModule* module);
void ir_print_function(IRFunction* function);
void ir_print_block(IRBlock* block);
void ir_print_instruction(IRInstruction* ins);
const char* ir_opcode_to_string(IROpcode opcode);

#endif
