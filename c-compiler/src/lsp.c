#define _POSIX_C_SOURCE 200809L
#include "tools.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "mem.h"
#include "parser.h"
#include "semantic.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct {
    char *uri;
    char *text;
    bool is_open;
} LspDoc;

static LspDoc *g_docs = NULL;
static size_t g_doc_count = 0;
static size_t g_doc_cap = 0;

static void lsp_set_doc_ex(const char *uri, const char *text, bool is_open) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) {
            if (!is_open && g_docs[i].is_open) return;
            free(g_docs[i].text);
            g_docs[i].text = ak_strdup(text);
            if (is_open) g_docs[i].is_open = true;
            return;
        }
    }
    if (g_doc_count == g_doc_cap) {
        size_t nc = g_doc_cap == 0 ? 32 : g_doc_cap * 2;
        g_docs = (LspDoc *)ak_realloc(g_docs, nc * sizeof(LspDoc));
        g_doc_cap = nc;
    }
    g_docs[g_doc_count].uri = ak_strdup(uri);
    g_docs[g_doc_count].text = ak_strdup(text);
    g_docs[g_doc_count].is_open = is_open;
    g_doc_count++;
}

static void lsp_set_doc(const char *uri, const char *text) {
    lsp_set_doc_ex(uri, text, true);
}

static char *lsp_read_file_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0 || sz > (4L * 1024L * 1024L)) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)ak_malloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static bool lsp_uri_to_path(const char *uri, char *out, size_t cap) {
    if (!uri || !uri[0]) return false;
    if (strncmp(uri, "file://", 7) == 0) {
        snprintf(out, cap, "%s", uri + 7);
        return true;
    }
    if (uri[0] == '/') {
        snprintf(out, cap, "%s", uri);
        return true;
    }
    return false;
}

static void lsp_index_workspace_dir(const char *dir, int depth) {
    if (!dir || !dir[0] || depth > 5 || g_doc_count >= 512) return;
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL && g_doc_count < 512) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strcmp(ent->d_name, ".git") == 0 || strcmp(ent->d_name, ".aksum") == 0 ||
            strcmp(ent->d_name, "target") == 0 || strcmp(ent->d_name, "node_modules") == 0 ||
            strcmp(ent->d_name, "build") == 0 || strcmp(ent->d_name, "dist") == 0) continue;
        char full[2048];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            lsp_index_workspace_dir(full, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
            size_t nl = strlen(ent->d_name);
            if (nl > 3 && strcmp(ent->d_name + nl - 3, ".ak") == 0) {
                char *txt = lsp_read_file_text(full);
                if (txt) {
                    char furi[2080];
                    snprintf(furi, sizeof(furi), "file://%s", full);
                    lsp_set_doc_ex(furi, txt, false);
                    free(txt);
                }
            }
        }
    }
    closedir(dp);
}

static void lsp_close_doc(const char *uri) {
    if (!uri) return;
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) {
            char path[2048];
            if (lsp_uri_to_path(uri, path, sizeof(path))) {
                char *disk = lsp_read_file_text(path);
                if (disk) {
                    free(g_docs[i].text);
                    g_docs[i].text = disk;
                    g_docs[i].is_open = false;
                    return;
                }
            }
            free(g_docs[i].uri);
            free(g_docs[i].text);
            for (size_t j = i + 1; j < g_doc_count; j++) {
                g_docs[j - 1] = g_docs[j];
            }
            g_doc_count--;
            return;
        }
    }
}

static const char *lsp_get_doc(const char *uri) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) return g_docs[i].text;
    }
    return NULL;
}

static void lsp_send_raw(const char *json) {
    size_t len = strlen(json);
    fprintf(stdout, "Content-Length: %zu\r\n\r\n%s", len, json);
    fflush(stdout);
}

static char *json_escape_str(const char *s) {
    size_t len = s ? strlen(s) : 0;
    char *out = (char *)ak_malloc(len * 2 + 16);
    size_t p = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"') { out[p++] = '\\'; out[p++] = '"'; }
        else if (c == '\\') { out[p++] = '\\'; out[p++] = '\\'; }
        else if (c == '\n') { out[p++] = '\\'; out[p++] = 'n'; }
        else if (c == '\r') { out[p++] = '\\'; out[p++] = 'r'; }
        else if (c == '\t') { out[p++] = '\\'; out[p++] = 't'; }
        else if (c < 0x20) { out[p++] = ' '; }
        else out[p++] = (char)c;
    }
    out[p] = '\0';
    return out;
}

