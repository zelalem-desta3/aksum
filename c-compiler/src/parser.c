#include "parser.h"
#include "mem.h"
#include <stdio.h>
#include <string.h>

#define MAX_PARSE_DEPTH 256

typedef struct {
    char *alias;
    DataType type;
    char *struct_name;
    TypeDesc *type_desc;
} TypeAlias;

typedef struct {
    const TokenList *tokens;
    size_t current;
    DiagList *diags;
    int depth;
    TypeAlias *aliases;
    size_t alias_count;
    bool pending_gt;
} Parser;

static const Token *peek_n(const Parser *p, size_t offset) {
    size_t idx = p->current + offset;
    if (idx >= p->tokens->count) idx = p->tokens->count - 1;
    return &p->tokens->items[idx];
}

static const Token *peek(const Parser *p) { return peek_n(p, 0); }

static const Token *previous(const Parser *p) {
    return &p->tokens->items[p->current > 0 ? p->current - 1 : 0];
}

static bool is_at_end(const Parser *p) {
    return peek(p)->type == TOKEN_EOF;
}

static const Token *advance_tok(Parser *p) {
    if (!is_at_end(p)) p->current++;
    return previous(p);
}

static bool check(const Parser *p, TokenType type) {
    if (is_at_end(p)) return false;
    return peek(p)->type == type;
}

static bool match_tok(Parser *p, TokenType type) {
    if (!check(p, type)) return false;
    advance_tok(p);
    return true;
}

static const Token *consume(Parser *p, TokenType type, const char *msg) {
    if (check(p, type)) return advance_tok(p);
    const Token *t = peek(p);
    diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column, "%s", msg);
    return NULL;
}

static void consume_optional_semi(Parser *p) {
    while (match_tok(p, TOKEN_SEMICOLON)) {}
}

static bool is_tok_ident(const Token *t, const char *a, const char *b) {
    if (!t || t->type != TOKEN_IDENTIFIER || !t->lexeme) return false;
    return (a && strcmp(t->lexeme, a) == 0) || (b && strcmp(t->lexeme, b) == 0);
}

static bool match_ctx_kw(Parser *p, const char *en, const char *ge) {
    if (is_tok_ident(peek(p), en, ge)) {
        advance_tok(p);
        return true;
    }
    return false;
}

static bool consume_gt_in_type(Parser *p) {
    if (p->pending_gt) {
        p->pending_gt = false;
        return true;
    }
    if (match_tok(p, TOKEN_GREATER)) return true;
    if (match_tok(p, TOKEN_GREATER_GREATER)) {
        p->pending_gt = true;
        return true;
    }
    const Token *t = peek(p);
    diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
             "'>' ተጠበቀ (Expected '>')");
    return false;
}

static TypeDesc *parse_type_desc(Parser *p);
static ASTNode *parse_expression(Parser *p);
static ASTNode *parse_statement(Parser *p);
static ASTNode *parse_block(Parser *p);
static ASTNode *parse_match_expr(Parser *p, const Token *mt);

static TypeDesc *map_builtin_type_desc(const Parser *p, const char *name) {
    for (size_t i = 0; i < p->alias_count; i++) {
        if (strcmp(p->aliases[i].alias, name) == 0) {
            if (p->aliases[i].type_desc) return typedesc_clone(p->aliases[i].type_desc);
            return typedesc_named(p->aliases[i].type, p->aliases[i].struct_name);
        }
    }
    if (strcmp(name, "i8") == 0) return typedesc_new(TYPE_I8);
    if (strcmp(name, "i16") == 0) return typedesc_new(TYPE_I16);
    if (strcmp(name, "i32") == 0) return typedesc_new(TYPE_I32);
    if (strcmp(name, "int") == 0 || strcmp(name, "int32") == 0 || strcmp(name, "ኢ32") == 0 ||
        strcmp(name, "int64") == 0 || strcmp(name, "i64") == 0 || strcmp(name, "ቁጥር") == 0)
        return typedesc_new(TYPE_I64);
    if (strcmp(name, "u8") == 0) return typedesc_new(TYPE_U8);
    if (strcmp(name, "u16") == 0) return typedesc_new(TYPE_U16);
    if (strcmp(name, "u32") == 0) return typedesc_new(TYPE_U32);
    if (strcmp(name, "u64") == 0) return typedesc_new(TYPE_U64);
    if (strcmp(name, "usize") == 0) return typedesc_new(TYPE_USIZE);
    if (strcmp(name, "f32") == 0) return typedesc_new(TYPE_F32);
    if (strcmp(name, "float") == 0 || strcmp(name, "f64") == 0 || strcmp(name, "double") == 0 || strcmp(name, "ነጥብ") == 0)
        return typedesc_new(TYPE_F64);
    if (strcmp(name, "str") == 0 || strcmp(name, "string") == 0 || strcmp(name, "ጽሑፍ") == 0)
        return typedesc_new(TYPE_STRING);
    if (strcmp(name, "char") == 0 || strcmp(name, "ቁምፊ") == 0)
        return typedesc_new(TYPE_CHAR);
    if (strcmp(name, "bool") == 0 || strcmp(name, "እውነት_ሐሰት") == 0)
        return typedesc_new(TYPE_BOOL);
    if (strcmp(name, "void") == 0 || strcmp(name, "ባዶ") == 0)
        return typedesc_new(TYPE_VOID);
    if (strcmp(name, "never") == 0)
        return typedesc_new(TYPE_NEVER);
    return typedesc_named(TYPE_STRUCT, name);
}

static TypeDesc *parse_type_desc(Parser *p) {
    if (match_tok(p, TOKEN_KW_VOID)) return typedesc_new(TYPE_VOID);
    if (match_tok(p, TOKEN_BANG)) return typedesc_new(TYPE_NEVER);

    if (match_tok(p, TOKEN_AMPERSAND)) {
        TypeDesc *td = typedesc_new(TYPE_REF);
        if (match_tok(p, TOKEN_LIFETIME)) {
            td->lifetime = ak_strdup(previous(p)->lexeme);
        }
        td->is_mut = match_ctx_kw(p, "mut", NULL);
        td->inner = parse_type_desc(p);
        return td;
    }
    if (match_tok(p, TOKEN_STAR)) {
        TypeDesc *td = typedesc_new(TYPE_PTR);
        td->is_mut = match_ctx_kw(p, "mut", NULL);
        td->inner = parse_type_desc(p);
        return td;
    }
    if (match_tok(p, TOKEN_LBRACKET)) {
        TypeDesc *td = typedesc_new(TYPE_ARRAY);
        if (!check(p, TOKEN_RBRACKET)) {
            td->inner = parse_type_desc(p);
            if (match_tok(p, TOKEN_SEMICOLON)) {
                if (match_tok(p, TOKEN_INTEGER)) {
                    int64_t n = previous(p)->int_value;
                    td->array_len = n > 0 ? (size_t)n : 0;
                    td->is_fixed_size = true;
                } else {
                    const Token *t = peek(p);
                    diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
                             "Fixed array size must be an integer constant");
                }
            }
        }
        consume(p, TOKEN_RBRACKET, "']' ተጠበቀ (Expected ']')");
        return td;
    }
    if (match_tok(p, TOKEN_LPAREN)) {
        TypeDesc **items = NULL;
        size_t count = 0, cap = 0;
        bool had_trailing_comma = false;
        if (!check(p, TOKEN_RPAREN)) {
            do {
                if (check(p, TOKEN_RPAREN)) { had_trailing_comma = true; break; }
                TypeDesc *sub = parse_type_desc(p);
                if (count == cap) {
                    cap = cap == 0 ? 4 : cap * 2;
                    items = (TypeDesc **)ak_realloc(items, cap * sizeof(TypeDesc *));
                }
                items[count++] = sub;
            } while (match_tok(p, TOKEN_COMMA));
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ (Expected ')')");
        if (match_tok(p, TOKEN_ARROW) || match_tok(p, TOKEN_COLON)) {
            TypeDesc *fn = typedesc_new(TYPE_FN);
            fn->params = items;
            fn->param_count = count;
            fn->inner = parse_type_desc(p);
            return fn;
        }
        if (count == 0) {
            free(items);
            return typedesc_new(TYPE_VOID);
        }
        if (count == 1 && !had_trailing_comma) {
            TypeDesc *single = items[0];
            free(items);
            return single;
        }
        TypeDesc *tup = typedesc_new(TYPE_TUPLE);
        tup->params = items;
        tup->param_count = count;
        return tup;
    }
    if (match_tok(p, TOKEN_KW_FUNC)) {
        consume(p, TOKEN_LPAREN, "'(' ተጠበቀ");
        TypeDesc *fn = typedesc_new(TYPE_FN);
        size_t cap = 0;
        if (!check(p, TOKEN_RPAREN)) {
            do {
                if (check(p, TOKEN_RPAREN)) break;
                TypeDesc *pt = parse_type_desc(p);
                if (fn->param_count == cap) {
                    cap = cap == 0 ? 4 : cap * 2;
                    fn->params = (TypeDesc **)ak_realloc(fn->params, cap * sizeof(TypeDesc *));
                }
                fn->params[fn->param_count++] = pt;
            } while (match_tok(p, TOKEN_COMMA));
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
        if (match_tok(p, TOKEN_ARROW) || match_tok(p, TOKEN_COLON)) {
            fn->inner = parse_type_desc(p);
        } else {
            fn->inner = typedesc_new(TYPE_VOID);
        }
        return fn;
    }
    if (match_tok(p, TOKEN_IDENTIFIER)) {
        const Token *id = previous(p);
        TypeDesc *td = map_builtin_type_desc(p, id->lexeme);
        if (match_tok(p, TOKEN_LESS)) {
            size_t cap = 0;
            size_t lt_cap = 0;
            while (!p->pending_gt && !check(p, TOKEN_GREATER) && !check(p, TOKEN_GREATER_GREATER) && !is_at_end(p)) {
                if (match_tok(p, TOKEN_LIFETIME)) {
                    if (td->lifetime_arg_count == lt_cap) {
                        lt_cap = lt_cap == 0 ? 4 : lt_cap * 2;
                        td->lifetime_args = (char **)ak_realloc(td->lifetime_args, lt_cap * sizeof(char *));
                    }
                    td->lifetime_args[td->lifetime_arg_count++] = ak_strdup(previous(p)->lexeme);
                    if (!match_tok(p, TOKEN_COMMA)) break;
                    continue;
                }
                TypeDesc *arg = parse_type_desc(p);
                if (td->param_count == cap) {
                    cap = cap == 0 ? 4 : cap * 2;
                    td->params = (TypeDesc **)ak_realloc(td->params, cap * sizeof(TypeDesc *));
                }
                td->params[td->param_count++] = arg;
                if (!match_tok(p, TOKEN_COMMA)) break;
            }
            consume_gt_in_type(p);
        }
        if (match_tok(p, TOKEN_COLON_COLON)) {
            const Token *assoc = consume(p, TOKEN_IDENTIFIER, "Expected associated type name after '::'");
            if (assoc) {
                const char *base = td->name ? td->name : datatype_name(td->kind);
                size_t jlen = strlen(base) + 2 + strlen(assoc->lexeme) + 1;
                char *joined = (char *)ak_malloc(jlen);
                snprintf(joined, jlen, "%s::%s", base, assoc->lexeme);
                free(td->name);
                td->name = joined;
                td->kind = TYPE_STRUCT;
            }
        }
        if (td->kind == TYPE_STRUCT && td->name &&
            (strcmp(td->name, "Future") == 0 || strcmp(td->name, "ተስፋ") == 0) &&
            td->param_count == 1) {
            TypeDesc *ft = typedesc_new(TYPE_FUTURE);
            ft->inner = td->params[0];
            td->params[0] = NULL;
            td->param_count = 0;
            typedesc_free(td);
            return ft;
        }
        return td;
    }

    const Token *t = peek(p);
    diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
             "የአይነት ስም ተጠበቀ (Expected type name)");
    return typedesc_new(TYPE_I64);
}

static DataType parse_type_annotation(Parser *p, char **out_struct, TypeDesc **out_desc) {
    TypeDesc *td = parse_type_desc(p);
    DataType dt = td->kind;
    if (out_struct) {
        *out_struct = td->name ? ak_strdup(td->name) : NULL;
    }
    if (out_desc) *out_desc = td;
    else typedesc_free(td);
    return dt;
}

