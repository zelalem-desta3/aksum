#include "parser.h"
#include "mem.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n > 0) {
        if (sb->len + (size_t)n + 1 > sb->cap) {
            sb->cap = (sb->cap + (size_t)n + 64) * 2;
            sb->buf = (char *)ak_realloc(sb->buf, sb->cap);
        }
        vsnprintf(sb->buf + sb->len, (size_t)n + 1, fmt, args);
        sb->len += (size_t)n;
    }
    va_end(args);
}

static void sb_indent(StrBuf *sb, int ind) {
    for (int i = 0; i < ind; i++) sb_appendf(sb, "    ");
}

static void fmt_node(StrBuf *sb, const ASTNode *n, int ind);

static void fmt_expr(StrBuf *sb, const ASTNode *n) {
    if (!n) return;
    switch (n->kind) {
        case AST_INTEGER: sb_appendf(sb, "%lld", (long long)n->as.int_lit.value); break;
        case AST_FLOAT: sb_appendf(sb, "%g", n->as.float_lit.value); break;
        case AST_STRING: sb_appendf(sb, "\"%s\"", n->as.str_lit.value); break;
        case AST_CHAR: sb_appendf(sb, "'%s'", n->as.char_lit.value); break;
        case AST_BOOL: sb_appendf(sb, "%s", n->as.bool_lit.value ? "እውነት" : "ሐሰት"); break;
        case AST_IDENTIFIER: sb_appendf(sb, "%s", n->as.ident.name); break;
        case AST_UNARY_OP:
            if (n->as.unary.is_await) {
                sb_appendf(sb, "await ");
            } else {
                sb_appendf(sb, "%s", token_type_name(n->as.unary.op));
            }
            fmt_expr(sb, n->as.unary.operand);
            break;
        case AST_BINARY_OP:
            fmt_expr(sb, n->as.binary.left);
            sb_appendf(sb, " %s ", token_type_name(n->as.binary.op));
            fmt_expr(sb, n->as.binary.right);
            break;
        case AST_CALL:
            sb_appendf(sb, "%s(", n->as.call.callee);
            for (size_t i = 0; i < n->as.call.arg_count; i++) {
                if (i > 0) sb_appendf(sb, ", ");
                fmt_expr(sb, n->as.call.args[i]);
            }
            sb_appendf(sb, ")");
            break;
        case AST_ARRAY_LIT:
            sb_appendf(sb, "[");
            for (size_t i = 0; i < n->as.array_lit.element_count; i++) {
                if (i > 0) sb_appendf(sb, ", ");
                fmt_expr(sb, n->as.array_lit.elements[i]);
            }
            sb_appendf(sb, "]");
            break;
        case AST_INDEX_EXPR:
            fmt_expr(sb, n->as.index_expr.object);
            sb_appendf(sb, "[");
            fmt_expr(sb, n->as.index_expr.index);
            sb_appendf(sb, "]");
            break;
        case AST_MEMBER_EXPR:
            fmt_expr(sb, n->as.member_expr.object);
            sb_appendf(sb, ".%s", n->as.member_expr.property);
            break;
        case AST_STRUCT_LIT:
            sb_appendf(sb, "%s { ", n->as.struct_lit.struct_name);
            for (size_t i = 0; i < n->as.struct_lit.field_count; i++) {
                if (i > 0) sb_appendf(sb, ", ");
                sb_appendf(sb, "%s: ", n->as.struct_lit.fields[i].name);
                fmt_expr(sb, n->as.struct_lit.fields[i].value);
            }
            sb_appendf(sb, " }");
            break;
        case AST_CAST:
            fmt_expr(sb, n->as.cast_expr.expr);
            sb_appendf(sb, " as %s", datatype_name(n->as.cast_expr.target_type));
            break;
        case AST_TUPLE_LIT:
            sb_appendf(sb, "(");
            for (size_t i = 0; i < n->as.tuple_lit.element_count; i++) {
                if (i > 0) sb_appendf(sb, ", ");
                fmt_expr(sb, n->as.tuple_lit.elements[i]);
            }
            if (n->as.tuple_lit.element_count == 1) sb_appendf(sb, ",");
            sb_appendf(sb, ")");
            break;
        case AST_ARRAY_REPEAT:
            sb_appendf(sb, "[");
            fmt_expr(sb, n->as.array_repeat.value);
            sb_appendf(sb, "; ");
            fmt_expr(sb, n->as.array_repeat.count_expr);
            sb_appendf(sb, "]");
            break;
        case AST_CLOSURE:
            sb_appendf(sb, "|");
            for (size_t i = 0; i < n->as.closure.param_count; i++) {
                if (i > 0) sb_appendf(sb, ", ");
                sb_appendf(sb, "%s: %s", n->as.closure.params[i].name,
                           datatype_name(n->as.closure.params[i].type));
            }
            sb_appendf(sb, "| ");
            if (n->as.closure.body && n->as.closure.body->kind == AST_BLOCK) {
                fmt_node(sb, n->as.closure.body, 0);
            } else {
                fmt_expr(sb, n->as.closure.body);
            }
            break;
        case AST_MATCH:
            sb_appendf(sb, "match ");
            fmt_expr(sb, n->as.match_stmt.discriminant);
            sb_appendf(sb, " { ");
            for (size_t i = 0; i < n->as.match_stmt.arm_count; i++) {
                if (i > 0) sb_appendf(sb, ", ");
                sb_appendf(sb, "_ => ");
                fmt_expr(sb, n->as.match_stmt.arms[i].body);
            }
            sb_appendf(sb, " }");
            break;
        case AST_ASM:
            sb_appendf(sb, "asm(\"%s\")", n->as.inline_asm.code ? n->as.inline_asm.code : "");
            break;
        default:
            break;
    }
}