static const char *skip_json_ws(const char *p) {
    while (p && *p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *skip_json_string(const char *p) {
    if (!p || *p != '"') return p;
    p++;
    while (*p) {
        if (*p == '\\' && p[1]) {
            p += 2;
        } else if (*p == '"') {
            return p + 1;
        } else {
            p++;
        }
    }
    return p;
}

static const char *skip_json_value(const char *p) {
    p = skip_json_ws(p);
    if (!p || !*p) return p;
    if (*p == '"') return skip_json_string(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = skip_json_string(p);
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') {
                depth--;
                if (depth == 0) return p + 1;
            }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}

static char *decode_json_string_alloc(const char *p, size_t max_out) {
    if (!p || *p != '"') return NULL;
    p++;
    const char *end = p;
    while (*end) {
        if (*end == '\\' && end[1]) end += 2;
        else if (*end == '"') break;
        else end++;
    }
    size_t raw_len = (size_t)(end - p);
    size_t cap = (max_out > 0 && raw_len + 1 > max_out) ? max_out : (raw_len + 1);
    char *out = (char *)ak_malloc(cap);
    size_t wi = 0;
    while (p < end && wi + 1 < cap) {
        if (*p == '\\' && p + 1 < end) {
            p++;
            if (*p == 'n') out[wi++] = '\n';
            else if (*p == 'r') out[wi++] = '\r';
            else if (*p == 't') out[wi++] = '\t';
            else out[wi++] = *p;
            p++;
        } else {
            out[wi++] = *p++;
        }
    }
    out[wi] = '\0';
    return out;
}

static bool json_obj_find_val_ptr(const char *obj, const char *key, const char **out_val, bool recursive) {
    const char *p = skip_json_ws(obj);
    if (!p || *p != '{') return false;
    p++;
    while (*p) {
        p = skip_json_ws(p);
        if (!*p || *p == '}') return false;
        if (*p == ',') { p++; continue; }
        if (*p != '"') return false;
        char *k = decode_json_string_alloc(p, 256);
        p = skip_json_string(p);
        p = skip_json_ws(p);
        if (*p != ':') { free(k); return false; }
        p = skip_json_ws(p + 1);
        if (k && strcmp(k, key) == 0) {
            free(k);
            *out_val = p;
            return true;
        }
        free(k);
        if (recursive && (*p == '{' || *p == '[')) {
            if (*p == '{' && json_obj_find_val_ptr(p, key, out_val, true)) return true;
            if (*p == '[') {
                const char *ap = skip_json_ws(p + 1);
                while (*ap && *ap != ']') {
                    if (*ap == '{' && json_obj_find_val_ptr(ap, key, out_val, true)) return true;
                    ap = skip_json_value(ap);
                    ap = skip_json_ws(ap);
                    if (*ap == ',') ap++;
                }
            }
        }
        p = skip_json_value(p);
    }
    return false;
}

static const char *find_top_level_json_raw(const char *json, const char *key, char *out_buf, size_t out_sz) {
    const char *val = NULL;
    if (!json_obj_find_val_ptr(json, key, &val, false)) return NULL;
    const char *end = skip_json_value(val);
    size_t len = (size_t)(end - val);
    if (len == 0 || len >= out_sz) return NULL;
    memcpy(out_buf, val, len);
    out_buf[len] = '\0';
    return out_buf;
}

static const char *find_json_field_in(const char *scope, const char *key, char *out_buf, size_t out_sz, bool recursive) {
    const char *val = NULL;
    if (!json_obj_find_val_ptr(scope, key, &val, recursive)) return NULL;
    if (*val == '"') {
        char *dec = decode_json_string_alloc(val, out_sz);
        if (!dec) return NULL;
        snprintf(out_buf, out_sz, "%s", dec);
        free(dec);
        return out_buf;
    }
    const char *end = skip_json_value(val);
    size_t len = (size_t)(end - val);
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out_buf, val, len);
    out_buf[len] = '\0';
    return out_buf;
}

static const char *find_json_field(const char *json, const char *key, char *out_buf, size_t out_sz) {
    return find_json_field_in(json, key, out_buf, out_sz, true);
}

static bool find_json_position(const char *json, size_t *out_line, size_t *out_char) {
    const char *pos = NULL;
    if (!json_obj_find_val_ptr(json, "position", &pos, true)) pos = json;
    char lbuf[32] = "", cbuf[32] = "";
    if (!find_json_field_in(pos, "line", lbuf, sizeof(lbuf), true)) return false;
    if (!find_json_field_in(pos, "character", cbuf, sizeof(cbuf), true)) return false;
    *out_line = (size_t)strtoul(lbuf, NULL, 10);
    *out_char = (size_t)strtoul(cbuf, NULL, 10);
    return true;
}

static char *find_json_text_alloc(const char *json) {
    const char *val = NULL;
    if (!json_obj_find_val_ptr(json, "text", &val, true)) return NULL;
    return decode_json_string_alloc(val, 0);
}

static size_t utf8_cp_len(const char *s) {
    if (!s) return 0;
    size_t cnt = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if ((*p & 0xC0) != 0x80) cnt++;
    }
    return cnt;
}

static const Token *find_token_at_pos(const TokenList *tokens, size_t line0, size_t col0) {
    size_t line1 = line0 + 1;
    size_t col1 = col0 + 1;
    for (size_t i = 0; i < tokens->count; i++) {
        const Token *t = &tokens->items[i];
        if (t->type == TOKEN_EOF) continue;
        if (t->line != line1) continue;
        size_t tlen = utf8_cp_len(t->lexeme);
        if (tlen == 0) tlen = 1;
        if (col1 >= t->column && col1 < t->column + tlen) {
            return t;
        }
    }
    return NULL;
}

typedef struct {
    char *name;
    char *kind;
    char *detail;
    size_t line;
    size_t col;
    size_t len;
} LspSymbolInfo;

static void format_type_desc_str(const TypeDesc *td, char *buf, size_t cap) {
    if (!td) {
        snprintf(buf, cap, "unknown");
        return;
    }
    char *s = typedesc_to_string(td);
    if (s) {
        snprintf(buf, cap, "%s", s);
        free(s);
    } else {
        snprintf(buf, cap, "%s", datatype_name(td->kind));
    }
}

static void collect_stmt_symbols(const ASTNode *n, const char *target, size_t cursor_line1,
                                 LspSymbolInfo *out, size_t *count, size_t cap) {
    if (!n || *count >= cap) return;
    switch (n->kind) {
        case AST_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                collect_stmt_symbols(n->as.block.statements[i], target, cursor_line1, out, count, cap);
            }
            break;
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                collect_stmt_symbols(n->as.block.statements[i], target, cursor_line1, out, count, cap);
            }
            break;
        case AST_VAR_DECL: {
            const char *nm = n->as.var_decl.name;
            if (nm && (!target || strcmp(nm, target) == 0)) {
                LspSymbolInfo *s = &out[(*count)++];
                s->name = ak_strdup(nm);
                bool is_const = !n->as.var_decl.is_mutable;
                s->kind = ak_strdup(is_const ? "const" : "var");
                char tbuf[160];
                if (n->as.var_decl.declared_type_desc) {
                    format_type_desc_str(n->as.var_decl.declared_type_desc, tbuf, sizeof(tbuf));
                } else if (n->inferred_type_desc) {
                    format_type_desc_str(n->inferred_type_desc, tbuf, sizeof(tbuf));
                } else if (n->as.var_decl.has_declared_type) {
                    snprintf(tbuf, sizeof(tbuf), "%s", datatype_name(n->as.var_decl.declared_type));
                } else {
                    snprintf(tbuf, sizeof(tbuf), "%s", datatype_name(n->inferred_type));
                }
                char dbuf[320];
                snprintf(dbuf, sizeof(dbuf), "%s %s: %s", is_const ? "const" : "var", nm, tbuf);
                s->detail = ak_strdup(dbuf);
                s->line = n->line;
                s->col = n->column;
                s->len = utf8_cp_len(nm);
            }
            break;
        }
        case AST_IF:
            collect_stmt_symbols(n->as.if_stmt.then_branch, target, cursor_line1, out, count, cap);
            collect_stmt_symbols(n->as.if_stmt.else_branch, target, cursor_line1, out, count, cap);
            break;
        case AST_WHILE:
            collect_stmt_symbols(n->as.while_stmt.body, target, cursor_line1, out, count, cap);
            break;
        case AST_FOR:
            collect_stmt_symbols(n->as.for_stmt.init, target, cursor_line1, out, count, cap);
            collect_stmt_symbols(n->as.for_stmt.body, target, cursor_line1, out, count, cap);
            break;
        case AST_FOR_IN:
            if (n->as.for_in.variable && (!target || strcmp(n->as.for_in.variable, target) == 0)) {
                LspSymbolInfo *s = &out[(*count)++];
                s->name = ak_strdup(n->as.for_in.variable);
                s->kind = ak_strdup("var");
                char dbuf[256];
                snprintf(dbuf, sizeof(dbuf), "for-in var %s", n->as.for_in.variable);
                s->detail = ak_strdup(dbuf);
                s->line = n->line;
                s->col = n->column;
                s->len = utf8_cp_len(n->as.for_in.variable);
            }
            collect_stmt_symbols(n->as.for_in.body, target, cursor_line1, out, count, cap);
            break;
        default:
            break;
    }
    (void)cursor_line1;
}