static bool try_parse_generic_type_args(Parser *p, TypeDesc ***out_args, size_t *out_count) {
    *out_args = NULL;
    *out_count = 0;
    if (!check(p, TOKEN_LESS)) return false;

    size_t saved_pos = p->current;
    size_t saved_diag_cnt = p->diags->count;
    bool saved_pgt = p->pending_gt;

    advance_tok(p); /* < */
    TypeDesc **args = NULL;
    size_t count = 0, cap = 0;
    bool ok = true;
    if (!check(p, TOKEN_GREATER) && !check(p, TOKEN_GREATER_GREATER)) {
        for (;;) {
            if (match_tok(p, TOKEN_LIFETIME)) {
                if (!match_tok(p, TOKEN_COMMA)) break;
                continue;
            }
            size_t prev_d = p->diags->count;
            TypeDesc *td = parse_type_desc(p);
            if (p->diags->count > prev_d) {
                typedesc_free(td);
                ok = false;
                break;
            }
            if (count == cap) {
                cap = cap == 0 ? 4 : cap * 2;
                args = (TypeDesc **)ak_realloc(args, cap * sizeof(TypeDesc *));
            }
            args[count++] = td;
            if (!match_tok(p, TOKEN_COMMA)) break;
        }
    } else {
        ok = false;
    }

    if (ok) {
        size_t prev_d = p->diags->count;
        if (!consume_gt_in_type(p) || p->diags->count > prev_d) {
            ok = false;
        }
    }

    /* Require (, {, or :: right after > so a < b > c stays comparison! */
    if (ok && !p->pending_gt) {
        const Token *nx = peek(p);
        if (nx->type != TOKEN_LPAREN && nx->type != TOKEN_LBRACE && nx->type != TOKEN_COLON_COLON) {
            ok = false;
        }
    } else {
        ok = false;
    }

    if (ok) {
        *out_args = args;
        *out_count = count;
        return true;
    }

    for (size_t i = 0; i < count; i++) typedesc_free(args[i]);
    free(args);
    p->current = saved_pos;
    p->pending_gt = saved_pgt;
    while (p->diags->count > saved_diag_cnt) {
        p->diags->count--;
        if (p->diags->items[p->diags->count].severity == DIAG_ERROR && p->diags->error_count > 0) {
            p->diags->error_count--;
        } else if (p->diags->items[p->diags->count].severity == DIAG_WARNING && p->diags->warning_count > 0) {
            p->diags->warning_count--;
        }
        free(p->diags->items[p->diags->count].file);
        free(p->diags->items[p->diags->count].message);
    }
    return false;
}

static bool is_struct_literal_ahead(const Parser *p) {
    if (!check(p, TOKEN_LBRACE)) return false;
    const Token *t1 = peek_n(p, 1);
    const Token *t2 = peek_n(p, 2);
    if (t1->type == TOKEN_RBRACE) return true;
    if (t1->type == TOKEN_IDENTIFIER && t2->type == TOKEN_COLON) return true;
    return false;
}

static bool is_match_ahead(const Parser *p) {
    if (!is_tok_ident(peek(p), "match", "አዛምድ")) return false;
    const Token *n1 = peek_n(p, 1);
    switch (n1->type) {
        case TOKEN_EQUAL:
        case TOKEN_PLUS_EQUAL: case TOKEN_MINUS_EQUAL:
        case TOKEN_STAR_EQUAL: case TOKEN_SLASH_EQUAL: case TOKEN_PERCENT_EQUAL:
        case TOKEN_RPAREN: case TOKEN_RBRACKET: case TOKEN_RBRACE:
        case TOKEN_COMMA: case TOKEN_SEMICOLON: case TOKEN_COLON:
        case TOKEN_DOT: case TOKEN_LBRACKET:
        case TOKEN_PLUS: case TOKEN_MINUS: case TOKEN_STAR: case TOKEN_SLASH: case TOKEN_PERCENT:
        case TOKEN_AMPERSAND: case TOKEN_PIPE: case TOKEN_CARET:
        case TOKEN_EQUAL_EQUAL: case TOKEN_BANG_EQUAL:
        case TOKEN_LESS: case TOKEN_LESS_EQUAL: case TOKEN_GREATER: case TOKEN_GREATER_EQUAL:
        case TOKEN_LOGICAL_AND: case TOKEN_LOGICAL_OR:
        case TOKEN_EOF:
            return false;
        default:
            return true;
    }
}

static ASTNode *parse_closure_after_pipes(Parser *p, const Token *start_tok, bool empty_params) {
    ASTNode *cl = ast_new(AST_CLOSURE, start_tok->line, start_tok->column);
    cl->as.closure.return_type = TYPE_VOID;
    size_t pcap = 0;
    if (!empty_params) {
        if (!check(p, TOKEN_PIPE)) {
            do {
                const Token *pn = consume(p, TOKEN_IDENTIFIER, "የግቤት ስም ተጠበቀ");
                DataType pt = TYPE_I64;
                char *pstruct = NULL;
                TypeDesc *ptd = NULL;
                bool inferred_param = false;
                if (match_tok(p, TOKEN_COLON)) {
                    pt = parse_type_annotation(p, &pstruct, &ptd);
                } else {
                    ptd = typedesc_new(TYPE_I64);
                    inferred_param = true;
                }
                if (pn) {
                    if (cl->as.closure.param_count == pcap) {
                        pcap = pcap == 0 ? 4 : pcap * 2;
                        cl->as.closure.params = (ASTParam *)ak_realloc(cl->as.closure.params, pcap * sizeof(ASTParam));
                    }
                    ASTParam *param = &cl->as.closure.params[cl->as.closure.param_count++];
                    memset(param, 0, sizeof(*param));
                    param->name = ak_strdup(pn->lexeme);
                    param->type = pt;
                    param->struct_name = pstruct;
                    param->type_desc = ptd;
                    param->type_inferred = inferred_param;
                    param->line = pn->line;
                    param->column = pn->column;
                } else {
                    free(pstruct);
                    typedesc_free(ptd);
                }
            } while (match_tok(p, TOKEN_COMMA));
        }
        consume(p, TOKEN_PIPE, "'|' ተጠበቀ (Expected '|')");
    }
    if (match_tok(p, TOKEN_ARROW) || match_tok(p, TOKEN_COLON)) {
        cl->as.closure.return_type = parse_type_annotation(p, NULL, &cl->as.closure.return_type_desc);
    }
    if (match_tok(p, TOKEN_LBRACE)) {
        cl->as.closure.body = parse_block(p);
    } else {
        ASTNode *expr = parse_expression(p);
        ASTNode *blk = ast_new(AST_BLOCK, expr->line, expr->column);
        ASTNode *ret = ast_new(AST_RETURN, expr->line, expr->column);
        ret->as.ret.expr = expr;
        blk->as.block.statements = (ASTNode **)ak_malloc(sizeof(ASTNode *));
        blk->as.block.statements[0] = ret;
        blk->as.block.stmt_count = 1;
        cl->as.closure.body = blk;
    }
    return cl;
}