static void fmt_node(StrBuf *sb, const ASTNode *n, int ind) {
    if (!n) return;
    switch (n->kind) {
        case AST_BLOCK:
            sb_appendf(sb, "{\n");
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                fmt_node(sb, n->as.block.statements[i], ind + 1);
            }
            sb_indent(sb, ind);
            sb_appendf(sb, "}");
            break;
        case AST_VAR_DECL:
            sb_indent(sb, ind);
            if (n->as.var_decl.is_no_mangle) sb_appendf(sb, "@no_mangle ");
            if (n->as.var_decl.section_name) sb_appendf(sb, "@section(\"%s\") ", n->as.var_decl.section_name);
            if (n->as.var_decl.align_bytes > 0) sb_appendf(sb, "@align(%llu) ", (unsigned long long)n->as.var_decl.align_bytes);
            sb_appendf(sb, "%s %s", n->as.var_decl.is_mutable ? "ለውጥ" : "ቋሚ", n->as.var_decl.name);
            if (n->as.var_decl.has_declared_type) {
                sb_appendf(sb, ": %s", datatype_name(n->as.var_decl.declared_type));
            }
            if (n->as.var_decl.init) {
                sb_appendf(sb, " = ");
                fmt_expr(sb, n->as.var_decl.init);
            }
            sb_appendf(sb, "\n");
            break;
        case AST_ASSIGN:
            sb_indent(sb, ind);
            if (n->as.assign.target_kind == ASSIGN_TARGET_VAR) {
                sb_appendf(sb, "%s", n->as.assign.var_name);
            } else if (n->as.assign.target_kind == ASSIGN_TARGET_INDEX) {
                fmt_expr(sb, n->as.assign.target_obj);
                sb_appendf(sb, "[");
                fmt_expr(sb, n->as.assign.target_index);
                sb_appendf(sb, "]");
            } else {
                fmt_expr(sb, n->as.assign.target_obj);
                sb_appendf(sb, ".%s", n->as.assign.target_prop);
            }
            sb_appendf(sb, " %s ", token_type_name(n->as.assign.op));
            fmt_expr(sb, n->as.assign.expr);
            sb_appendf(sb, "\n");
            break;
        case AST_RETURN:
            sb_indent(sb, ind);
            sb_appendf(sb, "ተመለስ");
            if (n->as.ret.expr) {
                sb_appendf(sb, " ");
                fmt_expr(sb, n->as.ret.expr);
            }
            sb_appendf(sb, "\n");
            break;
        case AST_DEFER:
            sb_indent(sb, ind);
            sb_appendf(sb, "አስተናግድ ");
            fmt_expr(sb, n->as.defer.statement);
            sb_appendf(sb, "\n");
            break;
        case AST_IF:
            sb_indent(sb, ind);
            sb_appendf(sb, "ከሆነ ");
            fmt_expr(sb, n->as.if_stmt.condition);
            sb_appendf(sb, " ");
            fmt_node(sb, n->as.if_stmt.then_branch, ind);
            if (n->as.if_stmt.else_branch) {
                sb_appendf(sb, " ሌላ ");
                fmt_node(sb, n->as.if_stmt.else_branch, ind);
            }
            sb_appendf(sb, "\n");
            break;
        case AST_WHILE:
            sb_indent(sb, ind);
            sb_appendf(sb, "እስከ ");
            fmt_expr(sb, n->as.while_stmt.condition);
            sb_appendf(sb, " ");
            fmt_node(sb, n->as.while_stmt.body, ind);
            sb_appendf(sb, "\n");
            break;
        case AST_FOR:
            sb_indent(sb, ind);
            sb_appendf(sb, "ለ ");
            if (n->as.for_stmt.init) {
                fmt_expr(sb, n->as.for_stmt.init);
            }
            sb_appendf(sb, "; ");
            if (n->as.for_stmt.condition) {
                fmt_expr(sb, n->as.for_stmt.condition);
            }
            sb_appendf(sb, "; ");
            if (n->as.for_stmt.update) {
                fmt_expr(sb, n->as.for_stmt.update);
            }
            sb_appendf(sb, " ");
            fmt_node(sb, n->as.for_stmt.body, ind);
            sb_appendf(sb, "\n");
            break;
        case AST_FOR_IN:
            sb_indent(sb, ind);
            sb_appendf(sb, "ለ %s ውስጥ ", n->as.for_in.variable ? n->as.for_in.variable : "_");
            fmt_expr(sb, n->as.for_in.iterable);
            if (n->as.for_in.range_end) {
                sb_appendf(sb, "%s", n->as.for_in.inclusive ? "..=" : "..");
                fmt_expr(sb, n->as.for_in.range_end);
            }
            sb_appendf(sb, " ");
            fmt_node(sb, n->as.for_in.body, ind);
            sb_appendf(sb, "\n");
            break;
        case AST_BREAK:
            sb_indent(sb, ind);
            sb_appendf(sb, "ሰብስብ\n");
            break;
        case AST_CONTINUE:
            sb_indent(sb, ind);
            sb_appendf(sb, "ቀጥል\n");
            break;
        case AST_UNSAFE_BLOCK:
            sb_indent(sb, ind);
            sb_appendf(sb, "unsafe {\n");
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                fmt_node(sb, n->as.block.statements[i], ind + 1);
            }
            sb_indent(sb, ind);
            sb_appendf(sb, "}\n");
            break;
        case AST_ASM:
            sb_indent(sb, ind);
            sb_appendf(sb, "asm(\"%s\")\n", n->as.inline_asm.code ? n->as.inline_asm.code : "");
            break;
        default:
            sb_indent(sb, ind);
            fmt_expr(sb, n);
            sb_appendf(sb, "\n");
            break;
    }
}

