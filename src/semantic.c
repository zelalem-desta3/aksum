#include "semantic.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static SymbolTable* scope_create(SymbolTable* parent) {
    SymbolTable* table = calloc(1, sizeof(SymbolTable));
    table->parent = parent;
    return table;
}

static void scope_free(SymbolTable* table) {
    if (!table) return;
    Symbol* current = table->head;
    while (current) {
        Symbol* next = current->next;
        free(current->name);
        free(current);
        current = next;
    }
    free(table);
}

static void symbol_insert(SymbolTable* table, const char* name, DataType type, bool is_initialized) {
    Symbol* sym = calloc(1, sizeof(Symbol));
    sym->name = strdup(name);
    sym->type = type;
    sym->is_initialized = is_initialized;
    sym->next = table->head;
    table->head = sym;
}

static Symbol* symbol_lookup(SymbolTable* table, const char* name) {
    SymbolTable* current_table = table;
    while (current_table) {
        Symbol* sym = current_table->head;
        while (sym) {
            if (strcmp(sym->name, name) == 0) {
                return sym;
            }
            sym = sym->next;
        }
        current_table = current_table->parent;
    }
    return NULL;
}

SemanticAnalyzer semantic_analyzer_init(void) {
    SemanticAnalyzer analyzer = {
        .current_scope = scope_create(NULL),
        .had_error = false
    };
    return analyzer;
}

void semantic_analyzer_free(SemanticAnalyzer* analyzer) {
    while (analyzer->current_scope) {
        SymbolTable* parent = analyzer->current_scope->parent;
        scope_free(analyzer->current_scope);
        analyzer->current_scope = parent;
    }
}

static DataType analyze_expression(SemanticAnalyzer* analyzer, ASTNode* expr) {
    if (!expr) return TYPE_VOID;

    switch (expr->type) {
        case NODE_INTEGER:
            return TYPE_I32;

        case NODE_IDENTIFIER: {
            Symbol* sym = symbol_lookup(analyzer->current_scope, expr->id.name);
            if (!sym) {
                fprintf(stderr, "ስህተት: ያልታወቀ ተለዋዋጭ '%s'\n", expr->id.name);
                analyzer->had_error = true;
                return TYPE_VOID;
            }
            if (!sym->is_initialized) {
                fprintf(stderr, "ስህተት: ተለዋዋጭ '%s' ዋጋ አልተሰጠውም\n", expr->id.name);
                analyzer->had_error = true;
            }
            return sym->type;
        }

        case NODE_BINARY_OP: {
            DataType left_t = analyze_expression(analyzer, expr->binary.left);
            DataType right_t = analyze_expression(analyzer, expr->binary.right);
            
            if (left_t != TYPE_I32 || right_t != TYPE_I32) {
                fprintf(stderr, "ስህተት: የአይነት አለመመሳሰል በሂሳብ ስሌት ላይ\n");
                analyzer->had_error = true;
                return TYPE_VOID;
            }
            return TYPE_I32;
        }
        default:
            return TYPE_VOID;
    }
}

void semantic_analyze(SemanticAnalyzer* analyzer, ASTNode* node) {
    if (!node) return;

    switch (node->type) {
        case NODE_PROGRAM:
            semantic_analyze(analyzer, node->block.statement);
            break;

        case NODE_FUNCTION: {
            // Push function scope
            analyzer->current_scope = scope_create(analyzer->current_scope);
            semantic_analyze(analyzer, node->func.body);
            // Pop function scope
            SymbolTable* parent = analyzer->current_scope->parent;
            scope_free(analyzer->current_scope);
            analyzer->current_scope = parent;
            break;
        }

        case NODE_BLOCK: {
            analyzer->current_scope = scope_create(analyzer->current_scope);
            
            ASTNode* stmt = node->block.statement;
            while (stmt) {
                semantic_analyze(analyzer, stmt);
                stmt = stmt->next;
            }
            
            SymbolTable* parent = analyzer->current_scope->parent;
            scope_free(analyzer->current_scope);
            analyzer->current_scope = parent;
            break;
        }

        case NODE_VARIABLE_DECL: {
            Symbol* existing = symbol_lookup(analyzer->current_scope, node->var_decl.name);
            if (existing && existing == analyzer->current_scope->head) {
                fprintf(stderr, "ስህተት: ተለዋዋጭ '%s' እንደገና ተደንግጓል\n", node->var_decl.name);
                analyzer->had_error = true;
                break;
            }
            
            bool has_init = (node->var_decl.init != NULL);
            if (has_init) {
                DataType init_t = analyze_expression(analyzer, node->var_decl.init);
                if (init_t != TYPE_I32) {
                    fprintf(stderr, "ስህተት: የአይነት አለመመሳሰል ተለዋዋጭ '%s' ሲደነገግ\n", node->var_decl.name);
                    analyzer->had_error = true;
                }
            }
            symbol_insert(analyzer->current_scope, node->var_decl.name, TYPE_I32, has_init);
            break;
        }

        case NODE_ASSIGN: {
            Symbol* sym = symbol_lookup(analyzer->current_scope, node->assign.name);
            if (!sym) {
                fprintf(stderr, "ስህተት: ያልታወቀ ተለዋዋጭ '%s' በዋጋ ምደባ ላይ\n", node->assign.name);
                analyzer->had_error = true;
                break;
            }
            DataType expr_t = analyze_expression(analyzer, node->assign.expr);
            if (sym->type != expr_t) {
                fprintf(stderr, "ስህተት: የአይነት አለመመሳሰል በምደባ ላይ ለ'%s'\n", node->assign.name);
                analyzer->had_error = true;
            }
            sym->is_initialized = true;
            break;
        }

        case NODE_RETURN:
            analyze_expression(analyzer, node->ret.expr);
            break;

        default:
            break;
    }

    if (node->next) {
        semantic_analyze(analyzer, node->next);
    }
}