static ASTNode *parse_primary(Parser *p) {
    if (p->depth > MAX_PARSE_DEPTH) {
        const Token *t = peek(p);
        diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
                 "የአገላለጽ ጥልቀት ገደብ አልፏል (Maximum expression nesting depth exceeded)");
        return ast_new(AST_INTEGER, t->line, t->column);
    }

    if (is_match_ahead(p)) {
        const Token *mt = advance_tok(p);
        return parse_match_expr(p, mt);
    }
    if (match_tok(p, TOKEN_LOGICAL_OR)) {
        return parse_closure_after_pipes(p, previous(p), true);
    }
    if (match_tok(p, TOKEN_PIPE)) {
        return parse_closure_after_pipes(p, previous(p), false);
    }
    if (match_tok(p, TOKEN_KW_FUNC)) {
        const Token *ft = previous(p);
        consume(p, TOKEN_LPAREN, "'(' ተጠበቀ");
        ASTNode *cl = ast_new(AST_CLOSURE, ft->line, ft->column);
        cl->as.closure.return_type = TYPE_I64;
        size_t pcap = 0;
        if (!check(p, TOKEN_RPAREN)) {
            do {
                const Token *pn = consume(p, TOKEN_IDENTIFIER, "የግቤት ስም ተጠበቀ");
                DataType pt = TYPE_I64;
                char *pstruct = NULL;
                TypeDesc *ptd = NULL;
                bool inferred_param = false;
                if (match_tok(p, TOKEN_COLON)) {
                    pt = parse_type_annotation(p, &pstruct, &ptd);
                } else {
                    ptd = typedesc_new(TYPE_I64);
                    inferred_param = true;
                }
                if (pn) {
                    if (cl->as.closure.param_count == pcap) {
                        pcap = pcap == 0 ? 4 : pcap * 2;
                        cl->as.closure.params = (ASTParam *)ak_realloc(cl->as.closure.params, pcap * sizeof(ASTParam));
                    }
                    ASTParam *param = &cl->as.closure.params[cl->as.closure.param_count++];
                    memset(param, 0, sizeof(*param));
                    param->name = ak_strdup(pn->lexeme);
                    param->type = pt;
                    param->struct_name = pstruct;
                    param->type_desc = ptd;
                    param->type_inferred = inferred_param;
                    param->line = pn->line;
                    param->column = pn->column;
                } else {
                    free(pstruct);
                    typedesc_free(ptd);
                }
            } while (match_tok(p, TOKEN_COMMA));
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
        if (match_tok(p, TOKEN_COLON) || match_tok(p, TOKEN_ARROW)) {
            cl->as.closure.return_type = parse_type_annotation(p, NULL, &cl->as.closure.return_type_desc);
        }
        consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
        cl->as.closure.body = parse_block(p);
        return cl;
    }

    if (is_tok_ident(peek(p), "asm", NULL) && peek_n(p, 1)->type == TOKEN_LPAREN) {
        const Token *at = advance_tok(p);
        advance_tok(p); /* ( */
        ASTNode *n = ast_new(AST_ASM, at->line, at->column);
        if (match_tok(p, TOKEN_STRING)) {
            const Token *s = previous(p);
            n->as.inline_asm.code = ak_strdup(s->string_value ? s->string_value : "");
        } else {
            const Token *bad = peek(p);
            diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, bad->line, bad->column,
                     "Expected string literal inside asm(\"...\")");
            n->as.inline_asm.code = ak_strdup("");
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ (Expected ')')");
        return n;
    }

    if (match_tok(p, TOKEN_INTEGER)) {
        const Token *t = previous(p);
        ASTNode *n = ast_new(AST_INTEGER, t->line, t->column);
        n->as.int_lit.value = t->int_value;
        DataType st = TYPE_VOID;
        switch (t->num_suffix) {
            case TOK_SUFFIX_I8:  st = TYPE_I8;  break;
            case TOK_SUFFIX_U8:  st = TYPE_U8;  break;
            case TOK_SUFFIX_I16: st = TYPE_I16; break;
            case TOK_SUFFIX_U16: st = TYPE_U16; break;
            case TOK_SUFFIX_I32: st = TYPE_I32; break;
            case TOK_SUFFIX_U32: st = TYPE_U32; break;
            case TOK_SUFFIX_I64: st = TYPE_I64; break;
            case TOK_SUFFIX_U64: st = TYPE_U64; break;
            default: break;
        }
        n->as.int_lit.explicit_type = st;
        n->is_untyped_lit = (st == TYPE_VOID);
        return n;
    }
    if (match_tok(p, TOKEN_FLOAT)) {
        const Token *t = previous(p);
        ASTNode *n = ast_new(AST_FLOAT, t->line, t->column);
        n->as.float_lit.value = t->float_value;
        DataType st = TYPE_VOID;
        if (t->num_suffix == TOK_SUFFIX_F32) st = TYPE_F32;
        else if (t->num_suffix == TOK_SUFFIX_F64) st = TYPE_F64;
        n->as.float_lit.explicit_type = st;
        n->is_untyped_lit = (st == TYPE_VOID);
        return n;
    }
    if (match_tok(p, TOKEN_STRING)) {
        const Token *t = previous(p);
        ASTNode *n = ast_new(AST_STRING, t->line, t->column);
        n->as.str_lit.value = ak_strdup(t->string_value ? t->string_value : "");
        return n;
    }
    if (match_tok(p, TOKEN_CHAR)) {
        const Token *t = previous(p);
        ASTNode *n = ast_new(AST_CHAR, t->line, t->column);
        n->as.char_lit.value = ak_strdup(t->string_value ? t->string_value : "");
        return n;
    }
    if (match_tok(p, TOKEN_KW_TRUE) || match_tok(p, TOKEN_KW_FALSE)) {
        const Token *t = previous(p);
        ASTNode *n = ast_new(AST_BOOL, t->line, t->column);
        n->as.bool_lit.value = (t->type == TOKEN_KW_TRUE);
        return n;
    }
    if (is_tok_ident(peek(p), "null", "ባዶ_ጠቋሚ") &&
        peek_n(p, 1)->type != TOKEN_LPAREN && peek_n(p, 1)->type != TOKEN_COLON_COLON) {
        const Token *nt = advance_tok(p);
        return ast_new(AST_NULL, nt->line, nt->column);
    }
    if (is_tok_ident(peek(p), "unsafe", "ያልተጠበቀ") && peek_n(p, 1)->type == TOKEN_LBRACE) {
        const Token *ut = advance_tok(p);
        advance_tok(p); /* { */
        ASTNode *blk = parse_block(p);
        blk->kind = AST_UNSAFE_BLOCK;
        blk->line = ut->line;
        blk->column = ut->column;
        return blk;
    }
    if (match_tok(p, TOKEN_LBRACE)) {
        return parse_block(p);
    }
    if (match_tok(p, TOKEN_LBRACKET)) {
        const Token *t = previous(p);
        if (!check(p, TOKEN_RBRACKET)) {
            ASTNode *first = parse_expression(p);
            if (match_tok(p, TOKEN_SEMICOLON)) {
                ASTNode *cnt_expr = parse_expression(p);
                consume(p, TOKEN_RBRACKET, "']' ተጠበቀ (Expected ']')");
                ASTNode *rep = ast_new(AST_ARRAY_REPEAT, t->line, t->column);
                rep->as.array_repeat.value = first;
                rep->as.array_repeat.count_expr = cnt_expr;
                return rep;
            }
            ASTNode *n = ast_new(AST_ARRAY_LIT, t->line, t->column);
            size_t cap = 4;
            n->as.array_lit.elements = (ASTNode **)ak_malloc(cap * sizeof(ASTNode *));
            n->as.array_lit.elements[n->as.array_lit.element_count++] = first;
            while (match_tok(p, TOKEN_COMMA)) {
                if (check(p, TOKEN_RBRACKET)) break;
                ASTNode *el = parse_expression(p);
                if (n->as.array_lit.element_count == cap) {
                    cap *= 2;
                    n->as.array_lit.elements = (ASTNode **)ak_realloc(
                        n->as.array_lit.elements, cap * sizeof(ASTNode *));
                }
                n->as.array_lit.elements[n->as.array_lit.element_count++] = el;
            }
            consume(p, TOKEN_RBRACKET, "']' ተጠበቀ (Expected ']')");
            return n;
        }
        consume(p, TOKEN_RBRACKET, "']' ተጠበቀ (Expected ']')");
        return ast_new(AST_ARRAY_LIT, t->line, t->column);
    }
    if (match_tok(p, TOKEN_IDENTIFIER)) {
        const Token *id = previous(p);
        TypeDesc **targs = NULL;
        size_t targ_count = 0;
        try_parse_generic_type_args(p, &targs, &targ_count);

        if (match_tok(p, TOKEN_LPAREN)) {
            ASTNode *n = ast_new(AST_CALL, id->line, id->column);
            n->as.call.callee = ak_strdup(id->lexeme);
            n->as.call.type_args = targs;
            n->as.call.type_arg_count = targ_count;
            size_t cap = 0;
            if (!check(p, TOKEN_RPAREN)) {
                do {
                    ASTNode *arg = parse_expression(p);
                    if (n->as.call.arg_count == cap) {
                        cap = cap == 0 ? 4 : cap * 2;
                        n->as.call.args = (ASTNode **)ak_realloc(
                            n->as.call.args, cap * sizeof(ASTNode *));
                    }
                    n->as.call.args[n->as.call.arg_count++] = arg;
                } while (match_tok(p, TOKEN_COMMA));
            }
            consume(p, TOKEN_RPAREN, "')' ተጠበቀ (Expected ')')");
            return n;
        }
        if (is_struct_literal_ahead(p)) {
            advance_tok(p); /* { */
            ASTNode *n = ast_new(AST_STRUCT_LIT, id->line, id->column);
            n->as.struct_lit.struct_name = ak_strdup(id->lexeme);
            n->as.struct_lit.type_args = targs;
            n->as.struct_lit.type_arg_count = targ_count;
            size_t cap = 0;
            if (!check(p, TOKEN_RBRACE)) {
                do {
                    if (check(p, TOKEN_RBRACE)) break;
                    const Token *fn = consume(p, TOKEN_IDENTIFIER, "የመስክ ስም ተጠበቀ");
                    consume(p, TOKEN_COLON, "':' ተጠበቀ");
                    ASTNode *val = parse_expression(p);
                    if (n->as.struct_lit.field_count == cap) {
                        cap = cap == 0 ? 4 : cap * 2;
                        n->as.struct_lit.fields = (ASTStructInitField *)ak_realloc(
                            n->as.struct_lit.fields, cap * sizeof(ASTStructInitField));
                    }
                    n->as.struct_lit.fields[n->as.struct_lit.field_count].name =
                        ak_strdup(fn ? fn->lexeme : "");
                    n->as.struct_lit.fields[n->as.struct_lit.field_count].value = val;
                    n->as.struct_lit.field_count++;
                } while (match_tok(p, TOKEN_COMMA));
            }
            consume(p, TOKEN_RBRACE, "'}' ተጠበቀ (Expected '}')");
            return n;
        }
        ASTNode *n = ast_new(AST_IDENTIFIER, id->line, id->column);
        n->as.ident.name = ak_strdup(id->lexeme);
        if (targ_count > 0 && check(p, TOKEN_COLON_COLON)) {
            /* e.g. Option<i64>::Some(x) */
            advance_tok(p); /* :: */
            const Token *prop = consume(p, TOKEN_IDENTIFIER, "Expected identifier after '::'");
            ASTNode *m = ast_new(AST_MEMBER_EXPR, id->line, id->column);
            m->as.member_expr.object = n;
            m->as.member_expr.property = ak_strdup(prop ? prop->lexeme : "");
            m->as.member_expr.tuple_index = -1;
            m->as.member_expr.is_static_path = true;
            if (match_tok(p, TOKEN_LPAREN)) {
                ASTNode *c = ast_new(AST_CALL, id->line, id->column);
                c->as.call.callee_expr = m;
                c->as.call.type_args = targs;
                c->as.call.type_arg_count = targ_count;
                size_t cap = 0;
                if (!check(p, TOKEN_RPAREN)) {
                    do {
                        ASTNode *arg = parse_expression(p);
                        if (c->as.call.arg_count == cap) {
                            cap = cap == 0 ? 4 : cap * 2;
                            c->as.call.args = (ASTNode **)ak_realloc(c->as.call.args, cap * sizeof(ASTNode *));
                        }
                        c->as.call.args[c->as.call.arg_count++] = arg;
                    } while (match_tok(p, TOKEN_COMMA));
                }
                consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
                return c;
            }
            m->as.member_expr.type_args = targs;
            m->as.member_expr.type_arg_count = targ_count;
            return m;
        }
        for (size_t i = 0; i < targ_count; i++) typedesc_free(targs[i]);
        free(targs);
        return n;
    }
    if (match_tok(p, TOKEN_LPAREN)) {
        const Token *lt = previous(p);
        if (match_tok(p, TOKEN_RPAREN)) {
            return ast_new(AST_TUPLE_LIT, lt->line, lt->column);
        }
        ASTNode *first = parse_expression(p);
        if (match_tok(p, TOKEN_COMMA)) {
            ASTNode *tup = ast_new(AST_TUPLE_LIT, lt->line, lt->column);
            size_t cap = 4;
            tup->as.tuple_lit.elements = (ASTNode **)ak_malloc(cap * sizeof(ASTNode *));
            tup->as.tuple_lit.elements[tup->as.tuple_lit.element_count++] = first;
            while (!check(p, TOKEN_RPAREN) && !is_at_end(p)) {
                ASTNode *el = parse_expression(p);
                if (tup->as.tuple_lit.element_count == cap) {
                    cap *= 2;
                    tup->as.tuple_lit.elements = (ASTNode **)ak_realloc(
                        tup->as.tuple_lit.elements, cap * sizeof(ASTNode *));
                }
                tup->as.tuple_lit.elements[tup->as.tuple_lit.element_count++] = el;
                if (!match_tok(p, TOKEN_COMMA)) break;
            }
            consume(p, TOKEN_RPAREN, "')' ተጠበቀ (Expected ')')");
            return tup;
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ (Expected ')')");
        return first;
    }

    const Token *t = peek(p);
    diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
             "ያልተጠበቀ ምልክት '%s' (Unexpected token)",
             t->lexeme[0] ? t->lexeme : "EOF");
    if (!is_at_end(p)) advance_tok(p);
    return ast_new(AST_INTEGER, t->line, t->column);
}

static ASTNode *parse_postfix(Parser *p) {
    ASTNode *expr = parse_primary(p);
    for (;;) {
        if (match_tok(p, TOKEN_LBRACKET)) {
            const Token *t = previous(p);
            ASTNode *idx = parse_expression(p);
            consume(p, TOKEN_RBRACKET, "']' ተጠበቀ (Expected ']')");
            ASTNode *n = ast_new(AST_INDEX_EXPR, t->line, t->column);
            n->as.index_expr.object = expr;
            n->as.index_expr.index = idx;
            expr = n;
        } else if (match_tok(p, TOKEN_DOT) || match_tok(p, TOKEN_COLON_COLON)) {
            const Token *t = previous(p);
            bool is_static = (t->type == TOKEN_COLON_COLON);
            ASTNode *n = ast_new(AST_MEMBER_EXPR, t->line, t->column);
            n->as.member_expr.object = expr;
            n->as.member_expr.tuple_index = -1;
            n->as.member_expr.is_static_path = is_static;
            if (!is_static && match_tok(p, TOKEN_INTEGER)) {
                const Token *idx = previous(p);
                n->as.member_expr.tuple_index = (int)idx->int_value;
                n->as.member_expr.property = ak_strdup(idx->lexeme);
            } else {
                const Token *prop = consume(p, TOKEN_IDENTIFIER, "የመስክ ስም ተጠበቀ (Expected property name)");
                n->as.member_expr.property = ak_strdup(prop ? prop->lexeme : "");
            }
            TypeDesc **targs = NULL;
            size_t targ_count = 0;
            try_parse_generic_type_args(p, &targs, &targ_count);
            if (match_tok(p, TOKEN_LPAREN)) {
                ASTNode *c = ast_new(AST_CALL, t->line, t->column);
                c->as.call.callee_expr = n;
                c->as.call.type_args = targs;
                c->as.call.type_arg_count = targ_count;
                size_t cap = 0;
                if (!check(p, TOKEN_RPAREN)) {
                    do {
                        ASTNode *arg = parse_expression(p);
                        if (c->as.call.arg_count == cap) {
                            cap = cap == 0 ? 4 : cap * 2;
                            c->as.call.args = (ASTNode **)ak_realloc(c->as.call.args, cap * sizeof(ASTNode *));
                        }
                        c->as.call.args[c->as.call.arg_count++] = arg;
                    } while (match_tok(p, TOKEN_COMMA));
                }
                consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
                expr = c;
            } else {
                for (size_t i = 0; i < targ_count; i++) typedesc_free(targs[i]);
                free(targs);
                if (!is_static && n->as.member_expr.property &&
                    (strcmp(n->as.member_expr.property, "await") == 0 ||
                     strcmp(n->as.member_expr.property, "ጠብቅ") == 0)) {
                    ASTNode *aw = ast_new(AST_UNARY_OP, t->line, t->column);
                    aw->as.unary.op = TOKEN_IDENTIFIER;
                    aw->as.unary.operand = expr;
                    aw->as.unary.is_await = true;
                    n->as.member_expr.object = NULL;
                    ast_free(n);
                    expr = aw;
                } else {
                    expr = n;
                }
            }
        } else if (match_tok(p, TOKEN_LPAREN)) {
            const Token *t = previous(p);
            ASTNode *c = ast_new(AST_CALL, t->line, t->column);
            c->as.call.callee_expr = expr;
            size_t cap = 0;
            if (!check(p, TOKEN_RPAREN)) {
                do {
                    ASTNode *arg = parse_expression(p);
                    if (c->as.call.arg_count == cap) {
                        cap = cap == 0 ? 4 : cap * 2;
                        c->as.call.args = (ASTNode **)ak_realloc(c->as.call.args, cap * sizeof(ASTNode *));
                    }
                    c->as.call.args[c->as.call.arg_count++] = arg;
                } while (match_tok(p, TOKEN_COMMA));
            }
            consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
            expr = c;
        } else if (match_tok(p, TOKEN_QUESTION)) {
            const Token *t = previous(p);
            ASTNode *n = ast_new(AST_UNARY_OP, t->line, t->column);
            n->as.unary.op = TOKEN_QUESTION;
            n->as.unary.operand = expr;
            n->as.unary.is_try = true;
            expr = n;
        } else {
            break;
        }
    }
    return expr;
}

