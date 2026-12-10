#define _POSIX_C_SOURCE 200809L
#include "tools.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "mem.h"
#include "parser.h"
#include "semantic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char *uri;
    char *text;
} LspDoc;

static LspDoc g_docs[32];
static size_t g_doc_count = 0;

static void lsp_set_doc(const char *uri, const char *text) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) {
            free(g_docs[i].text);
            g_docs[i].text = ak_strdup(text);
            return;
        }
    }
    if (g_doc_count < 32) {
        g_docs[g_doc_count].uri = ak_strdup(uri);
        g_docs[g_doc_count].text = ak_strdup(text);
        g_doc_count++;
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

static const char *find_json_field(const char *json, const char *key, char *out_buf, size_t out_sz) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p && (*p == ' ' || *p == ':' || *p == '\t')) p++;
    if (*p == '"') {
        p++;
        size_t wi = 0;
        while (*p && *p != '"' && wi + 1 < out_sz) {
            if (*p == '\\' && p[1]) {
                p++;
                if (*p == 'n') out_buf[wi++] = '\n';
                else if (*p == 'r') out_buf[wi++] = '\r';
                else if (*p == 't') out_buf[wi++] = '\t';
                else out_buf[wi++] = *p;
                p++;
            } else {
                out_buf[wi++] = *p++;
            }
        }
        out_buf[wi] = '\0';
        return out_buf;
    }
    size_t wi = 0;
    while (*p && *p != ',' && *p != '}' && !isspace((unsigned char)*p) && wi + 1 < out_sz) {
        out_buf[wi++] = *p++;
    }
    out_buf[wi] = '\0';
    return out_buf;
}

static char *find_json_text_alloc(const char *json) {
    const char *p = strstr(json, "\"text\"");
    if (!p) return NULL;
    p += 6;
    while (*p && (*p == ' ' || *p == ':' || *p == '\t')) p++;
    if (*p != '"') return NULL;
    p++;
    size_t cap = strlen(p) + 16, wi = 0;
    char *out = (char *)ak_malloc(cap);
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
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
        if (content_len <= 0) break;

        char *body = (char *)ak_malloc((size_t)content_len + 1);
        size_t got = fread(body, 1, (size_t)content_len, stdin);
        body[got] = '\0';

        char id_buf[64] = "", method[128] = "", uri[1024] = "";
        bool has_id = (find_json_field(body, "id", id_buf, sizeof(id_buf)) != NULL);
        find_json_field(body, "method", method, sizeof(method));
        find_json_field(body, "uri", uri, sizeof(uri));

        if (strcmp(method, "initialize") == 0) {
            char resp[1024];
            snprintf(resp, sizeof(resp),
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"capabilities\":{"
                "\"textDocumentSync\":1,"
                "\"completionProvider\":{\"triggerCharacters\":[\".\"]},"
                "\"hoverProvider\":true,"
                "\"definitionProvider\":true,"
                "\"documentFormattingProvider\":true"
                "},\"serverInfo\":{\"name\":\"aksum-lsp\",\"version\":\"1.0.0\"}}}",
                has_id ? id_buf : "null");
            lsp_send_raw(resp);
        } else if (strcmp(method, "shutdown") == 0) {
            char resp[256];
            snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
            lsp_send_raw(resp);
        } else if (strcmp(method, "exit") == 0) {
            running = false;
        } else if (strcmp(method, "textDocument/didOpen") == 0 ||
                   strcmp(method, "textDocument/didChange") == 0) {
            char *txt = find_json_text_alloc(body);
            if (uri[0] && txt) {
                lsp_set_doc(uri, txt);
                publish_diagnostics(uri, txt);
            }
            free(txt);
        } else if (strcmp(method, "textDocument/completion") == 0) {
            char resp[2048];
            snprintf(resp, sizeof(resp),
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":["
                "{\"label\":\"func\",\"kind\":14},{\"label\":\"ተግባር\",\"kind\":14},"
                "{\"label\":\"var\",\"kind\":14},{\"label\":\"ለውጥ\",\"kind\":14},"
                "{\"label\":\"struct\",\"kind\":14},{\"label\":\"መዋቅር\",\"kind\":14},"
                "{\"label\":\"import\",\"kind\":14},{\"label\":\"println\",\"kind\":3},"
                "{\"label\":\"አትም\",\"kind\":3},{\"label\":\"return\",\"kind\":14},"
                "{\"label\":\"ተመለስ\",\"kind\":14}]}",
                has_id ? id_buf : "null");
            lsp_send_raw(resp);
        } else if (strcmp(method, "textDocument/hover") == 0) {
            char resp[512];
            snprintf(resp, sizeof(resp),
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"contents\":{\"kind\":\"markdown\","
                "\"value\":\"**AKSUM Native Symbol**\"}}}",
                has_id ? id_buf : "null");
            lsp_send_raw(resp);
        } else if (strcmp(method, "textDocument/definition") == 0) {
            char resp[512];
            snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", has_id ? id_buf : "null");
            lsp_send_raw(resp);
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
    return 0;
}
