#define _XOPEN_SOURCE 700
#include "tools.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "mem.h"
#include "module.h"
#include "parser.h"
#include "semantic.h"
#include "utf8.h"
#include "ak_platform.h"
#include <ctype.h>
#if !defined(_WIN32)
#include <dirent.h>
#include <libgen.h>
#include <strings.h>
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    char *uri;
    char *text;
    bool is_open;
} LspDoc;

static LspDoc *g_docs = NULL;
static size_t g_doc_count = 0;
static size_t g_doc_cap = 0;
static char g_ws_root[1024] = "";

#define LSP_MAX_CANCELLED 128
static char g_cancelled_ids[LSP_MAX_CANCELLED][128];
static size_t g_cancelled_count = 0;

static void lsp_mark_cancelled(const char *id_raw) {
    if (!id_raw || !id_raw[0]) return;
    for (size_t i = 0; i < g_cancelled_count; i++) {
        if (strcmp(g_cancelled_ids[i], id_raw) == 0) return;
    }
    if (g_cancelled_count >= LSP_MAX_CANCELLED) {
        memmove(g_cancelled_ids[0], g_cancelled_ids[1], (LSP_MAX_CANCELLED - 1) * sizeof(g_cancelled_ids[0]));
        g_cancelled_count = LSP_MAX_CANCELLED - 1;
    }
    snprintf(g_cancelled_ids[g_cancelled_count++], sizeof(g_cancelled_ids[0]), "%s", id_raw);
}

static bool lsp_consume_cancelled(const char *id_raw) {
    if (!id_raw || !id_raw[0]) return false;
    for (size_t i = 0; i < g_cancelled_count; i++) {
        if (strcmp(g_cancelled_ids[i], id_raw) == 0) {
            for (size_t j = i + 1; j < g_cancelled_count; j++) {
                memcpy(g_cancelled_ids[j - 1], g_cancelled_ids[j], sizeof(g_cancelled_ids[0]));
            }
            g_cancelled_count--;
            return true;
        }
    }
    return false;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} LspStrBuf;

static void lsb_init(LspStrBuf *b, size_t init_cap) {
    b->cap = init_cap > 64 ? init_cap : 256;
    b->data = (char *)ak_malloc(b->cap);
    b->data[0] = '\0';
    b->len = 0;
}

static void lsb_free(LspStrBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void lsb_reserve(LspStrBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return;
    size_t nc = b->cap == 0 ? 256 : b->cap;
    while (nc < b->len + extra + 1) nc *= 2;
    b->data = (char *)ak_realloc(b->data, nc);
    b->cap = nc;
}

static void lsb_append_n(LspStrBuf *b, const char *s, size_t n) {
    if (!s || n == 0) return;
    lsb_reserve(b, n);
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void lsb_append(LspStrBuf *b, const char *s) {
    if (!s) return;
    lsb_append_n(b, s, strlen(s));
}

static void lsb_printf(LspStrBuf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need > 0) {
        lsb_reserve(b, (size_t)need);
        vsnprintf(b->data + b->len, b->cap - b->len, fmt, ap2);
        b->len += (size_t)need;
    }
    va_end(ap2);
}

static void lsb_append_json_str(LspStrBuf *b, const char *s) {
    lsb_append_n(b, "\"", 1);
    if (s) {
        for (size_t i = 0; s[i]; i++) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"') lsb_append_n(b, "\\\"", 2);
            else if (c == '\\') lsb_append_n(b, "\\\\", 2);
            else if (c == '\n') lsb_append_n(b, "\\n", 2);
            else if (c == '\r') lsb_append_n(b, "\\r", 2);
            else if (c == '\t') lsb_append_n(b, "\\t", 2);
            else if (c < 0x20) lsb_printf(b, "\\u%04x", (unsigned int)c);
            else {
                char ch = (char)c;
                lsb_append_n(b, &ch, 1);
            }
        }
    }
    lsb_append_n(b, "\"", 1);
}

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
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > (4L * 1024L * 1024L)) {
        fclose(f);
        return NULL;
    }
    long sz = (long)st.st_size;
    char *buf = (char *)ak_malloc((size_t)sz + 1);
    size_t n = sz > 0 ? fread(buf, 1, (size_t)sz, f) : 0;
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
            if ((nl > 7 && strcmp(ent->d_name + nl - 7, ".ኣክ") == 0) ||
                (nl > 3 && strcmp(ent->d_name + nl - 3, ".ak") == 0) ||
                (nl > 4 && strcmp(ent->d_name + nl - 4, ".aks") == 0) ||
                (nl > 6 && strcmp(ent->d_name + nl - 6, ".aksum") == 0) ||
                (nl > 7 && strcmp(ent->d_name + nl - 7, ".አክ") == 0)) {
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

static void lsp_send_buf(const LspStrBuf *b) {
    lsp_send_raw(b->data ? b->data : "{}");
}

static void lsp_send_error(const char *id_raw, int code, const char *message) {
    LspStrBuf resp;
    lsb_init(&resp, 256);
    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":",
               id_raw && id_raw[0] ? id_raw : "null", code);
    lsb_append_json_str(&resp, message ? message : "Error");
    lsb_append(&resp, "}}");
    lsp_send_buf(&resp);
    lsb_free(&resp);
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
            if (*p == 'n') { out[wi++] = '\n'; p++; }
            else if (*p == 'r') { out[wi++] = '\r'; p++; }
            else if (*p == 't') { out[wi++] = '\t'; p++; }
            else if (*p == 'b') { out[wi++] = '\b'; p++; }
            else if (*p == 'f') { out[wi++] = '\f'; p++; }
            else if (*p == 'u' && p + 4 < end) {
                unsigned int cp = 0;
                if (sscanf(p + 1, "%4x", &cp) == 1) {
                    if (cp >= 0xD800 && cp <= 0xDBFF && p + 10 < end && p[5] == '\\' && p[6] == 'u') {
                        unsigned int lo = 0;
                        if (sscanf(p + 7, "%4x", &lo) == 1 && lo >= 0xDC00 && lo <= 0xDFFF) {
                            uint32_t scalar = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            char u8[4];
                            size_t ul = utf8_encode(scalar, u8);
                            for (size_t k = 0; k < ul && wi + 1 < cap; k++) out[wi++] = u8[k];
                            p += 11;
                            continue;
                        }
                    }
                    char u8[4];
                    size_t ul = utf8_encode(cp, u8);
                    for (size_t k = 0; k < ul && wi + 1 < cap; k++) out[wi++] = u8[k];
                    p += 5;
                    continue;
                }
                out[wi++] = *p++;
            } else {
                out[wi++] = *p++;
            }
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

static bool find_json_position_in(const char *scope, size_t *out_line, size_t *out_char) {
    char lbuf[32] = "", cbuf[32] = "";
    if (!find_json_field_in(scope, "line", lbuf, sizeof(lbuf), false)) return false;
    if (!find_json_field_in(scope, "character", cbuf, sizeof(cbuf), false)) return false;
    *out_line = (size_t)strtoul(lbuf, NULL, 10);
    *out_char = (size_t)strtoul(cbuf, NULL, 10);
    return true;
}

static bool find_json_position(const char *json, size_t *out_line, size_t *out_char) {
    const char *pos = NULL;
    if (!json_obj_find_val_ptr(json, "position", &pos, true)) return false;
    return find_json_position_in(pos, out_line, out_char);
}

/* --- UTF-8 <-> UTF-16 Position Conversion Helpers --- */

static size_t lsp_utf16_str_len(const char *s) {
    if (!s) return 0;
    size_t u16 = 0;
    size_t len = strlen(s);
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(s + i, len - i, &cp, &valid);
        if (adv == 0) break;
        i += adv;
        u16 += (cp > 0xFFFFu) ? 2u : 1u;
    }
    return u16;
}

static size_t lsp_lexer_cp_len(const char *s) {
    if (!s) return 0;
    size_t cnt = 0;
    size_t len = strlen(s);
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(s + i, len - i, &cp, &valid);
        if (adv == 0) break;
        i += adv;
        if (!utf8_is_combining_mark(cp)) cnt++;
    }
    return cnt;
}

static const char *lsp_line_slice(const char *src, size_t line0, size_t *out_line_bytes) {
    if (!src) {
        if (out_line_bytes) *out_line_bytes = 0;
        return "";
    }
    const char *p = src;
    size_t cur_line = 0;
    while (*p && cur_line < line0) {
        if (*p == '\n') cur_line++;
        p++;
    }
    const char *end = p;
    while (*end && *end != '\n') end++;
    if (out_line_bytes) *out_line_bytes = (size_t)(end - p);
    return p;
}

static size_t lsp_pos_to_byte_off(const char *src, size_t line0, size_t utf16_col0) {
    if (!src) return 0;
    size_t line_bytes = 0;
    const char *line = lsp_line_slice(src, line0, &line_bytes);
    size_t base = (size_t)(line - src);
    size_t i = 0, u16 = 0;
    while (i < line_bytes && u16 < utf16_col0) {
        if (line[i] == '\r') break;
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(line + i, line_bytes - i, &cp, &valid);
        if (adv == 0) break;
        size_t units = (cp > 0xFFFFu) ? 2u : 1u;
        if (u16 + units > utf16_col0) break;
        u16 += units;
        i += adv;
    }
    return base + i;
}

static size_t lsp_utf16_col_to_col1(const char *src, size_t line0, size_t utf16_col0) {
    if (!src) return utf16_col0 + 1;
    size_t line_bytes = 0;
    const char *line = lsp_line_slice(src, line0, &line_bytes);
    size_t i = 0, u16 = 0, col1 = 1;
    while (i < line_bytes && u16 < utf16_col0) {
        if (line[i] == '\r') break;
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(line + i, line_bytes - i, &cp, &valid);
        if (adv == 0) break;
        u16 += (cp > 0xFFFFu) ? 2u : 1u;
        if (!utf8_is_combining_mark(cp)) col1++;
        i += adv;
    }
    return col1;
}

static size_t lsp_col1_to_utf16(const char *src, size_t line1, size_t col1) {
    if (col1 <= 1) return 0;
    if (!src) return col1 - 1;
    size_t line_bytes = 0;
    const char *line = lsp_line_slice(src, line1 > 0 ? line1 - 1 : 0, &line_bytes);
    size_t target_cps = col1 - 1;
    size_t i = 0, cps = 0, u16 = 0;
    while (i < line_bytes) {
        if (line[i] == '\r') break;
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(line + i, line_bytes - i, &cp, &valid);
        if (adv == 0) break;
        if (!utf8_is_combining_mark(cp)) {
            if (cps >= target_cps) break;
            cps++;
        }
        u16 += (cp > 0xFFFFu) ? 2u : 1u;
        i += adv;
    }
    return u16;
}