static ASTNode *parse_unary(Parser *p) {
    if (is_tok_ident(peek(p), "await", "ጠብቅ")) {
        const Token *nt = peek_n(p, 1);
        if (nt->type != TOKEN_EQUAL && nt->type != TOKEN_PLUS_EQUAL &&
            nt->type != TOKEN_MINUS_EQUAL && nt->type != TOKEN_SEMICOLON &&
            nt->type != TOKEN_COMMA && nt->type != TOKEN_RPAREN &&
            nt->type != TOKEN_RBRACKET && nt->type != TOKEN_RBRACE &&
            nt->type != TOKEN_COLON && nt->type != TOKEN_DOT &&
            nt->type != TOKEN_EOF) {
            const Token *t = advance_tok(p);
            p->depth++;
            ASTNode *op = parse_unary(p);
            p->depth--;
            ASTNode *n = ast_new(AST_UNARY_OP, t->line, t->column);
            n->as.unary.op = TOKEN_IDENTIFIER;
            n->as.unary.operand = op;
            n->as.unary.is_await = true;
            return n;
        }
    }
    if (match_tok(p, TOKEN_MINUS) || match_tok(p, TOKEN_BANG) ||
        match_tok(p, TOKEN_TILDE) || match_tok(p, TOKEN_STAR) ||
        match_tok(p, TOKEN_AMPERSAND)) {
        const Token *t = previous(p);
        bool is_mut = false;
        bool is_raw = false;
        if (t->type == TOKEN_AMPERSAND) {
            if (match_ctx_kw(p, "raw", NULL)) {
                is_raw = true;
                is_mut = match_ctx_kw(p, "mut", NULL);
            } else if (match_ctx_kw(p, "mut", NULL)) {
                is_mut = true;
            }
        }
        p->depth++;
        ASTNode *op = parse_unary(p);
        p->depth--;
        ASTNode *n = ast_new(AST_UNARY_OP, t->line, t->column);
        n->as.unary.op = t->type;
        n->as.unary.operand = op;
        n->as.unary.is_mut_ref = is_mut;
        n->as.unary.is_raw_addr = is_raw;
        return n;
    }
    return parse_postfix(p);
}

static ASTNode *parse_cast(Parser *p) {
    ASTNode *e = parse_unary(p);
    while (match_ctx_kw(p, "as", "እንደ")) {
        const Token *t = previous(p);
        ASTNode *c = ast_new(AST_CAST, t->line, t->column);
        c->as.cast_expr.expr = e;
        c->as.cast_expr.target_type = parse_type_annotation(p, &c->as.cast_expr.target_struct_name,
                                                            &c->as.cast_expr.target_type_desc);
        e = c;
    }
    return e;
}

static ASTNode *make_binary(TokenType op, size_t line, size_t col, ASTNode *l, ASTNode *r) {
    ASTNode *n = ast_new(AST_BINARY_OP, line, col);
    n->as.binary.op = op;
    n->as.binary.left = l;
    n->as.binary.right = r;
    return n;
}

static ASTNode *parse_mul(Parser *p) {
    ASTNode *e = parse_cast(p);
    while (match_tok(p, TOKEN_STAR) || match_tok(p, TOKEN_SLASH) || match_tok(p, TOKEN_PERCENT)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_cast(p));
    }
    return e;
}

static ASTNode *parse_add(Parser *p) {
    ASTNode *e = parse_mul(p);
    while (match_tok(p, TOKEN_PLUS) || match_tok(p, TOKEN_MINUS)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_mul(p));
    }
    return e;
}

static ASTNode *parse_shift(Parser *p) {
    ASTNode *e = parse_add(p);
    while (match_tok(p, TOKEN_LESS_LESS) || match_tok(p, TOKEN_GREATER_GREATER)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_add(p));
    }
    return e;
}

static ASTNode *parse_cmp(Parser *p) {
    ASTNode *e = parse_shift(p);
    while (match_tok(p, TOKEN_LESS) || match_tok(p, TOKEN_LESS_EQUAL) ||
           match_tok(p, TOKEN_GREATER) || match_tok(p, TOKEN_GREATER_EQUAL)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_shift(p));
    }
    return e;
}

static ASTNode *parse_eq(Parser *p) {
    ASTNode *e = parse_cmp(p);
    while (match_tok(p, TOKEN_EQUAL_EQUAL) || match_tok(p, TOKEN_BANG_EQUAL)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_cmp(p));
    }
    return e;
}

static ASTNode *parse_bit_and(Parser *p) {
    ASTNode *e = parse_eq(p);
    while (match_tok(p, TOKEN_AMPERSAND)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_eq(p));
    }
    return e;
}

static ASTNode *parse_bit_xor(Parser *p) {
    ASTNode *e = parse_bit_and(p);
    while (match_tok(p, TOKEN_CARET)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_bit_and(p));
    }
    return e;
}

static ASTNode *parse_bit_or(Parser *p) {
    ASTNode *e = parse_bit_xor(p);
    while (match_tok(p, TOKEN_PIPE)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_bit_xor(p));
    }
    return e;
}

static ASTNode *parse_and(Parser *p) {
    ASTNode *e = parse_bit_or(p);
    while (match_tok(p, TOKEN_LOGICAL_AND)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_bit_or(p));
    }
    return e;
}

static ASTNode *parse_or(Parser *p) {
    ASTNode *e = parse_and(p);
    while (match_tok(p, TOKEN_LOGICAL_OR)) {
        const Token *t = previous(p);
        e = make_binary(t->type, t->line, t->column, e, parse_and(p));
    }
    return e;
}

static ASTNode *parse_expression(Parser *p) {
    p->depth++;
    ASTNode *e = parse_or(p);
    p->depth--;
    return e;
}

static ASTPattern *parse_pattern(Parser *p) {
    const Token *t = peek(p);
    if (check(p, TOKEN_IDENTIFIER) && strcmp(t->lexeme, "_") == 0) {
        advance_tok(p);
        return ast_pattern_new(PAT_WILDCARD, t->line, t->column);
    }
    if (match_tok(p, TOKEN_LPAREN)) {
        ASTPattern *pat = ast_pattern_new(PAT_TUPLE, t->line, t->column);
        size_t cap = 0;
        if (!check(p, TOKEN_RPAREN)) {
            do {
                if (check(p, TOKEN_RPAREN)) break;
                ASTPattern *sub = parse_pattern(p);
                if (pat->subpattern_count == cap) {
                    cap = cap == 0 ? 4 : cap * 2;
                    pat->subpatterns = (ASTPattern **)ak_realloc(pat->subpatterns, cap * sizeof(ASTPattern *));
                }
                pat->subpatterns[pat->subpattern_count++] = sub;
            } while (match_tok(p, TOKEN_COMMA));
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
        return pat;
    }
    if (match_tok(p, TOKEN_MINUS) || check(p, TOKEN_INTEGER) || check(p, TOKEN_FLOAT) ||
        check(p, TOKEN_STRING) || check(p, TOKEN_CHAR) ||
        check(p, TOKEN_KW_TRUE) || check(p, TOKEN_KW_FALSE)) {
        bool neg = (previous(p)->type == TOKEN_MINUS && peek(p) != t);
        ASTNode *lit = NULL;
        if (neg) {
            if (match_tok(p, TOKEN_INTEGER)) {
                const Token *nt = previous(p);
                lit = ast_new(AST_INTEGER, t->line, t->column);
                lit->as.int_lit.value = -nt->int_value;
                lit->is_untyped_lit = (nt->num_suffix == TOK_SUFFIX_NONE);
                if (nt->num_suffix == TOK_SUFFIX_I8) lit->as.int_lit.explicit_type = TYPE_I8;
                else if (nt->num_suffix == TOK_SUFFIX_I16) lit->as.int_lit.explicit_type = TYPE_I16;
                else if (nt->num_suffix == TOK_SUFFIX_I32) lit->as.int_lit.explicit_type = TYPE_I32;
                else if (nt->num_suffix == TOK_SUFFIX_I64) lit->as.int_lit.explicit_type = TYPE_I64;
            } else if (match_tok(p, TOKEN_FLOAT)) {
                const Token *nt = previous(p);
                lit = ast_new(AST_FLOAT, t->line, t->column);
                lit->as.float_lit.value = -nt->float_value;
                lit->is_untyped_lit = (nt->num_suffix == TOK_SUFFIX_NONE);
                if (nt->num_suffix == TOK_SUFFIX_F32) lit->as.float_lit.explicit_type = TYPE_F32;
                else if (nt->num_suffix == TOK_SUFFIX_F64) lit->as.float_lit.explicit_type = TYPE_F64;
            } else {
                diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column, "Expected numeric literal after '-' in pattern");
                lit = ast_new(AST_INTEGER, t->line, t->column);
            }
        } else {
            lit = parse_primary(p);
        }
        if (match_tok(p, TOKEN_DOT_DOT) || match_tok(p, TOKEN_DOT_DOT_EQUAL)) {
            bool incl = (previous(p)->type == TOKEN_DOT_DOT_EQUAL);
            ASTNode *end_lit = NULL;
            if (match_tok(p, TOKEN_MINUS)) {
                if (match_tok(p, TOKEN_INTEGER)) {
                    const Token *nt = previous(p);
                    end_lit = ast_new(AST_INTEGER, nt->line, nt->column);
                    end_lit->as.int_lit.value = -nt->int_value;
                    end_lit->is_untyped_lit = (nt->num_suffix == TOK_SUFFIX_NONE);
                    if (nt->num_suffix == TOK_SUFFIX_I8) end_lit->as.int_lit.explicit_type = TYPE_I8;
                    else if (nt->num_suffix == TOK_SUFFIX_I16) end_lit->as.int_lit.explicit_type = TYPE_I16;
                    else if (nt->num_suffix == TOK_SUFFIX_I32) end_lit->as.int_lit.explicit_type = TYPE_I32;
                    else if (nt->num_suffix == TOK_SUFFIX_I64) end_lit->as.int_lit.explicit_type = TYPE_I64;
                } else {
                    end_lit = ast_new(AST_INTEGER, t->line, t->column);
                }
            } else {
                end_lit = parse_primary(p);
            }
            ASTPattern *pat = ast_pattern_new(PAT_RANGE, t->line, t->column);
            pat->lit_expr = lit;
            pat->range_end = end_lit;
            pat->inclusive = incl;
            return pat;
        }
        ASTPattern *pat = ast_pattern_new(PAT_LITERAL, t->line, t->column);
        pat->lit_expr = lit;
        return pat;
    }
    if (match_tok(p, TOKEN_IDENTIFIER)) {
        const Token *id = previous(p);
        char *enum_name = NULL;
        char *var_name = ak_strdup(id->lexeme);
        if (match_tok(p, TOKEN_DOT) || match_tok(p, TOKEN_COLON_COLON)) {
            const Token *vn = consume(p, TOKEN_IDENTIFIER, "Expected variant name");
            enum_name = var_name;
            var_name = ak_strdup(vn ? vn->lexeme : "");
        }
        if (match_tok(p, TOKEN_LPAREN)) {
            ASTPattern *pat = ast_pattern_new(PAT_VARIANT, id->line, id->column);
            pat->enum_name = enum_name;
            pat->name = var_name;
            size_t cap = 0;
            if (!check(p, TOKEN_RPAREN)) {
                do {
                    if (check(p, TOKEN_RPAREN)) break;
                    ASTPattern *sub = parse_pattern(p);
                    if (pat->subpattern_count == cap) {
                        cap = cap == 0 ? 4 : cap * 2;
                        pat->subpatterns = (ASTPattern **)ak_realloc(pat->subpatterns, cap * sizeof(ASTPattern *));
                    }
                    pat->subpatterns[pat->subpattern_count++] = sub;
                } while (match_tok(p, TOKEN_COMMA));
            }
            consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
            return pat;
        }
        if (enum_name) {
            ASTPattern *pat = ast_pattern_new(PAT_VARIANT, id->line, id->column);
            pat->enum_name = enum_name;
            pat->name = var_name;
            return pat;
        }
        ASTPattern *pat = ast_pattern_new(PAT_BIND, id->line, id->column);
        pat->name = var_name;
        return pat;
    }
    diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
             "Expected pattern in match arm");
    if (!is_at_end(p)) advance_tok(p);
    return ast_pattern_new(PAT_WILDCARD, t->line, t->column);
}

