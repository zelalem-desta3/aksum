#ifndef AKSUM_AST_H
#define AKSUM_AST_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    NODE_PROGRAM,
    NODE_FUNCTION,
    NODE_PARAMETER,
    NODE_BLOCK,
    NODE_STATEMENT,
    NODE_BINARY,
    NODE_UNARY,
    NODE_LITERAL,
    NODE_IDENTIFIER,
    NODE_ASSIGNMENT,
    NODE_CALL,
    NODE_VARIABLE,
    NODE_STRUCT,
    NODE_ENUM,
    NODE_UNION,
    NODE_IF,
    NODE_WHILE,
    NODE_FOR,
    NODE_RETURN,
    NODE_SWITCH,
    NODE_CASE,
    NODE_DEFER,
    NODE_BREAK,
    NODE_CONTINUE,
    NODE_IMPORT,
    NODE_TYPE_ALIAS
} NodeType;

typedef enum {
    LITERAL_INT,
    LITERAL_FLOAT,
    LITERAL_STRING,
    LITERAL_BOOL,
    LITERAL_CHAR,
    LITERAL_NULL
} LiteralType;

typedef enum {
    STATEMENT_EXPRESSION,
    STATEMENT_IF,
    STATEMENT_WHILE,
    STATEMENT_FOR,
    STATEMENT_RETURN,
    STATEMENT_SWITCH,
    STATEMENT_DEFER,
    STATEMENT_BREAK,
    STATEMENT_CONTINUE,
    STATEMENT_VARIABLE,
    STATEMENT_BLOCK
} StatementType;

typedef struct ASTNode {
    NodeType type;
    struct ASTNode* next;
    struct ASTNode* parent;
    size_t line;
    size_t column;
    void* data;
    
    union {
        struct {
            const char* name;
            size_t name_len;
        } identifier;
        struct {
            LiteralType type;
            union {
                int64_t int_value;
                double float_value;
                char* string_value;
                size_t string_length;
                bool bool_value;
                uint32_t char_value;
            };
        } literal;
        struct {
            struct ASTNode* left;
            struct ASTNode* right;
            int op;
        } binary;
        struct {
            struct ASTNode* operand;
            int op;
        } unary;
        struct {
            struct ASTNode* left;
            struct ASTNode* right;
            int op;
        } assignment;
        struct {
            struct ASTNode* callee;
            struct ASTNode** args;
            size_t arg_count;
            size_t arg_capacity;
        } call;
        struct {
            struct ASTNode* condition;
            struct ASTNode* then_block;
            struct ASTNode* else_block;
            bool has_else;
        } if_stmt;
        struct {
            struct ASTNode* condition;
            struct ASTNode* body;
        } while_stmt;
        struct {
            struct ASTNode* init;
            struct ASTNode* condition;
            struct ASTNode* increment;
            struct ASTNode* body;
        } for_stmt;
        struct {
            struct ASTNode* value;
        } return_stmt;
        struct {
            const char* name;
            size_t name_len;
            struct ASTNode* type;
            struct ASTNode* init;
            bool is_mutable;
            bool is_const;
            bool is_global;
        } var_decl;
        struct {
            const char* name;
            size_t name_len;
            struct ASTNode** params;
            size_t param_count;
            struct ASTNode* return_type;
            struct ASTNode* body;
            bool is_void;
            bool has_return;
        } func;
        struct {
            const char* name;
            size_t name_len;
            struct ASTNode** fields;
            size_t field_count;
        } struct_def;
        struct {
            const char* name;
            size_t name_len;
            struct ASTNode** variants;
            size_t variant_count;
        } enum_def;
        struct {
            struct ASTNode* value;
            struct ASTNode** cases;
            size_t case_count;
            struct ASTNode* default_case;
        } switch_stmt;
        struct {
            struct ASTNode* value;
            struct ASTNode* body;
        } case_stmt;
        struct {
            struct ASTNode* value;
        } defer_stmt;
        struct {
            const char* path;
            size_t path_len;
            const char* alias;
            size_t alias_len;
        } import;
    };
} ASTNode;

typedef struct {
    struct ASTNode** statements;
    size_t count;
    size_t capacity;
} ASTBlock;

typedef struct {
    struct ASTNode** functions;
    size_t function_count;
    struct ASTNode** globals;
    size_t global_count;
    struct ASTNode** imports;
    size_t import_count;
    struct ASTNode** types;
    size_t type_count;
    bool has_errors;
    const char* filename;
} ASTProgram;

ASTProgram* ast_program_create(void);
void ast_program_destroy(ASTProgram* program);
ASTNode* ast_node_create(NodeType type);
void ast_node_destroy(ASTNode* node);
ASTBlock* ast_block_create(void);
void ast_block_destroy(ASTBlock* block);

#endif