static const Token *find_token_at_pos(const char *src, const TokenList *tokens, size_t line0, size_t utf16_col0) {
    size_t line1 = line0 + 1;
    size_t col1 = lsp_utf16_col_to_col1(src, line0, utf16_col0);
    for (size_t i = 0; i < tokens->count; i++) {
        const Token *t = &tokens->items[i];
        if (t->type == TOKEN_EOF) continue;
        if (t->line != line1) continue;
        size_t tlen = lsp_lexer_cp_len(t->lexeme);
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
    char **params;
    size_t param_count;
    size_t line;
    size_t col;
    size_t len_u16;
} LspSymbolInfo;

typedef struct {
    LspSymbolInfo *items;
    size_t count;
    size_t cap;
} LspSymVec;

static void symvec_init(LspSymVec *v) {
    v->items = NULL;
    v->count = 0;
    v->cap = 0;
}

static LspSymbolInfo *symvec_add(LspSymVec *v) {
    if (v->count == v->cap) {
        size_t nc = v->cap == 0 ? 32 : v->cap * 2;
        v->items = (LspSymbolInfo *)ak_realloc(v->items, nc * sizeof(LspSymbolInfo));
        v->cap = nc;
    }
    LspSymbolInfo *s = &v->items[v->count++];
    memset(s, 0, sizeof(*s));
    return s;
}

static void symvec_free(LspSymVec *v) {
    for (size_t i = 0; i < v->count; i++) {
        free(v->items[i].name);
        free(v->items[i].kind);
        free(v->items[i].detail);
        for (size_t p = 0; p < v->items[i].param_count; p++) free(v->items[i].params[p]);
        free(v->items[i].params);
    }
    free(v->items);
    v->items = NULL;
    v->count = 0;
    v->cap = 0;
}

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

static void collect_stmt_symbols(const ASTNode *n, const char *target, size_t cursor_line1, LspSymVec *out) {
    if (!n) return;
    switch (n->kind) {
        case AST_BLOCK:
        case AST_UNSAFE_BLOCK:
            for (size_t i = 0; i < n->as.block.stmt_count; i++) {
                collect_stmt_symbols(n->as.block.statements[i], target, cursor_line1, out);
            }
            break;
        case AST_VAR_DECL: {
            const char *nm = n->as.var_decl.name;
            if (nm && (!target || strcmp(nm, target) == 0)) {
                LspSymbolInfo *s = symvec_add(out);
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
                s->len_u16 = lsp_utf16_str_len(nm);
            }
            break;
        }
        case AST_IF:
            collect_stmt_symbols(n->as.if_stmt.then_branch, target, cursor_line1, out);
            collect_stmt_symbols(n->as.if_stmt.else_branch, target, cursor_line1, out);
            break;
        case AST_WHILE:
            collect_stmt_symbols(n->as.while_stmt.body, target, cursor_line1, out);
            break;
        case AST_FOR:
            collect_stmt_symbols(n->as.for_stmt.init, target, cursor_line1, out);
            collect_stmt_symbols(n->as.for_stmt.body, target, cursor_line1, out);
            break;
        case AST_FOR_IN:
            if (n->as.for_in.variable && (!target || strcmp(n->as.for_in.variable, target) == 0)) {
                LspSymbolInfo *s = symvec_add(out);
                s->name = ak_strdup(n->as.for_in.variable);
                s->kind = ak_strdup("var");
                char dbuf[256];
                snprintf(dbuf, sizeof(dbuf), "for-in var %s", n->as.for_in.variable);
                s->detail = ak_strdup(dbuf);
                s->line = n->line;
                s->col = n->column;
                s->len_u16 = lsp_utf16_str_len(n->as.for_in.variable);
            }
            collect_stmt_symbols(n->as.for_in.body, target, cursor_line1, out);
            break;
        default:
            break;
    }
    (void)cursor_line1;
}

static void collect_doc_symbols(const ASTNode *prog, const char *target, size_t cursor_line1, LspSymVec *out) {
    if (!prog || prog->kind != AST_PROGRAM) return;

    for (size_t i = 0; i < prog->as.program.function_count; i++) {
        const ASTNode *d = prog->as.program.functions[i];
        if (!d || d->kind != AST_FUNCTION || !d->as.func.name) continue;
        if (!target || strcmp(d->as.func.name, target) == 0) {
            LspSymbolInfo *s = symvec_add(out);
            s->name = ak_strdup(d->as.func.name);
            s->kind = ak_strdup("func");
            LspStrBuf sig;
            lsb_init(&sig, 128);
            lsb_printf(&sig, "%sfunc %s(", d->as.func.is_async ? "async " : "", d->as.func.name);
            if (d->as.func.param_count > 0) {
                s->params = (char **)ak_calloc(d->as.func.param_count, sizeof(char *));
                s->param_count = d->as.func.param_count;
            }
            for (size_t pi = 0; pi < d->as.func.param_count; pi++) {
                char pt[128];
                if (d->as.func.params[pi].type_desc) {
                    format_type_desc_str(d->as.func.params[pi].type_desc, pt, sizeof(pt));
                } else {
                    snprintf(pt, sizeof(pt), "%s", datatype_name(d->as.func.params[pi].type));
                }
                char plabel[256];
                snprintf(plabel, sizeof(plabel), "%s: %s",
                         d->as.func.params[pi].name ? d->as.func.params[pi].name : "_", pt);
                s->params[pi] = ak_strdup(plabel);
                lsb_printf(&sig, "%s%s", pi > 0 ? ", " : "", plabel);
            }
            char rt[128];
            if (d->as.func.return_type_desc) format_type_desc_str(d->as.func.return_type_desc, rt, sizeof(rt));
            else snprintf(rt, sizeof(rt), "%s", datatype_name(d->as.func.return_type));
            lsb_printf(&sig, ") -> %s", rt);
            s->detail = sig.data;
            s->line = d->line;
            s->col = d->column;
            s->len_u16 = lsp_utf16_str_len(d->as.func.name);
        }
        if (cursor_line1 == 0 || d->line <= cursor_line1) {
            for (size_t pi = 0; pi < d->as.func.param_count; pi++) {
                const char *pnm = d->as.func.params[pi].name;
                if (pnm && (!target || strcmp(pnm, target) == 0)) {
                    LspSymbolInfo *s = symvec_add(out);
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
                    s->len_u16 = lsp_utf16_str_len(pnm);
                }
            }
            collect_stmt_symbols(d->as.func.body, target, cursor_line1, out);
        }
    }

    for (size_t i = 0; i < prog->as.program.struct_count; i++) {
        const ASTNode *d = prog->as.program.structs[i];
        if (d && d->kind == AST_STRUCT_DECL && d->as.struct_decl.name &&
            (!target || strcmp(d->as.struct_decl.name, target) == 0)) {
            LspSymbolInfo *s = symvec_add(out);
            s->name = ak_strdup(d->as.struct_decl.name);
            s->kind = ak_strdup("struct");
            char dbuf[256];
            snprintf(dbuf, sizeof(dbuf), "struct %s (%zu fields)",
                     d->as.struct_decl.name, d->as.struct_decl.field_count);
            s->detail = ak_strdup(dbuf);
            s->line = d->line;
            s->col = d->column;
            s->len_u16 = lsp_utf16_str_len(d->as.struct_decl.name);
        }
    }

    for (size_t i = 0; i < prog->as.program.enum_count; i++) {
        const ASTNode *d = prog->as.program.enums[i];
        if (d && d->kind == AST_ENUM_DECL && d->as.enum_decl.name &&
            (!target || strcmp(d->as.enum_decl.name, target) == 0)) {
            LspSymbolInfo *s = symvec_add(out);
            s->name = ak_strdup(d->as.enum_decl.name);
            s->kind = ak_strdup("enum");
            char dbuf[256];
            snprintf(dbuf, sizeof(dbuf), "enum %s (%zu variants)",
                     d->as.enum_decl.name, d->as.enum_decl.variant_count);
            s->detail = ak_strdup(dbuf);
            s->line = d->line;
            s->col = d->column;
            s->len_u16 = lsp_utf16_str_len(d->as.enum_decl.name);
        }
    }

    for (size_t i = 0; i < prog->as.program.trait_count; i++) {
        const ASTNode *d = prog->as.program.traits[i];
        if (d && d->kind == AST_TRAIT_DECL && d->as.trait_decl.name &&
            (!target || strcmp(d->as.trait_decl.name, target) == 0)) {
            LspSymbolInfo *s = symvec_add(out);
            s->name = ak_strdup(d->as.trait_decl.name);
            s->kind = ak_strdup("trait");
            char dbuf[256];
            snprintf(dbuf, sizeof(dbuf), "trait %s (%zu methods)",
                     d->as.trait_decl.name, d->as.trait_decl.method_count);
            s->detail = ak_strdup(dbuf);
            s->line = d->line;
            s->col = d->column;
            s->len_u16 = lsp_utf16_str_len(d->as.trait_decl.name);
        }
    }

    for (size_t i = 0; i < prog->as.program.stmt_count; i++) {
        collect_stmt_symbols(prog->as.program.statements[i], target, cursor_line1, out);
    }

    for (size_t i = 0; i < prog->as.program.impl_count; i++) {
        const ASTNode *d = prog->as.program.impls[i];
        if (!d || d->kind != AST_IMPL_BLOCK) continue;
        for (size_t mi = 0; mi < d->as.impl_block.method_count; mi++) {
            const ASTNode *m = d->as.impl_block.methods[mi];
            if (m && m->kind == AST_FUNCTION && m->as.func.name &&
                (!target || strcmp(m->as.func.name, target) == 0)) {
                LspSymbolInfo *s = symvec_add(out);
                s->name = ak_strdup(m->as.func.name);
                s->kind = ak_strdup("method");
                char dbuf[256];
                snprintf(dbuf, sizeof(dbuf), "method %s.%s",
                         d->as.impl_block.target_name ? d->as.impl_block.target_name : "?",
                         m->as.func.name);
                s->detail = ak_strdup(dbuf);
                s->line = m->line;
                s->col = m->column;
                s->len_u16 = lsp_utf16_str_len(m->as.func.name);
            }
        }
    }
}

static bool lsp_str_in_list(char *const *arr, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(arr[i], s) == 0) return true;
    }
    return false;
}

static void lsp_str_push(char ***arr, size_t *n, size_t *cap, const char *s) {
    if (*n == *cap) {
        *cap = (*cap == 0) ? 16 : (*cap) * 2;
        *arr = (char **)ak_realloc(*arr, (*cap) * sizeof(char *));
    }
    (*arr)[(*n)++] = ak_strdup(s);
}