static ASTNode *parse_match_expr(Parser *p, const Token *mt) {
    ASTNode *disc = parse_expression(p);
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    ASTNode *m = ast_new(AST_MATCH, mt->line, mt->column);
    m->as.match_stmt.discriminant = disc;
    size_t cap = 0;

    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        const Token *at = peek(p);
        ASTPattern *pat = parse_pattern(p);
        ASTNode *guard = NULL;
        if (match_tok(p, TOKEN_KW_IF)) {
            guard = parse_expression(p);
        }
        if (!match_tok(p, TOKEN_FAT_ARROW)) {
            consume(p, TOKEN_COLON, "'=>' ተጠበቀ (Expected '=>')");
        }
        ASTNode *body = NULL;
        if (match_tok(p, TOKEN_LBRACE)) {
            body = parse_block(p);
        } else if (check(p, TOKEN_KW_RETURN) || check(p, TOKEN_KW_BREAK) || check(p, TOKEN_KW_CONTINUE)) {
            body = parse_statement(p);
        } else {
            body = parse_expression(p);
        }
        match_tok(p, TOKEN_COMMA);
        consume_optional_semi(p);

        if (m->as.match_stmt.arm_count == cap) {
            cap = cap == 0 ? 4 : cap * 2;
            m->as.match_stmt.arms = (ASTMatchArm *)ak_realloc(m->as.match_stmt.arms, cap * sizeof(ASTMatchArm));
        }
        ASTMatchArm *arm = &m->as.match_stmt.arms[m->as.match_stmt.arm_count++];
        arm->pattern = pat;
        arm->guard = guard;
        arm->body = body;
        arm->line = at->line;
        arm->column = at->column;
    }
    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ");
    return m;
}

static ASTNode *parse_var_decl(Parser *p, const Token *kw, bool consume_semi) {
    ASTNode *n = ast_new(AST_VAR_DECL, kw->line, kw->column);
    n->as.var_decl.is_mutable = (kw->type == TOKEN_KW_VAR);

    if (match_tok(p, TOKEN_LPAREN)) {
        size_t cap = 0;
        if (!check(p, TOKEN_RPAREN)) {
            do {
                const Token *tn = consume(p, TOKEN_IDENTIFIER, "የተለዋዋጭ ስም ተጠበቀ");
                if (tn) {
                    if (n->as.var_decl.tuple_name_count == cap) {
                        cap = cap == 0 ? 4 : cap * 2;
                        n->as.var_decl.tuple_names = (char **)ak_realloc(
                            n->as.var_decl.tuple_names, cap * sizeof(char *));
                    }
                    n->as.var_decl.tuple_names[n->as.var_decl.tuple_name_count++] = ak_strdup(tn->lexeme);
                }
            } while (match_tok(p, TOKEN_COMMA));
        }
        consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
        n->as.var_decl.name = ak_strdup("__tuple_destr");
    } else {
        const Token *name = consume(p, TOKEN_IDENTIFIER, "የተለዋዋጭ ስም ተጠበቀ (Expected variable name)");
        n->as.var_decl.name = ak_strdup(name ? name->lexeme : "_unnamed");
    }

    if (match_tok(p, TOKEN_COLON)) {
        n->as.var_decl.has_declared_type = true;
        n->as.var_decl.declared_type = parse_type_annotation(p, &n->as.var_decl.declared_struct_name,
                                                              &n->as.var_decl.declared_type_desc);
    }
    if (match_tok(p, TOKEN_EQUAL)) {
        n->as.var_decl.init = parse_expression(p);
    }
    if (consume_semi) consume_optional_semi(p);
    return n;
}

static ASTNode *parse_assign_or_expr(Parser *p) {
    ASTNode *lhs = parse_expression(p);
    if (match_tok(p, TOKEN_EQUAL) || match_tok(p, TOKEN_PLUS_EQUAL) ||
        match_tok(p, TOKEN_MINUS_EQUAL) || match_tok(p, TOKEN_STAR_EQUAL) ||
        match_tok(p, TOKEN_SLASH_EQUAL)) {
        const Token *op = previous(p);
        ASTNode *rhs = parse_expression(p);
        ASTNode *a = ast_new(AST_ASSIGN, lhs->line, lhs->column);
        a->as.assign.op = op->type;
        a->as.assign.expr = rhs;

        if (lhs->kind == AST_IDENTIFIER) {
            a->as.assign.target_kind = ASSIGN_TARGET_VAR;
            a->as.assign.var_name = ak_strdup(lhs->as.ident.name);
            ast_free(lhs);
            return a;
        } else if (lhs->kind == AST_INDEX_EXPR) {
            a->as.assign.target_kind = ASSIGN_TARGET_INDEX;
            a->as.assign.target_obj = lhs->as.index_expr.object;
            a->as.assign.target_index = lhs->as.index_expr.index;
            lhs->as.index_expr.object = NULL;
            lhs->as.index_expr.index = NULL;
            ast_free(lhs);
            return a;
        } else if (lhs->kind == AST_MEMBER_EXPR) {
            a->as.assign.target_kind = ASSIGN_TARGET_MEMBER;
            a->as.assign.target_obj = lhs->as.member_expr.object;
            a->as.assign.target_prop = ak_strdup(lhs->as.member_expr.property);
            lhs->as.member_expr.object = NULL;
            ast_free(lhs);
            return a;
        } else if (lhs->kind == AST_UNARY_OP && lhs->as.unary.op == TOKEN_STAR) {
            a->as.assign.target_kind = ASSIGN_TARGET_DEREF;
            a->as.assign.target_obj = lhs->as.unary.operand;
            lhs->as.unary.operand = NULL;
            ast_free(lhs);
            return a;
        } else {
            diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, op->line, op->column,
                     "ትክክለኛ የምደባ ዒላማ አይደለም (Invalid assignment target)");
            ast_free(a);
            return lhs;
        }
    }
    return lhs;
}

static ASTNode *parse_block(Parser *p) {
    const Token *open = previous(p);
    ASTNode *blk = ast_new(AST_BLOCK, open->line, open->column);
    size_t cap = 0;
    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        ASTNode *s = parse_statement(p);
        if (s) {
            if (blk->as.block.stmt_count == cap) {
                cap = cap == 0 ? 8 : cap * 2;
                blk->as.block.statements = (ASTNode **)ak_realloc(
                    blk->as.block.statements, cap * sizeof(ASTNode *));
            }
            blk->as.block.statements[blk->as.block.stmt_count++] = s;
        }
        consume_optional_semi(p);
    }
    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ (Expected '}')");
    return blk;
}

static ASTNode *parse_for_stmt(Parser *p, const Token *ftok) {
    bool has_paren = match_tok(p, TOKEN_LPAREN);
    if (check(p, TOKEN_IDENTIFIER) && peek_n(p, 1)->type == TOKEN_KW_IN) {
        const Token *var = advance_tok(p);
        advance_tok(p);
        ASTNode *iter = parse_expression(p);
        ASTNode *range_end = NULL;
        bool inclusive = false;
        if (match_tok(p, TOKEN_DOT_DOT) || match_tok(p, TOKEN_DOT_DOT_EQUAL)) {
            inclusive = (previous(p)->type == TOKEN_DOT_DOT_EQUAL);
            range_end = parse_expression(p);
        }
        if (has_paren) consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
        consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
        ASTNode *body = parse_block(p);
        ASTNode *n = ast_new(AST_FOR_IN, ftok->line, ftok->column);
        n->as.for_in.variable = ak_strdup(var->lexeme);
        n->as.for_in.iterable = iter;
        n->as.for_in.range_end = range_end;
        n->as.for_in.inclusive = inclusive;
        n->as.for_in.body = body;
        return n;
    }

    ASTNode *init = NULL;
    if (!check(p, TOKEN_SEMICOLON)) {
        if (match_tok(p, TOKEN_KW_VAR) || match_tok(p, TOKEN_KW_CONST)) {
            init = parse_var_decl(p, previous(p), false);
        } else {
            init = parse_assign_or_expr(p);
        }
    }
    consume(p, TOKEN_SEMICOLON, "';' ተጠበቀ በ'ለ'/'for' ውስጥ (Expected ';')");
    ASTNode *cond = NULL;
    if (!check(p, TOKEN_SEMICOLON)) cond = parse_expression(p);
    consume(p, TOKEN_SEMICOLON, "';' ተጠበቀ በ'ለ'/'for' ውስጥ (Expected ';')");
    ASTNode *upd = NULL;
    if (!check(p, TOKEN_LBRACE) && !(has_paren && check(p, TOKEN_RPAREN))) {
        upd = parse_assign_or_expr(p);
    }
    if (has_paren) consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    ASTNode *body = parse_block(p);
    ASTNode *n = ast_new(AST_FOR, ftok->line, ftok->column);
    n->as.for_stmt.init = init;
    n->as.for_stmt.condition = cond;
    n->as.for_stmt.update = upd;
    n->as.for_stmt.body = body;
    return n;
}

static ASTNode *parse_switch_stmt(Parser *p, const Token *stok) {
    ASTNode *disc = parse_expression(p);
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    ASTNode *sw = ast_new(AST_SWITCH, stok->line, stok->column);
    sw->as.switch_stmt.discriminant = disc;
    size_t cap = 0;

    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        bool is_case = match_tok(p, TOKEN_KW_CASE);
        bool is_def = !is_case && match_tok(p, TOKEN_KW_DEFAULT);
        if (!is_case && !is_def) {
            const Token *t = peek(p);
            diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
                     "'ጉዳይ'/'case' ወይም 'ነባሪ'/'default' ተጠበቀ");
            advance_tok(p);
            continue;
        }
        const Token *ctok = previous(p);
        ASTNode *val = is_case ? parse_expression(p) : NULL;
        consume(p, TOKEN_COLON, "':' ተጠበቀ");

        ASTSwitchCase sc = {0};
        sc.value = val;
        sc.line = ctok->line;
        sc.column = ctok->column;
        size_t scap = 0;

        if (match_tok(p, TOKEN_LBRACE)) {
            sc.statements = (ASTNode **)ak_malloc(sizeof(ASTNode *));
            sc.statements[0] = parse_block(p);
            sc.stmt_count = 1;
        } else {
            while (!check(p, TOKEN_KW_CASE) && !check(p, TOKEN_KW_DEFAULT) &&
                   !check(p, TOKEN_RBRACE) && !is_at_end(p)) {
                ASTNode *s = parse_statement(p);
                if (s) {
                    if (sc.stmt_count == scap) {
                        scap = scap == 0 ? 4 : scap * 2;
                        sc.statements = (ASTNode **)ak_realloc(sc.statements, scap * sizeof(ASTNode *));
                    }
                    sc.statements[sc.stmt_count++] = s;
                }
                consume_optional_semi(p);
            }
        }

        if (sw->as.switch_stmt.case_count == cap) {
            cap = cap == 0 ? 4 : cap * 2;
            sw->as.switch_stmt.cases = (ASTSwitchCase *)ak_realloc(
                sw->as.switch_stmt.cases, cap * sizeof(ASTSwitchCase));
        }
        sw->as.switch_stmt.cases[sw->as.switch_stmt.case_count++] = sc;
    }

    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ");
    return sw;
}

static bool is_static_assert_ahead(const Parser *p) {
    if (!is_tok_ident(peek(p), "static_assert", "ቋሚ_ማረጋገጫ") &&
        !is_tok_ident(peek(p), "const_assert", NULL)) {
        return false;
    }
    const Token *n1 = peek_n(p, 1);
    if (n1->type == TOKEN_LPAREN) return true;
    if (n1->type == TOKEN_BANG && peek_n(p, 2)->type == TOKEN_LPAREN) return true;
    return false;
}

static ASTNode *parse_static_assert(Parser *p) {
    const Token *st = advance_tok(p);
    (void)match_tok(p, TOKEN_BANG);
    consume(p, TOKEN_LPAREN, "'(' expected in static_assert");
    ASTNode *cond = parse_expression(p);
    char *msg = NULL;
    if (match_tok(p, TOKEN_COMMA)) {
        if (match_tok(p, TOKEN_STRING)) {
            msg = ak_strdup(previous(p)->string_value ? previous(p)->string_value : previous(p)->lexeme);
        } else {
            const Token *t = peek(p);
            diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
                     "Expected string literal message in static_assert");
        }
    }
    consume(p, TOKEN_RPAREN, "')' expected after static_assert");
    consume_optional_semi(p);
    ASTNode *n = ast_new(AST_STATIC_ASSERT, st->line, st->column);
    n->as.static_assert.cond = cond;
    n->as.static_assert.message = msg;
    return n;
}

