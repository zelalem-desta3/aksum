#define _XOPEN_SOURCE 700
#include "tools.h"
#include "ak_platform.h"
#include "mem.h"
#include "project.h"
#include "source.h"
#include <ctype.h>
#if !defined(_WIN32)
#include <dirent.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    char *file;
    size_t line;
    char *kind;
    char *sig;
    char *doc;
} DocItem;

typedef struct {
    DocItem *items;
    size_t count;
    size_t cap;
} DocList;

static void doc_list_push(DocList *dl, const char *file, size_t line, const char *kind, const char *sig, const char *doc) {
    if (dl->count == dl->cap) {
        dl->cap = dl->cap == 0 ? 32 : dl->cap * 2;
        dl->items = (DocItem *)ak_realloc(dl->items, dl->cap * sizeof(DocItem));
    }
    dl->items[dl->count].file = ak_strdup(file);
    dl->items[dl->count].line = line;
    dl->items[dl->count].kind = ak_strdup(kind);
    dl->items[dl->count].sig = ak_strdup(sig);
    dl->items[dl->count].doc = ak_strdup(doc ? doc : "");
    dl->count++;
}

static void doc_list_free(DocList *dl) {
    for (size_t i = 0; i < dl->count; i++) {
        free(dl->items[i].file);
        free(dl->items[i].kind);
        free(dl->items[i].sig);
        free(dl->items[i].doc);
    }
    free(dl->items);
}

static void scan_file_docs(const char *path, DocList *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return;

    char doc_buf[8192];
    doc_buf[0] = '\0';
    size_t doc_len = 0;

    char line[4096];
    size_t lineno = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        char *s = line;
        while (*s && isspace((unsigned char)*s)) s++;
        size_t slen = strlen(s);
        while (slen > 0 && (s[slen - 1] == '\n' || s[slen - 1] == '\r')) s[--slen] = '\0';

        if (strncmp(s, "///", 3) == 0) {
            char *txt = s + 3;
            if (*txt == ' ') txt++;
            size_t tlen = strlen(txt);
            if (doc_len + tlen + 2 < sizeof(doc_buf)) {
                if (doc_len > 0) doc_buf[doc_len++] = '\n';
                memcpy(doc_buf + doc_len, txt, tlen);
                doc_len += tlen;
                doc_buf[doc_len] = '\0';
            }
            continue;
        }

        const char *kind = NULL;
        if (strncmp(s, "func ", 5) == 0 || strncmp(s, "fn ", 3) == 0 || strncmp(s, "ተግባር ", strlen("ተግባር ")) == 0) {
            kind = "function";
        } else if (strncmp(s, "struct ", 7) == 0 || strncmp(s, "መዋቅር ", strlen("መዋቅር ")) == 0) {
            kind = "struct";
        } else if (strncmp(s, "enum ", 5) == 0 || strncmp(s, "መረጃ ", strlen("መረጃ ")) == 0) {
            kind = "enum";
        }

        if (kind) {
            char *brace = strchr(s, '{');
            if (brace) *brace = '\0';
            size_t siglen = strlen(s);
            while (siglen > 0 && isspace((unsigned char)s[siglen - 1])) s[--siglen] = '\0';
            doc_list_push(out, path, lineno, kind, s, doc_buf);
        }

        if (s[0] != '\0') {
            doc_buf[0] = '\0';
            doc_len = 0;
        }
    }
    fclose(f);
}

static bool ends_with_ak(const char *s) {
    size_t n = strlen(s);
    return (n > 7 && strcmp(s + n - 7, ".ኣክ") == 0) ||
           (n > 3 && strcmp(s + n - 3, ".ak") == 0) ||
           (n > 4 && strcmp(s + n - 4, ".aks") == 0) ||
           (n > 6 && strcmp(s + n - 6, ".aksum") == 0) ||
           (n > 7 && strcmp(s + n - 7, ".አክ") == 0);
}