static void lsp_find_project_root(const char *uri, char *out, size_t cap) {
    char doc_path[2048] = "";
    if (lsp_uri_to_path(uri, doc_path, sizeof(doc_path))) {
        char *dcopy = ak_strdup(doc_path);
        char *dir = dirname(dcopy);
        char cur[2048];
        char *rp = realpath(dir, NULL);
        snprintf(cur, sizeof(cur), "%s", rp ? rp : dir);
        free(rp);
        free(dcopy);

        for (int depth = 0; depth < 16 && cur[0]; depth++) {
            char manifest[2200];
            if (strcmp(cur, "/") == 0) snprintf(manifest, sizeof(manifest), "/aksum.toml");
            else snprintf(manifest, sizeof(manifest), "%s/aksum.toml", cur);
            struct stat st;
            if (stat(manifest, &st) == 0 && S_ISREG(st.st_mode)) {
                snprintf(out, cap, "%s", cur);
                return;
            }
            if (strcmp(cur, "/") == 0) break;
            char *sl = strrchr(cur, '/');
            if (!sl) break;
            if (sl == cur) cur[1] = '\0';
            else *sl = '\0';
        }
    }
    snprintf(out, cap, "%s", g_ws_root[0] ? g_ws_root : ".");
}

static const char *lsp_get_doc_or_disk(const char *file_path, char **out_alloc) {
    *out_alloc = NULL;
    char *rp = realpath(file_path, NULL);
    const char *canon = rp ? rp : file_path;
    for (size_t i = 0; i < g_doc_count; i++) {
        if (!g_docs[i].uri || !g_docs[i].text) continue;
        char dp[2048];
        if (lsp_uri_to_path(g_docs[i].uri, dp, sizeof(dp))) {
            char *drp = realpath(dp, NULL);
            const char *dc = drp ? drp : dp;
            bool match = (strcmp(dc, canon) == 0);
            free(drp);
            if (match) {
                free(rp);
                return g_docs[i].text;
            }
        }
    }
    *out_alloc = lsp_read_file_text(canon);
    free(rp);
    return *out_alloc;
}

typedef struct {
    ModuleSearchConfig cfg;
    ASTNode *merged;
    char **loaded;
    size_t loaded_count;
    size_t loaded_cap;
    char **active;
    size_t active_count;
    size_t active_cap;
    char **uris;
    size_t uri_count;
    size_t uri_cap;
    DiagList *out_diags;
    bool record_uris;
} LspImportCtx;

static void lsp_load_imports_rec(LspImportCtx *ctx, const ASTNode *prog, const char *from_file) {
    if (!prog || prog->kind != AST_PROGRAM) return;
    for (size_t i = 0; i < prog->as.program.import_count; i++) {
        const char *spec = prog->as.program.imports[i];
        if (!spec || !spec[0]) continue;
        char resolved[4096];
        if (!module_resolve_import(from_file, spec, &ctx->cfg, resolved, sizeof(resolved))) {
            if (ctx->out_diags) {
                diag_add(ctx->out_diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                         "Cannot resolve import '%s'", spec);
            }
            continue;
        }
        if (lsp_str_in_list(ctx->active, ctx->active_count, resolved)) {
            if (ctx->out_diags) {
                diag_add(ctx->out_diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                         "Circular import detected involving '%s'", spec);
            }
            continue;
        }
        if (lsp_str_in_list(ctx->loaded, ctx->loaded_count, resolved)) {
            continue;
        }

        char *disk_buf = NULL;
        const char *imp_src = lsp_get_doc_or_disk(resolved, &disk_buf);
        if (!imp_src) {
            if (ctx->out_diags) {
                diag_add(ctx->out_diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                         "Cannot read imported module '%s'", spec);
            }
            continue;
        }

        DiagList imp_diags;
        diag_list_init(&imp_diags);
        TokenList imp_toks = {0};
        char *imp_norm = NULL;
        ASTNode *sub = NULL;
        bool imp_ok = lexer_tokenize(imp_src, strlen(imp_src), &imp_toks, &imp_diags, &imp_norm) &&
                      !diag_has_errors(&imp_diags);
        if (imp_ok) {
            sub = parser_parse(&imp_toks, &imp_diags);
            imp_ok = (sub != NULL && !diag_has_errors(&imp_diags));
        }
        token_list_free(&imp_toks);
        free(imp_norm);
        free(disk_buf);

        if (!imp_ok) {
            if (ctx->out_diags) {
                const char *first_msg = (imp_diags.count > 0 && imp_diags.items[0].message)
                                            ? imp_diags.items[0].message
                                            : "syntax error";
                diag_add(ctx->out_diags, DIAG_ERROR, STAGE_PARSER, 1, 1,
                         "Error in imported module '%s': %s", spec, first_msg);
            }
            ast_free(sub);
            diag_list_free(&imp_diags);
            continue;
        }
        diag_list_free(&imp_diags);

        lsp_str_push(&ctx->active, &ctx->active_count, &ctx->active_cap, resolved);
        lsp_load_imports_rec(ctx, sub, resolved);
        ctx->active_count--;
        free(ctx->active[ctx->active_count]);

        lsp_str_push(&ctx->loaded, &ctx->loaded_count, &ctx->loaded_cap, resolved);
        if (ctx->record_uris) {
            char furi[4120];
            snprintf(furi, sizeof(furi), "file://%s", resolved);
            if (!lsp_str_in_list(ctx->uris, ctx->uri_count, furi)) {
                lsp_str_push(&ctx->uris, &ctx->uri_count, &ctx->uri_cap, furi);
            }
        }
        module_merge_ast(ctx->merged, sub, false);
    }
}

static ASTNode *lsp_merge_imports(const char *uri, ASTNode *root_prog, DiagList *out_diags,
                                  char ***out_imp_uris, size_t *out_imp_uri_count) {
    if (out_imp_uris) *out_imp_uris = NULL;
    if (out_imp_uri_count) *out_imp_uri_count = 0;
    if (!root_prog || root_prog->kind != AST_PROGRAM || root_prog->as.program.import_count == 0) {
        return root_prog;
    }

    char proj_root[2048] = ".";
    lsp_find_project_root(uri, proj_root, sizeof(proj_root));

    char doc_path[2100] = "";
    char *canon_doc = NULL;
    if (lsp_uri_to_path(uri, doc_path, sizeof(doc_path))) {
        canon_doc = realpath(doc_path, NULL);
    } else {
        snprintf(doc_path, sizeof(doc_path), "%s/__unsaved.ኣክ", proj_root);
    }
    const char *from_path = canon_doc ? canon_doc : doc_path;

    char entry_dir[4096] = "";
    snprintf(entry_dir, sizeof(entry_dir), "%s", from_path);
    char *esl = strrchr(entry_dir, '/');
    if (esl) {
        if (esl == entry_dir) entry_dir[1] = '\0';
        else *esl = '\0';
    }

    LspImportCtx ctx = {0};
    ctx.cfg.project_root = proj_root;
    ctx.cfg.entry_dir = entry_dir[0] ? entry_dir : NULL;
    ctx.cfg.workspace_root = getenv("AKSUM_WORKSPACE_ROOT");
    ctx.merged = ast_new(AST_PROGRAM, 1, 1);
    ctx.out_diags = out_diags;
    ctx.record_uris = (out_imp_uris != NULL);
    lsp_str_push(&ctx.active, &ctx.active_count, &ctx.active_cap, from_path);

    lsp_load_imports_rec(&ctx, root_prog, from_path);

    ctx.active_count--;
    free(ctx.active[ctx.active_count]);
    free(canon_doc);
    for (size_t i = 0; i < ctx.loaded_count; i++) free(ctx.loaded[i]);
    free(ctx.loaded);
    free(ctx.active);

    if (out_imp_uris && out_imp_uri_count) {
        *out_imp_uris = ctx.uris;
        *out_imp_uri_count = ctx.uri_count;
    } else {
        for (size_t i = 0; i < ctx.uri_count; i++) free(ctx.uris[i]);
        free(ctx.uris);
    }

    module_merge_ast(ctx.merged, root_prog, true);
    return ctx.merged;
}