static ASTNode *parse_statement(Parser *p) {
    if (p->depth > MAX_PARSE_DEPTH) {
        const Token *t = peek(p);
        diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, t->line, t->column,
                 "የመግለጫ ጥልቀት ገደብ አልፏል (Maximum statement nesting depth exceeded)");
        if (!is_at_end(p)) advance_tok(p);
        return NULL;
    }
    p->depth++;
    ASTNode *res = NULL;

    if (is_static_assert_ahead(p)) {
        res = parse_static_assert(p);
    } else if (match_tok(p, TOKEN_KW_VAR) || match_tok(p, TOKEN_KW_CONST)) {
        res = parse_var_decl(p, previous(p), true);
    } else if (match_tok(p, TOKEN_KW_RETURN)) {
        const Token *rt = previous(p);
        ASTNode *expr = NULL;
        if (!check(p, TOKEN_SEMICOLON) && !check(p, TOKEN_RBRACE) && !is_at_end(p)) {
            const Token *nx = peek(p);
            if (nx->line == rt->line ||
                (nx->type != TOKEN_KW_VAR && nx->type != TOKEN_KW_CONST &&
                 nx->type != TOKEN_KW_IF && nx->type != TOKEN_KW_WHILE &&
                 nx->type != TOKEN_KW_FOR && nx->type != TOKEN_KW_SWITCH &&
                 nx->type != TOKEN_KW_DEFER && nx->type != TOKEN_KW_RETURN &&
                 nx->type != TOKEN_KW_FUNC)) {
                expr = parse_expression(p);
            }
        }
        consume_optional_semi(p);
        res = ast_new(AST_RETURN, rt->line, rt->column);
        res->as.ret.expr = expr;
    } else if (match_tok(p, TOKEN_KW_DEFER)) {
        const Token *dt = previous(p);
        res = ast_new(AST_DEFER, dt->line, dt->column);
        res->as.defer.statement = parse_statement(p);
    } else if (match_tok(p, TOKEN_KW_IF)) {
        const Token *it = previous(p);
        ASTNode *cond = parse_expression(p);
        consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
        ASTNode *then_b = parse_block(p);
        ASTNode *else_b = NULL;
        if (match_tok(p, TOKEN_KW_ELSE)) {
            if (check(p, TOKEN_KW_IF)) else_b = parse_statement(p);
            else {
                consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
                else_b = parse_block(p);
            }
        }
        res = ast_new(AST_IF, it->line, it->column);
        res->as.if_stmt.condition = cond;
        res->as.if_stmt.then_branch = then_b;
        res->as.if_stmt.else_branch = else_b;
    } else if (match_tok(p, TOKEN_KW_WHILE)) {
        const Token *wt = previous(p);
        ASTNode *cond = parse_expression(p);
        consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
        ASTNode *body = parse_block(p);
        res = ast_new(AST_WHILE, wt->line, wt->column);
        res->as.while_stmt.condition = cond;
        res->as.while_stmt.body = body;
    } else if (match_tok(p, TOKEN_KW_FOR)) {
        res = parse_for_stmt(p, previous(p));
    } else if (match_tok(p, TOKEN_KW_SWITCH)) {
        res = parse_switch_stmt(p, previous(p));
    } else if (is_tok_ident(peek(p), "unsafe", "ያልተጠበቀ") && peek_n(p, 1)->type == TOKEN_LBRACE) {
        const Token *ut = advance_tok(p);
        advance_tok(p); /* { */
        res = parse_block(p);
        res->kind = AST_UNSAFE_BLOCK;
        res->line = ut->line;
        res->column = ut->column;
    } else if (match_tok(p, TOKEN_KW_BREAK)) {
        const Token *bt = previous(p);
        consume_optional_semi(p);
        res = ast_new(AST_BREAK, bt->line, bt->column);
    } else if (match_tok(p, TOKEN_KW_CONTINUE)) {
        const Token *ct = previous(p);
        consume_optional_semi(p);
        res = ast_new(AST_CONTINUE, ct->line, ct->column);
    } else if (match_tok(p, TOKEN_LBRACE)) {
        res = parse_block(p);
    } else {
        res = parse_assign_or_expr(p);
        consume_optional_semi(p);
    }

    p->depth--;
    return res;
}

static char *parse_trait_bound_list(Parser *p) {
    char *acc = NULL;
    size_t alen = 0;
    do {
        TypeDesc *btd = parse_type_desc(p);
        char *bstr = typedesc_to_string(btd);
        typedesc_free(btd);
        if (bstr && bstr[0]) {
            size_t bl = strlen(bstr);
            if (!acc) {
                acc = bstr;
                alen = bl;
            } else {
                acc = (char *)ak_realloc(acc, alen + 1 + bl + 1);
                acc[alen] = '+';
                memcpy(acc + alen + 1, bstr, bl + 1);
                alen += 1 + bl;
                free(bstr);
            }
        } else {
            free(bstr);
        }
    } while (match_tok(p, TOKEN_PLUS));
    return acc;
}

static void append_bound_to_slot(char **slot, const char *extra) {
    if (!extra || !extra[0]) return;
    if (!*slot || !(*slot)[0]) {
        free(*slot);
        *slot = ak_strdup(extra);
        return;
    }
    size_t l1 = strlen(*slot), l2 = strlen(extra);
    *slot = (char *)ak_realloc(*slot, l1 + 1 + l2 + 1);
    (*slot)[l1] = '+';
    memcpy(*slot + l1 + 1, extra, l2 + 1);
}

static void parse_where_clause(Parser *p, char *const *tparams, char ***tbounds, size_t tp_count) {
    if (!match_ctx_kw(p, "where", "የት")) return;
    while (!check(p, TOKEN_LBRACE) && !check(p, TOKEN_SEMICOLON) && !is_at_end(p)) {
        const Token *tp = consume(p, TOKEN_IDENTIFIER, "Expected type parameter name in where clause");
        if (!tp) break;
        consume(p, TOKEN_COLON, "':' expected after type parameter in where clause");
        char *blist = parse_trait_bound_list(p);
        if (blist) {
            bool found = false;
            for (size_t i = 0; i < tp_count; i++) {
                if (strcmp(tparams[i], tp->lexeme) == 0) {
                    if (tbounds && *tbounds) append_bound_to_slot(&(*tbounds)[i], blist);
                    found = true;
                    break;
                }
            }
            if (!found) {
                diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, tp->line, tp->column,
                         "Unknown type parameter '%s' in where clause", tp->lexeme);
            }
            free(blist);
        }
        if (!match_tok(p, TOKEN_COMMA)) break;
    }
}

static void parse_type_params_ex(Parser *p, char ***out_params, char ***out_bounds, size_t *out_count,
                                   char ***out_lifetimes, size_t *out_lt_count) {
    *out_params = NULL;
    if (out_bounds) *out_bounds = NULL;
    *out_count = 0;
    if (out_lifetimes) *out_lifetimes = NULL;
    if (out_lt_count) *out_lt_count = 0;
    if (!match_tok(p, TOKEN_LESS)) return;

    size_t cap = 0, lcap = 0;
    while (!p->pending_gt && !check(p, TOKEN_GREATER) && !check(p, TOKEN_GREATER_GREATER) && !is_at_end(p)) {
        if (match_tok(p, TOKEN_LIFETIME)) {
            const Token *lt = previous(p);
            if (match_tok(p, TOKEN_COLON)) {
                (void)match_tok(p, TOKEN_LIFETIME);
            }
            if (out_lifetimes && out_lt_count) {
                if (*out_lt_count == lcap) {
                    lcap = lcap == 0 ? 4 : lcap * 2;
                    *out_lifetimes = (char **)ak_realloc(*out_lifetimes, lcap * sizeof(char *));
                }
                (*out_lifetimes)[(*out_lt_count)++] = ak_strdup(lt->lexeme);
            }
            if (!match_tok(p, TOKEN_COMMA)) break;
            continue;
        }
        const Token *tp = consume(p, TOKEN_IDENTIFIER, "Generic type parameter name expected");
        char *bound = NULL;
        if (match_tok(p, TOKEN_COLON)) {
            bound = parse_trait_bound_list(p);
        }
        if (tp) {
            if (*out_count == cap) {
                cap = cap == 0 ? 4 : cap * 2;
                *out_params = (char **)ak_realloc(*out_params, cap * sizeof(char *));
                if (out_bounds) *out_bounds = (char **)ak_realloc(*out_bounds, cap * sizeof(char *));
            }
            (*out_params)[*out_count] = ak_strdup(tp->lexeme);
            if (out_bounds) (*out_bounds)[*out_count] = bound;
            else free(bound);
            (*out_count)++;
        } else {
            free(bound);
        }
        if (!match_tok(p, TOKEN_COMMA)) break;
    }
    consume_gt_in_type(p);
}

static ASTNode *parse_struct_decl(Parser *p, const Token *st, bool is_packed, bool is_repr_c, uint64_t align_bytes) {
    const Token *name = consume(p, TOKEN_IDENTIFIER, "የመዋቅር ስም ተጠበቀ");
    ASTNode *n = ast_new(AST_STRUCT_DECL, st->line, st->column);
    n->as.struct_decl.name = ak_strdup(name ? name->lexeme : "_Anon");
    n->as.struct_decl.is_packed = is_packed;
    n->as.struct_decl.is_repr_c = is_repr_c;
    n->as.struct_decl.align_bytes = align_bytes;
    parse_type_params_ex(p, &n->as.struct_decl.type_params, &n->as.struct_decl.type_bounds,
                         &n->as.struct_decl.type_param_count,
                         &n->as.struct_decl.lifetime_params, &n->as.struct_decl.lifetime_param_count);
    parse_where_clause(p, n->as.struct_decl.type_params, &n->as.struct_decl.type_bounds,
                       n->as.struct_decl.type_param_count);
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    size_t cap = 0;

    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        bool f_pub = false, f_priv = false;
        if (peek_n(p, 1)->type == TOKEN_IDENTIFIER) {
            if (match_ctx_kw(p, "pub", "ይፋ")) f_pub = true;
            else if (match_ctx_kw(p, "private", "ግል")) f_priv = true;
        }
        const Token *fn = consume(p, TOKEN_IDENTIFIER, "የመስክ ስም ተጠበቀ");
        DataType ft = TYPE_I64;
        char *fstruct = NULL;
        TypeDesc *ftd = NULL;
        if (match_tok(p, TOKEN_COLON)) {
            ft = parse_type_annotation(p, &fstruct, &ftd);
        } else {
            ftd = typedesc_new(TYPE_I64);
        }
        if (n->as.struct_decl.field_count == cap) {
            cap = cap == 0 ? 4 : cap * 2;
            n->as.struct_decl.fields = (ASTStructField *)ak_realloc(
                n->as.struct_decl.fields, cap * sizeof(ASTStructField));
        }
        ASTStructField *f = &n->as.struct_decl.fields[n->as.struct_decl.field_count++];
        memset(f, 0, sizeof(*f));
        f->name = ak_strdup(fn ? fn->lexeme : "");
        f->type = ft;
        f->struct_name = fstruct;
        f->type_desc = ftd;
        f->is_pub = f_pub;
        f->is_private = f_priv;
        f->line = fn ? fn->line : st->line;
        f->column = fn ? fn->column : st->column;
        if (!match_tok(p, TOKEN_COMMA)) match_tok(p, TOKEN_SEMICOLON);
    }
    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ");
    return n;
}

static ASTNode *parse_enum_decl(Parser *p, const Token *et) {
    const Token *name = consume(p, TOKEN_IDENTIFIER, "የመረጃ ስም ተጠበቀ");
    ASTNode *n = ast_new(AST_ENUM_DECL, et->line, et->column);
    n->as.enum_decl.name = ak_strdup(name ? name->lexeme : "_AnonEnum");
    parse_type_params_ex(p, &n->as.enum_decl.type_params, &n->as.enum_decl.type_bounds,
                         &n->as.enum_decl.type_param_count,
                         &n->as.enum_decl.lifetime_params, &n->as.enum_decl.lifetime_param_count);
    parse_where_clause(p, n->as.enum_decl.type_params, &n->as.enum_decl.type_bounds,
                       n->as.enum_decl.type_param_count);
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    size_t cap = 0;

    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        const Token *v = consume(p, TOKEN_IDENTIFIER, "የመረጃ አባል ስም ተጠበቀ");
        ASTEnumPayload payload = {0};
        if (match_tok(p, TOKEN_LPAREN)) {
            size_t pcap = 0;
            if (!check(p, TOKEN_RPAREN)) {
                do {
                    if (check(p, TOKEN_RPAREN)) break;
                    TypeDesc *ptd = parse_type_desc(p);
                    if (payload.count == pcap) {
                        pcap = pcap == 0 ? 4 : pcap * 2;
                        payload.types = (TypeDesc **)ak_realloc(payload.types, pcap * sizeof(TypeDesc *));
                    }
                    payload.types[payload.count++] = ptd;
                } while (match_tok(p, TOKEN_COMMA));
            }
            consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
        }
        if (v) {
            if (n->as.enum_decl.variant_count == cap) {
                cap = cap == 0 ? 4 : cap * 2;
                n->as.enum_decl.variants = (char **)ak_realloc(n->as.enum_decl.variants, cap * sizeof(char *));
                n->as.enum_decl.variant_payloads = (ASTEnumPayload *)ak_realloc(
                    n->as.enum_decl.variant_payloads, cap * sizeof(ASTEnumPayload));
            }
            size_t idx = n->as.enum_decl.variant_count++;
            n->as.enum_decl.variants[idx] = ak_strdup(v->lexeme);
            n->as.enum_decl.variant_payloads[idx] = payload;
        } else {
            for (size_t j = 0; j < payload.count; j++) typedesc_free(payload.types[j]);
            free(payload.types);
        }
        if (!match_tok(p, TOKEN_COMMA)) match_tok(p, TOKEN_SEMICOLON);
    }
    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ");
    return n;
}