static void scan_path_recursive(const char *path, DocList *out) {
    struct stat st;
    if (stat(path, &st) != 0) return;
    if (S_ISREG(st.st_mode)) {
        if (ends_with_ak(path)) scan_file_docs(path, out);
        return;
    }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sub[4096];
        snprintf(sub, sizeof(sub), "%s/%s", path, de->d_name);
        scan_path_recursive(sub, out);
    }
    closedir(d);
}

static void fputs_html_escaped(FILE *f, const char *s) {
    for (size_t i = 0; s && s[i]; i++) {
        if (s[i] == '&') fputs("&amp;", f);
        else if (s[i] == '<') fputs("&lt;", f);
        else if (s[i] == '>') fputs("&gt;", f);
        else if (s[i] == '"') fputs("&quot;", f);
        else fputc(s[i], f);
    }
}

int docgen_cmd(int argc, char **argv) {
    const char *input = "lib/std";
    const char *out_dir = "docs/api";
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_dir = argv[++i];
        else input = argv[i];
    }

    DocList dl = {0};
    scan_path_recursive(input, &dl);
    if (!project_mkdir_p(out_dir)) {
        fprintf(stderr, "aksum doc error: cannot create output directory '%s'\n", out_dir);
        doc_list_free(&dl);
        return 1;
    }

    char md_path[4096], html_path[4096];
    snprintf(md_path, sizeof(md_path), "%s/API.md", out_dir);
    snprintf(html_path, sizeof(html_path), "%s/index.html", out_dir);

    FILE *mf = fopen(md_path, "wb");
    FILE *hf = fopen(html_path, "wb");
    if (!mf || !hf) {
        if (mf) fclose(mf);
        if (hf) fclose(hf);
        fprintf(stderr, "aksum doc error: cannot write documentation files in '%s'\n", out_dir);
        doc_list_free(&dl);
        return 1;
    }

    fprintf(mf, "# AKSUM API Reference\n\nGenerated offline from `%s` (%zu symbols).\n\n", input, dl.count);
    fprintf(hf,
        "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<title>AKSUM API Reference</title>"
        "<style>body{font-family:system-ui,sans-serif;max-width:960px;margin:2rem auto;padding:0 1rem;background:#faf8f5;color:#1b1b18}"
        "h1{border-bottom:2px solid #9e3d21;padding-bottom:.4rem}"
        ".card{background:#fff;border:1px solid #ddd6cb;padding:1rem;margin:.75rem 0;border-radius:6px}"
        "code{font-family:ui-monospace,monospace;font-size:.95rem;color:#822f18}"
        ".meta{font-size:.8rem;color:#6b6459;margin-bottom:.35rem}</style></head><body>"
        "<h1>AKSUM API Reference</h1><p>Generated from <code>");
    fputs_html_escaped(hf, input);
    fprintf(hf, "</code> (%zu symbols).</p>\n", dl.count);

    const char *cur_file = "";
    for (size_t i = 0; i < dl.count; i++) {
        const DocItem *it = &dl.items[i];
        if (strcmp(cur_file, it->file) != 0) {
            cur_file = it->file;
            fprintf(mf, "## %s\n\n", cur_file);
            fprintf(hf, "<h2>");
            fputs_html_escaped(hf, cur_file);
            fprintf(hf, "</h2>\n");
        }
        fprintf(mf, "### `%s` *(line %zu, %s)*\n\n", it->sig, it->line, it->kind);
        if (it->doc[0]) fprintf(mf, "%s\n\n", it->doc);

        fprintf(hf, "<div class=\"card\"><div class=\"meta\">%s &middot; line %zu</div><code>", it->kind, it->line);
        fputs_html_escaped(hf, it->sig);
        fprintf(hf, "</code>");
        if (it->doc[0]) {
            fprintf(hf, "<p>");
            fputs_html_escaped(hf, it->doc);
            fprintf(hf, "</p>");
        }
        fprintf(hf, "</div>\n");
    }

    fprintf(hf, "</body></html>\n");
    fclose(mf);
    fclose(hf);

    printf("Generated %zu documented items into %s/API.md and %s/index.html\n", dl.count, out_dir, out_dir);
    doc_list_free(&dl);
    return 0;
}
