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
    
    for (size_t i = 0; i < module->global_count; i++) {
        free(module->globals[i]);
    }
    free(module->globals);
    
    for (size_t i = 0; i < module->constant_count; i++) {
        free(module->constants[i]);
    }
    free(module->constants);
    
    for (size_t i = 0; i < module->string_count; i++) {
        free(module->strings[i]);
    }
    free(module->strings);
    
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

IRValue* ir_value_float(IRModule* module, double value, Type* type) {
    IRValue* val = ir_value_create(module, 1);
    val->float_value = value;
    val->type = type;
    val->is_const = true;
    return val;
}

IRValue* ir_value_string(IRModule* module, const char* value) {
    IRValue* val = ir_value_create(module, 2);
    val->string_value = value;
    val->is_const = true;
    
    if (module->string_count >= module->string_capacity) {
        module->string_capacity = module->string_capacity == 0 ? 4 : module->string_capacity * 2;
        module->strings = realloc(module->strings, module->string_capacity * sizeof(IRValue*));
    }
    module->strings[module->string_count++] = val;
    
    return val;
}

IRValue* ir_value_label(IRModule* module, const char* name) {
    IRValue* val = ir_value_create(module, 3);
    val->label_name = name;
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

IRValue* ir_value_global(IRModule* module, const char* name, Type* type) {
    IRValue* val = ir_value_create(module, 5);
    val->global_name = name;
    val->type = type;
    
    if (module->global_count >= module->global_capacity) {
        module->global_capacity = module->global_capacity == 0 ? 4 : module->global_capacity * 2;
        module->globals = realloc(module->globals, module->global_capacity * sizeof(IRValue*));
    }
    module->globals[module->global_count++] = val;
    
    return val;
}

const char* ir_opcode_to_string(IROpcode opcode) {
    switch (opcode) {
        case IR_NOP: return "nop";
        case IR_ADD: return "add";
        case IR_SUB: return "sub";
        case IR_MUL: return "mul";
        case IR_DIV: return "div";
        case IR_MOD: return "mod";
        case IR_AND: return "and";
        case IR_OR: return "or";
        case IR_XOR: return "xor";
        case IR_SHL: return "shl";
        case IR_SHR: return "shr";
        case IR_NEG: return "neg";
        case IR_NOT: return "not";
        case IR_CMP_EQ: return "cmp_eq";
        case IR_CMP_NE: return "cmp_ne";
        case IR_CMP_LT: return "cmp_lt";
        case IR_CMP_GT: return "cmp_gt";
        case IR_CMP_LE: return "cmp_le";
        case IR_CMP_GE: return "cmp_ge";
        case IR_LOAD: return "load";
        case IR_STORE: return "store";
        case IR_MOVE: return "move";
        case IR_PTR_ADD: return "ptr_add";
        case IR_PTR_SUB: return "ptr_sub";
        case IR_ALLOCA: return "alloca";
        case IR_CALL: return "call";
        case IR_RETURN: return "return";
        case IR_JMP: return "jmp";
        case IR_BRANCH: return "branch";
        case IR_LABEL: return "label";
        case IR_GLOBAL: return "global";
        case IR_STRING: return "string";
        case IR_PHI: return "phi";
        case IR_SELECT: return "select";
        case IR_CAST: return "cast";
        case IR_SIZEOF: return "sizeof";
        case IR_ALIGNOF: return "alignof";
        case IR_MEMCPY: return "memcpy";
        case IR_MEMMOVE: return "memmove";
        case IR_FREE: return "free";
        case IR_DEBUG: return "debug";
        case IR_COMMENT: return "comment";
        default: return "unknown";
    }
}

void ir_print(IRModule* module) {
    if (!module) return;
    
    printf("\n=== IR Module ===\n");
    printf("Filename: %s\n", module->filename ? module->filename : "<unknown>");
    
    for (size_t i = 0; i < module->function_count; i++) {
        ir_print_function(module->functions[i]);
    }
    printf("=== End IR ===\n");
}

void ir_print_function(IRFunction* function) {
    if (!function) return;
    
    printf("\nFunction: %s\n", function->name);
    printf("  Blocks: %zu\n", function->block_count);
    
    IRBlock* block = function->blocks;
    while (block) {
        ir_print_block(block);
        block = block->next;
    }
}

void ir_print_block(IRBlock* block) {
    if (!block) return;
    
    printf("\n  Block: %s [%u]\n", block->name ? block->name : "<unnamed>", block->id);
    
    IRInstruction* ins = block->head;
    while (ins) {
        printf("    ");
        ir_print_instruction(ins);
        printf("\n");
        ins = ins->next;
    }
}

void ir_print_instruction(IRInstruction* ins) {
    if (!ins) return;
    
    printf("%s", ir_opcode_to_string(ins->opcode));
    
    if (ins->dest) {
        printf(" %s", ins->dest->temp_name ? ins->dest->temp_name : 
                     ins->dest->global_name ? ins->dest->global_name : "<dest>");
    }
    
    if (ins->arg1) {
        printf(" %s", ins->arg1->temp_name ? ins->arg1->temp_name :
                     ins->arg1->label_name ? ins->arg1->label_name :
                     ins->arg1->int_value ? "const" : "<arg>");
    }
    
    if (ins->arg2) {
        printf(", %s", ins->arg2->temp_name ? ins->arg2->temp_name :
                       ins->arg2->label_name ? ins->arg2->label_name :
                       ins->arg2->int_value ? "const" : "<arg>");
    }
}