static ASTNode *parse_function_ex(Parser *p, const Token *ft, bool allow_bodyless,
                                  const char *self_struct_name, const TypeDesc *self_type_desc) {
    const Token *name = consume(p, TOKEN_IDENTIFIER, "የተግባር ስም ተጠበቀ");
    ASTNode *fn = ast_new(AST_FUNCTION, ft->line, ft->column);
    fn->as.func.name = ak_strdup(name ? name->lexeme : "anonymous");
    fn->as.func.return_type = TYPE_I64;
    parse_type_params_ex(p, &fn->as.func.type_params, &fn->as.func.type_bounds,
                         &fn->as.func.type_param_count,
                         &fn->as.func.lifetime_params, &fn->as.func.lifetime_param_count);

    consume(p, TOKEN_LPAREN, "'(' ተጠበቀ");
    size_t pcap = 0;

    if (!check(p, TOKEN_RPAREN)) {
        do {
            if (allow_bodyless && match_tok(p, TOKEN_ELLIPSIS)) {
                fn->as.func.is_variadic = true;
                break;
            }
            bool is_mut = match_ctx_kw(p, "mut", NULL);
            bool saw_amp = false;
            if (match_tok(p, TOKEN_AMPERSAND)) {
                saw_amp = true;
                is_mut = match_ctx_kw(p, "mut", NULL);
            }
            const Token *pn = consume(p, TOKEN_IDENTIFIER, "የግቤት ስም ተጠበቀ");
            bool is_self = (pn && is_tok_ident(pn, "self", "ራሱ") && !check(p, TOKEN_COLON));
            bool is_ref_self = (saw_amp && is_self);
            DataType pt = TYPE_I64;
            char *pstruct = NULL;
            TypeDesc *ptd = NULL;
            ASTNode *def_val = NULL;

            if (is_self && self_type_desc) {
                if (is_ref_self) {
                    ptd = typedesc_new(TYPE_REF);
                    ptd->inner = typedesc_clone(self_type_desc);
                    ptd->is_mut = is_mut;
                    pt = TYPE_REF;
                } else {
                    ptd = typedesc_clone(self_type_desc);
                    pt = ptd->kind;
                    pstruct = self_struct_name ? ak_strdup(self_struct_name) : (ptd->name ? ak_strdup(ptd->name) : NULL);
                }
            } else if (match_tok(p, TOKEN_COLON)) {
                pt = parse_type_annotation(p, &pstruct, &ptd);
            } else {
                ptd = typedesc_new(TYPE_I64);
            }
            if (match_tok(p, TOKEN_EQUAL)) {
                def_val = parse_expression(p);
            }
            if (pn) {
                if (fn->as.func.param_count == pcap) {
                    pcap = pcap == 0 ? 4 : pcap * 2;
                    fn->as.func.params = (ASTParam *)ak_realloc(
                        fn->as.func.params, pcap * sizeof(ASTParam));
                }
                ASTParam *param = &fn->as.func.params[fn->as.func.param_count++];
                memset(param, 0, sizeof(*param));
                param->name = ak_strdup(pn->lexeme);
                param->type = pt;
                param->struct_name = pstruct;
                param->type_desc = ptd;
                param->default_val = def_val;
                param->is_mut = is_mut;
                param->is_self = is_self;
                param->is_ref_self = is_ref_self;
                param->line = pn->line;
                param->column = pn->column;
            } else {
                free(pstruct);
                typedesc_free(ptd);
                ast_free(def_val);
            }
        } while (match_tok(p, TOKEN_COMMA));
    }

    consume(p, TOKEN_RPAREN, "')' ተጠበቀ");
    if (match_tok(p, TOKEN_COLON) || match_tok(p, TOKEN_ARROW)) {
        fn->as.func.return_type = parse_type_annotation(p, &fn->as.func.return_struct_name,
                                                        &fn->as.func.return_type_desc);
    } else if (allow_bodyless) {
        fn->as.func.return_type = TYPE_VOID;
    }

    parse_where_clause(p, fn->as.func.type_params, &fn->as.func.type_bounds,
                       fn->as.func.type_param_count);

    if (allow_bodyless && !check(p, TOKEN_LBRACE)) {
        consume_optional_semi(p);
        fn->as.func.body = NULL;
    } else {
        consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
        fn->as.func.body = parse_block(p);
    }
    return fn;
}

static ASTNode *parse_trait_decl(Parser *p, const Token *tt) {
    const Token *name = consume(p, TOKEN_IDENTIFIER, "የባህሪ ስም ተጠበቀ (Expected trait name)");
    ASTNode *tr = ast_new(AST_TRAIT_DECL, tt->line, tt->column);
    tr->as.trait_decl.name = ak_strdup(name ? name->lexeme : "_AnonTrait");
    parse_type_params_ex(p, &tr->as.trait_decl.type_params, NULL, &tr->as.trait_decl.type_param_count, NULL, NULL);
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    size_t cap = 0, acap = 0;
    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        (void)match_ctx_kw(p, "pub", "ይፋ");
        if (match_tok(p, TOKEN_KW_TYPE)) {
            const Token *aname = consume(p, TOKEN_IDENTIFIER, "Expected associated type name");
            if (aname) {
                if (tr->as.trait_decl.assoc_type_count == acap) {
                    acap = acap == 0 ? 4 : acap * 2;
                    tr->as.trait_decl.assoc_types = (char **)ak_realloc(tr->as.trait_decl.assoc_types, acap * sizeof(char *));
                }
                tr->as.trait_decl.assoc_types[tr->as.trait_decl.assoc_type_count++] = ak_strdup(aname->lexeme);
            }
            consume_optional_semi(p);
        } else if (match_tok(p, TOKEN_KW_FUNC)) {
            ASTNode *m = parse_function_ex(p, previous(p), true, NULL, NULL);
            if (tr->as.trait_decl.method_count == cap) {
                cap = cap == 0 ? 4 : cap * 2;
                tr->as.trait_decl.methods = (ASTNode **)ak_realloc(tr->as.trait_decl.methods, cap * sizeof(ASTNode *));
            }
            tr->as.trait_decl.methods[tr->as.trait_decl.method_count++] = m;
        } else {
            const Token *bad = peek(p);
            diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, bad->line, bad->column,
                     "Expected 'func'/'ተግባር' or 'type' inside trait declaration");
            advance_tok(p);
        }
    }
    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ");
    return tr;
}

static ASTNode *parse_impl_block(Parser *p, const Token *it) {
    ASTNode *im = ast_new(AST_IMPL_BLOCK, it->line, it->column);
    parse_type_params_ex(p, &im->as.impl_block.type_params, &im->as.impl_block.type_bounds,
                         &im->as.impl_block.type_param_count,
                         &im->as.impl_block.lifetime_params, &im->as.impl_block.lifetime_param_count);
    TypeDesc *first = parse_type_desc(p);
    if (match_ctx_kw(p, "for", NULL) || match_tok(p, TOKEN_KW_FOR)) {
        im->as.impl_block.trait_name = first->name ? ak_strdup(first->name) : NULL;
        im->as.impl_block.trait_type = first;
        im->as.impl_block.target_type = parse_type_desc(p);
    } else {
        im->as.impl_block.target_type = first;
    }
    im->as.impl_block.target_name = im->as.impl_block.target_type && im->as.impl_block.target_type->name
                                        ? ak_strdup(im->as.impl_block.target_type->name)
                                        : typedesc_to_string(im->as.impl_block.target_type);
    parse_where_clause(p, im->as.impl_block.type_params, &im->as.impl_block.type_bounds,
                       im->as.impl_block.type_param_count);
    consume(p, TOKEN_LBRACE, "'{' ተጠበቀ");
    size_t cap = 0, acap = 0;
    while (!check(p, TOKEN_RBRACE) && !is_at_end(p)) {
        bool m_pub = false, m_priv = false;
        if (match_ctx_kw(p, "pub", "ይፋ")) m_pub = true;
        else if (match_ctx_kw(p, "private", "ግል")) m_priv = true;

        if (match_tok(p, TOKEN_KW_TYPE)) {
            const Token *aname = consume(p, TOKEN_IDENTIFIER, "Expected associated type name");
            consume(p, TOKEN_EQUAL, "'=' expected in associated type definition");
            TypeDesc *atd = parse_type_desc(p);
            consume_optional_semi(p);
            if (aname) {
                if (im->as.impl_block.assoc_type_count == acap) {
                    acap = acap == 0 ? 4 : acap * 2;
                    im->as.impl_block.assoc_types = (ASTAssocType *)ak_realloc(
                        im->as.impl_block.assoc_types, acap * sizeof(ASTAssocType));
                }
                ASTAssocType *at = &im->as.impl_block.assoc_types[im->as.impl_block.assoc_type_count++];
                at->name = ak_strdup(aname->lexeme);
                at->type = atd;
                at->line = aname->line;
                at->column = aname->column;
            } else {
                typedesc_free(atd);
            }
            continue;
        }
        bool is_inline = match_ctx_kw(p, "inline", "ውስጠ_መስመር");
        bool is_unsafe = match_ctx_kw(p, "unsafe", "ያልተጠበቀ");
        if (match_tok(p, TOKEN_KW_FUNC)) {
            ASTNode *m = parse_function_ex(p, previous(p), false,
                                           im->as.impl_block.target_name,
                                           im->as.impl_block.target_type);
            m->as.func.is_inline = is_inline;
            m->as.func.is_unsafe = is_unsafe;
            m->is_pub = m_pub;
            m->is_private = m_priv;
            if (im->as.impl_block.method_count == cap) {
                cap = cap == 0 ? 4 : cap * 2;
                im->as.impl_block.methods = (ASTNode **)ak_realloc(im->as.impl_block.methods, cap * sizeof(ASTNode *));
            }
            im->as.impl_block.methods[im->as.impl_block.method_count++] = m;
        } else {
            const Token *bad = peek(p);
            diag_add(p->diags, DIAG_ERROR, STAGE_PARSER, bad->line, bad->column,
                     "Expected 'func'/'ተግባር' or 'type' inside impl block");
            advance_tok(p);
        }
    }
    consume(p, TOKEN_RBRACE, "'}' ተጠበቀ");
    return im;
}