char *aksum_format_ast(const ASTNode *program) {
    StrBuf sb = {ak_calloc(1, 256), 0, 256};
    if (!program || program->kind != AST_PROGRAM) return sb.buf;

    for (size_t i = 0; i < program->as.program.import_count; i++) {
        sb_appendf(&sb, "import \"%s\";\n", program->as.program.imports[i]);
    }
    if (program->as.program.import_count > 0) sb_appendf(&sb, "\n");

    for (size_t i = 0; i < program->as.program.stmt_count; i++) {
        fmt_node(&sb, program->as.program.statements[i], 0);
    }
    if (program->as.program.stmt_count > 0) sb_appendf(&sb, "\n");

    for (size_t i = 0; i < program->as.program.struct_count; i++) {
        const ASTNode *st = program->as.program.structs[i];
        if (st->as.struct_decl.is_repr_c) sb_appendf(&sb, "@repr(C)\n");
        if (st->as.struct_decl.is_packed) sb_appendf(&sb, "@packed\n");
        if (st->as.struct_decl.align_bytes > 0) sb_appendf(&sb, "@align(%llu)\n", (unsigned long long)st->as.struct_decl.align_bytes);
        sb_appendf(&sb, "መዋቅር %s {\n", st->as.struct_decl.name);
        for (size_t f = 0; f < st->as.struct_decl.field_count; f++) {
            sb_appendf(&sb, "    %s: %s%s\n", st->as.struct_decl.fields[f].name,
                       datatype_name(st->as.struct_decl.fields[f].type),
                       f + 1 < st->as.struct_decl.field_count ? "," : "");
        }
        sb_appendf(&sb, "}\n\n");
    }

    for (size_t i = 0; i < program->as.program.enum_count; i++) {
        const ASTNode *en = program->as.program.enums[i];
        sb_appendf(&sb, "መረጃ %s {\n", en->as.enum_decl.name);
        for (size_t v = 0; v < en->as.enum_decl.variant_count; v++) {
            sb_appendf(&sb, "    %s%s\n", en->as.enum_decl.variants[v],
                       v + 1 < en->as.enum_decl.variant_count ? "," : "");
        }
        sb_appendf(&sb, "}\n\n");
    }

    for (size_t i = 0; i < program->as.program.trait_count; i++) {
        const ASTNode *tr = program->as.program.traits[i];
        sb_appendf(&sb, "trait %s {\n", tr->as.trait_decl.name);
        for (size_t m = 0; m < tr->as.trait_decl.method_count; m++) {
            const ASTNode *fn = tr->as.trait_decl.methods[m];
            sb_appendf(&sb, "    ተግባር %s(", fn->as.func.name);
            for (size_t p = 0; p < fn->as.func.param_count; p++) {
                if (p > 0) sb_appendf(&sb, ", ");
                sb_appendf(&sb, "%s: %s", fn->as.func.params[p].name,
                           datatype_name(fn->as.func.params[p].type));
            }
            sb_appendf(&sb, "): %s\n", datatype_name(fn->as.func.return_type));
        }
        sb_appendf(&sb, "}\n\n");
    }

    for (size_t i = 0; i < program->as.program.impl_count; i++) {
        const ASTNode *im = program->as.program.impls[i];
        if (im->as.impl_block.trait_name) {
            sb_appendf(&sb, "impl %s for %s {\n", im->as.impl_block.trait_name, im->as.impl_block.target_name);
        } else {
            sb_appendf(&sb, "impl %s {\n", im->as.impl_block.target_name);
        }
        for (size_t m = 0; m < im->as.impl_block.method_count; m++) {
            const ASTNode *fn = im->as.impl_block.methods[m];
            sb_appendf(&sb, "    ተግባር %s(", fn->as.func.name);
            for (size_t p = 0; p < fn->as.func.param_count; p++) {
                if (p > 0) sb_appendf(&sb, ", ");
                sb_appendf(&sb, "%s: %s", fn->as.func.params[p].name,
                           datatype_name(fn->as.func.params[p].type));
            }
            sb_appendf(&sb, "): %s ", datatype_name(fn->as.func.return_type));
            fmt_node(&sb, fn->as.func.body, 1);
            sb_appendf(&sb, "\n");
        }
        sb_appendf(&sb, "}\n\n");
    }

    for (size_t i = 0; i < program->as.program.function_count; i++) {
        const ASTNode *fn = program->as.program.functions[i];
        if (fn->as.func.is_entry) sb_appendf(&sb, "@entry\n");
        if (fn->as.func.is_no_mangle && !fn->as.func.is_entry) sb_appendf(&sb, "@no_mangle\n");
        if (fn->as.func.is_naked) sb_appendf(&sb, "@naked\n");
        if (fn->as.func.section_name) sb_appendf(&sb, "@section(\"%s\")\n", fn->as.func.section_name);
        if (fn->as.func.align_bytes > 0) sb_appendf(&sb, "@align(%llu)\n", (unsigned long long)fn->as.func.align_bytes);
        sb_appendf(&sb, "%sተግባር %s(", fn->as.func.is_const ? "const " : "", fn->as.func.name);
        for (size_t p = 0; p < fn->as.func.param_count; p++) {
            if (p > 0) sb_appendf(&sb, ", ");
            sb_appendf(&sb, "%s: %s", fn->as.func.params[p].name,
                       datatype_name(fn->as.func.params[p].type));
        }
        sb_appendf(&sb, "): %s ", datatype_name(fn->as.func.return_type));
        fmt_node(&sb, fn->as.func.body, 0);
        sb_appendf(&sb, "\n\n");
    }

    return sb.buf;
}
