#include "ir.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

IRModule* ir_module_create(const char* filename) {
    IRModule* module = malloc(sizeof(IRModule));
    if (!module) return NULL;
    memset(module, 0, sizeof(IRModule));
    module->filename = filename;
    module->next_value_id = 1;
    module->next_block_id = 1;
    module->next_function_id = 1;
    module->debug_mode = true;
    return module;
}

void ir_module_destroy(IRModule* module) {
    if (!module) return;
    for (size_t i = 0; i < module->function_count; i++) {
        free(module->functions[i]);
    }
    free(module->functions);
    free(module);
}

IRFunction* ir_function_create(IRModule* module, const char* name, Type* type) {
    if (!module) return NULL;
    IRFunction* func = malloc(sizeof(IRFunction));
    if (!func) return NULL;
    memset(func, 0, sizeof(IRFunction));
    func->name = name;
    func->type = type;
    func->id = module->next_function_id++;
    if (module->function_count >= module->function_capacity) {
        module->function_capacity = module->function_capacity == 0 ? 4 : module->function_capacity * 2;
        module->functions = realloc(module->functions, module->function_capacity * sizeof(IRFunction*));
    }
    module->functions[module->function_count++] = func;
    module->current_function = func;
    return func;
}

IRBlock* ir_block_create(IRModule* module, IRFunction* function, const char* name) {
    if (!module || !function) return NULL;
    IRBlock* block = malloc(sizeof(IRBlock));
    if (!block) return NULL;
    memset(block, 0, sizeof(IRBlock));
    block->name = name;
    block->id = module->next_block_id++;
    if (function->blocks) {
        IRBlock* last = function->blocks;
        while (last->next) last = last->next;
        last->next = block;
        block->prev = last;
    } else {
        function->blocks = block;
        if (!function->entry_block) function->entry_block = block;
    }
    function->block_count++;
    module->current_block = block;
    return block;
}

IRInstruction* ir_instruction_create(IRModule* module, IROpcode opcode) {
    if (!module) return NULL;
    IRInstruction* ins = malloc(sizeof(IRInstruction));
    if (!ins) return NULL;
    memset(ins, 0, sizeof(IRInstruction));
    ins->opcode = opcode;
    ins->id = module->next_value_id++;
    if (module->current_block) {
        if (module->current_block->tail) {
            module->current_block->tail->next = ins;
            ins->prev = module->current_block->tail;
        } else {
            module->current_block->head = ins;
        }
        module->current_block->tail = ins;
        module->current_block->instruction_count++;
    }
    module->current_instruction = ins;
    return ins;
}

IRValue* ir_value_create(IRModule* module, int kind) {
    if (!module) return NULL;
    IRValue* value = malloc(sizeof(IRValue));
    if (!value) return NULL;
    memset(value, 0, sizeof(IRValue));
    value->kind = kind;
    value->id = module->next_value_id++;
    return value;
}

IRValue* ir_value_int(IRModule* module, int64_t value, Type* type) {
    IRValue* val = ir_value_create(module, 0);
    val->int_value = value;
    val->type = type;
    val->is_const = true;
    return val;
}

IRValue* ir_value_temp(IRModule* module, Type* type) {
    static char name[64];
    snprintf(name, sizeof(name), "t%d", module->next_value_id);
    IRValue* val = ir_value_create(module, 4);
    val->temp_name = strdup(name);
    val->type = type;
    return val;
}