ASTNode *parser_parse(const TokenList *tokens, DiagList *diags) {
    Parser p = {0};
    p.tokens = tokens;
    p.current = 0;
    p.diags = diags;

    ASTNode *prog = ast_new(AST_PROGRAM, 1, 1);
    size_t icap = 0, scap = 0, ecap = 0, tcap = 0, mcap = 0, fcap = 0, xcap = 0, stcap = 0;

    while (!is_at_end(&p)) {
        bool mod_pub = false, mod_priv = false;
        const Token *nx_vis = peek_n(&p, 1);
        if ((is_tok_ident(peek(&p), "pub", "ይፋ") || is_tok_ident(peek(&p), "private", "ግል")) &&
            (nx_vis->type == TOKEN_AT || nx_vis->type == TOKEN_KW_FUNC || nx_vis->type == TOKEN_KW_STRUCT ||
             nx_vis->type == TOKEN_KW_ENUM || nx_vis->type == TOKEN_KW_VAR || nx_vis->type == TOKEN_KW_CONST ||
             nx_vis->type == TOKEN_KW_TYPE ||
             is_tok_ident(nx_vis, "trait", "ባህሪ") || is_tok_ident(nx_vis, "inline", "ውስጠ_መስመር") ||
             is_tok_ident(nx_vis, "unsafe", "ያልተጠበቀ") || is_tok_ident(nx_vis, "async", "ያልተመሳሰለ"))) {
            if (match_ctx_kw(&p, "pub", "ይፋ")) mod_pub = true;
            else if (match_ctx_kw(&p, "private", "ግል")) mod_priv = true;
        }

        bool attr_packed = false, attr_repr_c = false, attr_inline = false;
        bool attr_no_mangle = false, attr_entry = false, attr_naked = false;
        uint64_t attr_align = 0;
        char *attr_export = NULL;
        char *attr_section = NULL;
        while (match_tok(&p, TOKEN_AT)) {
            const Token *an = consume(&p, TOKEN_IDENTIFIER, "Attribute name expected after '@'");
            if (an) {
                if (strcmp(an->lexeme, "packed") == 0) attr_packed = true;
                else if (strcmp(an->lexeme, "inline") == 0) attr_inline = true;
                else if (strcmp(an->lexeme, "no_mangle") == 0) attr_no_mangle = true;
                else if (strcmp(an->lexeme, "entry") == 0) { attr_entry = true; attr_no_mangle = true; }
                else if (strcmp(an->lexeme, "naked") == 0) attr_naked = true;
                else if (strcmp(an->lexeme, "section") == 0) {
                    consume(&p, TOKEN_LPAREN, "'(' expected after @section");
                    if (match_tok(&p, TOKEN_STRING)) {
                        free(attr_section);
                        attr_section = ak_strdup(previous(&p)->string_value ? previous(&p)->string_value : "");
                    } else {
                        const Token *bad = peek(&p);
                        diag_add(p.diags, DIAG_ERROR, STAGE_PARSER, bad->line, bad->column,
                                 "Expected string literal inside @section(\"...\")");
                    }
                    consume(&p, TOKEN_RPAREN, "')' expected after @section");
                } else if (strcmp(an->lexeme, "align") == 0) {
                    consume(&p, TOKEN_LPAREN, "'(' expected after @align");
                    if (match_tok(&p, TOKEN_INTEGER)) {
                        int64_t av = previous(&p)->int_value;
                        if (av <= 0 || (av & (av - 1)) != 0) {
                            const Token *pt = previous(&p);
                            diag_add(p.diags, DIAG_ERROR, STAGE_PARSER, pt->line, pt->column,
                                     "@align argument must be a positive power of two");
                        } else {
                            attr_align = (uint64_t)av;
                        }
                    } else {
                        const Token *bad = peek(&p);
                        diag_add(p.diags, DIAG_ERROR, STAGE_PARSER, bad->line, bad->column,
                                 "Expected integer power of two inside @align(...)");
                    }
                    consume(&p, TOKEN_RPAREN, "')' expected after @align");
                } else if (strcmp(an->lexeme, "repr") == 0 && match_tok(&p, TOKEN_LPAREN)) {
                    const Token *rk = consume(&p, TOKEN_IDENTIFIER, "Expected repr kind");
                    if (rk && strcmp(rk->lexeme, "C") == 0) attr_repr_c = true;
                    consume(&p, TOKEN_RPAREN, "')' expected");
                } else if (strcmp(an->lexeme, "export") == 0) {
                    if (match_tok(&p, TOKEN_LPAREN)) {
                        if (match_tok(&p, TOKEN_STRING)) {
                            free(attr_export);
                            attr_export = ak_strdup(previous(&p)->string_value);
                        }
                        consume(&p, TOKEN_RPAREN, "')' expected");
                    } else {
                        free(attr_export);
                        attr_export = ak_strdup("");
                    }
                }
            }
        }

        bool mod_const = false, mod_inline = attr_inline, mod_unsafe = false, mod_async = false;
        while (true) {
            if ((is_tok_ident(peek(&p), "pub", "ይፋ") || is_tok_ident(peek(&p), "private", "ግል")) &&
                (peek_n(&p, 1)->type == TOKEN_KW_FUNC || peek_n(&p, 1)->type == TOKEN_KW_STRUCT ||
                 peek_n(&p, 1)->type == TOKEN_KW_ENUM || peek_n(&p, 1)->type == TOKEN_KW_VAR ||
                 peek_n(&p, 1)->type == TOKEN_KW_CONST || is_tok_ident(peek_n(&p, 1), "trait", "ባህሪ") ||
                 is_tok_ident(peek_n(&p, 1), "inline", "ውስጠ_መስመር") ||
                 is_tok_ident(peek_n(&p, 1), "unsafe", "ያልተጠበቀ") ||
                 is_tok_ident(peek_n(&p, 1), "async", "ያልተመሳሰለ"))) {
                if (match_ctx_kw(&p, "pub", "ይፋ")) mod_pub = true;
                else if (match_ctx_kw(&p, "private", "ግል")) mod_priv = true;
            } else if (check(&p, TOKEN_KW_CONST) && peek_n(&p, 1)->type == TOKEN_KW_FUNC) {
                advance_tok(&p);
                mod_const = true;
            } else if (match_ctx_kw(&p, "inline", "ውስጠ_መስመር")) {
                mod_inline = true;
            } else if (is_tok_ident(peek(&p), "unsafe", "ያልተጠበቀ") && peek_n(&p, 1)->type == TOKEN_KW_FUNC) {
                advance_tok(&p);
                mod_unsafe = true;
            } else if (is_tok_ident(peek(&p), "async", "ያልተመሳሰለ") && peek_n(&p, 1)->type == TOKEN_KW_FUNC) {
                advance_tok(&p);
                mod_async = true;
            } else {
                break;
            }
        }

        if (match_tok(&p, TOKEN_KW_FUNC)) {
            ASTNode *fn = parse_function_ex(&p, previous(&p), false, NULL, NULL);
            fn->is_pub = mod_pub;
            fn->is_private = mod_priv;
            fn->as.func.is_const = mod_const;
            fn->as.func.is_inline = mod_inline;
            fn->as.func.is_unsafe = mod_unsafe;
            fn->as.func.is_async = mod_async;
            fn->as.func.is_no_mangle = attr_no_mangle;
            fn->as.func.is_entry = attr_entry;
            fn->as.func.is_naked = attr_naked;
            fn->as.func.section_name = attr_section;
            fn->as.func.align_bytes = attr_align;
            attr_section = NULL;
            if (attr_export && attr_export[0] == '\0') {
                free(attr_export);
                attr_export = ak_strdup(fn->as.func.name);
            }
            fn->as.func.export_name = attr_export;
            attr_export = NULL;
            if (prog->as.program.function_count == fcap) {
                fcap = fcap == 0 ? 4 : fcap * 2;
                prog->as.program.functions = (ASTNode **)ak_realloc(
                    prog->as.program.functions, fcap * sizeof(ASTNode *));
            }
            prog->as.program.functions[prog->as.program.function_count++] = fn;
        } else if (match_tok(&p, TOKEN_KW_STRUCT)) {
            free(attr_export);
            free(attr_section);
            ASTNode *st = parse_struct_decl(&p, previous(&p), attr_packed, attr_repr_c, attr_align);
            st->is_pub = mod_pub;
            st->is_private = mod_priv;
            if (prog->as.program.struct_count == scap) {
                scap = scap == 0 ? 4 : scap * 2;
                prog->as.program.structs = (ASTNode **)ak_realloc(
                    prog->as.program.structs, scap * sizeof(ASTNode *));
            }
            prog->as.program.structs[prog->as.program.struct_count++] = st;
        } else if (match_tok(&p, TOKEN_KW_ENUM)) {
            free(attr_export);
            free(attr_section);
            ASTNode *en = parse_enum_decl(&p, previous(&p));
            en->is_pub = mod_pub;
            en->is_private = mod_priv;
            if (prog->as.program.enum_count == ecap) {
                ecap = ecap == 0 ? 4 : ecap * 2;
                prog->as.program.enums = (ASTNode **)ak_realloc(
                    prog->as.program.enums, ecap * sizeof(ASTNode *));
            }
            prog->as.program.enums[prog->as.program.enum_count++] = en;
        } else if (match_ctx_kw(&p, "trait", "ባህሪ")) {
            free(attr_export);
            free(attr_section);
            ASTNode *tr = parse_trait_decl(&p, previous(&p));
            tr->is_pub = mod_pub;
            tr->is_private = mod_priv;
            if (prog->as.program.trait_count == tcap) {
                tcap = tcap == 0 ? 4 : tcap * 2;
                prog->as.program.traits = (ASTNode **)ak_realloc(
                    prog->as.program.traits, tcap * sizeof(ASTNode *));
            }
            prog->as.program.traits[prog->as.program.trait_count++] = tr;
        } else if (match_ctx_kw(&p, "impl", "ትግበራ")) {
            free(attr_export);
            free(attr_section);
            ASTNode *im = parse_impl_block(&p, previous(&p));
            if (prog->as.program.impl_count == mcap) {
                mcap = mcap == 0 ? 4 : mcap * 2;
                prog->as.program.impls = (ASTNode **)ak_realloc(
                    prog->as.program.impls, mcap * sizeof(ASTNode *));
            }
            prog->as.program.impls[prog->as.program.impl_count++] = im;
        } else if (match_ctx_kw(&p, "extern", "ውጭ")) {
            free(attr_export);
            free(attr_section);
            if (match_tok(&p, TOKEN_STRING)) { /* e.g. "C" */ }
            if (match_tok(&p, TOKEN_LBRACE)) {
                while (!check(&p, TOKEN_RBRACE) && !is_at_end(&p)) {
                    if (match_tok(&p, TOKEN_KW_FUNC)) {
                        ASTNode *xfn = parse_function_ex(&p, previous(&p), true, NULL, NULL);
                        xfn->as.func.is_extern = true;
                        if (prog->as.program.extern_fn_count == xcap) {
                            xcap = xcap == 0 ? 4 : xcap * 2;
                            prog->as.program.extern_fns = (ASTNode **)ak_realloc(
                                prog->as.program.extern_fns, xcap * sizeof(ASTNode *));
                        }
                        prog->as.program.extern_fns[prog->as.program.extern_fn_count++] = xfn;
                    } else {
                        advance_tok(&p);
                    }
                }
                consume(&p, TOKEN_RBRACE, "'}' ተጠበቀ");
            } else if (match_tok(&p, TOKEN_KW_FUNC)) {
                ASTNode *xfn = parse_function_ex(&p, previous(&p), true, NULL, NULL);
                xfn->as.func.is_extern = true;
                if (prog->as.program.extern_fn_count == xcap) {
                    xcap = xcap == 0 ? 4 : xcap * 2;
                    prog->as.program.extern_fns = (ASTNode **)ak_realloc(
                        prog->as.program.extern_fns, xcap * sizeof(ASTNode *));
                }
                prog->as.program.extern_fns[prog->as.program.extern_fn_count++] = xfn;
            }
        } else if (match_tok(&p, TOKEN_KW_TYPE)) {
            free(attr_export);
            free(attr_section);
            const Token *nm = consume(&p, TOKEN_IDENTIFIER, "የአይነት ስም ተጠበቀ");
            consume(&p, TOKEN_EQUAL, "'=' ተጠበቀ");
            char *sname = NULL;
            TypeDesc *td = NULL;
            DataType dt = parse_type_annotation(&p, &sname, &td);
            if (nm) {
                p.aliases = (TypeAlias *)ak_realloc(p.aliases, (p.alias_count + 1) * sizeof(TypeAlias));
                p.aliases[p.alias_count].alias = ak_strdup(nm->lexeme);
                p.aliases[p.alias_count].type = dt;
                p.aliases[p.alias_count].struct_name = sname;
                p.aliases[p.alias_count].type_desc = td;
                p.alias_count++;
            } else {
                free(sname);
                typedesc_free(td);
            }
            consume_optional_semi(&p);
        } else if (match_tok(&p, TOKEN_KW_IMPORT)) {
            free(attr_export);
            free(attr_section);
            if (match_tok(&p, TOKEN_STRING) || match_tok(&p, TOKEN_IDENTIFIER)) {
                const Token *it = previous(&p);
                if (prog->as.program.import_count == icap) {
                    icap = icap == 0 ? 4 : icap * 2;
                    prog->as.program.imports = (char **)ak_realloc(
                        prog->as.program.imports, icap * sizeof(char *));
                }
                prog->as.program.imports[prog->as.program.import_count++] =
                    ak_strdup(it->string_value ? it->string_value : it->lexeme);
            }
            consume_optional_semi(&p);
        } else if (match_tok(&p, TOKEN_SEMICOLON)) {
            free(attr_export);
            free(attr_section);
            continue;
        } else if (check(&p, TOKEN_ERROR)) {
            free(attr_export);
            free(attr_section);
            advance_tok(&p);
        } else {
            free(attr_export);
            ASTNode *stmt = parse_statement(&p);
            if (stmt) {
                if (stmt->kind == AST_VAR_DECL) {
                    stmt->is_pub = mod_pub;
                    stmt->is_private = mod_priv;
                    stmt->as.var_decl.is_no_mangle = attr_no_mangle;
                    stmt->as.var_decl.section_name = attr_section;
                    stmt->as.var_decl.align_bytes = attr_align;
                    attr_section = NULL;
                } else {
                    free(attr_section);
                }
                if (prog->as.program.stmt_count == stcap) {
                    stcap = stcap == 0 ? 4 : stcap * 2;
                    prog->as.program.statements = (ASTNode **)ak_realloc(
                        prog->as.program.statements, stcap * sizeof(ASTNode *));
                }
                prog->as.program.statements[prog->as.program.stmt_count++] = stmt;
            } else {
                free(attr_section);
            }
        }
    }

    for (size_t i = 0; i < p.alias_count; i++) {
        free(p.aliases[i].alias);
        free(p.aliases[i].struct_name);
        typedesc_free(p.aliases[i].type_desc);
    }
    free(p.aliases);
    return prog;
}