static size_t collect_doc_symbols(const ASTNode *prog, const char *target, size_t cursor_line1,
                                  LspSymbolInfo *out, size_t cap) {
    if (!prog || prog->kind != AST_PROGRAM) return 0;
    size_t count = 0;

    for (size_t i = 0; i < prog->as.program.function_count && count < cap; i++) {
        const ASTNode *d = prog->as.program.functions[i];
        if (!d || d->kind != AST_FUNCTION || !d->as.func.name) continue;
        if (!target || strcmp(d->as.func.name, target) == 0) {
            LspSymbolInfo *s = &out[count++];
            s->name = ak_strdup(d->as.func.name);
            s->kind = ak_strdup("func");
            char sig[512];
            size_t p = (size_t)snprintf(sig, sizeof(sig), "%sfunc %s(",
                                        d->as.func.is_async ? "async " : "", d->as.func.name);
            for (size_t pi = 0; pi < d->as.func.param_count && p + 32 < sizeof(sig); pi++) {
                char pt[128];
                if (d->as.func.params[pi].type_desc) {
                    format_type_desc_str(d->as.func.params[pi].type_desc, pt, sizeof(pt));
                } else {
                    snprintf(pt, sizeof(pt), "%s", datatype_name(d->as.func.params[pi].type));
                }
                p += (size_t)snprintf(sig + p, sizeof(sig) - p, "%s%s: %s",
                                      pi > 0 ? ", " : "",
                                      d->as.func.params[pi].name ? d->as.func.params[pi].name : "_", pt);
            }
            char rt[128];
            if (d->as.func.return_type_desc) format_type_desc_str(d->as.func.return_type_desc, rt, sizeof(rt));
            else snprintf(rt, sizeof(rt), "%s", datatype_name(d->as.func.return_type));
            snprintf(sig + p, sizeof(sig) - p, ") -> %s", rt);
            s->detail = ak_strdup(sig);
            s->line = d->line;
            s->col = d->column;
            s->len = utf8_cp_len(d->as.func.name);
        }
        if (cursor_line1 == 0 || d->line <= cursor_line1) {
            for (size_t pi = 0; pi < d->as.func.param_count && count < cap; pi++) {
                const char *pnm = d->as.func.params[pi].name;
                if (pnm && (!target || strcmp(pnm, target) == 0)) {
                    LspSymbolInfo *s = &out[count++];
                    s->name = ak_strdup(pnm);
                    s->kind = ak_strdup("param");
                    char pt[128], dbuf[256];
                    if (d->as.func.params[pi].type_desc) {
                        format_type_desc_str(d->as.func.params[pi].type_desc, pt, sizeof(pt));
                    } else {
                        snprintf(pt, sizeof(pt), "%s", datatype_name(d->as.func.params[pi].type));
                    }
                    snprintf(dbuf, sizeof(dbuf), "param %s: %s", pnm, pt);
                    s->detail = ak_strdup(dbuf);
                    s->line = d->line;
                    s->col = d->column;
                    s->len = utf8_cp_len(pnm);
                }
            }
            collect_stmt_symbols(d->as.func.body, target, cursor_line1, out, &count, cap);
        }
    }

    for (size_t i = 0; i < prog->as.program.struct_count && count < cap; i++) {
        const ASTNode *d = prog->as.program.structs[i];
        if (d && d->kind == AST_STRUCT_DECL && d->as.struct_decl.name &&
            (!target || strcmp(d->as.struct_decl.name, target) == 0)) {
            LspSymbolInfo *s = &out[count++];
            s->name = ak_strdup(d->as.struct_decl.name);
            s->kind = ak_strdup("struct");
            char dbuf[256];
            snprintf(dbuf, sizeof(dbuf), "struct %s (%zu fields)",
                     d->as.struct_decl.name, d->as.struct_decl.field_count);
            s->detail = ak_strdup(dbuf);
            s->line = d->line;
            s->col = d->column;
            s->len = utf8_cp_len(d->as.struct_decl.name);
        }
    }

    for (size_t i = 0; i < prog->as.program.enum_count && count < cap; i++) {
        const ASTNode *d = prog->as.program.enums[i];
        if (d && d->kind == AST_ENUM_DECL && d->as.enum_decl.name &&
            (!target || strcmp(d->as.enum_decl.name, target) == 0)) {
            LspSymbolInfo *s = &out[count++];
            s->name = ak_strdup(d->as.enum_decl.name);
            s->kind = ak_strdup("enum");
            char dbuf[256];
            snprintf(dbuf, sizeof(dbuf), "enum %s (%zu variants)",
                     d->as.enum_decl.name, d->as.enum_decl.variant_count);
            s->detail = ak_strdup(dbuf);
            s->line = d->line;
            s->col = d->column;
            s->len = utf8_cp_len(d->as.enum_decl.name);
        }
    }

    for (size_t i = 0; i < prog->as.program.trait_count && count < cap; i++) {
        const ASTNode *d = prog->as.program.traits[i];
        if (d && d->kind == AST_TRAIT_DECL && d->as.trait_decl.name &&
            (!target || strcmp(d->as.trait_decl.name, target) == 0)) {
            LspSymbolInfo *s = &out[count++];
            s->name = ak_strdup(d->as.trait_decl.name);
            s->kind = ak_strdup("trait");
            char dbuf[256];
            snprintf(dbuf, sizeof(dbuf), "trait %s (%zu methods)",
                     d->as.trait_decl.name, d->as.trait_decl.method_count);
            s->detail = ak_strdup(dbuf);
            s->line = d->line;
            s->col = d->column;
            s->len = utf8_cp_len(d->as.trait_decl.name);
        }
    }

    for (size_t i = 0; i < prog->as.program.stmt_count && count < cap; i++) {
        collect_stmt_symbols(prog->as.program.statements[i], target, cursor_line1, out, &count, cap);
    }

    for (size_t i = 0; i < prog->as.program.impl_count && count < cap; i++) {
        const ASTNode *d = prog->as.program.impls[i];
        if (!d || d->kind != AST_IMPL_BLOCK) continue;
        for (size_t mi = 0; mi < d->as.impl_block.method_count && count < cap; mi++) {
            const ASTNode *m = d->as.impl_block.methods[mi];
            if (m && m->kind == AST_FUNCTION && m->as.func.name &&
                (!target || strcmp(m->as.func.name, target) == 0)) {
                LspSymbolInfo *s = &out[count++];
                s->name = ak_strdup(m->as.func.name);
                s->kind = ak_strdup("method");
                char dbuf[256];
                snprintf(dbuf, sizeof(dbuf), "method %s.%s",
                         d->as.impl_block.target_name ? d->as.impl_block.target_name : "?",
                         m->as.func.name);
                s->detail = ak_strdup(dbuf);
                s->line = m->line;
                s->col = m->column;
                s->len = utf8_cp_len(m->as.func.name);
            }
        }
    }
    return count;
}