static void publish_diagnostics(const char *uri, const char *src) {
    DiagList diags;
    diag_list_init(&diags);
    TokenList tokens = {0};
    char *norm = NULL;
    if (lexer_tokenize(src, strlen(src), &tokens, &diags, &norm) && !diag_has_errors(&diags)) {
        ASTNode *prog = parser_parse(&tokens, &diags);
        if (prog && !diag_has_errors(&diags)) {
            prog = lsp_merge_imports(uri, prog, &diags, NULL, NULL);
            if (!diag_has_errors(&diags)) {
                SemanticContext sctx = {0};
                semantic_analyze(prog, &sctx, &diags);
                semantic_context_free(&sctx);
            }
        }
        ast_free(prog);
    }
    const char *ref_src = norm ? norm : src;

    LspStrBuf msg;
    lsb_init(&msg, 512);
    lsb_append(&msg, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    lsb_append_json_str(&msg, uri);
    lsb_append(&msg, ",\"diagnostics\":[");

    for (size_t i = 0; i < diags.count; i++) {
        const Diagnostic *d = &diags.items[i];
        size_t ln = d->line > 0 ? d->line - 1 : 0;
        size_t col = lsp_col1_to_utf16(ref_src, d->line, d->column);
        int sev = (d->severity == DIAG_WARNING) ? 2 : 1;
        lsb_printf(&msg,
            "%s{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
            "\"end\":{\"line\":%zu,\"character\":%zu}},\"severity\":%d,\"source\":\"aksum\",\"message\":",
            i > 0 ? "," : "", ln, col, ln, col + 1, sev);
        lsb_append_json_str(&msg, d->message);
        lsb_append_n(&msg, "}", 1);
    }
    lsb_append(&msg, "]}}");
    lsp_send_buf(&msg);
    lsb_free(&msg);
    token_list_free(&tokens);
    free(norm);
    diag_list_free(&diags);
}

static char *apply_did_change_edits(const char *initial, const char *body) {
    char *cur = ak_strdup(initial ? initial : "");
    const char *changes = NULL;
    if (!json_obj_find_val_ptr(body, "contentChanges", &changes, true) || *changes != '[') {
        const char *val = NULL;
        if (json_obj_find_val_ptr(body, "text", &val, true)) {
            char *full = decode_json_string_alloc(val, 0);
            if (full) { free(cur); cur = full; }
        }
        return cur;
    }
    const char *p = skip_json_ws(changes + 1);
    while (*p && *p != ']') {
        if (*p == '{') {
            const char *txt_ptr = NULL;
            if (json_obj_find_val_ptr(p, "text", &txt_ptr, false) && *txt_ptr == '"') {
                char *ntxt = decode_json_string_alloc(txt_ptr, 0);
                if (ntxt) {
                    const char *rng_ptr = NULL;
                    if (json_obj_find_val_ptr(p, "range", &rng_ptr, false) && *rng_ptr == '{') {
                        const char *st_ptr = NULL, *en_ptr = NULL;
                        size_t sl = 0, sc = 0, el = 0, ec = 0;
                        if (json_obj_find_val_ptr(rng_ptr, "start", &st_ptr, false) &&
                            json_obj_find_val_ptr(rng_ptr, "end", &en_ptr, false) &&
                            find_json_position_in(st_ptr, &sl, &sc) &&
                            find_json_position_in(en_ptr, &el, &ec)) {
                            size_t cur_len = strlen(cur);
                            size_t s_off = lsp_pos_to_byte_off(cur, sl, sc);
                            size_t e_off = lsp_pos_to_byte_off(cur, el, ec);
                            if (s_off > cur_len) s_off = cur_len;
                            if (e_off > cur_len) e_off = cur_len;
                            if (e_off < s_off) e_off = s_off;
                            size_t nlen = strlen(ntxt);
                            size_t new_len = s_off + nlen + (cur_len - e_off);
                            char *nb = (char *)ak_malloc(new_len + 1);
                            if (s_off > 0) memcpy(nb, cur, s_off);
                            if (nlen > 0) memcpy(nb + s_off, ntxt, nlen);
                            if (cur_len > e_off) memcpy(nb + s_off + nlen, cur + e_off, cur_len - e_off);
                            nb[new_len] = '\0';
                            free(cur);
                            cur = nb;
                            free(ntxt);
                        } else {
                            free(cur);
                            cur = ntxt;
                        }
                    } else {
                        free(cur);
                        cur = ntxt;
                    }
                }
            }
        }
        p = skip_json_value(p);
        p = skip_json_ws(p);
        if (*p == ',') p = skip_json_ws(p + 1);
    }
    return cur;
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

static bool find_enclosing_call(const char *src, size_t line0, size_t utf16_col0,
                                char *out_fn, size_t fn_cap, size_t *out_param_idx) {
    size_t off = lsp_pos_to_byte_off(src, line0, utf16_col0);
    size_t slen = strlen(src);
    if (off > slen) off = slen;

    int depth = 0;
    size_t commas = 0;
    size_t open_paren = SIZE_MAX;
    for (size_t i = off; i > 0; i--) {
        char c = src[i - 1];
        if (c == ')' || c == ']' || c == '}') {
            depth++;
        } else if (c == '(' || c == '[' || c == '{') {
            if (depth == 0) {
                if (c == '(') {
                    open_paren = i - 1;
                    break;
                }
                return false;
            }
            depth--;
        } else if (c == ',' && depth == 0) {
            commas++;
        }
    }
    if (open_paren == SIZE_MAX) return false;

    size_t end = open_paren;
    while (end > 0 && (src[end - 1] == ' ' || src[end - 1] == '\t')) end--;
    size_t start = end;
    while (start > 0 && (unsigned char)src[start - 1] > ' ' &&
           strchr("()[]{},;+-*/%=!<>&|^~.:", src[start - 1]) == NULL) {
        start--;
    }
    if (start >= end) return false;
    size_t nlen = end - start;
    if (nlen >= fn_cap) nlen = fn_cap - 1;
    memcpy(out_fn, src + start, nlen);
    out_fn[nlen] = '\0';
    *out_param_idx = commas;
    return true;
}

int lsp_cmd(void) {
    g_ws_root[0] = '\0';
    g_cancelled_count = 0;
    memset(g_cancelled_ids, 0, sizeof(g_cancelled_ids));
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
                if (lsp_uri_to_path(ruri, dir, sizeof(dir))) {
                    char *rp = realpath(dir, NULL);
                    snprintf(g_ws_root, sizeof(g_ws_root), "%s", rp ? rp : dir);
                    free(rp);
                    lsp_index_workspace_dir(dir, 0);
                }
            } else if (find_json_field(body, "rootPath", rpath, sizeof(rpath)) && rpath[0]) {
                char *rp = realpath(rpath, NULL);
                snprintf(g_ws_root, sizeof(g_ws_root), "%s", rp ? rp : rpath);
                free(rp);
                lsp_index_workspace_dir(rpath, 0);
            }
            LspStrBuf resp;
            lsb_init(&resp, 1024);
            lsb_printf(&resp,
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"capabilities\":{"
                "\"positionEncoding\":\"utf-16\","
                "\"textDocumentSync\":{\"openClose\":true,\"change\":2,\"save\":{\"includeText\":true}},"
                "\"completionProvider\":{\"triggerCharacters\":[\".\",\":\"],\"resolveProvider\":true},"
                "\"hoverProvider\":true,"
                "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]},"
                "\"definitionProvider\":true,"
                "\"declarationProvider\":true,"
                "\"referencesProvider\":true,"
                "\"documentSymbolProvider\":true,"
                "\"workspaceSymbolProvider\":true,"
                "\"foldingRangeProvider\":true,"
                "\"renameProvider\":{\"prepareProvider\":true},"
                "\"codeActionProvider\":true,"
                "\"documentFormattingProvider\":true,"
                "\"semanticTokensProvider\":{\"legend\":{\"tokenTypes\":[\"keyword\",\"type\",\"function\",\"variable\",\"number\",\"string\",\"comment\",\"operator\"],\"tokenModifiers\":[]},\"full\":true}"
                "},\"serverInfo\":{\"name\":\"aksum-lsp\",\"version\":\"3.0.1\"}}}",
                has_id ? id_buf : "null");
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "$/cancelRequest") == 0) {
            const char *pptr = NULL;
            char cid[128] = "";
            if (json_obj_find_val_ptr(body, "params", &pptr, false) &&
                find_top_level_json_raw(pptr, "id", cid, sizeof(cid)) != NULL) {
                lsp_mark_cancelled(cid);
            }
        } else if (strcmp(method, "initialized") == 0 || strncmp(method, "$/", 2) == 0) {
            /* Notification: no response */
        } else if (strcmp(method, "exit") == 0) {
            running = false;
        } else if (has_id && strcmp(method, "shutdown") != 0 && lsp_consume_cancelled(id_buf)) {
            lsp_send_error(id_buf, -32800, "Request cancelled");
        } else if (strcmp(method, "shutdown") == 0) {
            LspStrBuf resp;
            lsb_init(&resp, 128);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "textDocument/didClose") == 0) {
            if (uri[0]) lsp_close_doc(uri);
        } else if (strcmp(method, "textDocument/didOpen") == 0) {
            const char *val = NULL;
            char *txt = (json_obj_find_val_ptr(body, "text", &val, true)) ? decode_json_string_alloc(val, 0) : NULL;
            if (uri[0] && txt) {
                lsp_set_doc(uri, txt);
                publish_diagnostics(uri, txt);
            }
            free(txt);
        } else if (strcmp(method, "textDocument/didChange") == 0) {
            if (uri[0]) {
                char *updated = apply_did_change_edits(lsp_get_doc(uri), body);
                lsp_set_doc(uri, updated);
                publish_diagnostics(uri, updated);
                free(updated);
            }
        } else if (strcmp(method, "textDocument/didSave") == 0) {
            if (uri[0]) {
                const char *val = NULL;
                if (json_obj_find_val_ptr(body, "text", &val, true) && *val == '"') {
                    char *txt = decode_json_string_alloc(val, 0);
                    if (txt) { lsp_set_doc(uri, txt); free(txt); }
                }
                const char *src = lsp_get_doc(uri);
                if (src) publish_diagnostics(uri, src);
            }
        } else if (strcmp(method, "textDocument/completion") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspSymVec syms; symvec_init(&syms);
            if (src) {
                DiagList diags; diag_list_init(&diags);
                TokenList toks = {0}; char *norm = NULL;
                if (lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                    ASTNode *prog = parser_parse(&toks, &diags);
                    if (prog) {
                        prog = lsp_merge_imports(uri, prog, NULL, NULL, NULL);
                        SemanticContext sctx = {0};
                        semantic_analyze(prog, &sctx, &diags);
                        collect_doc_symbols(prog, NULL, 0, &syms);
                        semantic_context_free(&sctx);
                    }
                    ast_free(prog);
                    /* Also expose identifier tokens from active buffer even when partial syntax fails */
                    for (size_t ti = 0; ti < toks.count; ti++) {
                        if (toks.items[ti].type != TOKEN_IDENTIFIER || !toks.items[ti].lexeme || !toks.items[ti].lexeme[0]) continue;
                        const char *iname = toks.items[ti].lexeme;
                        bool dup = false;
                        for (size_t si = 0; si < syms.count; si++) {
                            if (strcmp(syms.items[si].name, iname) == 0) { dup = true; break; }
                        }
                        if (!dup) {
                            LspSymbolInfo *dst = symvec_add(&syms);
                            dst->name = ak_strdup(iname);
                            dst->kind = ak_strdup("var");
                            dst->detail = ak_strdup("identifier");
                            dst->line = toks.items[ti].line;
                            dst->col = toks.items[ti].column;
                            dst->len_u16 = lsp_utf16_str_len(iname);
                        }
                    }
                }
                token_list_free(&toks); free(norm); diag_list_free(&diags);
            }
            for (size_t di = 0; di < g_doc_count; di++) {
                const char *dsrc = g_docs[di].text;
                if (!dsrc || (src && strcmp(g_docs[di].uri, uri) == 0)) continue;
                DiagList dd; diag_list_init(&dd);
                TokenList dt = {0}; char *dn = NULL;
                if (lexer_tokenize(dsrc, strlen(dsrc), &dt, &dd, &dn)) {
                    ASTNode *dp = parser_parse(&dt, &dd);
                    if (dp) {
                        LspSymVec wsyms; symvec_init(&wsyms);
                        collect_doc_symbols(dp, NULL, 0, &wsyms);
                        for (size_t wi = 0; wi < wsyms.count; wi++) {
                            if (strcmp(wsyms.items[wi].kind, "param") == 0 ||
                                strcmp(wsyms.items[wi].kind, "var") == 0) continue;
                            bool dup = false;
                            for (size_t si = 0; si < syms.count; si++) {
                                if (strcmp(syms.items[si].name, wsyms.items[wi].name) == 0) { dup = true; break; }
                            }
                            if (!dup) {
                                LspSymbolInfo *dst = symvec_add(&syms);
                                dst->name = ak_strdup(wsyms.items[wi].name);
                                dst->kind = ak_strdup(wsyms.items[wi].kind);
                                dst->detail = ak_strdup(wsyms.items[wi].detail);
                                dst->line = wsyms.items[wi].line;
                                dst->col = wsyms.items[wi].col;
                                dst->len_u16 = wsyms.items[wi].len_u16;
                            }
                        }
                        symvec_free(&wsyms);
                        ast_free(dp);
                    }
                }
                token_list_free(&dt); free(dn); diag_list_free(&dd);
            }
            LspStrBuf resp;
            lsb_init(&resp, 4096);
            lsb_printf(&resp,
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":["
                "{\"label\":\"func\",\"kind\":14,\"detail\":\"function declaration\"},"
                "{\"label\":\"fn\",\"kind\":14,\"detail\":\"function declaration (alias)\"},"
                "{\"label\":\"ተግባር\",\"kind\":14,\"detail\":\"Ge'ez keyword: func / fn\"},"
                "{\"label\":\"main\",\"kind\":3,\"detail\":\"program entry point\"},"
                "{\"label\":\"ዋና\",\"kind\":3,\"detail\":\"Ge'ez entry point: main\"},"
                "{\"label\":\"var\",\"kind\":14,\"detail\":\"mutable variable\"},"
                "{\"label\":\"let\",\"kind\":14,\"detail\":\"mutable variable (alias)\"},"
                "{\"label\":\"ለውጥ\",\"kind\":14,\"detail\":\"Ge'ez keyword: var / let\"},"
                "{\"label\":\"const\",\"kind\":14,\"detail\":\"immutable constant\"},"
                "{\"label\":\"ቋሚ\",\"kind\":14,\"detail\":\"Ge'ez keyword: const\"},"
                "{\"label\":\"if\",\"kind\":14,\"detail\":\"conditional branch\"},"
                "{\"label\":\"ከሆነ\",\"kind\":14,\"detail\":\"Ge'ez keyword: if\"},"
                "{\"label\":\"else\",\"kind\":14,\"detail\":\"alternative branch\"},"
                "{\"label\":\"ሌላ\",\"kind\":14,\"detail\":\"Ge'ez keyword: else\"},"
                "{\"label\":\"while\",\"kind\":14,\"detail\":\"condition loop\"},"
                "{\"label\":\"እስከ\",\"kind\":14,\"detail\":\"Ge'ez keyword: while\"},"
                "{\"label\":\"for\",\"kind\":14,\"detail\":\"for / range loop\"},"
                "{\"label\":\"ለ\",\"kind\":14,\"detail\":\"Ge'ez keyword: for\"},"
                "{\"label\":\"in\",\"kind\":14,\"detail\":\"range / collection membership\"},"
                "{\"label\":\"ውስጥ\",\"kind\":14,\"detail\":\"Ge'ez keyword: in\"},"
                "{\"label\":\"struct\",\"kind\":14,\"detail\":\"struct declaration\"},"
                "{\"label\":\"መዋቅር\",\"kind\":14,\"detail\":\"Ge'ez keyword: struct\"},"
                "{\"label\":\"import\",\"kind\":14,\"detail\":\"module import\"},"
                "{\"label\":\"ጨምር\",\"kind\":14,\"detail\":\"Ge'ez keyword: import\"},"
                "{\"label\":\"return\",\"kind\":14,\"detail\":\"return from function\"},"
                "{\"label\":\"ተመለስ\",\"kind\":14,\"detail\":\"Ge'ez keyword: return\"},"
                "{\"label\":\"print\",\"kind\":3,\"detail\":\"print output\"},"
                "{\"label\":\"println\",\"kind\":3,\"detail\":\"print output with newline\"},"
                "{\"label\":\"አትም\",\"kind\":3,\"detail\":\"Ge'ez builtin: print / println\"},"
                "{\"label\":\"true\",\"kind\":14,\"detail\":\"boolean literal true\"},"
                "{\"label\":\"እውነት\",\"kind\":14,\"detail\":\"Ge'ez literal: true\"},"
                "{\"label\":\"false\",\"kind\":14,\"detail\":\"boolean literal false\"},"
                "{\"label\":\"ሐሰት\",\"kind\":14,\"detail\":\"Ge'ez literal: false\"},"
                "{\"label\":\"enum\",\"kind\":14},{\"label\":\"መረጃ\",\"kind\":14,\"detail\":\"Ge'ez keyword: enum\"},"
                "{\"label\":\"break\",\"kind\":14},{\"label\":\"ሰብስብ\",\"kind\":14,\"detail\":\"Ge'ez keyword: break\"},"
                "{\"label\":\"continue\",\"kind\":14},{\"label\":\"ቀጥል\",\"kind\":14,\"detail\":\"Ge'ez keyword: continue\"},"
                "{\"label\":\"switch\",\"kind\":14},{\"label\":\"ወደ\",\"kind\":14,\"detail\":\"Ge'ez keyword: switch\"},"
                "{\"label\":\"case\",\"kind\":14},{\"label\":\"ጉዳይ\",\"kind\":14,\"detail\":\"Ge'ez keyword: case\"},"
                "{\"label\":\"default\",\"kind\":14},{\"label\":\"ነባሪ\",\"kind\":14,\"detail\":\"Ge'ez keyword: default\"},"
                "{\"label\":\"defer\",\"kind\":14},{\"label\":\"አስተናግድ\",\"kind\":14,\"detail\":\"Ge'ez keyword: defer\"},"
                "{\"label\":\"void\",\"kind\":14},{\"label\":\"ባዶ\",\"kind\":14,\"detail\":\"Ge'ez keyword: void\"},"
                "{\"label\":\"trait\",\"kind\":14},{\"label\":\"impl\",\"kind\":14},"
                "{\"label\":\"match\",\"kind\":14},{\"label\":\"unsafe\",\"kind\":14},"
                "{\"label\":\"async\",\"kind\":14},{\"label\":\"await\",\"kind\":14},"
                "{\"label\":\"ጠብቅ\",\"kind\":14,\"detail\":\"Ge'ez keyword: await\"},"
                "{\"label\":\"Future\",\"kind\":7}",
                has_id ? id_buf : "null");
            for (size_t i = 0; i < syms.count; i++) {
                int k = strcmp(syms.items[i].kind, "func") == 0 ? 3 :
                        strcmp(syms.items[i].kind, "struct") == 0 ? 22 :
                        strcmp(syms.items[i].kind, "enum") == 0 ? 13 :
                        strcmp(syms.items[i].kind, "trait") == 0 ? 8 : 6;
                lsb_append(&resp, ",{\"label\":");
                lsb_append_json_str(&resp, syms.items[i].name);
                lsb_printf(&resp, ",\"kind\":%d,\"detail\":", k);
                lsb_append_json_str(&resp, syms.items[i].detail);
                lsb_append_n(&resp, "}", 1);
            }
            lsb_append(&resp, "]}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
            symvec_free(&syms);
        } else if (strcmp(method, "completionItem/resolve") == 0) {
            char label[256] = "", kind_s[32] = "14", detail[512] = "";
            find_json_field(body, "label", label, sizeof(label));
            find_json_field(body, "kind", kind_s, sizeof(kind_s));
            find_json_field(body, "detail", detail, sizeof(detail));
            const char *doc = "AKSUM language symbol.";
            if (strcmp(label, "func") == 0 || strcmp(label, "fn") == 0 || strcmp(label, "ተግባር") == 0) {
                doc = "Declare an AKSUM function (`ተግባር` / `func` / `fn`).";
            } else if (strcmp(label, "main") == 0 || strcmp(label, "ዋና") == 0) {
                doc = "Program entry-point function (`ዋና` / `main`).";
            } else if (strcmp(label, "var") == 0 || strcmp(label, "let") == 0 || strcmp(label, "ለውጥ") == 0) {
                doc = "Declare a mutable variable (`ለውጥ` / `var` / `let`).";
            } else if (strcmp(label, "const") == 0 || strcmp(label, "ቋሚ") == 0) {
                doc = "Declare an immutable constant (`ቋሚ` / `const`).";
            } else if (strcmp(label, "if") == 0 || strcmp(label, "ከሆነ") == 0) {
                doc = "Conditional branch (`ከሆነ` / `if`).";
            } else if (strcmp(label, "else") == 0 || strcmp(label, "ሌላ") == 0) {
                doc = "Alternative conditional branch (`ሌላ` / `else`).";
            } else if (strcmp(label, "while") == 0 || strcmp(label, "እስከ") == 0) {
                doc = "Condition-controlled loop (`እስከ` / `while`).";
            } else if (strcmp(label, "for") == 0 || strcmp(label, "ለ") == 0) {
                doc = "Loop construct (`ለ` / `for`).";
            } else if (strcmp(label, "in") == 0 || strcmp(label, "ውስጥ") == 0) {
                doc = "Range or collection iteration operator (`ውስጥ` / `in`).";
            } else if (strcmp(label, "struct") == 0 || strcmp(label, "መዋቅር") == 0) {
                doc = "Declare a composite struct type (`መዋቅር` / `struct`).";
            } else if (strcmp(label, "import") == 0 || strcmp(label, "ጨምር") == 0) {
                doc = "Import an AKSUM module (`ጨምር` / `import`).";
            } else if (strcmp(label, "return") == 0 || strcmp(label, "ተመለስ") == 0) {
                doc = "Return a value from the current function (`ተመለስ` / `return`).";
            } else if (strcmp(label, "print") == 0 || strcmp(label, "println") == 0 || strcmp(label, "አትም") == 0) {
                doc = "Print formatted values to standard output (`አትም` / `print` / `println`).";
            } else if (strcmp(label, "true") == 0 || strcmp(label, "እውነት") == 0) {
                doc = "Boolean true literal (`እውነት` / `true`).";
            } else if (strcmp(label, "false") == 0 || strcmp(label, "ሐሰት") == 0) {
                doc = "Boolean false literal (`ሐሰት` / `false`).";
            } else if (strcmp(label, "async") == 0 || strcmp(label, "await") == 0 || strcmp(label, "ጠብቅ") == 0) {
                doc = "Asynchronous coroutine / Future suspension primitive.";
            }
            LspStrBuf resp;
            lsb_init(&resp, 512);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"label\":", has_id ? id_buf : "null");
            lsb_append_json_str(&resp, label);
            lsb_printf(&resp, ",\"kind\":%s,\"detail\":", kind_s[0] ? kind_s : "14");
            lsb_append_json_str(&resp, detail);
            lsb_append(&resp, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
            lsb_append_json_str(&resp, doc);
            lsb_append(&resp, "}}}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "textDocument/prepareRename") == 0) {
            size_t line0 = 0, col0 = 0;
            bool has_pos = find_json_position(body, &line0, &col0);
            if (!uri[0] || !has_pos) {
                if (has_id) lsp_send_error(id_buf, -32602, "Invalid params: missing textDocument.uri or position");
                free(body);
                continue;
            }
            const char *src = lsp_get_doc(uri);
            LspStrBuf resp; lsb_init(&resp, 256);
            bool ok_ren = false;
            if (src) {
                DiagList diags; diag_list_init(&diags);
                TokenList toks = {0}; char *norm = NULL;
                if (lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                    const char *ref_src = norm ? norm : src;
                    const Token *tok = find_token_at_pos(ref_src, &toks, line0, col0);
                    if (tok && tok->type == TOKEN_IDENTIFIER && tok->lexeme && tok->lexeme[0]) {
                        size_t tl = tok->line > 0 ? tok->line - 1 : 0;
                        size_t tc = lsp_col1_to_utf16(ref_src, tok->line, tok->column);
                        size_t tlen = lsp_utf16_str_len(tok->lexeme);
                        lsb_printf(&resp,
                            "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"range\":"
                            "{\"start\":{\"line\":%zu,\"character\":%zu},"
                            "\"end\":{\"line\":%zu,\"character\":%zu}},\"placeholder\":",
                            has_id ? id_buf : "null", tl, tc, tl, tc + tlen);
                        lsb_append_json_str(&resp, tok->lexeme);
                        lsb_append(&resp, "}}");
                        ok_ren = true;
                    }
                }
                token_list_free(&toks); free(norm); diag_list_free(&diags);
            }
            if (!ok_ren) {
                lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
            }
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "textDocument/hover") == 0 ||
                   strcmp(method, "textDocument/definition") == 0 ||
                   strcmp(method, "textDocument/declaration") == 0 ||
                   strcmp(method, "textDocument/references") == 0 ||
                   strcmp(method, "textDocument/rename") == 0) {
            size_t line0 = 0, col0 = 0;
            bool has_pos = find_json_position(body, &line0, &col0);
            if (!uri[0] || !has_pos) {
                if (has_id) lsp_send_error(id_buf, -32602, "Invalid params: missing textDocument.uri or position");
                free(body);
                continue;
            }
            const char *src = lsp_get_doc(uri);
            char sym_name[256] = "";
            TokenType tok_type = TOKEN_ERROR;
            int64_t tok_int_val = 0;
            TokenList toks = {0};
            char *norm = NULL;
            ASTNode *prog = NULL;
            char **imp_uris = NULL;
            size_t imp_uri_count = 0;
            DiagList diags; diag_list_init(&diags);
            if (src && lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                const char *ref_src = norm ? norm : src;
                const Token *tok = find_token_at_pos(ref_src, &toks, line0, col0);
                if (tok && tok->lexeme) {
                    snprintf(sym_name, sizeof(sym_name), "%s", tok->lexeme);
                    tok_type = tok->type;
                    tok_int_val = tok->int_value;
                }
                prog = parser_parse(&toks, &diags);
                if (prog && strcmp(method, "textDocument/definition") != 0 &&
                    strcmp(method, "textDocument/declaration") != 0) {
                    prog = lsp_merge_imports(uri, prog, NULL, NULL, NULL);
                } else if (prog) {
                    /* Keep root_prog unmerged for accurate local definition range; extract resolved import URIs */
                    ASTNode *tmp = parser_parse(&toks, &diags);
                    if (tmp) {
                        tmp = lsp_merge_imports(uri, tmp, NULL, &imp_uris, &imp_uri_count);
                        ast_free(tmp);
                    }
                }
                if (prog) {
                    SemanticContext sctx = {0};
                    semantic_analyze(prog, &sctx, &diags);
                    semantic_context_free(&sctx);
                }
            }

            if (strcmp(method, "textDocument/hover") == 0) {
                LspSymVec syms; symvec_init(&syms);
                if (prog && sym_name[0]) collect_doc_symbols(prog, sym_name, line0 + 1, &syms);
                LspStrBuf resp;
                lsb_init(&resp, 512);
                if (syms.count > 0) {
                    LspStrBuf md; lsb_init(&md, 256);
                    lsb_printf(&md, "```aksum\n%s\n```", syms.items[0].detail);
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":",
                               has_id ? id_buf : "null");
                    lsb_append_json_str(&resp, md.data);
                    lsb_append(&resp, "}}}");
                    lsb_free(&md);
                } else if (sym_name[0]) {
                    const char *kw_doc = NULL;
                    if (strcmp(sym_name, "func") == 0 || strcmp(sym_name, "fn") == 0 || strcmp(sym_name, "ተግባር") == 0) {
                        kw_doc = "`ተግባር` / `func` / `fn` — Declare a function.";
                    } else if (strcmp(sym_name, "main") == 0 || strcmp(sym_name, "ዋና") == 0) {
                        kw_doc = "`ዋና` / `main` — Program entry-point function.";
                    } else if (strcmp(sym_name, "var") == 0 || strcmp(sym_name, "let") == 0 || strcmp(sym_name, "ለውጥ") == 0) {
                        kw_doc = "`ለውጥ` / `var` / `let` — Declare a mutable variable.";
                    } else if (strcmp(sym_name, "const") == 0 || strcmp(sym_name, "ቋሚ") == 0) {
                        kw_doc = "`ቋሚ` / `const` — Declare an immutable constant.";
                    } else if (strcmp(sym_name, "if") == 0 || strcmp(sym_name, "ከሆነ") == 0) {
                        kw_doc = "`ከሆነ` / `if` — Conditional branch statement.";
                    } else if (strcmp(sym_name, "else") == 0 || strcmp(sym_name, "ሌላ") == 0) {
                        kw_doc = "`ሌላ` / `else` — Alternative branch of a conditional.";
                    } else if (strcmp(sym_name, "while") == 0 || strcmp(sym_name, "እስከ") == 0) {
                        kw_doc = "`እስከ` / `while` — Condition-controlled loop.";
                    } else if (strcmp(sym_name, "for") == 0 || strcmp(sym_name, "ለ") == 0) {
                        kw_doc = "`ለ` / `for` — Loop statement (C-style or `ውስጥ` / `in` range loop).";
                    } else if (strcmp(sym_name, "in") == 0 || strcmp(sym_name, "ውስጥ") == 0) {
                        kw_doc = "`ውስጥ` / `in` — Iteration membership / range operator.";
                    } else if (strcmp(sym_name, "struct") == 0 || strcmp(sym_name, "መዋቅር") == 0) {
                        kw_doc = "`መዋቅር` / `struct` — Declare a composite data structure.";
                    } else if (strcmp(sym_name, "import") == 0 || strcmp(sym_name, "ጨምር") == 0) {
                        kw_doc = "`ጨምር` / `import` — Import an external or local AKSUM module.";
                    } else if (strcmp(sym_name, "return") == 0 || strcmp(sym_name, "ተመለስ") == 0) {
                        kw_doc = "`ተመለስ` / `return` — Return from the enclosing function.";
                    } else if (strcmp(sym_name, "print") == 0 || strcmp(sym_name, "println") == 0 || strcmp(sym_name, "አትም") == 0) {
                        kw_doc = "`አትም` / `print` / `println` — Builtin output routine.";
                    } else if (strcmp(sym_name, "true") == 0 || strcmp(sym_name, "እውነት") == 0) {
                        kw_doc = "`እውነት` / `true` — Boolean true literal (`bool`).";
                    } else if (strcmp(sym_name, "false") == 0 || strcmp(sym_name, "ሐሰት") == 0) {
                        kw_doc = "`ሐሰት` / `false` — Boolean false literal (`bool`).";
                    } else if (strcmp(sym_name, "enum") == 0 || strcmp(sym_name, "መረጃ") == 0) {
                        kw_doc = "`መረጃ` / `enum` — Declare an enumeration type.";
                    } else if (strcmp(sym_name, "break") == 0 || strcmp(sym_name, "ሰብስብ") == 0) {
                        kw_doc = "`ሰብስብ` / `break` — Exit the innermost loop.";
                    } else if (strcmp(sym_name, "continue") == 0 || strcmp(sym_name, "ቀጥል") == 0) {
                        kw_doc = "`ቀጥል` / `continue` — Skip to the next loop iteration.";
                    } else if (strcmp(sym_name, "switch") == 0 || strcmp(sym_name, "ወደ") == 0) {
                        kw_doc = "`ወደ` / `switch` — Multi-branch value dispatch.";
                    } else if (strcmp(sym_name, "case") == 0 || strcmp(sym_name, "ጉዳይ") == 0) {
                        kw_doc = "`ጉዳይ` / `case` — Switch branch arm.";
                    } else if (strcmp(sym_name, "default") == 0 || strcmp(sym_name, "ነባሪ") == 0) {
                        kw_doc = "`ነባሪ` / `default` — Default switch fallback arm.";
                    } else if (strcmp(sym_name, "defer") == 0 || strcmp(sym_name, "አስተናግድ") == 0) {
                        kw_doc = "`አስተናግድ` / `defer` — Run statement on scope exit (LIFO).";
                    } else if (strcmp(sym_name, "void") == 0 || strcmp(sym_name, "ባዶ") == 0) {
                        kw_doc = "`ባዶ` / `void` — Empty return type.";
                    }
                    LspStrBuf md; lsb_init(&md, 192);
                    if (kw_doc) {
                        lsb_append(&md, kw_doc);
                    } else if (tok_type == TOKEN_INTEGER && (unsigned char)sym_name[0] >= 0x80) {
                        lsb_printf(&md, "```aksum\n%s = %lld (Ethiopic integer literal)\n```",
                                   sym_name, (long long)tok_int_val);
                    } else {
                        lsb_printf(&md, "`%s` (AKSUM 3.0.1 symbol)", sym_name);
                    }
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":",
                               has_id ? id_buf : "null");
                    lsb_append_json_str(&resp, md.data);
                    lsb_append(&resp, "}}}");
                    lsb_free(&md);
                } else {
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
                }
                lsp_send_buf(&resp);
                lsb_free(&resp);
                symvec_free(&syms);
            } else if (strcmp(method, "textDocument/definition") == 0 ||
                       strcmp(method, "textDocument/declaration") == 0) {
                LspSymVec syms; symvec_init(&syms);
                if (prog && sym_name[0]) collect_doc_symbols(prog, sym_name, line0 + 1, &syms);
                char def_uri_buf[4120] = "";
                snprintf(def_uri_buf, sizeof(def_uri_buf), "%s", uri);
                char *def_disk_alloc = NULL;
                const char *def_src = norm ? norm : src;
                if (syms.count == 0 && sym_name[0]) {
                    for (size_t ii = 0; ii < imp_uri_count && syms.count == 0; ii++) {
                        char ipath[2048];
                        if (!lsp_uri_to_path(imp_uris[ii], ipath, sizeof(ipath))) continue;
                        char *dalloc = NULL;
                        const char *isrc = lsp_get_doc_or_disk(ipath, &dalloc);
                        if (!isrc) continue;
                        DiagList d2; diag_list_init(&d2);
                        TokenList t2 = {0}; char *n2 = NULL;
                        if (lexer_tokenize(isrc, strlen(isrc), &t2, &d2, &n2)) {
                            ASTNode *p2 = parser_parse(&t2, &d2);
                            if (p2) {
                                collect_doc_symbols(p2, sym_name, 0, &syms);
                                if (syms.count > 0) {
                                    snprintf(def_uri_buf, sizeof(def_uri_buf), "%s", imp_uris[ii]);
                                    def_disk_alloc = dalloc ? dalloc : ak_strdup(isrc);
                                    dalloc = NULL;
                                    def_src = def_disk_alloc;
                                }
                                ast_free(p2);
                            }
                        }
                        free(dalloc);
                        token_list_free(&t2); free(n2); diag_list_free(&d2);
                    }
                }
                if (syms.count == 0 && sym_name[0]) {
                    for (size_t di = 0; di < g_doc_count && syms.count == 0; di++) {
                        if (strcmp(g_docs[di].uri, uri) == 0 || !g_docs[di].text) continue;
                        DiagList d2; diag_list_init(&d2);
                        TokenList t2 = {0}; char *n2 = NULL;
                        if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &t2, &d2, &n2)) {
                            ASTNode *p2 = parser_parse(&t2, &d2);
                            if (p2) {
                                collect_doc_symbols(p2, sym_name, 0, &syms);
                                if (syms.count > 0) {
                                    snprintf(def_uri_buf, sizeof(def_uri_buf), "%s", g_docs[di].uri);
                                    def_src = g_docs[di].text;
                                }
                                ast_free(p2);
                            }
                        }
                        token_list_free(&t2); free(n2); diag_list_free(&d2);
                    }
                }
                LspStrBuf resp;
                lsb_init(&resp, 512);
                if (syms.count > 0) {
                    size_t dl = syms.items[0].line > 0 ? syms.items[0].line - 1 : 0;
                    size_t dc = lsp_col1_to_utf16(def_src, syms.items[0].line, syms.items[0].col);
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"uri\":", has_id ? id_buf : "null");
                    lsb_append_json_str(&resp, def_uri_buf);
                    lsb_printf(&resp, ",\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}}}}",
                               dl, dc, dl, dc + syms.items[0].len_u16);
                } else {
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
                }
                lsp_send_buf(&resp);
                lsb_free(&resp);
                free(def_disk_alloc);
                symvec_free(&syms);
            } else if (strcmp(method, "textDocument/references") == 0) {
                LspStrBuf resp;
                lsb_init(&resp, 1024);
                lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
                bool first = true;
                if (sym_name[0]) {
                    size_t slen_u16 = lsp_utf16_str_len(sym_name);
                    for (size_t di = 0; di < g_doc_count; di++) {
                        if (!g_docs[di].text) continue;
                        TokenList dt = {0}; char *dn = NULL; DiagList dd; diag_list_init(&dd);
                        if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &dt, &dd, &dn)) {
                            const char *ds = dn ? dn : g_docs[di].text;
                            for (size_t i = 0; i < dt.count; i++) {
                                const Token *t = &dt.items[i];
                                if (t->type == TOKEN_IDENTIFIER && t->lexeme && strcmp(t->lexeme, sym_name) == 0) {
                                    size_t tl = t->line > 0 ? t->line - 1 : 0;
                                    size_t tc = lsp_col1_to_utf16(ds, t->line, t->column);
                                    lsb_printf(&resp, "%s{\"uri\":", first ? "" : ",");
                                    lsb_append_json_str(&resp, g_docs[di].uri);
                                    lsb_printf(&resp, ",\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                               "\"end\":{\"line\":%zu,\"character\":%zu}}}",
                                               tl, tc, tl, tc + slen_u16);
                                    first = false;
                                }
                            }
                        }
                        token_list_free(&dt); free(dn); diag_list_free(&dd);
                    }
                }
                lsb_append(&resp, "]}");
                lsp_send_buf(&resp);
                lsb_free(&resp);
            } else { /* textDocument/rename */
                char new_name[256] = "";
                find_json_field(body, "newName", new_name, sizeof(new_name));
                if (!new_name[0]) {
                    lsp_send_error(id_buf, -32602, "Invalid params: missing newName");
                } else {
                    LspStrBuf resp;
                    lsb_init(&resp, 1024);
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"changes\":{",
                               has_id ? id_buf : "null");
                    bool first_doc = true;
                    if (sym_name[0]) {
                        size_t slen_u16 = lsp_utf16_str_len(sym_name);
                        for (size_t di = 0; di < g_doc_count; di++) {
                            if (!g_docs[di].text) continue;
                            TokenList dt = {0}; char *dn = NULL; DiagList dd; diag_list_init(&dd);
                            if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &dt, &dd, &dn)) {
                                const char *ds = dn ? dn : g_docs[di].text;
                                bool any = false;
                                for (size_t i = 0; i < dt.count; i++) {
                                    if (dt.items[i].type == TOKEN_IDENTIFIER && dt.items[i].lexeme &&
                                        strcmp(dt.items[i].lexeme, sym_name) == 0) { any = true; break; }
                                }
                                if (any) {
                                    lsb_append(&resp, first_doc ? "" : ",");
                                    lsb_append_json_str(&resp, g_docs[di].uri);
                                    lsb_append_n(&resp, ":[", 2);
                                    first_doc = false;
                                    bool first_ed = true;
                                    for (size_t i = 0; i < dt.count; i++) {
                                        const Token *t = &dt.items[i];
                                        if (t->type == TOKEN_IDENTIFIER && t->lexeme && strcmp(t->lexeme, sym_name) == 0) {
                                            size_t tl = t->line > 0 ? t->line - 1 : 0;
                                            size_t tc = lsp_col1_to_utf16(ds, t->line, t->column);
                                            lsb_printf(&resp,
                                                "%s{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                                "\"end\":{\"line\":%zu,\"character\":%zu}},\"newText\":",
                                                first_ed ? "" : ",", tl, tc, tl, tc + slen_u16);
                                            lsb_append_json_str(&resp, new_name);
                                            lsb_append_n(&resp, "}", 1);
                                            first_ed = false;
                                        }
                                    }
                                    lsb_append_n(&resp, "]", 1);
                                }
                            }
                            token_list_free(&dt); free(dn); diag_list_free(&dd);
                        }
                    }
                    lsb_append(&resp, "}}}");
                    lsp_send_buf(&resp);
                    lsb_free(&resp);
                }
            }

            for (size_t ii = 0; ii < imp_uri_count; ii++) free(imp_uris[ii]);
            free(imp_uris);
            ast_free(prog);
            token_list_free(&toks);
            free(norm);
            diag_list_free(&diags);
        } else if (strcmp(method, "textDocument/signatureHelp") == 0) {
            size_t line0 = 0, col0 = 0;
            bool has_pos = find_json_position(body, &line0, &col0);
            if (!uri[0] || !has_pos) {
                if (has_id) lsp_send_error(id_buf, -32602, "Invalid params: missing textDocument.uri or position");
                free(body);
                continue;
            }
            const char *src = lsp_get_doc(uri);
            char callee[256] = "";
            size_t active_param = 0;
            LspSymVec matches; symvec_init(&matches);
            if (src && find_enclosing_call(src, line0, col0, callee, sizeof(callee), &active_param)) {
                DiagList dd; diag_list_init(&dd);
                TokenList dt = {0}; char *dn = NULL;
                if (lexer_tokenize(src, strlen(src), &dt, &dd, &dn)) {
                    ASTNode *dp = parser_parse(&dt, &dd);
                    if (dp) {
                        dp = lsp_merge_imports(uri, dp, NULL, NULL, NULL);
                        collect_doc_symbols(dp, callee, 0, &matches);
                        ast_free(dp);
                    }
                }
                token_list_free(&dt); free(dn); diag_list_free(&dd);
                if (matches.count == 0) {
                    for (size_t di = 0; di < g_doc_count && matches.count == 0; di++) {
                        if (strcmp(g_docs[di].uri, uri) == 0 || !g_docs[di].text) continue;
                        DiagList d2; diag_list_init(&d2);
                        TokenList t2 = {0}; char *n2 = NULL;
                        if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &t2, &d2, &n2)) {
                            ASTNode *p2 = parser_parse(&t2, &d2);
                            if (p2) { collect_doc_symbols(p2, callee, 0, &matches); ast_free(p2); }
                        }
                        token_list_free(&t2); free(n2); diag_list_free(&d2);
                    }
                }
            }
            LspStrBuf resp;
            lsb_init(&resp, 512);
            const LspSymbolInfo *fn_sym = NULL;
            for (size_t i = 0; i < matches.count; i++) {
                if (strcmp(matches.items[i].kind, "func") == 0) { fn_sym = &matches.items[i]; break; }
            }
            if (fn_sym) {
                lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"signatures\":[{\"label\":",
                           has_id ? id_buf : "null");
                lsb_append_json_str(&resp, fn_sym->detail);
                lsb_append(&resp, ",\"parameters\":[");
                for (size_t p = 0; p < fn_sym->param_count; p++) {
                    lsb_append(&resp, p > 0 ? ",{\"label\":" : "{\"label\":");
                    lsb_append_json_str(&resp, fn_sym->params[p]);
                    lsb_append_n(&resp, "}", 1);
                }
                size_t clamped = fn_sym->param_count > 0 && active_param >= fn_sym->param_count
                                 ? fn_sym->param_count - 1 : active_param;
                lsb_printf(&resp, "]}],\"activeSignature\":0,\"activeParameter\":%zu}}", clamped);
            } else {
                lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"signatures\":[]}}",
                           has_id ? id_buf : "null");
            }
            lsp_send_buf(&resp);
            lsb_free(&resp);
            symvec_free(&matches);
        } else if (strcmp(method, "textDocument/foldingRange") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspStrBuf resp;
            lsb_init(&resp, 512);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
            bool first = true;
            if (src) {
                TokenList toks = {0}; char *norm = NULL; DiagList diags; diag_list_init(&diags);
                if (lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                    size_t stack[512];
                    size_t sp = 0;
                    for (size_t i = 0; i < toks.count; i++) {
                        if (toks.items[i].type == TOKEN_LBRACE && sp < 512) {
                            stack[sp++] = toks.items[i].line > 0 ? toks.items[i].line - 1 : 0;
                        } else if (toks.items[i].type == TOKEN_RBRACE && sp > 0) {
                            size_t sl = stack[--sp];
                            size_t el = toks.items[i].line > 0 ? toks.items[i].line - 1 : 0;
                            if (el > sl) {
                                lsb_printf(&resp, "%s{\"startLine\":%zu,\"endLine\":%zu,\"kind\":\"region\"}",
                                           first ? "" : ",", sl, el);
                                first = false;
                            }
                        }
                    }
                }
                token_list_free(&toks); free(norm); diag_list_free(&diags);
            }
            lsb_append(&resp, "]}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspSymVec syms; symvec_init(&syms);
            char *norm = NULL;
            if (src) {
                DiagList diags; diag_list_init(&diags);
                TokenList toks = {0};
                if (lexer_tokenize(src, strlen(src), &toks, &diags, &norm)) {
                    ASTNode *prog = parser_parse(&toks, &diags);
                    if (prog) {
                        SemanticContext sctx = {0};
                        semantic_analyze(prog, &sctx, &diags);
                        collect_doc_symbols(prog, NULL, 0, &syms);
                        semantic_context_free(&sctx);
                    }
                    ast_free(prog);
                }
                token_list_free(&toks); diag_list_free(&diags);
            }
            const char *ref_src = norm ? norm : src;
            LspStrBuf resp;
            lsb_init(&resp, 512);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
            for (size_t i = 0; i < syms.count; i++) {
                int sk = strcmp(syms.items[i].kind, "func") == 0 ? 12 :
                         strcmp(syms.items[i].kind, "struct") == 0 ? 23 :
                         strcmp(syms.items[i].kind, "enum") == 0 ? 10 :
                         strcmp(syms.items[i].kind, "trait") == 0 ? 11 :
                         strcmp(syms.items[i].kind, "method") == 0 ? 6 : 13;
                size_t l0 = syms.items[i].line > 0 ? syms.items[i].line - 1 : 0;
                size_t c0 = lsp_col1_to_utf16(ref_src, syms.items[i].line, syms.items[i].col);
                lsb_append(&resp, i > 0 ? ",{\"name\":" : "{\"name\":");
                lsb_append_json_str(&resp, syms.items[i].name);
                lsb_append(&resp, ",\"detail\":");
                lsb_append_json_str(&resp, syms.items[i].detail);
                lsb_printf(&resp,
                    ",\"kind\":%d,"
                    "\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}},"
                    "\"selectionRange\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}}}",
                    sk, l0, c0, l0, c0 + syms.items[i].len_u16, l0, c0, l0, c0 + syms.items[i].len_u16);
            }
            lsb_append(&resp, "]}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
            free(norm);
            symvec_free(&syms);
        } else if (strcmp(method, "textDocument/semanticTokens/full") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            TokenList toks = {0};
            char *norm = NULL;
            DiagList diags; diag_list_init(&diags);
            if (src) lexer_tokenize(src, strlen(src), &toks, &diags, &norm);
            const char *ref_src = norm ? norm : src;
            LspStrBuf resp;
            lsb_init(&resp, 512 + toks.count * 16);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"data\":[", has_id ? id_buf : "null");
            size_t prev_line = 0, prev_col = 0;
            bool first = true;
            for (size_t i = 0; i < toks.count; i++) {
                const Token *t = &toks.items[i];
                if (t->type == TOKEN_EOF) continue;
                int st = semantic_token_type(t);
                if (st < 0) continue;
                size_t l0 = t->line > 0 ? t->line - 1 : 0;
                size_t c0 = lsp_col1_to_utf16(ref_src, t->line, t->column);
                size_t dl = l0 >= prev_line ? (l0 - prev_line) : 0;
                size_t dc = (dl == 0) ? (c0 >= prev_col ? c0 - prev_col : 0) : c0;
                size_t len = lsp_utf16_str_len(t->lexeme);
                if (len == 0) len = 1;
                lsb_printf(&resp, "%s%zu,%zu,%zu,%d,0", first ? "" : ",", dl, dc, len, st);
                first = false;
                prev_line = l0;
                prev_col = c0;
            }
            lsb_append(&resp, "]}}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
            token_list_free(&toks);
            free(norm);
            diag_list_free(&diags);
        } else if (strcmp(method, "textDocument/formatting") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspStrBuf resp;
            lsb_init(&resp, 256);
            if (!src) {
                lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", has_id ? id_buf : "null");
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
                    lsb_printf(&resp,
                        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[{\"range\":"
                        "{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":999999,\"character\":0}},\"newText\":",
                        has_id ? id_buf : "null");
                    lsb_append_json_str(&resp, formatted);
                    lsb_append(&resp, "}]}");
                    free(formatted);
                } else {
                    lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", has_id ? id_buf : "null");
                }
            }
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "workspace/symbol") == 0) {
            char query[256] = "";
            find_json_field(body, "query", query, sizeof(query));
            LspStrBuf resp;
            lsb_init(&resp, 1024);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
            bool first = true;
            for (size_t di = 0; di < g_doc_count; di++) {
                if (!g_docs[di].text) continue;
                DiagList dd; diag_list_init(&dd);
                TokenList dt = {0}; char *dn = NULL;
                LspSymVec syms; symvec_init(&syms);
                if (lexer_tokenize(g_docs[di].text, strlen(g_docs[di].text), &dt, &dd, &dn)) {
                    ASTNode *dp = parser_parse(&dt, &dd);
                    if (dp) {
                        collect_doc_symbols(dp, NULL, 0, &syms);
                        ast_free(dp);
                    }
                }
                const char *ds = dn ? dn : g_docs[di].text;
                for (size_t i = 0; i < syms.count; i++) {
                    if (query[0] && strstr(syms.items[i].name, query) == NULL) continue;
                    int sk = strcmp(syms.items[i].kind, "func") == 0 ? 12 :
                             strcmp(syms.items[i].kind, "struct") == 0 ? 23 :
                             strcmp(syms.items[i].kind, "enum") == 0 ? 10 :
                             strcmp(syms.items[i].kind, "trait") == 0 ? 11 :
                             strcmp(syms.items[i].kind, "method") == 0 ? 6 : 13;
                    size_t l0 = syms.items[i].line > 0 ? syms.items[i].line - 1 : 0;
                    size_t c0 = lsp_col1_to_utf16(ds, syms.items[i].line, syms.items[i].col);
                    lsb_append(&resp, first ? "{\"name\":" : ",{\"name\":");
                    lsb_append_json_str(&resp, syms.items[i].name);
                    lsb_printf(&resp, ",\"kind\":%d,\"location\":{\"uri\":", sk);
                    lsb_append_json_str(&resp, g_docs[di].uri);
                    lsb_printf(&resp, ",\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}}}}",
                               l0, c0, l0, c0 + syms.items[i].len_u16);
                    first = false;
                }
                symvec_free(&syms);
                token_list_free(&dt); free(dn); diag_list_free(&dd);
            }
            lsb_append(&resp, "]}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (strcmp(method, "textDocument/codeAction") == 0) {
            const char *src = uri[0] ? lsp_get_doc(uri) : NULL;
            LspStrBuf resp;
            lsb_init(&resp, 1024);
            lsb_printf(&resp, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", has_id ? id_buf : "null");
            bool first = true;
            if (src) {
                DiagList dd; diag_list_init(&dd);
                TokenList dt = {0}; char *dn = NULL;
                if (lexer_tokenize(src, strlen(src), &dt, &dd, &dn)) {
                    const char *ds = dn ? dn : src;
                    ASTNode *dp = parser_parse(&dt, &dd);
                    for (size_t i = 0; i < dd.count; i++) {
                        if (dd.items[i].message && strstr(dd.items[i].message, "Expected ';'") != NULL) {
                            size_t l0 = dd.items[i].line > 0 ? dd.items[i].line - 1 : 0;
                            size_t c0 = lsp_col1_to_utf16(ds, dd.items[i].line, dd.items[i].column);
                            lsb_printf(&resp, "%s{\"title\":\"Insert missing ';'\",\"kind\":\"quickfix\",\"edit\":{\"changes\":{",
                                       first ? "" : ",");
                            lsb_append_json_str(&resp, uri);
                            lsb_printf(&resp, ":[{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                       "\"end\":{\"line\":%zu,\"character\":%zu}},\"newText\":\";\"}]}}}",
                                       l0, c0, l0, c0);
                            first = false;
                        } else if (dd.items[i].message && strstr(dd.items[i].message, "Expected '}'") != NULL) {
                            size_t l0 = dd.items[i].line > 0 ? dd.items[i].line - 1 : 0;
                            size_t c0 = lsp_col1_to_utf16(ds, dd.items[i].line, dd.items[i].column);
                            lsb_printf(&resp, "%s{\"title\":\"Insert missing '}'\",\"kind\":\"quickfix\",\"edit\":{\"changes\":{",
                                       first ? "" : ",");
                            lsb_append_json_str(&resp, uri);
                            lsb_printf(&resp, ":[{\"range\":{\"start\":{\"line\":%zu,\"character\":%zu},"
                                       "\"end\":{\"line\":%zu,\"character\":%zu}},\"newText\":\"}\"}]}}}",
                                       l0, c0, l0, c0);
                            first = false;
                        }
                    }
                    if (dp && !diag_has_errors(&dd)) {
                        char *fmt = aksum_format_ast(dp);
                        if (fmt) {
                            lsb_printf(&resp, "%s{\"title\":\"Format AKSUM document\",\"kind\":\"source.fixAll\",\"edit\":{\"changes\":{",
                                       first ? "" : ",");
                            lsb_append_json_str(&resp, uri);
                            lsb_append(&resp, ":[{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":999999,\"character\":0}},\"newText\":");
                            lsb_append_json_str(&resp, fmt);
                            lsb_append(&resp, "}]}}}");
                            free(fmt);
                        }
                    }
                    ast_free(dp);
                }
                token_list_free(&dt); free(dn); diag_list_free(&dd);
            }
            lsb_append(&resp, "]}");
            lsp_send_buf(&resp);
            lsb_free(&resp);
        } else if (has_id) {
            char emsg[256];
            snprintf(emsg, sizeof(emsg), "Method not found: %s", method);
            lsp_send_error(id_buf, -32601, emsg);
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
