#ifndef AKSUM_IR_H
#define AKSUM_IR_H

#include "ast.h"
#include "diag.h"
#include "semantic.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    IR_TY_VOID = 0,
    IR_TY_I8,
    IR_TY_I16,
    IR_TY_I32,
    IR_TY_I64,
    IR_TY_U8,
    IR_TY_U16,
    IR_TY_U32,
    IR_TY_U64,
    IR_TY_F32,
    IR_TY_F64,
    IR_TY_BOOL,
    IR_TY_CHAR,
    IR_TY_STR,
    IR_TY_ARRAY,
    IR_TY_STRUCT,
    IR_TY_PTR
} IRType;

typedef enum {
    OP_NONE = 0,
    OP_IMM_I64,
    OP_IMM_F64,
    OP_IMM_STR,
    OP_TEMP,
    OP_VAR
} IROperandKind;

typedef struct {
    IROperandKind kind;
    IRType type;
    union {
        int64_t imm_i64;
        double imm_f64;
        size_t str_id;
        int temp_id;
        struct {
            char *name;
            int slot_id;
        } var;
    } as;
} IROperand;

typedef enum {
    IR_MOV = 0,
    IR_PHI,
    IR_ADD,
    IR_SUB,
    IR_MUL,
    IR_DIV,
    IR_MOD,
    IR_UDIV,
    IR_UMOD,
    IR_FADD,
    IR_FSUB,
    IR_FMUL,
    IR_FDIV,
    IR_BIT_AND,
    IR_BIT_OR,
    IR_BIT_XOR,
    IR_SHL,
    IR_SHR,
    IR_USHR,
    IR_EQ,
    IR_NEQ,
    IR_LT,
    IR_LTE,
    IR_GT,
    IR_GTE,
    IR_ULT,
    IR_ULTE,
    IR_UGT,
    IR_UGTE,
    IR_FEQ,
    IR_FNEQ,
    IR_FLT,
    IR_FLTE,
    IR_FGT,
    IR_FGTE,
    IR_NEG,
    IR_FNEG,
    IR_NOT,
    IR_BIT_NOT,
    IR_CAST,
    IR_STR_CONCAT,
    IR_ARRAY_NEW,
    IR_ARRAY_PUSH,
    IR_ARRAY_GET,
    IR_ARRAY_SET,
    IR_STRUCT_NEW,
    IR_STRUCT_GET,
    IR_STRUCT_SET,
    IR_ADDR_OF,
    IR_LOAD,
    IR_STORE,
    IR_ARG,
    IR_CALL,
    IR_CALL_INDIRECT,
    IR_FN_ADDR,
    IR_GLOBAL_GET,
    IR_GLOBAL_SET,
    IR_PRINT_VAL,
    IR_PRINT_SPACE,
    IR_PRINT_NL,
    IR_STACK_ALLOC,
    IR_GLOBAL_ADDR,
    IR_VLOAD,
    IR_VSTORE,
    IR_HW_OP,
    /* Terminators */
    IR_JMP,
    IR_BR,
    IR_RET
} IROpcode;

typedef struct {
    size_t pred_bb;
    IROperand value;
} IRPhiIncoming;

typedef struct {
    IROpcode opcode;
    IROperand dest;
    IROperand src1;
    IROperand src2;
    IRPhiIncoming *phi_args;
    size_t phi_count;
    char *call_target;
    int call_argc;
    bool is_c_abi;
    size_t target_bb;
    size_t false_bb;
    size_t line;
    size_t column;
} IRInst;

typedef struct {
    size_t id;
    char *label;
    IRInst *insts;
    size_t inst_count;
    size_t inst_cap;
    size_t *preds;
    size_t pred_count;
    size_t *succs;
    size_t succ_count;
    bool terminated;
} IRBasicBlock;

typedef struct {
    char *name;
    char *asm_name;
    char *export_name;
    char *source_file;
    IRType return_type;
    int param_count;
    char **param_names;
    IRType *param_types;
    int *param_slots;
    char **local_names;
    int local_count;
    int temp_count;
    IRBasicBlock *blocks;
    size_t block_count;
    size_t block_cap;
    bool in_ssa;
    bool is_no_mangle;
    bool is_entry;
    bool is_naked;
    char *section_name;
    uint64_t align_bytes;
} IRFunction;

typedef struct {
    char *name;
    IRType return_type;
    IRType *param_types;
    int param_count;
    bool is_variadic;
} IRExternFn;

typedef struct {
    size_t byte_offset;
    char *sym_name;
    int64_t addend;
} IRGlobalReloc;

typedef struct {
    char *name;
    char *asm_name;
    char *section_name;
    IRType type;
    bool is_const;
    bool is_no_mangle;
    bool is_static_data;
    uint64_t align_bytes;
    size_t byte_size;
    uint8_t *init_bytes;
    IRGlobalReloc *relocs;
    size_t reloc_count;
} IRGlobal;

typedef struct {
    char *source_file;
    char **strings;
    size_t string_count;
    size_t string_cap;
    IRGlobal *globals;
    size_t global_count;
    size_t global_cap;
    IRFunction *functions;
    size_t function_count;
    size_t function_cap;
    IRExternFn *extern_fns;
    size_t extern_fn_count;
    int opt_level;
    bool opt_size;
    int size_opt_level;
} IRModule;

IRModule *ir_lower(const ASTNode *program, const SemanticContext *ctx, DiagList *diags);
void ir_module_free(IRModule *mod);
void ir_module_dump(const IRModule *mod);
bool ir_verify(const IRModule *mod, DiagList *diags);
void ir_rebuild_cfg(IRFunction *fn);
void ir_module_rebuild_cfg(IRModule *mod);
void ir_construct_ssa(IRModule *mod);
void ir_destruct_ssa(IRModule *mod);
void ir_optimize(IRModule *mod, bool constant_folding, bool dce);
void ir_optimize_level(IRModule *mod, int opt_level, bool opt_size);
void ir_optimize_ssa(IRModule *mod, int opt_level, bool opt_size, bool keep_ssa);

char *ir_mangle_func_name(const char *name);

#endif