static void free_lsp_symbols(LspSymbolInfo *syms, size_t n) {
    for (size_t i = 0; i < n; i++) {
        free(syms[i].name);
        free(syms[i].kind);
        free(syms[i].detail);
    }
}

static void publish_diagnostics(const char *uri, const char *src) {
    DiagList diags;
    diag_list_init(&diags);
    TokenList tokens = {0};
    char *norm = NULL;
    if (lexer_tokenize(src, strlen(src), &tokens, &diags, &norm) && !diag_has_errors(&diags)) {
        ASTNode *prog = parser_parse(&tokens, &diags);
        if (prog && !diag_has_errors(&diags)) {
            SemanticContext sctx = {0};
            semantic_analyze(prog, &sctx, &diags);
            semantic_context_free(&sctx);
        }
        ast_free(prog);
    }
    token_list_free(&tokens);
    free(norm);

    size_t cap = 1024 + diags.count * 512;
    char *msg = (char *)ak_malloc(cap);
    char *euri = json_escape_str(uri);
    size_t pos = (size_t)snprintf(msg, cap,
        "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\","
        "\"params\":{\"uri\":\"%s\",\"diagnostics\":[", euri);
    free(euri);

    for (size_t i = 0; i < diags.count; i++) {
        const Diagnostic *d = &diags.items[i];
        size_t ln = d->line > 0 ? d->line - 1 : 0;
        size_t col = d->column > 0 ? d->column - 1 : 0;
        int sev = (d->severity == DIAG_WARNING) ? 2 : 1;
        char *emsg = json_escape_str(d->message);
        pos += (size_t)snprintf(msg + pos, cap - pos,
            "%s{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
            "\"end\":{\"line\":%zu,\"character\":%zu}},"
            "\"severity\":%d,\"source\":\"aksum\",\"message\":\"%s\"}",
            i > 0 ? "," : "", ln, col, ln, col + 1, sev, emsg);
        free(emsg);
    }
    snprintf(msg + pos, cap - pos, "]}}");
    lsp_send_raw(msg);
    free(msg);
    diag_list_free(&diags);
}

static int semantic_token_type(const Token *t) {
    if (t->type >= TOKEN_KW_IF && t->type <= TOKEN_KW_IN) {
        if (t->type == TOKEN_KW_VOID) return 1; /* type */
        return 0; /* keyword */
    }
    if (t->type == TOKEN_INTEGER || t->type == TOKEN_FLOAT) return 4;
    if (t->type == TOKEN_STRING || t->type == TOKEN_CHAR) return 5;
    if (t->type >= TOKEN_PLUS && t->type <= TOKEN_LOGICAL_OR) return 7;
    if (t->type == TOKEN_IDENTIFIER && t->lexeme) {
        const char *s = t->lexeme;
        if (strcmp(s, "match") == 0 || strcmp(s, "trait") == 0 || strcmp(s, "impl") == 0 ||
            strcmp(s, "unsafe") == 0 || strcmp(s, "ያልተጠበቀ") == 0 ||
            strcmp(s, "extern") == 0 || strcmp(s, "ውጭ") == 0 ||
            strcmp(s, "async") == 0 || strcmp(s, "await") == 0 || strcmp(s, "ጠብቅ") == 0 ||
            strcmp(s, "as") == 0 || strcmp(s, "self") == 0 || strcmp(s, "where") == 0) {
            return 0; /* keyword */
        }
        if (strcmp(s, "int") == 0 || strcmp(s, "i8") == 0 || strcmp(s, "i16") == 0 ||
            strcmp(s, "i32") == 0 || strcmp(s, "i64") == 0 || strcmp(s, "u8") == 0 ||
            strcmp(s, "u16") == 0 || strcmp(s, "u32") == 0 || strcmp(s, "u64") == 0 ||
            strcmp(s, "float") == 0 || strcmp(s, "f32") == 0 || strcmp(s, "f64") == 0 ||
            strcmp(s, "bool") == 0 || strcmp(s, "str") == 0 || strcmp(s, "string") == 0 ||
            strcmp(s, "char") == 0 || strcmp(s, "Future") == 0 || strcmp(s, "Option") == 0 ||
            strcmp(s, "Result") == 0 || strcmp(s, "ተስፋ") == 0) {
            return 1; /* type */
        }
        if (strcmp(s, "println") == 0 || strcmp(s, "print") == 0 ||
            strcmp(s, "አትም") == 0 || strcmp(s, "len") == 0 ||
            strcmp(s, "push") == 0 || strcmp(s, "pop") == 0) {
            return 2; /* function */
        }
        return 3; /* variable */
    }
    return -1;
}

