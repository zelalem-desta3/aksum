#include "ir.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

IRProgram* ir_program_init(void) {
    return calloc(1, sizeof(IRProgram));
}

static IRInstruction* ir_emit(IRProgram* program, IROpcode opcode, const char* dest, const char* arg1, const char* arg2) {
    IRInstruction* ins = calloc(1, sizeof(IRInstruction));
    ins->opcode = opcode;
    if (dest) ins->dest = strdup(dest);
    if (arg1) ins->arg1 = strdup(arg1);
    if (arg2) ins->arg2 = strdup(arg2);
    
    if (!program->head) {
        program->head = ins;
        program->tail = ins;
    } else {
        program->tail->next = ins;
        program->tail = ins;
    }
    return ins;
}

static char* new_temp(IRProgram* program) {
    char buf[32];
    snprintf(buf, sizeof(buf), "t%d", program->temp_counter++);
    return strdup(buf);
}

static char* ir_generate_expression(IRProgram* program, ASTNode* expr) {
    if (!expr) return NULL;

    switch (expr->type) {
        case NODE_INTEGER: {
            char buf[32];
            snprintf(buf, sizeof(buf), "%lld", (long long)expr->int_val);
            return strdup(buf);
        }

        case NODE_IDENTIFIER:
            return strdup(expr->id.name);

        case NODE_BINARY_OP: {
            char* left = ir_generate_expression(program, expr->binary.left);
            char* right = ir_generate_expression(program, expr->binary.right);
            char* dest = new_temp(program);
            
            IROpcode op;
            switch (expr->binary.op) {
                case TOKEN_PLUS:  op = IR_ADD; break;
                case TOKEN_MINUS: op = IR_SUB; break;
                case TOKEN_STAR:  op = IR_MUL; break;
                case TOKEN_SLASH: op = IR_DIV; break;
                default: return NULL;
            }
            
            ir_emit(program, op, dest, left, right);
            free(left);
            free(right);
            return dest;
        }
        default:
            return NULL;
    }
}

void ir_generate(IRProgram* program, ASTNode* node) {
    if (!node) return;

    switch (node->type) {
        case NODE_PROGRAM:
            ir_generate(program, node->block.statement);
            break;

        case NODE_FUNCTION:
            ir_emit(program, IR_FUNC_START, node->func.name, NULL, NULL);
            ir_generate(program, node->func.body);
            ir_emit(program, IR_FUNC_END, node->func.name, NULL, NULL);
            break;

        case NODE_BLOCK: {
            ASTNode* stmt = node->block.statement;
            while (stmt) {
                ir_generate(program, stmt);
                stmt = stmt->next;
            }
            break;
        }

        case NODE_VARIABLE_DECL: {
            if (node->var_decl.init) {
                char* val = ir_generate_expression(program, node->var_decl.init);
                ir_emit(program, IR_ASSIGN, node->var_decl.name, val, NULL);
                free(val);
            }
            break;
        }

        case NODE_ASSIGN: {
            char* val = ir_generate_expression(program, node->assign.expr);
            ir_emit(program, IR_ASSIGN, node->assign.name, val, NULL);
            free(val);
            break;
        }

        case NODE_RETURN: {
            char* val = ir_generate_expression(program, node->ret.expr);
            ir_emit(program, IR_RETURN, val, NULL, NULL);
            free(val);
            break;
        }

        default:
            break;
    }

    if (node->next) {
        ir_generate(program, node->next);
    }
}

void ir_program_print(IRProgram* program) {
    IRInstruction* curr = program->head;
    while (curr) {
        switch (curr->opcode) {
            case IR_FUNC_START: printf("ተግባር %s:\n", curr->dest); break;
            case IR_FUNC_END:   printf("ተግባር_ማብቂያ %s\n\n", curr->dest); break;
            case IR_ASSIGN:     printf("  %s = %s\n", curr->dest, curr->arg1); break;
            case IR_ADD:        printf("  %s = %s + %s\n", curr->dest, curr->arg1, curr->arg2); break;
            case IR_SUB:        printf("  %s = %s - %s\n", curr->dest, curr->arg1, curr->arg2); break;
            case IR_MUL:        printf("  %s = %s * %s\n", curr->dest, curr->arg1, curr->arg2); break;
            case IR_DIV:        printf("  %s = %s / %s\n", curr->dest, curr->arg1, curr->arg2); break;
            case IR_RETURN:     printf("  ተመለስ %s\n", curr->dest); break;
            default: break;
        }
        curr = curr->next;
    }
}

void ir_program_free(IRProgram* program) {
    if (!program) return;
    IRInstruction* curr = program->head;
    while (curr) {
        IRInstruction* next = curr->next;
        free(curr->dest);
        free(curr->arg1);
        free(curr->arg2);
        free(curr);
        current = next;
    }
    free(program);
}