int lsp_cmd(void) {
    bool running = true;
    while (running) {
        char line[1024];
        long content_len = -1;
        while (fgets(line, sizeof(line), stdin)) {
            if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) break;
            if (strncasecmp(line, "Content-Length:", 15) == 0) {
                content_len = atol(line + 15);
            }
        }
        if (content_len <= 0 || content_len > (16L * 1024L * 1024L)) break;

        char *body = (char *)ak_malloc((size_t)content_len + 1);
        size_t got = 0;
        while (got < (size_t)content_len) {
            size_t n = fread(body + got, 1, (size_t)content_len - got, stdin);
            if (n == 0) break;
            got += n;
        }
        if (got != (size_t)content_len) {
            free(body);
            break;
        }
        body[got] = '\0';

        char id_buf[128] = "", method[128] = "", uri[1024] = "";
        bool has_id = (find_top_level_json_raw(body, "id", id_buf, sizeof(id_buf)) != NULL);
        find_json_field_in(body, "method", method, sizeof(method), false);
        find_json_field(body, "uri", uri, sizeof(uri));

        if (strcmp(method, "initialize") == 0) {
            char ruri[1024] = "", rpath[1024] = "";
            if (find_json_field(body, "rootUri", ruri, sizeof(ruri)) && ruri[0]) {
                char dir[1024];
                if (lsp_uri_to_path(ruri, dir, sizeof(dir))) lsp_index_workspace_dir(dir, 0);
            } else if (find_json_field(body, "rootPath", rpath, sizeof(rpath)) && rpath[0]) {
                lsp_index_workspace_dir(rpath, 0);
            }
            char resp[2048];
            snprintf(resp, sizeof(resp),
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"capabilities\":{"
                "\"textDocumentSync\":1,"
                "\"completionProvider\":{\"triggerCharacters\":[\".\",\":\"]},"
                "\"hoverProvider\":true,"
                "\"definitionProvider\":true,"
                "\"referencesProvider\":true,"
                "\"documentSymbolProvider\":true,"
                "\"workspaceSymbolProvider\":true,"
                "\"renameProvider\":true,"
                "\"codeActionProvider\":true,"
                "\"documentFormattingProvider\":true,"
                "\"semanticTokensProvider\":{\"legend\":{\"tokenTypes\":[\"keyword\",\"type\",\"function\",\"variable\",\"number\",\"string\",\"comment\",\"operator\"],\"tokenModifiers\":[]},\"full\":true}"
                "},\"serverInfo\":{\"name\":\"aksum-lsp\",\"version\":\"2.2.0\"}}}",
                has_id ? id_buf : "null");
            lsp_send_raw(resp);
        } else if (strcmp(method, "shutdown") == 0) {
            char resp[256];
            snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
            lsp_send_raw(resp);
        } else if (strcmp(method, "exit") == 0) {
            running = false;
        } else if (strcmp(method, "textDocument/didClose") == 0) {
            if (uri[0]) lsp_close_doc(uri);
        } else if (strcmp(method, "textDocument/didOpen") == 0 ||
                   strcmp(method, "textDocument/didChange") == 0) {
            char *txt = find_json_text_alloc(body);
            if (uri[0] && txt) {
                lsp_set_doc(uri, txt);
                publish_diagnostics(uri, txt);
            }
            free(txt);
        } else if (strcmp(method, "textDocument/completion") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspSymbolInfo syms[128];
            size_t sym_cnt = 0;
            if (src) {
                DiagList diags; diag_list_init(&diags);
                TokenList toks = {0}; char *norm = NULL;
                if (lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                    ASTNode *prog = parser_parse(&toks, &diags);
                    if (prog) {
                        SemanticContext sctx = {0};
                        semantic_analyze(prog, &sctx, &diags);
                        sym_cnt = collect_doc_symbols(prog, NULL, 0, syms, 128);
                        semantic_context_free(&sctx);
                    }
                    ast_free(prog);
                }
                token_list_free(&toks); free(norm); diag_list_free(&diags);
            }
            size_t cap = 4096 + sym_cnt * 256;
            char *resp = (char *)ak_malloc(cap);
            size_t pos = (size_t)snprintf(resp, cap,
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":["
                "{\"label\":\"func\",\"kind\":14},{\"label\":\"ተግባር\",\"kind\":14},"
                "{\"label\":\"async\",\"kind\":14},{\"label\":\"await\",\"kind\":14},"
                "{\"label\":\"ጠብቅ\",\"kind\":14},{\"label\":\"Future\",\"kind\":7},"
                "{\"label\":\"var\",\"kind\":14},{\"label\":\"ለውጥ\",\"kind\":14},"
                "{\"label\":\"const\",\"kind\":14},{\"label\":\"ቋሚ\",\"kind\":14},"
                "{\"label\":\"struct\",\"kind\":14},{\"label\":\"መዋቅር\",\"kind\":14},"
                "{\"label\":\"enum\",\"kind\":14},{\"label\":\"trait\",\"kind\":14},"
                "{\"label\":\"impl\",\"kind\":14},{\"label\":\"match\",\"kind\":14},"
                "{\"label\":\"unsafe\",\"kind\":14},{\"label\":\"import\",\"kind\":14},"
                "{\"label\":\"println\",\"kind\":3},{\"label\":\"አትም\",\"kind\":3},"
                "{\"label\":\"return\",\"kind\":14},{\"label\":\"ተመለስ\",\"kind\":14}",
                has_id ? id_buf : "null");
            for (size_t i = 0; i < sym_cnt && pos + 256 < cap; i++) {
                int k = strcmp(syms[i].kind, "func") == 0 ? 3 :
                        strcmp(syms[i].kind, "struct") == 0 ? 22 :
                        strcmp(syms[i].kind, "enum") == 0 ? 13 :
                        strcmp(syms[i].kind, "trait") == 0 ? 8 : 6;
                char *en = json_escape_str(syms[i].name);
                char *ed = json_escape_str(syms[i].detail);
                pos += (size_t)snprintf(resp + pos, cap - pos,
                    ",{\"label\":\"%s\",\"kind\":%d,\"detail\":\"%s\"}", en, k, ed);
                free(en); free(ed);
            }
            snprintf(resp + pos, cap - pos, "]}");
            lsp_send_raw(resp);
            free(resp);
            free_lsp_symbols(syms, sym_cnt);
        } else if (strcmp(method, "textDocument/hover") == 0 ||
                   strcmp(method, "textDocument/definition") == 0 ||
                   strcmp(method, "textDocument/references") == 0 ||
                   strcmp(method, "textDocument/rename") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            size_t line0 = 0, col0 = 0;
            bool has_pos = find_json_position(body, &line0, &col0);
            char sym_name[256] = "";
            TokenList toks = {0};
            char *norm = NULL;
            ASTNode *prog = NULL;
            DiagList diags; diag_list_init(&diags);
            if (src && has_pos && lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                const Token *tok = find_token_at_pos(&toks, line0, col0);
                if (tok && tok->lexeme) snprintf(sym_name, sizeof(sym_name), "%s", tok->lexeme);
                prog = parser_parse(&toks, &diags);
                if (prog) {
                    SemanticContext sctx = {0};
                    semantic_analyze(prog, &sctx, &diags);
                    semantic_context_free(&sctx);
                }
            }

            if (strcmp(method, "textDocument/hover") == 0) {
                LspSymbolInfo syms[32];
                size_t cnt = (prog && sym_name[0]) ? collect_doc_symbols(prog, sym_name, line0 + 1, syms, 32) : 0;
                char resp[2048];
                if (cnt > 0) {
                    char *ed = json_escape_str(syms[0].detail);
                    snprintf(resp, sizeof(resp),
                        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"contents\":{\"kind\":\"markdown\","
                        "\"value\":\"```aksum\\n%s\\n```\"}}}",
                        has_id ? id_buf : "null", ed);
                    free(ed);
                    free_lsp_symbols(syms, cnt);
                } else if (sym_name[0]) {
                    char *es = json_escape_str(sym_name);
                    snprintf(resp, sizeof(resp),
                        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"contents\":{\"kind\":\"markdown\","
                        "\"value\":\"`%s` (AKSUM 2.0 symbol)\"}}}",
                        has_id ? id_buf : "null", es);
                    free(es);
                } else {
                    snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}",
                             has_id ? id_buf : "null");
                }
                lsp_send_raw(resp);
            } else if (strcmp(method, "textDocument/definition") == 0) {
                LspSymbolInfo syms[32];
                size_t cnt = (prog && sym_name[0]) ? collect_doc_symbols(prog, sym_name, line0 + 1, syms, 32) : 0;
                const char *def_uri = uri;
                if (cnt == 0 && sym_name[0]) {
                    for (size_t di = 0; di < g_doc_count && cnt == 0; di++) {
                        if (strcmp(g_docs[di].uri, uri) == 0 || !g_docs[di].text) continue;
                        DiagList d2; diag_list_init(&d2);
                        TokenList t2 = {0}; char *n2 = NULL;
                        if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &t2, &d2, &n2)) {
                            ASTNode *p2 = parser_parse(&t2, &d2);
                            if (p2) {
                                cnt = collect_doc_symbols(p2, sym_name, 0, syms, 32);
                                if (cnt > 0) def_uri = g_docs[di].uri;
                                ast_free(p2);
                            }
                        }
                        token_list_free(&t2); free(n2); diag_list_free(&d2);
                    }
                }
                if (cnt > 0) {
                    size_t dl = syms[0].line > 0 ? syms[0].line - 1 : 0;
                    size_t dc = syms[0].col > 0 ? syms[0].col - 1 : 0;
                    char *euri = json_escape_str(def_uri);
                    char resp[2048];
                    snprintf(resp, sizeof(resp),
                        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"uri\":\"%s\",\"range\":"
                        "{\"start\":{\"line\":%zu,\"character\":%zu},"
                        "\"end\":{\"line\":%zu,\"character\":%zu}}}}",
                        has_id ? id_buf : "null", euri, dl, dc, dl, dc + syms[0].len);
                    free(euri);
                    lsp_send_raw(resp);
                    free_lsp_symbols(syms, cnt);
                } else {
                    char resp[256];
                    snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}",
                             has_id ? id_buf : "null");
                    lsp_send_raw(resp);
                }
            } else if (strcmp(method, "textDocument/references") == 0) {
                size_t cap = 4096 + g_doc_count * 1024;
                char *resp = (char *)ak_malloc(cap);
                size_t pos = (size_t)snprintf(resp, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[",
                                              has_id ? id_buf : "null");
                bool first = true;
                if (sym_name[0]) {
                    size_t slen = utf8_cp_len(sym_name);
                    for (size_t di = 0; di < g_doc_count; di++) {
                        if (!g_docs[di].text) continue;
                        TokenList dt = {0}; char *dn = NULL; DiagList dd; diag_list_init(&dd);
                        if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &dt, &dd, &dn)) {
                            char *euri = json_escape_str(g_docs[di].uri);
                            for (size_t i = 0; i < dt.count && pos + 256 < cap; i++) {
                                const Token *t = &dt.items[i];
                                if (t->type == TOKEN_IDENTIFIER && t->lexeme && strcmp(t->lexeme, sym_name) == 0) {
                                    size_t tl = t->line > 0 ? t->line - 1 : 0;
                                    size_t tc = t->column > 0 ? t->column - 1 : 0;
                                    pos += (size_t)snprintf(resp + pos, cap - pos,
                                        "%s{\"uri\":\"%s\",\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                        "\"end\":{\"line\":%zu,\"character\":%zu}}}",
                                        first ? "" : ",", euri, tl, tc, tl, tc + slen);
                                    first = false;
                                }
                            }
                            free(euri);
                        }
                        token_list_free(&dt); free(dn); diag_list_free(&dd);
                    }
                }
                snprintf(resp + pos, cap - pos, "]}");
                lsp_send_raw(resp);
                free(resp);
            } else { /* textDocument/rename (workspace-wide across g_docs) */
                char new_name[256] = "";
                find_json_field(body, "newName", new_name, sizeof(new_name));
                size_t cap = 4096 + g_doc_count * 1024;
                char *resp = (char *)ak_malloc(cap);
                char *enew = json_escape_str(new_name);
                size_t pos = (size_t)snprintf(resp, cap,
                    "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"changes\":{",
                    has_id ? id_buf : "null");
                bool first_doc = true;
                if (sym_name[0] && new_name[0]) {
                    size_t slen = utf8_cp_len(sym_name);
                    for (size_t di = 0; di < g_doc_count && pos + 512 < cap; di++) {
                        if (!g_docs[di].text) continue;
                        TokenList dt = {0}; char *dn = NULL; DiagList dd; diag_list_init(&dd);
                        if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &dt, &dd, &dn)) {
                            bool any = false;
                            for (size_t i = 0; i < dt.count; i++) {
                                if (dt.items[i].type == TOKEN_IDENTIFIER && dt.items[i].lexeme &&
                                    strcmp(dt.items[i].lexeme, sym_name) == 0) { any = true; break; }
                            }
                            if (any) {
                                char *euri = json_escape_str(g_docs[di].uri);
                                pos += (size_t)snprintf(resp + pos, cap - pos, "%s\"%s\":[",
                                                        first_doc ? "" : ",", euri);
                                free(euri);
                                first_doc = false;
                                bool first_ed = true;
                                for (size_t i = 0; i < dt.count && pos + 256 < cap; i++) {
                                    const Token *t = &dt.items[i];
                                    if (t->type == TOKEN_IDENTIFIER && t->lexeme && strcmp(t->lexeme, sym_name) == 0) {
                                        size_t tl = t->line > 0 ? t->line - 1 : 0;
                                        size_t tc = t->column > 0 ? t->column - 1 : 0;
                                        pos += (size_t)snprintf(resp + pos, cap - pos,
                                            "%s{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                            "\"end\":{\"line\":%zu,\"character\":%zu}},\"newText\":\"%s\"}",
                                            first_ed ? "" : ",", tl, tc, tl, tc + slen, enew);
                                        first_ed = false;
                                    }
                                }
                                pos += (size_t)snprintf(resp + pos, cap - pos, "]");
                            }
                        }
                        token_list_free(&dt); free(dn); diag_list_free(&dd);
                    }
                }
                snprintf(resp + pos, cap - pos, "}}}");
                free(enew);
                lsp_send_raw(resp);
                free(resp);
            }

            ast_free(prog);
            token_list_free(&toks);
            free(norm);
            diag_list_free(&diags);
        } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspSymbolInfo syms[128];
            size_t sym_cnt = 0;
            if (src) {
                DiagList diags; diag_list_init(&diags);
                TokenList toks = {0}; char *norm = NULL;
                if (lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                    ASTNode *prog = parser_parse(&toks, &diags);
                    if (prog) {
                        SemanticContext sctx = {0};
                        semantic_analyze(prog, &sctx, &diags);
                        sym_cnt = collect_doc_symbols(prog, NULL, 0, syms, 128);
                        semantic_context_free(&sctx);
                    }
                    ast_free(prog);
                }
                token_list_free(&toks); free(norm); diag_list_free(&diags);
            }
            size_t cap = 512 + sym_cnt * 256;
            char *resp = (char *)ak_malloc(cap);
            size_t pos = (size_t)snprintf(resp, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[",
                                          has_id ? id_buf : "null");
            bool first = true;
            for (size_t i = 0; i < sym_cnt && pos + 256 < cap; i++) {
                int sk = strcmp(syms[i].kind, "func") == 0 ? 12 :
                         strcmp(syms[i].kind, "struct") == 0 ? 23 :
                         strcmp(syms[i].kind, "enum") == 0 ? 10 :
                         strcmp(syms[i].kind, "trait") == 0 ? 11 :
                         strcmp(syms[i].kind, "method") == 0 ? 6 : 13;
                size_t l0 = syms[i].line > 0 ? syms[i].line - 1 : 0;
                size_t c0 = syms[i].col > 0 ? syms[i].col - 1 : 0;
                char *en = json_escape_str(syms[i].name);
                char *ed = json_escape_str(syms[i].detail);
                pos += (size_t)snprintf(resp + pos, cap - pos,
                    "%s{\"name\":\"%s\",\"detail\":\"%s\",\"kind\":%d,"
                    "\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}},"
                    "\"selectionRange\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}}}",
                    first ? "" : ",", en, ed, sk, l0, c0, l0, c0 + syms[i].len, l0, c0, l0, c0 + syms[i].len);
                free(en); free(ed);
                first = false;
            }
            snprintf(resp + pos, cap - pos, "]}");
            lsp_send_raw(resp);
            free(resp);
            free_lsp_symbols(syms, sym_cnt);
        } else if (strcmp(method, "textDocument/semanticTokens/full") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            TokenList toks = {0};
            char *norm = NULL;
            DiagList diags; diag_list_init(&diags);
            if (src) lexer_tokenize(src, strlen(src), &toks, &diags, &norm);
            size_t cap = 512 + toks.count * 40;
            char *resp = (char *)ak_malloc(cap);
            size_t pos = (size_t)snprintf(resp, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"data\":[",
                                          has_id ? id_buf : "null");
            size_t prev_line = 0, prev_col = 0;
            bool first = true;
            for (size_t i = 0; i < toks.count && pos + 64 < cap; i++) {
                const Token *t = &toks.items[i];
                if (t->type == TOKEN_EOF) continue;
                int st = semantic_token_type(t);
                if (st < 0) continue;
                size_t l0 = t->line > 0 ? t->line - 1 : 0;
                size_t c0 = t->column > 0 ? t->column - 1 : 0;
                size_t dl = l0 >= prev_line ? (l0 - prev_line) : 0;
                size_t dc = (dl == 0) ? (c0 >= prev_col ? c0 - prev_col : 0) : c0;
                size_t len = utf8_cp_len(t->lexeme);
                if (len == 0) len = 1;
                pos += (size_t)snprintf(resp + pos, cap - pos, "%s%zu,%zu,%zu,%d,0",
                                      first ? "" : ",", dl, dc, len, st);
                first = false;
                prev_line = l0;
                prev_col = c0;
            }
            snprintf(resp + pos, cap - pos, "]}}");
            lsp_send_raw(resp);
            free(resp);
            token_list_free(&toks);
            free(norm);
            diag_list_free(&diags);
        } else if (strcmp(method, "textDocument/formatting") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            if (!src) {
                char resp[256];
                snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", has_id ? id_buf : "null");
                lsp_send_raw(resp);
            } else {
                DiagList diags;
                diag_list_init(&diags);
                TokenList tokens = {0};
                char *norm = NULL;
                char *formatted = NULL;
                if (lexer_tokenize(src, strlen(src), &tokens, &diags, &norm) && !diag_has_errors(&diags)) {
                    ASTNode *prog = parser_parse(&tokens, &diags);
                    if (prog && !diag_has_errors(&diags)) formatted = aksum_format_ast(prog);
                    ast_free(prog);
                }
                token_list_free(&tokens);
                free(norm);
                diag_list_free(&diags);

                if (formatted) {
                    char *efmt = json_escape_str(formatted);
                    size_t rcap = strlen(efmt) + 512;
                    char *resp = (char *)ak_malloc(rcap);
                    snprintf(resp, rcap,
                        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[{\"range\":"
                        "{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":999999,\"character\":0}},"
                        "\"newText\":\"%s\"}]}",
                        has_id ? id_buf : "null", efmt);
                    lsp_send_raw(resp);
                    free(resp);
                    free(efmt);
                    free(formatted);
                } else {
                    char resp[256];
                    snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", has_id ? id_buf : "null");
                    lsp_send_raw(resp);
                }
            }
        } else if (strcmp(method, "workspace/symbol") == 0) {
            char query[256] = "";
            find_json_field(body, "query", query, sizeof(query));
            size_t cap = 4096 + g_doc_count * 512;
            char *resp = (char *)ak_malloc(cap);
            size_t pos = (size_t)snprintf(resp, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
            bool first = true;
            for (size_t di = 0; di < g_doc_count && pos + 512 < cap; di++) {
                if (!g_docs[di].text) continue;
                DiagList dd; diag_list_init(&dd);
                TokenList dt = {0}; char *dn = NULL;
                LspSymbolInfo syms[64];
                size_t scnt = 0;
                if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &dt, &dd, &dn)) {
                    ASTNode *dp = parser_parse(&dt, &dd);
                    if (dp) {
                        scnt = collect_doc_symbols(dp, NULL, 0, syms, 64);
                        ast_free(dp);
                    }
                }
                char *euri = json_escape_str(g_docs[di].uri);
                for (size_t i = 0; i < scnt && pos + 320 < cap; i++) {
                    if (query[0] && strstr(syms[i].name, query) == NULL) continue;
                    int sk = strcmp(syms[i].kind, "func") == 0 ? 12 :
                             strcmp(syms[i].kind, "struct") == 0 ? 23 :
                             strcmp(syms[i].kind, "enum") == 0 ? 10 :
                             strcmp(syms[i].kind, "trait") == 0 ? 11 :
                             strcmp(syms[i].kind, "method") == 0 ? 6 : 13;
                    size_t l0 = syms[i].line > 0 ? syms[i].line - 1 : 0;
                    size_t c0 = syms[i].col > 0 ? syms[i].col - 1 : 0;
                    char *en = json_escape_str(syms[i].name);
                    pos += (size_t)snprintf(resp + pos, cap - pos,
                        "%s{\"name\":\"%s\",\"kind\":%d,\"location\":{\"uri\":\"%s\","
                        "\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}}}}",
                        first ? "" : ",", en, sk, euri, l0, c0, l0, c0 + syms[i].len);
                    free(en);
                    first = false;
                }
                free(euri);
                free_lsp_symbols(syms, scnt);
                token_list_free(&dt); free(dn); diag_list_free(&dd);
            }
            snprintf(resp + pos, cap - pos, "]}");
            lsp_send_raw(resp);
            free(resp);
        } else if (strcmp(method, "textDocument/codeAction") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            size_t cap = 4096;
            char *resp = (char *)ak_malloc(cap);
            size_t pos = (size_t)snprintf(resp, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
            bool first = true;
            if (src) {
                DiagList dd; diag_list_init(&dd);
                TokenList dt = {0}; char *dn = NULL;
                if (lexer_tokenize(src, strlen(src), &dt, &dd, &dn)) {
                    ASTNode *dp = parser_parse(&dt, &dd);
                    char *euri = json_escape_str(uri);
                    for (size_t i = 0; i < dd.count && pos + 512 < cap; i++) {
                        if (dd.items[i].message && strstr(dd.items[i].message, "Expected ';'") != NULL) {
                            size_t l0 = dd.items[i].line > 0 ? dd.items[i].line - 1 : 0;
                            size_t c0 = dd.items[i].column > 0 ? dd.items[i].column - 1 : 0;
                            pos += (size_t)snprintf(resp + pos, cap - pos,
                                "%s{\"title\":\"Insert missing ';'\",\"kind\":\"quickfix\","
                                "\"edit\":{\"changes\":{\"%s\":[{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                "\"end\":{\"line\":%zu,\"character\":%zu}},\"newText\":\";\"}]}}}",
                                first ? "" : ",", euri, l0, c0, l0, c0);
                            first = false;
                        } else if (dd.items[i].message && strstr(dd.items[i].message, "Expected '}'") != NULL) {
                            size_t l0 = dd.items[i].line > 0 ? dd.items[i].line - 1 : 0;
                            size_t c0 = dd.items[i].column > 0 ? dd.items[i].column - 1 : 0;
                            pos += (size_t)snprintf(resp + pos, cap - pos,
                                "%s{\"title\":\"Insert missing '}'\",\"kind\":\"quickfix\","
                                "\"edit\":{\"changes\":{\"%s\":[{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                "\"end\":{\"line\":%zu,\"character\":%zu}},\"newText\":\"}\"}]}}}",
                                first ? "" : ",", euri, l0, c0, l0, c0);
                            first = false;
                        }
                    }
                    if (dp && !diag_has_errors(&dd)) {
                        char *fmt = aksum_format_ast(dp);
                        if (fmt) {
                            char *efmt = json_escape_str(fmt);
                            size_t need = pos + strlen(efmt) + 512;
                            if (need > cap) {
                                cap = need + 256;
                                resp = (char *)ak_realloc(resp, cap);
                            }
                            pos += (size_t)snprintf(resp + pos, cap - pos,
                                "%s{\"title\":\"Format AKSUM document\",\"kind\":\"source.fixAll\","
                                "\"edit\":{\"changes\":{\"%s\":[{\"range\":{\"start\":{\"line\":0,\"character\":0},"
                                "\"end\":{\"line\":999999,\"character\":0}},\"newText\":\"%s\"}]}}}",
                                first ? "" : ",", euri, efmt);
                            free(efmt);
                            free(fmt);
                        }
                    }
                    free(euri);
                    ast_free(dp);
                }
                token_list_free(&dt); free(dn); diag_list_free(&dd);
            }
            snprintf(resp + pos, cap - pos, "]}");
            lsp_send_raw(resp);
            free(resp);
        } else if (has_id) {
            char resp[256];
            snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", id_buf);
            lsp_send_raw(resp);
        }

        free(body);
    }

    for (size_t i = 0; i < g_doc_count; i++) {
        free(g_docs[i].uri);
        free(g_docs[i].text);
    }
    free(g_docs);
    g_docs = NULL;
    g_doc_count = 0;
    g_doc_cap = 0;
    return 0;
}
