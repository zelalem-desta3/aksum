#define _POSIX_C_SOURCE 200809L
#include "linker.h"
#include "mem.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} LinkEhdr64;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} LinkPhdr64;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} LinkShdr64;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} LinkSym64;

typedef struct {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
} LinkRela64;

typedef struct {
    int64_t  d_tag;
    uint64_t d_val;
} LinkDyn64;

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} LVec;

static void lv_append(LVec *v, const void *data, size_t n) {
    if (n == 0) return;
    if (n > SIZE_MAX - v->len) {
        fprintf(stderr, "aksum linker error: vector size overflow\n");
        exit(1);
    }
    size_t need = v->len + n;
    if (need > v->cap) {
        size_t nc = v->cap == 0 ? 512 : v->cap;
        while (nc < need) {
            if (nc > SIZE_MAX / 2) {
                nc = need;
                break;
            }
            nc *= 2;
        }
        v->buf = (uint8_t *)ak_realloc(v->buf, nc);
        v->cap = nc;
    }
    memcpy(v->buf + v->len, data, n);
    v->len += n;
}

static size_t lv_align(LVec *v, size_t align) {
    if (align <= 1) return v->len;
    size_t rem = v->len % align;
    if (rem != 0) {
        size_t pad = align - rem;
        uint8_t zeros[64] = {0};
        while (pad > 0) {
            size_t ch = pad > sizeof(zeros) ? sizeof(zeros) : pad;
            lv_append(v, zeros, ch);
            pad -= ch;
        }
    }
    return v->len;
}

static uint32_t lv_add_str(LVec *v, const char *s) {
    uint32_t off = (uint32_t)v->len;
    const char *str = s ? s : "";
    lv_append(v, str, strlen(str) + 1);
    return off;
}

static size_t align_up_sz(size_t val, size_t align) {
    if (align <= 1) return val;
    return ((val + align - 1) / align) * align;
}

static uint32_t elf_sysv_hash(const char *name) {
    uint32_t h = 0, g = 0;
    const unsigned char *p = (const unsigned char *)(name ? name : "");
    while (*p) {
        h = (h << 4) + *p++;
        g = h & 0xf0000000u;
        if (g) h ^= g >> 24;
        h &= ~g;
    }
    return h;
}

typedef enum {
    SEC_BUCKET_NONE = 0,
    SEC_BUCKET_TEXT,
    SEC_BUCKET_RODATA,
    SEC_BUCKET_DATA,
    SEC_BUCKET_BSS
} SecBucket;

static SecBucket classify_section(const ElfObjSection *s) {
    if (!s || !(s->flags & AK_SHF_ALLOC)) return SEC_BUCKET_NONE;
    if (s->type == AK_SHT_NOBITS) return SEC_BUCKET_BSS;
    if (s->flags & AK_SHF_EXECINSTR) return SEC_BUCKET_TEXT;
    if (s->flags & AK_SHF_WRITE) return SEC_BUCKET_DATA;
    return SEC_BUCKET_RODATA;
}

typedef struct {
    SecBucket bucket;
    size_t offset; /* offset inside merged bucket */
} SecPlacement;

typedef struct {
    char *name;
    uint8_t bind;
    uint8_t type;
    size_t obj_idx;
    uint16_t sec_idx;
    uint64_t value;     /* relative to section (or ABS, or bss offset for COMMON) */
    uint64_t size;
    bool is_common;
    bool defined;
    size_t common_bss_off;
    int dyn_import_idx; /* >=0 if undefined dynamic import */
} GlobalSym;

typedef struct {
    char *name;
    uint32_t got_off;
    uint32_t plt_off;
} DynImport;

typedef struct {
    uint64_t r_offset_in_data; /* offset in .data if relocatable, or exact vaddr once placed */
    bool in_text;
    size_t sec_off;
    uint32_t type;
    int dyn_import_idx;
    int64_t addend;
    uint64_t target_vaddr;
} DynRelocRec;

static bool file_exists(const char *p) {
    struct stat st;
    return p && stat(p, &st) == 0;
}

static bool has_suffix(const char *s, const char *suf) {
    size_t ls = strlen(s), lsf = strlen(suf);
    return ls >= lsf && strcmp(s + ls - lsf, suf) == 0;
}

static const char *map_shared_lib_soname(const char *lib, const char *const *lib_dirs, size_t lib_dir_count, char *buf, size_t buf_sz) {
    if (!lib) return "";
    if (strchr(lib, '/') != NULL || has_suffix(lib, ".so") || strstr(lib, ".so.") != NULL) {
        snprintf(buf, buf_sz, "%s", lib);
        return buf;
    }
    if (strcmp(lib, "c") == 0) { snprintf(buf, buf_sz, "libc.so.6"); return buf; }
    if (strcmp(lib, "m") == 0) { snprintf(buf, buf_sz, "libm.so.6"); return buf; }
    if (strcmp(lib, "dl") == 0) { snprintf(buf, buf_sz, "libdl.so.2"); return buf; }
    if (strcmp(lib, "pthread") == 0) { snprintf(buf, buf_sz, "libpthread.so.0"); return buf; }
    if (strcmp(lib, "X11") == 0) { snprintf(buf, buf_sz, "libX11.so.6"); return buf; }
    if (strcmp(lib, "SDL2") == 0) { snprintf(buf, buf_sz, "libSDL2-2.0.so.0"); return buf; }
    for (size_t i = 0; i < lib_dir_count; i++) {
        snprintf(buf, buf_sz, "%s/lib%s.so", lib_dirs[i], lib);
        if (file_exists(buf)) return buf;
    }
    snprintf(buf, buf_sz, "lib%s.so", lib);
    return buf;
}

static int find_gsym(const GlobalSym *gsyms, size_t n, const char *name) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(gsyms[i].name, name) == 0) return (int)i;
    }
    return -1;
}

static bool is_ar_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char hdr[8] = {0};
    size_t got = fread(hdr, 1, 8, f);
    fclose(f);
    return got == 8 && memcmp(hdr, "!<arch>\n", 8) == 0;
}

typedef struct {
    ElfObj obj;
    bool owned;
    const ElfObj *ptr;
} LinkActiveObj;

/* ==================== GNU LD Script Engine (-T) ==================== */

typedef enum {
    LD_TOK_EOF = 0,
    LD_TOK_IDENT,
    LD_TOK_NUM,
    LD_TOK_LBRACE,
    LD_TOK_RBRACE,
    LD_TOK_LPAREN,
    LD_TOK_RPAREN,
    LD_TOK_SEMI,
    LD_TOK_COLON,
    LD_TOK_COMMA,
    LD_TOK_EQ,
    LD_TOK_PLUS,
    LD_TOK_MINUS,
    LD_TOK_STAR,
    LD_TOK_SLASH,
    LD_TOK_AMP,
    LD_TOK_PIPE,
    LD_TOK_TILDE,
    LD_TOK_LSH,
    LD_TOK_RSH
} LdTokKind;

typedef struct {
    LdTokKind kind;
    char *text;
    uint64_t num_val;
    int line;
} LdTok;

typedef struct {
    LdTok *toks;
    size_t count;
    size_t pos;
} LdTokStream;

static void ld_tok_stream_free(LdTokStream *ts) {
    if (!ts) return;
    for (size_t i = 0; i < ts->count; i++) free(ts->toks[i].text);
    free(ts->toks);
    memset(ts, 0, sizeof(*ts));
}

static bool ld_is_ident_char(unsigned char c) {
    return isalnum(c) || c == '_' || c == '.' || c == '$' || c == '/' || c == '?' || c == '[' || c == ']' || c == '-';
}

static bool ld_tokenize(const char *src, LdTokStream *out, DiagList *diags) {
    memset(out, 0, sizeof(*out));
    size_t cap = 128;
    out->toks = (LdTok *)ak_malloc(cap * sizeof(LdTok));
    size_t i = 0, len = strlen(src);
    int line = 1;

    while (i < len) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\n') { line++; i++; continue; }
        if (isspace(c)) { i++; continue; }
        if (c == '#') {
            while (i < len && src[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') line++;
                i++;
            }
            if (i + 1 < len) i += 2;
            else {
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, (size_t)line, 0,
                         "Unterminated comment in linker script");
                return false;
            }
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '/') {
            while (i < len && src[i] != '\n') i++;
            continue;
        }

        if (out->count + 2 >= cap) {
            cap *= 2;
            out->toks = (LdTok *)ak_realloc(out->toks, cap * sizeof(LdTok));
        }
        LdTok *tk = &out->toks[out->count];
        memset(tk, 0, sizeof(*tk));
        tk->line = line;

        if (c == '<' && i + 1 < len && src[i + 1] == '<') {
            tk->kind = LD_TOK_LSH; i += 2; out->count++; continue;
        }
        if (c == '>' && i + 1 < len && src[i + 1] == '>') {
            tk->kind = LD_TOK_RSH; i += 2; out->count++; continue;
        }
        if (c == '{') { tk->kind = LD_TOK_LBRACE; i++; out->count++; continue; }
        if (c == '}') { tk->kind = LD_TOK_RBRACE; i++; out->count++; continue; }
        if (c == '(') { tk->kind = LD_TOK_LPAREN; i++; out->count++; continue; }
        if (c == ')') { tk->kind = LD_TOK_RPAREN; i++; out->count++; continue; }
        if (c == ';') { tk->kind = LD_TOK_SEMI; i++; out->count++; continue; }
        if (c == ':') { tk->kind = LD_TOK_COLON; i++; out->count++; continue; }
        if (c == ',') { tk->kind = LD_TOK_COMMA; i++; out->count++; continue; }
        if (c == '=') { tk->kind = LD_TOK_EQ; i++; out->count++; continue; }
        if (c == '+') { tk->kind = LD_TOK_PLUS; i++; out->count++; continue; }
        if (c == '&') { tk->kind = LD_TOK_AMP; i++; out->count++; continue; }
        if (c == '|') { tk->kind = LD_TOK_PIPE; i++; out->count++; continue; }
        if (c == '~') { tk->kind = LD_TOK_TILDE; i++; out->count++; continue; }

        if (c == '*') {
            if (i + 1 < len && (ld_is_ident_char((unsigned char)src[i + 1]) || src[i + 1] == '*')) {
                size_t start = i;
                while (i < len && (ld_is_ident_char((unsigned char)src[i]) || src[i] == '*')) i++;
                tk->kind = LD_TOK_IDENT;
                tk->text = (char *)ak_malloc(i - start + 1);
                memcpy(tk->text, src + start, i - start);
                tk->text[i - start] = '\0';
                out->count++;
                continue;
            }
            tk->kind = LD_TOK_STAR; i++; out->count++; continue;
        }
        if (c == '/') {
            if (i + 1 < len && strncmp(src + i, "/DISCARD/", 9) == 0) {
                tk->kind = LD_TOK_IDENT;
                tk->text = ak_strdup("/DISCARD/");
                i += 9;
                out->count++;
                continue;
            }
            tk->kind = LD_TOK_SLASH; i++; out->count++; continue;
        }
        if (c == '-') {
            tk->kind = LD_TOK_MINUS; i++; out->count++; continue;
        }
        if (c == '"') {
            i++;
            size_t start = i;
            while (i < len && src[i] != '"') {
                if (src[i] == '\n') line++;
                i++;
            }
            tk->kind = LD_TOK_IDENT;
            tk->text = (char *)ak_malloc(i - start + 1);
            memcpy(tk->text, src + start, i - start);
            tk->text[i - start] = '\0';
            if (i < len && src[i] == '"') i++;
            out->count++;
            continue;
        }
        if (isdigit(c)) {
            char *endp = NULL;
            uint64_t val = strtoull(src + i, &endp, 0);
            i = (size_t)(endp - src);
            if (i < len && (src[i] == 'K' || src[i] == 'k')) { val *= 1024ULL; i++; }
            else if (i < len && (src[i] == 'M' || src[i] == 'm')) { val *= 1024ULL * 1024ULL; i++; }
            else if (i < len && (src[i] == 'G' || src[i] == 'g')) { val *= 1024ULL * 1024ULL * 1024ULL; i++; }
            tk->kind = LD_TOK_NUM;
            tk->num_val = val;
            out->count++;
            continue;
        }
        if (ld_is_ident_char(c)) {
            size_t start = i;
            while (i < len && (ld_is_ident_char((unsigned char)src[i]) || src[i] == '*')) {
                if (src[i] == '-' && (i + 1 >= len || !ld_is_ident_char((unsigned char)src[i + 1]))) break;
                i++;
            }
            tk->kind = LD_TOK_IDENT;
            tk->text = (char *)ak_malloc(i - start + 1);
            memcpy(tk->text, src + start, i - start);
            tk->text[i - start] = '\0';
            out->count++;
            continue;
        }
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, (size_t)line, 0,
                 "Unexpected character '%c' in linker script", (char)c);
        return false;
    }

    LdTok *eof = &out->toks[out->count++];
    memset(eof, 0, sizeof(*eof));
    eof->kind = LD_TOK_EOF;
    eof->line = line;
    return true;
}

static bool ld_wildcard_match(const char *pat, const char *str) {
    if (!pat || !str) return false;
    if (strcmp(pat, "*") == 0) return true;
    const char *star = NULL, *ss = NULL;
    while (*str) {
        if (*pat == '?' || *pat == *str) { pat++; str++; }
        else if (*pat == '*') { star = pat++; ss = str; }
        else if (star) { pat = star + 1; str = ++ss; }
        else return false;
    }
    while (*pat == '*') pat++;
    return *pat == '\0';
}

typedef struct {
    char *name;
    uint32_t p_type;
    uint32_t p_flags;
    bool has_flags;
} LdPhdrDef;

typedef struct {
    char *name;
    uint64_t value;
    bool defined;
} LdSymVal;

typedef struct {
    char *name;
    uint64_t vaddr;
    uint64_t lma;
    uint64_t file_off;
    uint64_t size;
    uint64_t align;
    uint64_t flags;
    bool is_nobits;
    bool is_discard;
    bool phdr_assigned;
    char *phdr_name;
    LVec data;
} LdOutSec;

typedef struct {
    size_t out_sec_idx;
    size_t offset;
    bool placed;
} LdSecPlace;

typedef struct {
    LdPhdrDef *phdrs;
    size_t phdr_count;
    LdSymVal *syms;
    size_t sym_count;
    size_t sym_cap;
    LdOutSec *out_secs;
    size_t out_sec_count;
    size_t out_sec_cap;
    uint64_t dot;
    uint64_t sizeof_headers;
    uint64_t stack_size;
    const GlobalSym *gsyms;
    size_t gsym_count;
    const LinkActiveObj *objs;
    LdSecPlace **places;
} LdEvalCtx;

static void ld_set_sym(LdEvalCtx *ctx, const char *name, uint64_t val, bool is_provide) {
    if (!name || !name[0]) return;
    if (is_provide) {
        int gi = find_gsym(ctx->gsyms, ctx->gsym_count, name);
        if (gi >= 0 && ctx->gsyms[gi].defined) return;
    }
    for (size_t i = 0; i < ctx->sym_count; i++) {
        if (strcmp(ctx->syms[i].name, name) == 0) {
            if (!is_provide) ctx->syms[i].value = val;
            return;
        }
    }
    if (ctx->sym_count == ctx->sym_cap) {
        ctx->sym_cap = ctx->sym_cap == 0 ? 32 : ctx->sym_cap * 2;
        ctx->syms = (LdSymVal *)ak_realloc(ctx->syms, ctx->sym_cap * sizeof(LdSymVal));
    }
    ctx->syms[ctx->sym_count].name = ak_strdup(name);
    ctx->syms[ctx->sym_count].value = val;
    ctx->syms[ctx->sym_count].defined = true;
    ctx->sym_count++;
}

static bool ld_lookup_sym(const LdEvalCtx *ctx, const char *name, uint64_t *out) {
    if (!name) return false;
    if (strcmp(name, ".") == 0) { *out = ctx->dot; return true; }
    if (strcmp(name, "SIZEOF_HEADERS") == 0) { *out = ctx->sizeof_headers; return true; }
    for (size_t i = 0; i < ctx->sym_count; i++) {
        if (strcmp(ctx->syms[i].name, name) == 0) { *out = ctx->syms[i].value; return true; }
    }
    if (strcmp(name, "__stack_size") == 0) { *out = ctx->stack_size; return true; }
    int gi = find_gsym(ctx->gsyms, ctx->gsym_count, name);
    if (gi >= 0 && ctx->gsyms[gi].defined) {
        const GlobalSym *g = &ctx->gsyms[gi];
        if (g->sec_idx == AK_SHN_ABS) { *out = g->value; return true; }
        if (g->sec_idx > 0 && g->sec_idx < ctx->objs[g->obj_idx].ptr->sec_count) {
            const LdSecPlace *pl = &ctx->places[g->obj_idx][g->sec_idx];
            if (pl->placed) {
                *out = ctx->out_secs[pl->out_sec_idx].vaddr + pl->offset + g->value;
                return true;
            }
        }
    }
    return false;
}

static const LdTok *ld_peek(const LdTokStream *ts, size_t ahead) {
    size_t idx = ts->pos + ahead;
    if (idx >= ts->count) return &ts->toks[ts->count - 1];
    return &ts->toks[idx];
}

static bool ld_eval_expr(LdTokStream *ts, LdEvalCtx *ctx, int depth, uint64_t *out, DiagList *diags);

static bool ld_eval_primary(LdTokStream *ts, LdEvalCtx *ctx, int depth, uint64_t *out, DiagList *diags) {
    if (depth > 32) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "Linker script expression too deeply nested");
        return false;
    }
    const LdTok *tk = ld_peek(ts, 0);
    if (tk->kind == LD_TOK_NUM) {
        *out = tk->num_val;
        ts->pos++;
        return true;
    }
    if (tk->kind == LD_TOK_LPAREN) {
        ts->pos++;
        if (!ld_eval_expr(ts, ctx, depth + 1, out, diags)) return false;
        if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
        return true;
    }
    if (tk->kind == LD_TOK_MINUS) {
        ts->pos++;
        uint64_t v = 0;
        if (!ld_eval_primary(ts, ctx, depth + 1, &v, diags)) return false;
        *out = (uint64_t)(-(int64_t)v);
        return true;
    }
    if (tk->kind == LD_TOK_TILDE) {
        ts->pos++;
        uint64_t v = 0;
        if (!ld_eval_primary(ts, ctx, depth + 1, &v, diags)) return false;
        *out = ~v;
        return true;
    }
    if (tk->kind == LD_TOK_IDENT && tk->text) {
        const char *id = tk->text;
        ts->pos++;
        if (ld_peek(ts, 0)->kind == LD_TOK_LPAREN) {
            ts->pos++;
            if (strcmp(id, "ALIGN") == 0) {
                uint64_t a = 0, b = 0;
                if (!ld_eval_expr(ts, ctx, depth + 1, &a, diags)) return false;
                if (ld_peek(ts, 0)->kind == LD_TOK_COMMA) {
                    ts->pos++;
                    if (!ld_eval_expr(ts, ctx, depth + 1, &b, diags)) return false;
                    if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
                    *out = b > 1 ? ((a + b - 1ULL) & ~(b - 1ULL)) : a;
                    return true;
                }
                if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
                *out = a > 1 ? ((ctx->dot + a - 1ULL) & ~(a - 1ULL)) : ctx->dot;
                return true;
            }
            if (strcmp(id, "CONSTANT") == 0) {
                const LdTok *arg = ld_peek(ts, 0);
                uint64_t val = 0x1000ULL;
                if (arg->kind == LD_TOK_IDENT && arg->text) {
                    if (strcmp(arg->text, "MAXPAGESIZE") == 0 || strcmp(arg->text, "COMMONPAGESIZE") == 0) val = 0x1000ULL;
                    ts->pos++;
                }
                if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
                *out = val;
                return true;
            }
            if (strcmp(id, "ADDR") == 0 || strcmp(id, "LOADADDR") == 0) {
                bool is_lma = (strcmp(id, "LOADADDR") == 0);
                const LdTok *arg = ld_peek(ts, 0);
                uint64_t val = 0;
                if (arg->kind == LD_TOK_IDENT && arg->text) {
                    for (size_t i = 0; i < ctx->out_sec_count; i++) {
                        if (strcmp(ctx->out_secs[i].name, arg->text) == 0) {
                            val = is_lma ? ctx->out_secs[i].lma : ctx->out_secs[i].vaddr;
                            break;
                        }
                    }
                    ts->pos++;
                }
                if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
                *out = val;
                return true;
            }
            if (strcmp(id, "SIZEOF") == 0) {
                const LdTok *arg = ld_peek(ts, 0);
                uint64_t val = 0;
                if (arg->kind == LD_TOK_IDENT && arg->text) {
                    for (size_t i = 0; i < ctx->out_sec_count; i++) {
                        if (strcmp(ctx->out_secs[i].name, arg->text) == 0) {
                            val = ctx->out_secs[i].size;
                            break;
                        }
                    }
                    ts->pos++;
                }
                if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
                *out = val;
                return true;
            }
            uint64_t fallback = 0;
            if (ld_peek(ts, 0)->kind != LD_TOK_RPAREN) ld_eval_expr(ts, ctx, depth + 1, &fallback, diags);
            if (ld_peek(ts, 0)->kind == LD_TOK_RPAREN) ts->pos++;
            *out = fallback;
            return true;
        }
        uint64_t val = 0;
        if (ld_lookup_sym(ctx, id, &val)) {
            *out = val;
            return true;
        }
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, (size_t)tk->line, 0,
                 "Undefined symbol '%s' in linker script expression", id);
        return false;
    }
    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, (size_t)tk->line, 0,
             "Expected linker script expression");
    return false;
}

static bool ld_eval_mul(LdTokStream *ts, LdEvalCtx *ctx, int depth, uint64_t *out, DiagList *diags) {
    if (!ld_eval_primary(ts, ctx, depth, out, diags)) return false;
    for (;;) {
        LdTokKind k = ld_peek(ts, 0)->kind;
        if (k != LD_TOK_STAR && k != LD_TOK_SLASH) break;
        ts->pos++;
        uint64_t rhs = 0;
        if (!ld_eval_primary(ts, ctx, depth, &rhs, diags)) return false;
        if (k == LD_TOK_STAR) *out *= rhs;
        else *out = rhs ? (*out / rhs) : 0;
    }
    return true;
}

static bool ld_eval_add(LdTokStream *ts, LdEvalCtx *ctx, int depth, uint64_t *out, DiagList *diags) {
    if (!ld_eval_mul(ts, ctx, depth, out, diags)) return false;
    for (;;) {
        LdTokKind k = ld_peek(ts, 0)->kind;
        if (k != LD_TOK_PLUS && k != LD_TOK_MINUS) break;
        ts->pos++;
        uint64_t rhs = 0;
        if (!ld_eval_mul(ts, ctx, depth, &rhs, diags)) return false;
        if (k == LD_TOK_PLUS) *out += rhs;
        else *out -= rhs;
    }
    return true;
}

static bool ld_eval_shift(LdTokStream *ts, LdEvalCtx *ctx, int depth, uint64_t *out, DiagList *diags) {
    if (!ld_eval_add(ts, ctx, depth, out, diags)) return false;
    for (;;) {
        LdTokKind k = ld_peek(ts, 0)->kind;
        if (k != LD_TOK_LSH && k != LD_TOK_RSH) break;
        ts->pos++;
        uint64_t rhs = 0;
        if (!ld_eval_add(ts, ctx, depth, &rhs, diags)) return false;
        if (k == LD_TOK_LSH) *out <<= (rhs & 63u);
        else *out >>= (rhs & 63u);
    }
    return true;
}

static bool ld_eval_expr(LdTokStream *ts, LdEvalCtx *ctx, int depth, uint64_t *out, DiagList *diags) {
    if (!ld_eval_shift(ts, ctx, depth, out, diags)) return false;
    for (;;) {
        LdTokKind k = ld_peek(ts, 0)->kind;
        if (k != LD_TOK_AMP && k != LD_TOK_PIPE) break;
        ts->pos++;
        uint64_t rhs = 0;
        if (!ld_eval_shift(ts, ctx, depth, &rhs, diags)) return false;
        if (k == LD_TOK_AMP) *out &= rhs;
        else *out |= rhs;
    }
    return true;
}

static void ld_skip_parens(LdTokStream *ts) {
    if (ld_peek(ts, 0)->kind != LD_TOK_LPAREN) return;
    int depth = 0;
    while (ld_peek(ts, 0)->kind != LD_TOK_EOF) {
        LdTokKind k = ld_peek(ts, 0)->kind;
        ts->pos++;
        if (k == LD_TOK_LPAREN) depth++;
        else if (k == LD_TOK_RPAREN && --depth <= 0) break;
    }
}

static void ld_pad_outsec_to(LdOutSec *os, uint64_t target_vaddr) {
    if (target_vaddr <= os->vaddr + os->size) return;
    uint64_t gap = target_vaddr - (os->vaddr + os->size);
    if (!os->is_nobits && !os->is_discard) {
        uint8_t zeros[256] = {0};
        while (gap > 0) {
            size_t ch = gap > sizeof(zeros) ? sizeof(zeros) : (size_t)gap;
            lv_append(&os->data, zeros, ch);
            gap -= ch;
        }
    }
    os->size = target_vaddr - os->vaddr;
}

static bool link_with_script(const LinkConfig *cfg,
                             const LinkActiveObj *objs, size_t obj_count,
                             uint16_t eff_machine,
                             GlobalSym *gsyms, size_t gsym_count,
                             const char *default_entry,
                             DiagList *diags) {
    FILE *sf = fopen(cfg->linker_script, "rb");
    if (!sf) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Cannot open linker script '%s': %s", cfg->linker_script, strerror(errno));
        return false;
    }
    struct stat st;
    if (fstat(fileno(sf), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > (4L * 1024L * 1024L)) {
        fclose(sf);
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Linker script '%s' is non-regular, too large, or unreadable", cfg->linker_script);
        return false;
    }
    size_t ssz = (size_t)st.st_size;
    char *script_src = (char *)ak_malloc(ssz + 1);
    size_t got = ssz > 0 ? fread(script_src, 1, ssz, sf) : 0;
    script_src[got] = '\0';
    fclose(sf);

    LdTokStream ts = {0};
    bool ok = ld_tokenize(script_src, &ts, diags);
    free(script_src);
    if (!ok) {
        ld_tok_stream_free(&ts);
        return false;
    }

    LdEvalCtx ctx = {0};
    ctx.gsyms = gsyms;
    ctx.gsym_count = gsym_count;
    ctx.objs = objs;
    ctx.stack_size = cfg->stack_size ? cfg->stack_size : 65536ULL;
    ctx.sizeof_headers = sizeof(LinkEhdr64) + 4 * sizeof(LinkPhdr64);
    ld_set_sym(&ctx, "__stack_size", ctx.stack_size, true);
    ctx.places = (LdSecPlace **)ak_calloc(obj_count, sizeof(LdSecPlace *));
    for (size_t oi = 0; oi < obj_count; oi++) {
        ctx.places[oi] = (LdSecPlace *)ak_calloc(objs[oi].ptr->sec_count, sizeof(LdSecPlace));
    }

    char script_entry[256] = "";
    bool has_script_entry = false;
    bool has_phdrs_block = false;
    size_t phdr_cap = 0;
    bool *common_placed = gsym_count > 0 ? (bool *)ak_calloc(gsym_count, sizeof(bool)) : NULL;

    /* Pass over top-level script directives */
    while (ok && ld_peek(&ts, 0)->kind != LD_TOK_EOF) {
        const LdTok *tk = ld_peek(&ts, 0);
        if (tk->kind == LD_TOK_SEMI) { ts.pos++; continue; }
        if (tk->kind == LD_TOK_IDENT && tk->text && strcmp(tk->text, "ENTRY") == 0) {
            ts.pos++;
            if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) {
                ts.pos++;
                const LdTok *nm = ld_peek(&ts, 0);
                if (nm->kind == LD_TOK_IDENT && nm->text) {
                    snprintf(script_entry, sizeof(script_entry), "%s", nm->text);
                    has_script_entry = true;
                    ts.pos++;
                }
                if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
            }
            continue;
        }
        if (tk->kind == LD_TOK_IDENT && tk->text &&
            (strcmp(tk->text, "OUTPUT_FORMAT") == 0 || strcmp(tk->text, "OUTPUT_ARCH") == 0 ||
             strcmp(tk->text, "STARTUP") == 0 || strcmp(tk->text, "SEARCH_DIR") == 0)) {
            ts.pos++;
            ld_skip_parens(&ts);
            continue;
        }
        if (tk->kind == LD_TOK_IDENT && tk->text && strcmp(tk->text, "PHDRS") == 0) {
            ts.pos++;
            has_phdrs_block = true;
            if (ld_peek(&ts, 0)->kind == LD_TOK_LBRACE) {
                ts.pos++;
                while (ld_peek(&ts, 0)->kind != LD_TOK_EOF && ld_peek(&ts, 0)->kind != LD_TOK_RBRACE) {
                    const LdTok *pn = ld_peek(&ts, 0);
                    if (pn->kind != LD_TOK_IDENT || !pn->text) { ts.pos++; continue; }
                    if (ctx.phdr_count == phdr_cap) {
                        phdr_cap = phdr_cap == 0 ? 8 : phdr_cap * 2;
                        ctx.phdrs = (LdPhdrDef *)ak_realloc(ctx.phdrs, phdr_cap * sizeof(LdPhdrDef));
                    }
                    LdPhdrDef *pd = &ctx.phdrs[ctx.phdr_count++];
                    memset(pd, 0, sizeof(*pd));
                    pd->name = ak_strdup(pn->text);
                    pd->p_type = 1;
                    pd->p_flags = 4;
                    ts.pos++;
                    while (ld_peek(&ts, 0)->kind != LD_TOK_EOF &&
                           ld_peek(&ts, 0)->kind != LD_TOK_SEMI &&
                           ld_peek(&ts, 0)->kind != LD_TOK_RBRACE) {
                        const LdTok *pt = ld_peek(&ts, 0);
                        if (pt->kind == LD_TOK_IDENT && pt->text) {
                            if (strcmp(pt->text, "PT_NULL") == 0) pd->p_type = 0;
                            else if (strcmp(pt->text, "PT_LOAD") == 0) pd->p_type = 1;
                            else if (strcmp(pt->text, "PT_DYNAMIC") == 0) pd->p_type = 2;
                            else if (strcmp(pt->text, "PT_INTERP") == 0) pd->p_type = 3;
                            else if (strcmp(pt->text, "PT_NOTE") == 0) pd->p_type = 4;
                            else if (strcmp(pt->text, "PT_PHDR") == 0) pd->p_type = 6;
                            else if (strcmp(pt->text, "FLAGS") == 0) {
                                ts.pos++;
                                if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) {
                                    ts.pos++;
                                    uint64_t fv = 4;
                                    if (ld_eval_expr(&ts, &ctx, 0, &fv, diags)) {
                                        pd->p_flags = (uint32_t)fv;
                                        pd->has_flags = true;
                                    }
                                    if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
                                }
                                continue;
                            }
                        }
                        ts.pos++;
                    }
                    if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
                }
                if (ld_peek(&ts, 0)->kind == LD_TOK_RBRACE) ts.pos++;
            }
            if (ctx.phdr_count > 0) {
                ctx.sizeof_headers = sizeof(LinkEhdr64) + ctx.phdr_count * sizeof(LinkPhdr64);
            }
            continue;
        }
        if (tk->kind == LD_TOK_IDENT && tk->text &&
            (strcmp(tk->text, "PROVIDE") == 0 || strcmp(tk->text, "PROVIDE_HIDDEN") == 0)) {
            ts.pos++;
            if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) {
                ts.pos++;
                const LdTok *sn = ld_peek(&ts, 0);
                if (sn->kind == LD_TOK_IDENT && sn->text) {
                    char *sname = ak_strdup(sn->text);
                    ts.pos++;
                    if (ld_peek(&ts, 0)->kind == LD_TOK_EQ) {
                        ts.pos++;
                        uint64_t v = 0;
                        if (!ld_eval_expr(&ts, &ctx, 0, &v, diags)) { free(sname); ok = false; break; }
                        ld_set_sym(&ctx, sname, v, true);
                    }
                    free(sname);
                }
                if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
            }
            if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
            continue;
        }
        if (tk->kind == LD_TOK_IDENT && ld_peek(&ts, 1)->kind == LD_TOK_EQ) {
            char *sname = ak_strdup(tk->text);
            ts.pos += 2;
            uint64_t v = 0;
            if (!ld_eval_expr(&ts, &ctx, 0, &v, diags)) { free(sname); ok = false; break; }
            if (strcmp(sname, ".") == 0) ctx.dot = v;
            else ld_set_sym(&ctx, sname, v, false);
            free(sname);
            if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
            continue;
        }
        if (tk->kind == LD_TOK_IDENT && tk->text && strcmp(tk->text, "SECTIONS") == 0) {
            ts.pos++;
            if (ld_peek(&ts, 0)->kind != LD_TOK_LBRACE) {
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, (size_t)tk->line, 0,
                         "Expected '{' after SECTIONS in linker script");
                ok = false; break;
            }
            ts.pos++;
            while (ok && ld_peek(&ts, 0)->kind != LD_TOK_EOF && ld_peek(&ts, 0)->kind != LD_TOK_RBRACE) {
                const LdTok *st = ld_peek(&ts, 0);
                if (st->kind == LD_TOK_SEMI) { ts.pos++; continue; }
                if (st->kind == LD_TOK_IDENT && st->text &&
                    (strcmp(st->text, "PROVIDE") == 0 || strcmp(st->text, "PROVIDE_HIDDEN") == 0)) {
                    ts.pos++;
                    if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) {
                        ts.pos++;
                        const LdTok *sn = ld_peek(&ts, 0);
                        if (sn->kind == LD_TOK_IDENT && sn->text) {
                            char *sname = ak_strdup(sn->text);
                            ts.pos++;
                            if (ld_peek(&ts, 0)->kind == LD_TOK_EQ) {
                                ts.pos++;
                                uint64_t v = 0;
                                if (!ld_eval_expr(&ts, &ctx, 0, &v, diags)) { free(sname); ok = false; break; }
                                ld_set_sym(&ctx, sname, v, true);
                            }
                            free(sname);
                        }
                        if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
                    }
                    if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
                    continue;
                }
                if (st->kind == LD_TOK_IDENT && ld_peek(&ts, 1)->kind == LD_TOK_EQ) {
                    char *sname = ak_strdup(st->text);
                    ts.pos += 2;
                    uint64_t v = 0;
                    if (!ld_eval_expr(&ts, &ctx, 0, &v, diags)) { free(sname); ok = false; break; }
                    if (strcmp(sname, ".") == 0) ctx.dot = v;
                    else ld_set_sym(&ctx, sname, v, false);
                    free(sname);
                    if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
                    continue;
                }
                if (st->kind == LD_TOK_IDENT && st->text) {
                    char *sec_name = ak_strdup(st->text);
                    ts.pos++;
                    uint64_t explicit_vma = 0;
                    bool has_vma = false;
                    if (ld_peek(&ts, 0)->kind != LD_TOK_COLON) {
                        if (!ld_eval_expr(&ts, &ctx, 0, &explicit_vma, diags)) { free(sec_name); ok = false; break; }
                        has_vma = true;
                        ctx.dot = explicit_vma;
                    }
                    if (ld_peek(&ts, 0)->kind == LD_TOK_COLON) ts.pos++;
                    uint64_t explicit_lma = 0;
                    bool has_lma = false;
                    if (ld_peek(&ts, 0)->kind == LD_TOK_IDENT && ld_peek(&ts, 0)->text &&
                        strcmp(ld_peek(&ts, 0)->text, "AT") == 0) {
                        ts.pos++;
                        if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) {
                            ts.pos++;
                            if (!ld_eval_expr(&ts, &ctx, 0, &explicit_lma, diags)) { free(sec_name); ok = false; break; }
                            has_lma = true;
                            if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
                        }
                    }
                    if (ld_peek(&ts, 0)->kind != LD_TOK_LBRACE) {
                        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, (size_t)st->line, 0,
                                 "Expected '{' in SECTIONS output section '%s'", sec_name);
                        free(sec_name);
                        ok = false;
                        break;
                    }
                    ts.pos++;

                    if (ctx.out_sec_count == ctx.out_sec_cap) {
                        ctx.out_sec_cap = ctx.out_sec_cap == 0 ? 16 : ctx.out_sec_cap * 2;
                        ctx.out_secs = (LdOutSec *)ak_realloc(ctx.out_secs, ctx.out_sec_cap * sizeof(LdOutSec));
                    }
                    size_t os_idx = ctx.out_sec_count++;
                    LdOutSec *os = &ctx.out_secs[os_idx];
                    memset(os, 0, sizeof(*os));
                    os->name = sec_name;
                    os->vaddr = has_vma ? explicit_vma : ctx.dot;
                    os->lma = has_lma ? explicit_lma : os->vaddr;
                    os->align = 1;
                    os->is_discard = (strcmp(sec_name, "/DISCARD/") == 0);
                    os->is_nobits = (!os->is_discard && (strcmp(sec_name, ".bss") == 0 || strncmp(sec_name, ".bss.", 5) == 0));
                    os->flags = AK_SHF_ALLOC;
                    if (os->is_nobits) os->flags |= AK_SHF_WRITE;

                    /* Parse output section body */
                    while (ok && ld_peek(&ts, 0)->kind != LD_TOK_EOF && ld_peek(&ts, 0)->kind != LD_TOK_RBRACE) {
                        const LdTok *it = ld_peek(&ts, 0);
                        if (it->kind == LD_TOK_SEMI) { ts.pos++; continue; }
                        if (it->kind == LD_TOK_IDENT && it->text &&
                            (strcmp(it->text, "PROVIDE") == 0 || strcmp(it->text, "PROVIDE_HIDDEN") == 0)) {
                            ts.pos++;
                            if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) {
                                ts.pos++;
                                const LdTok *sn = ld_peek(&ts, 0);
                                if (sn->kind == LD_TOK_IDENT && sn->text) {
                                    char *sname = ak_strdup(sn->text);
                                    ts.pos++;
                                    if (ld_peek(&ts, 0)->kind == LD_TOK_EQ) {
                                        ts.pos++;
                                        uint64_t v = 0;
                                        if (!ld_eval_expr(&ts, &ctx, 0, &v, diags)) { free(sname); ok = false; break; }
                                        ld_set_sym(&ctx, sname, v, true);
                                    }
                                    free(sname);
                                }
                                if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
                            }
                            if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
                            continue;
                        }
                        if (it->kind == LD_TOK_IDENT && ld_peek(&ts, 1)->kind == LD_TOK_EQ) {
                            char *sname = ak_strdup(it->text);
                            ts.pos += 2;
                            uint64_t v = 0;
                            if (!ld_eval_expr(&ts, &ctx, 0, &v, diags)) { free(sname); ok = false; break; }
                            if (strcmp(sname, ".") == 0) {
                                ld_pad_outsec_to(os, v);
                                ctx.dot = v;
                            } else {
                                ld_set_sym(&ctx, sname, v, false);
                            }
                            free(sname);
                            if (ld_peek(&ts, 0)->kind == LD_TOK_SEMI) ts.pos++;
                            continue;
                        }
                        bool keep_wrap = false;
                        if (it->kind == LD_TOK_IDENT && it->text && strcmp(it->text, "KEEP") == 0) {
                            keep_wrap = true;
                            ts.pos++;
                            if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) ts.pos++;
                            it = ld_peek(&ts, 0);
                        }
                        if ((it->kind == LD_TOK_STAR || (it->kind == LD_TOK_IDENT && it->text && it->text[0] == '*')) &&
                            ld_peek(&ts, 1)->kind == LD_TOK_LPAREN) {
                            ts.pos += 2; /* skip *( */
                            while (ld_peek(&ts, 0)->kind != LD_TOK_EOF && ld_peek(&ts, 0)->kind != LD_TOK_RPAREN) {
                                const LdTok *pt = ld_peek(&ts, 0);
                                if (pt->kind == LD_TOK_IDENT && pt->text) {
                                    const char *pat = pt->text;
                                    if (strcmp(pat, "SORT") == 0 || strcmp(pat, "SORT_BY_NAME") == 0 ||
                                        strcmp(pat, "SORT_BY_ALIGNMENT") == 0) {
                                        ts.pos++;
                                        if (ld_peek(&ts, 0)->kind == LD_TOK_LPAREN) ts.pos++;
                                        continue;
                                    }
                                    if (strcmp(pat, "COMMON") == 0) {
                                        for (size_t gi = 0; gi < gsym_count; gi++) {
                                            if (gsyms[gi].defined && gsyms[gi].is_common && !common_placed[gi]) {
                                                uint64_t al = gsyms[gi].value > 0 ? gsyms[gi].value : 8ULL;
                                                if (al > os->align) os->align = al;
                                                uint64_t nd = (ctx.dot + al - 1ULL) & ~(al - 1ULL);
                                                if (os->size == 0 && os->data.len == 0 && !has_vma) {
                                                    os->vaddr = nd;
                                                    if (!has_lma) os->lma = nd;
                                                }
                                                ld_pad_outsec_to(os, nd);
                                                gsyms[gi].common_bss_off = (size_t)(nd - os->vaddr);
                                                gsyms[gi].sec_idx = (uint16_t)(os_idx + 1); /* tag output sec */
                                                os->size = (nd + gsyms[gi].size) - os->vaddr;
                                                if (!os->is_nobits && !os->is_discard && gsyms[gi].size > 0) {
                                                    ld_pad_outsec_to(os, nd + gsyms[gi].size);
                                                }
                                                ctx.dot = nd + gsyms[gi].size;
                                                common_placed[gi] = true;
                                            }
                                        }
                                        ts.pos++;
                                        continue;
                                    }
                                    /* Match object input sections */
                                    for (size_t oi = 0; oi < obj_count; oi++) {
                                        const ElfObj *o = objs[oi].ptr;
                                        for (size_t si = 1; si < o->sec_count; si++) {
                                            if (ctx.places[oi][si].placed) continue;
                                            const ElfObjSection *isec = &o->secs[si];
                                            if (!os->is_discard && !(isec->flags & AK_SHF_ALLOC)) continue;
                                            if (!ld_wildcard_match(pat, isec->name)) continue;
                                            ctx.places[oi][si].placed = true;
                                            ctx.places[oi][si].out_sec_idx = os_idx;
                                            if (os->is_discard) continue;
                                            uint64_t al = isec->align > 0 ? isec->align : 1ULL;
                                            if (al > os->align) os->align = al;
                                            uint64_t nd = (ctx.dot + al - 1ULL) & ~(al - 1ULL);
                                            if (os->size == 0 && os->data.len == 0 && !has_vma) {
                                                os->vaddr = nd;
                                                if (!has_lma) os->lma = nd;
                                            }
                                            if (isec->type != AK_SHT_NOBITS && os->is_nobits) {
                                                /* Upgrade section from NOBITS to PROGBITS if initialized data enters */
                                                os->is_nobits = false;
                                                if (os->size > 0) {
                                                    uint8_t *z = (uint8_t *)ak_calloc(1, os->size);
                                                    lv_append(&os->data, z, os->size);
                                                    free(z);
                                                }
                                            }
                                            ld_pad_outsec_to(os, nd);
                                            ctx.places[oi][si].offset = (size_t)(nd - os->vaddr);
                                            if (!os->is_nobits) {
                                                if (isec->data && isec->size > 0) {
                                                    lv_append(&os->data, isec->data, isec->size);
                                                } else if (isec->size > 0) {
                                                    uint8_t *z = (uint8_t *)ak_calloc(1, isec->size);
                                                    lv_append(&os->data, z, isec->size);
                                                    free(z);
                                                }
                                            }
                                            os->flags |= isec->flags;
                                            os->size = (nd + isec->size) - os->vaddr;
                                            ctx.dot = nd + isec->size;
                                        }
                                    }
                                }
                                ts.pos++;
                            }
                            if (ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
                            if (keep_wrap && ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) ts.pos++;
                            continue;
                        }
                        if (keep_wrap && ld_peek(&ts, 0)->kind == LD_TOK_RPAREN) { ts.pos++; continue; }
                        ts.pos++;
                    }
                    if (ld_peek(&ts, 0)->kind == LD_TOK_RBRACE) ts.pos++;
                    if (ld_peek(&ts, 0)->kind == LD_TOK_COLON) {
                        ts.pos++;
                        const LdTok *ph = ld_peek(&ts, 0);
                        if (ph->kind == LD_TOK_IDENT && ph->text) {
                            os->phdr_name = ak_strdup(ph->text);
                            os->phdr_assigned = true;
                            ts.pos++;
                        }
                    }
                    if (ld_peek(&ts, 0)->kind == LD_TOK_EQ) {
                        ts.pos++;
                        uint64_t fill_v = 0;
                        ld_eval_expr(&ts, &ctx, 0, &fill_v, diags);
                    }
                    continue;
                }
                ts.pos++;
            }
            if (ld_peek(&ts, 0)->kind == LD_TOK_RBRACE) ts.pos++;
            continue;
        }
        ts.pos++;
    }

    if (!ok) {
        ld_tok_stream_free(&ts);
        free(common_placed);
        for (size_t oi = 0; oi < obj_count; oi++) free(ctx.places[oi]);
        free(ctx.places);
        for (size_t i = 0; i < ctx.out_sec_count; i++) {
            free(ctx.out_secs[i].name); free(ctx.out_secs[i].phdr_name); free(ctx.out_secs[i].data.buf);
        }
        free(ctx.out_secs);
        for (size_t i = 0; i < ctx.sym_count; i++) free(ctx.syms[i].name);
        free(ctx.syms);
        for (size_t i = 0; i < ctx.phdr_count; i++) free(ctx.phdrs[i].name);
        free(ctx.phdrs);
        return false;
    }

    /* Check any unplaced ALLOC input sections and place into matching output section (or create one) */
    for (size_t oi = 0; oi < obj_count; oi++) {
        const ElfObj *o = objs[oi].ptr;
        for (size_t si = 1; si < o->sec_count; si++) {
            if (ctx.places[oi][si].placed) continue;
            const ElfObjSection *isec = &o->secs[si];
            if (!(isec->flags & AK_SHF_ALLOC)) continue;
            const char *fb_name = (isec->type == AK_SHT_NOBITS) ? ".bss"
                                : (isec->flags & AK_SHF_EXECINSTR) ? ".text"
                                : (isec->flags & AK_SHF_WRITE) ? ".data" : ".rodata";
            ssize_t match = -1;
            for (size_t k = 0; k < ctx.out_sec_count; k++) {
                if (!ctx.out_secs[k].is_discard && strcmp(ctx.out_secs[k].name, isec->name) == 0) {
                    match = (ssize_t)k; break;
                }
            }
            if (match < 0) {
                for (size_t k = 0; k < ctx.out_sec_count; k++) {
                    if (!ctx.out_secs[k].is_discard && strcmp(ctx.out_secs[k].name, fb_name) == 0) {
                        match = (ssize_t)k; break;
                    }
                }
            }
            if (match < 0) {
                if (ctx.out_sec_count == ctx.out_sec_cap) {
                    ctx.out_sec_cap = ctx.out_sec_cap == 0 ? 16 : ctx.out_sec_cap * 2;
                    ctx.out_secs = (LdOutSec *)ak_realloc(ctx.out_secs, ctx.out_sec_cap * sizeof(LdOutSec));
                }
                match = (ssize_t)ctx.out_sec_count++;
                LdOutSec *nos = &ctx.out_secs[match];
                memset(nos, 0, sizeof(*nos));
                nos->name = ak_strdup(fb_name);
                nos->align = isec->align > 0 ? isec->align : 8ULL;
                uint64_t nd = (ctx.dot + nos->align - 1ULL) & ~(nos->align - 1ULL);
                nos->vaddr = nd; nos->lma = nd;
                nos->flags = isec->flags;
                nos->is_nobits = (isec->type == AK_SHT_NOBITS);
                ctx.dot = nd;
            }
            /* Note: inserting into middle would shift subsequent VMAs, so append only to last section or fallback at dot */
            LdOutSec *os = &ctx.out_secs[match];
            if ((size_t)match != ctx.out_sec_count - 1 && os->size > 0) {
                /* Create dedicated trailing fallback section to avoid overlapping following sections */
                if (ctx.out_sec_count == ctx.out_sec_cap) {
                    ctx.out_sec_cap = ctx.out_sec_cap == 0 ? 16 : ctx.out_sec_cap * 2;
                    ctx.out_secs = (LdOutSec *)ak_realloc(ctx.out_secs, ctx.out_sec_cap * sizeof(LdOutSec));
                }
                match = (ssize_t)ctx.out_sec_count++;
                os = &ctx.out_secs[match];
                memset(os, 0, sizeof(*os));
                os->name = ak_strdup(isec->name);
                os->align = isec->align > 0 ? isec->align : 8ULL;
                uint64_t nd = (ctx.dot + os->align - 1ULL) & ~(os->align - 1ULL);
                os->vaddr = nd; os->lma = nd;
                os->flags = isec->flags;
                os->is_nobits = (isec->type == AK_SHT_NOBITS);
                ctx.dot = nd;
            }
            uint64_t al = isec->align > 0 ? isec->align : 1ULL;
            if (al > os->align) os->align = al;
            uint64_t base = os->vaddr + os->size;
            uint64_t nd = (base + al - 1ULL) & ~(al - 1ULL);
            ld_pad_outsec_to(os, nd);
            ctx.places[oi][si].placed = true;
            ctx.places[oi][si].out_sec_idx = (size_t)match;
            ctx.places[oi][si].offset = (size_t)(nd - os->vaddr);
            if (!os->is_nobits) {
                if (isec->data && isec->size > 0) lv_append(&os->data, isec->data, isec->size);
                else if (isec->size > 0) {
                    uint8_t *z = (uint8_t *)ak_calloc(1, isec->size);
                    lv_append(&os->data, z, isec->size);
                    free(z);
                }
            }
            os->flags |= isec->flags;
            os->size = (nd + isec->size) - os->vaddr;
            if (nd + isec->size > ctx.dot) ctx.dot = nd + isec->size;
        }
    }

    /* Check undefined symbols in relocs (excluding linker-script-defined symbols!) */
    for (size_t oi = 0; oi < obj_count; oi++) {
        const ElfObj *o = objs[oi].ptr;
        for (size_t si = 1; si < o->sec_count; si++) {
            if (!ctx.places[oi][si].placed || ctx.out_secs[ctx.places[oi][si].out_sec_idx].is_discard) continue;
            const ElfObjSection *s = &o->secs[si];
            for (size_t ri = 0; ri < s->rela_count; ri++) {
                const ElfObjRela *r = &s->relas[ri];
                if (r->sym_index == 0 || r->sym_index >= o->sym_count) continue;
                const ElfObjSym *sym = &o->syms[r->sym_index];
                if (sym->bind == AK_STB_LOCAL || sym->sec_index != AK_SHN_UNDEF) continue;
                if (!sym->name || !sym->name[0]) continue;
                uint64_t dummy = 0;
                if (!ld_lookup_sym(&ctx, sym->name, &dummy)) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Undefined symbol '%s' referenced in '%s'", sym->name, o->origin);
                    ok = false;
                }
            }
        }
    }

    const char *eff_entry = default_entry;
    if (has_script_entry && (!cfg->entry_symbol || !cfg->entry_symbol[0] || strcmp(cfg->entry_symbol, "_start") == 0)) {
        eff_entry = script_entry;
    }
    uint64_t entry_vaddr = 0;
    if (cfg->kind != LINK_SHARED_LIB) {
        if (!ld_lookup_sym(&ctx, eff_entry, &entry_vaddr)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Undefined entry symbol '%s'", eff_entry);
            ok = false;
        }
    }

    /* Apply relocations against exact output section VMAs */
    for (size_t oi = 0; oi < obj_count && ok; oi++) {
        const ElfObj *o = objs[oi].ptr;
        for (size_t si = 1; si < o->sec_count && ok; si++) {
            if (!ctx.places[oi][si].placed) continue;
            LdOutSec *os = &ctx.out_secs[ctx.places[oi][si].out_sec_idx];
            if (os->is_discard || os->is_nobits) continue;
            size_t sec_off = ctx.places[oi][si].offset;
            const ElfObjSection *s = &o->secs[si];

            for (size_t ri = 0; ri < s->rela_count && ok; ri++) {
                const ElfObjRela *r = &s->relas[ri];
                if (r->sym_index >= o->sym_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Out-of-bounds relocation symbol index %u in '%s'", r->sym_index, o->origin);
                    ok = false; break;
                }
                uint64_t pw = (r->type == AK_R_X86_64_NONE || r->type == AK_R_AARCH64_NONE) ? 0u
                            : (r->type == AK_R_X86_64_64 || r->type == AK_R_X86_64_PC64 || r->type == AK_R_AARCH64_ABS64) ? 8u
                            : 4u;
                if (r->offset > s->size || pw > s->size - r->offset) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Out-of-bounds relocation offset in '%s:%s'", o->origin, s->name);
                    ok = false; break;
                }
                const ElfObjSym *sym = &o->syms[r->sym_index];
                uint64_t P = os->vaddr + sec_off + r->offset;
                uint8_t *patch = os->data.buf + sec_off + r->offset;
                uint64_t S = 0;
                if (sym->bind != AK_STB_LOCAL && sym->name && sym->name[0]) {
                    ld_lookup_sym(&ctx, sym->name, &S);
                } else if (sym->sec_index == AK_SHN_ABS) {
                    S = sym->value;
                } else if (sym->sec_index > 0 && sym->sec_index < o->sec_count && ctx.places[oi][sym->sec_index].placed) {
                    const LdSecPlace *tpl = &ctx.places[oi][sym->sec_index];
                    S = ctx.out_secs[tpl->out_sec_idx].vaddr + tpl->offset + sym->value;
                }

                if (eff_machine == AK_EM_X86_64) {
                    switch (r->type) {
                        case AK_R_X86_64_NONE: break;
                        case AK_R_X86_64_PC32:
                        case AK_R_X86_64_PLT32: {
                            int64_t val = (int64_t)S + r->addend - (int64_t)P;
                            int32_t v32 = (int32_t)val;
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        case AK_R_X86_64_GOTPCREL:
                        case AK_R_X86_64_GOTPCRELX:
                        case AK_R_X86_64_REX_GOTPCRELX: {
                            if (r->offset >= 2 && (sec_off + r->offset) >= 2 && patch[-2] == 0x8Bu) {
                                patch[-2] = 0x8Du;
                            }
                            int32_t v32 = (int32_t)((int64_t)S + r->addend - (int64_t)P);
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        case AK_R_X86_64_64: {
                            uint64_t val64 = S + (uint64_t)r->addend;
                            memcpy(patch, &val64, 8);
                            break;
                        }
                        case AK_R_X86_64_PC64: {
                            int64_t val64 = (int64_t)S + r->addend - (int64_t)P;
                            memcpy(patch, &val64, 8);
                            break;
                        }
                        case AK_R_X86_64_32:
                        case AK_R_X86_64_32S: {
                            uint32_t v32 = (uint32_t)((int64_t)S + r->addend);
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        default:
                            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                     "Unsupported x86-64 relocation type %u in '%s'", r->type, o->origin);
                            ok = false; break;
                    }
                } else {
                    switch (r->type) {
                        case AK_R_AARCH64_NONE: break;
                        case AK_R_AARCH64_ABS64: {
                            uint64_t val64 = S + (uint64_t)r->addend;
                            memcpy(patch, &val64, 8);
                            break;
                        }
                        case AK_R_AARCH64_PREL32: {
                            int32_t v32 = (int32_t)((int64_t)S + r->addend - (int64_t)P);
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        default:
                            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                     "Unsupported AArch64 relocation type %u in '%s'", r->type, o->origin);
                            ok = false; break;
                    }
                }
            }
        }
    }

    if (ok) {
        /* Build PT_LOAD segments */
        LinkPhdr64 phs[32];
        memset(phs, 0, sizeof(phs));
        uint16_t phnum = 0;

        typedef struct {
            int ph_idx;
            uint32_t p_flags;
            size_t first_sec;
            size_t last_sec;
        } SegRange;
        SegRange segs[32];
        size_t seg_cnt = 0;

        /* Map non-discard, non-empty sections (or keep empty script sections if needed; skip empty NOBITS only if size==0?) */
        int *sec_to_seg = (int *)ak_malloc((ctx.out_sec_count + 1) * sizeof(int));
        for (size_t i = 0; i < ctx.out_sec_count; i++) {
            sec_to_seg[i] = -1;
            LdOutSec *os = &ctx.out_secs[i];
            if (os->is_discard) continue;
            uint32_t sflags = 4u;
            if (os->flags & AK_SHF_WRITE) sflags |= 2u;
            if (os->flags & AK_SHF_EXECINSTR) sflags |= 1u;

            if (has_phdrs_block && os->phdr_assigned && os->phdr_name) {
                for (size_t p = 0; p < ctx.phdr_count; p++) {
                    if (strcmp(ctx.phdrs[p].name, os->phdr_name) == 0 && ctx.phdrs[p].has_flags) {
                        sflags = ctx.phdrs[p].p_flags;
                        break;
                    }
                }
            }

            if (seg_cnt > 0) {
                SegRange *prev = &segs[seg_cnt - 1];
                LdOutSec *pos = &ctx.out_secs[prev->last_sec];
                bool same_phdr = (!has_phdrs_block)
                                     ? (prev->p_flags == sflags)
                                     : (os->phdr_assigned && pos->phdr_assigned &&
                                        strcmp(os->phdr_name, pos->phdr_name) == 0);
                /* Ensure no huge virtual address gap (> 16MB) splits cleanly */
                bool close_va = (os->vaddr >= pos->vaddr + pos->size &&
                                 (os->vaddr - (pos->vaddr + pos->size)) < 0x100000ULL);
                if (same_phdr && close_va) {
                    prev->last_sec = i;
                    sec_to_seg[i] = (int)(seg_cnt - 1);
                    continue;
                }
            }
            if (seg_cnt < 32) {
                segs[seg_cnt].ph_idx = (int)seg_cnt;
                segs[seg_cnt].p_flags = sflags;
                segs[seg_cnt].first_sec = i;
                segs[seg_cnt].last_sec = i;
                sec_to_seg[i] = (int)seg_cnt;
                seg_cnt++;
            }
        }
        phnum = (uint16_t)seg_cnt;
        size_t hdr_end = sizeof(LinkEhdr64) + (size_t)phnum * sizeof(LinkPhdr64);
        size_t cur_file_off = align_up_sz(hdr_end, 0x1000u);

        for (size_t si = 0; si < seg_cnt; si++) {
            const LdOutSec *fs = &ctx.out_secs[segs[si].first_sec];
            uint64_t seg_va = fs->vaddr;
            uint64_t seg_pa = fs->lma;
            uint64_t page_mod = seg_va & 0xFFFULL;
            uint64_t cur_mod = cur_file_off & 0xFFFULL;
            if (cur_mod != page_mod) {
                cur_file_off += ((page_mod + 0x1000ULL - cur_mod) & 0xFFFULL);
            }
            size_t seg_foff = cur_file_off;
            size_t seg_filesz = 0;
            uint64_t seg_end_va = seg_va;

            for (size_t oi = segs[si].first_sec; oi <= segs[si].last_sec; oi++) {
                if (sec_to_seg[oi] != (int)si) continue;
                LdOutSec *os = &ctx.out_secs[oi];
                os->file_off = seg_foff + (size_t)(os->vaddr - seg_va);
                if (!os->is_nobits) {
                    size_t end_f = os->file_off + os->data.len;
                    if (end_f - seg_foff > seg_filesz) seg_filesz = end_f - seg_foff;
                    if (end_f > cur_file_off) cur_file_off = end_f;
                }
                if (os->vaddr + os->size > seg_end_va) seg_end_va = os->vaddr + os->size;
            }
            cur_file_off = align_up_sz(cur_file_off, 0x1000u);
            phs[si].p_type = 1; /* PT_LOAD */
            phs[si].p_flags = segs[si].p_flags;
            phs[si].p_offset = seg_foff;
            phs[si].p_vaddr = seg_va;
            phs[si].p_paddr = seg_pa;
            phs[si].p_filesz = seg_filesz;
            phs[si].p_memsz = seg_end_va - seg_va;
            phs[si].p_align = 0x1000;
        }
        free(sec_to_seg);

        /* Build .symtab, .strtab, .shstrtab */
        LVec shstr = {0}, strtab = {0}, symtab = {0};
        lv_add_str(&shstr, "");
        lv_add_str(&strtab, "");
        LinkSym64 null_sym = {0};
        lv_append(&symtab, &null_sym, sizeof(null_sym));

        for (size_t i = 0; i < gsym_count; i++) {
            if (!gsyms[i].defined) continue;
            uint64_t va = 0;
            if (!ld_lookup_sym(&ctx, gsyms[i].name, &va)) continue;
            LinkSym64 ls = {0};
            ls.st_name = lv_add_str(&strtab, gsyms[i].name);
            uint8_t stype = gsyms[i].type == AK_STT_NOTYPE ? AK_STT_FUNC : gsyms[i].type;
            ls.st_info = (uint8_t)((gsyms[i].bind << 4) | (stype & 0xFu));
            ls.st_shndx = (gsyms[i].sec_idx == AK_SHN_ABS) ? AK_SHN_ABS : 1;
            ls.st_value = va;
            ls.st_size = gsyms[i].size;
            lv_append(&symtab, &ls, sizeof(ls));
        }
        for (size_t i = 0; i < ctx.sym_count; i++) {
            LinkSym64 ls = {0};
            ls.st_name = lv_add_str(&strtab, ctx.syms[i].name);
            ls.st_info = (uint8_t)((AK_STB_GLOBAL << 4) | AK_STT_NOTYPE);
            ls.st_shndx = AK_SHN_ABS;
            ls.st_value = ctx.syms[i].value;
            lv_append(&symtab, &ls, sizeof(ls));
        }

        uint16_t emitted_out_cnt = 0;
        for (size_t i = 0; i < ctx.out_sec_count; i++) {
            if (!ctx.out_secs[i].is_discard) emitted_out_cnt++;
        }
        uint16_t num_shdrs = (uint16_t)(1 + emitted_out_cnt + 3); /* NULL + sections + symtab + strtab + shstrtab */

        uint32_t *shn_out = (uint32_t *)ak_calloc(ctx.out_sec_count + 1, sizeof(uint32_t));
        for (size_t i = 0; i < ctx.out_sec_count; i++) {
            if (!ctx.out_secs[i].is_discard) shn_out[i] = lv_add_str(&shstr, ctx.out_secs[i].name);
        }
        uint32_t shn_symtab = lv_add_str(&shstr, ".symtab");
        uint32_t shn_strtab = lv_add_str(&shstr, ".strtab");
        uint32_t shn_shstrtab = lv_add_str(&shstr, ".shstrtab");

        size_t symtab_off = align_up_sz(cur_file_off, 8u);
        size_t strtab_off = align_up_sz(symtab_off + symtab.len, 8u);
        size_t shstr_off = align_up_sz(strtab_off + strtab.len, 8u);
        size_t shdr_off = align_up_sz(shstr_off + shstr.len, 8u);
        size_t total_sz = shdr_off + (size_t)num_shdrs * sizeof(LinkShdr64);

        uint8_t *img = (uint8_t *)ak_calloc(1, total_sz);
        LinkEhdr64 eh = {0};
        eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
        eh.e_ident[4] = 2; eh.e_ident[5] = 1; eh.e_ident[6] = 1;
        eh.e_type = AK_ET_EXEC;
        eh.e_machine = eff_machine;
        eh.e_version = 1;
        eh.e_entry = entry_vaddr;
        eh.e_phoff = sizeof(LinkEhdr64);
        eh.e_shoff = shdr_off;
        eh.e_ehsize = sizeof(LinkEhdr64);
        eh.e_phentsize = sizeof(LinkPhdr64);
        eh.e_phnum = phnum;
        eh.e_shentsize = sizeof(LinkShdr64);
        eh.e_shnum = num_shdrs;
        eh.e_shstrndx = (uint16_t)(num_shdrs - 1);
        memcpy(img, &eh, sizeof(eh));
        if (phnum > 0) memcpy(img + sizeof(LinkEhdr64), phs, (size_t)phnum * sizeof(LinkPhdr64));

        LinkShdr64 *sh = (LinkShdr64 *)ak_calloc(num_shdrs, sizeof(LinkShdr64));
        uint16_t si = 1;
        for (size_t i = 0; i < ctx.out_sec_count; i++) {
            const LdOutSec *os = &ctx.out_secs[i];
            if (os->is_discard) continue;
            if (!os->is_nobits && os->data.len > 0) {
                memcpy(img + os->file_off, os->data.buf, os->data.len);
            }
            sh[si].sh_name = shn_out[i];
            sh[si].sh_type = os->is_nobits ? AK_SHT_NOBITS : AK_SHT_PROGBITS;
            sh[si].sh_flags = os->flags;
            sh[si].sh_addr = os->vaddr;
            sh[si].sh_offset = os->file_off;
            sh[si].sh_size = os->size;
            sh[si].sh_addralign = os->align > 0 ? os->align : 1;
            si++;
        }

        if (symtab.len > 0) memcpy(img + symtab_off, symtab.buf, symtab.len);
        if (strtab.len > 0) memcpy(img + strtab_off, strtab.buf, strtab.len);
        if (shstr.len > 0) memcpy(img + shstr_off, shstr.buf, shstr.len);

        uint16_t str_idx = si + 1;
        sh[si].sh_name = shn_symtab; sh[si].sh_type = AK_SHT_SYMTAB; sh[si].sh_offset = symtab_off;
        sh[si].sh_size = symtab.len; sh[si].sh_link = str_idx; sh[si].sh_info = 1;
        sh[si].sh_addralign = 8; sh[si].sh_entsize = sizeof(LinkSym64); si++;

        sh[si].sh_name = shn_strtab; sh[si].sh_type = AK_SHT_STRTAB; sh[si].sh_offset = strtab_off;
        sh[si].sh_size = strtab.len; sh[si].sh_addralign = 1; si++;

        sh[si].sh_name = shn_shstrtab; sh[si].sh_type = AK_SHT_STRTAB; sh[si].sh_offset = shstr_off;
        sh[si].sh_size = shstr.len; sh[si].sh_addralign = 1;

        memcpy(img + shdr_off, sh, (size_t)num_shdrs * sizeof(LinkShdr64));
        free(sh);
        free(shn_out);

        FILE *out_f = fopen(cfg->output_path, "wb");
        if (!out_f) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Cannot create linked binary '%s': %s", cfg->output_path, strerror(errno));
            ok = false;
        } else {
            size_t wr = fwrite(img, 1, total_sz, out_f);
            fclose(out_f);
            if (wr != total_sz) {
                diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                         "Short write on linked binary '%s'", cfg->output_path);
                ok = false;
            } else {
                chmod(cfg->output_path, 0755);
            }
        }
        free(img);
        free(shstr.buf);
        free(strtab.buf);
        free(symtab.buf);
    }

    ld_tok_stream_free(&ts);
    free(common_placed);
    for (size_t oi = 0; oi < obj_count; oi++) free(ctx.places[oi]);
    free(ctx.places);
    for (size_t i = 0; i < ctx.out_sec_count; i++) {
        free(ctx.out_secs[i].name); free(ctx.out_secs[i].phdr_name); free(ctx.out_secs[i].data.buf);
    }
    free(ctx.out_secs);
    for (size_t i = 0; i < ctx.sym_count; i++) free(ctx.syms[i].name);
    free(ctx.syms);
    for (size_t i = 0; i < ctx.phdr_count; i++) free(ctx.phdrs[i].name);
    free(ctx.phdrs);
    return ok;
}

bool aksum_link(const LinkConfig *cfg, DiagList *diags) {
    if (!cfg || !cfg->output_path) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "Invalid linker configuration");
        return false;
    }

    /* 1. Collect initial objects and archive pools */
    LinkActiveObj *objs = NULL;
    size_t obj_count = 0, obj_cap = 0;

    ElfObj *ar_pool = NULL;
    size_t ar_pool_count = 0, ar_pool_cap = 0;

    #define PUSH_OBJ_PTR(p, is_own) do { \
        if (obj_count == obj_cap) { \
            obj_cap = obj_cap == 0 ? 16 : obj_cap * 2; \
            objs = (LinkActiveObj *)ak_realloc(objs, obj_cap * sizeof(LinkActiveObj)); \
        } \
        objs[obj_count].owned = (is_own); \
        if (is_own) { objs[obj_count].obj = *(p); objs[obj_count].ptr = &objs[obj_count].obj; } \
        else { memset(&objs[obj_count].obj, 0, sizeof(ElfObj)); objs[obj_count].ptr = (p); } \
        obj_count++; \
    } while (0)

    for (size_t i = 0; i < cfg->mem_obj_count; i++) {
        if (cfg->mem_objs[i]) PUSH_OBJ_PTR(cfg->mem_objs[i], false);
    }

    bool ok = true;
    for (size_t i = 0; i < cfg->input_path_count; i++) {
        const char *path = cfg->input_paths[i];
        if (is_ar_file(path)) {
            ElfObj *members = NULL;
            size_t mcnt = 0;
            if (!elf_ar_read_members(path, &members, &mcnt, diags)) {
                ok = false;
                break;
            }
            for (size_t m = 0; m < mcnt; m++) {
                if (ar_pool_count == ar_pool_cap) {
                    ar_pool_cap = ar_pool_cap == 0 ? 32 : ar_pool_cap * 2;
                    ar_pool = (ElfObj *)ak_realloc(ar_pool, ar_pool_cap * sizeof(ElfObj));
                }
                ar_pool[ar_pool_count++] = members[m];
            }
            free(members);
        } else {
            ElfObj tmp;
            if (!elf_obj_read_rel_file(path, &tmp, diags)) {
                ok = false;
                break;
            }
            PUSH_OBJ_PTR(&tmp, true);
        }
    }

    if (!ok) goto cleanup_early;

    /* 2. Fixed-point archive resolution */
    bool *ar_used = ar_pool_count > 0 ? (bool *)ak_calloc(ar_pool_count, sizeof(bool)) : NULL;
    const char *entry_sym = (cfg->entry_symbol && cfg->entry_symbol[0]) ? cfg->entry_symbol : "_start";

    bool changed = true;
    while (changed && ar_pool_count > 0) {
        changed = false;
        /* Collect currently defined and referenced undefined symbols */
        for (size_t m = 0; m < ar_pool_count; m++) {
            if (ar_used[m]) continue;
            const ElfObj *cand = &ar_pool[m];
            bool needed = false;
            for (size_t s = 1; s < cand->sym_count && !needed; s++) {
                const ElfObjSym *cs = &cand->syms[s];
                if (cs->sec_index == AK_SHN_UNDEF || cs->bind == AK_STB_LOCAL || !cs->name[0]) continue;
                /* Check if entry_sym or any undefined symbol in active objs matches */
                bool is_def_already = false;
                bool is_ref_undef = (cfg->kind != LINK_SHARED_LIB && strcmp(cs->name, entry_sym) == 0);
                for (size_t oi = 0; oi < obj_count; oi++) {
                    const ElfObj *ao = objs[oi].ptr;
                    for (size_t as = 1; as < ao->sym_count; as++) {
                        const ElfObjSym *asym = &ao->syms[as];
                        if (strcmp(asym->name, cs->name) != 0) continue;
                        if (asym->sec_index != AK_SHN_UNDEF && asym->bind != AK_STB_LOCAL) {
                            is_def_already = true;
                        } else if (asym->sec_index == AK_SHN_UNDEF) {
                            is_ref_undef = true;
                        }
                    }
                }
                if (!is_def_already && is_ref_undef) needed = true;
            }
            if (needed) {
                ar_used[m] = true;
                PUSH_OBJ_PTR(&ar_pool[m], true);
                memset(&ar_pool[m], 0, sizeof(ElfObj));
                changed = true;
            }
        }
    }
    free(ar_used);

    if (obj_count == 0) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "Linker received no input object files");
        ok = false;
        goto cleanup_early;
    }

    uint16_t eff_machine = cfg->machine;
    for (size_t oi = 0; oi < obj_count; oi++) {
        uint16_t om = objs[oi].ptr->machine ? objs[oi].ptr->machine : AK_EM_X86_64;
        if (eff_machine == 0) {
            eff_machine = om;
        } else if (om != eff_machine) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Incompatible ELF machine architecture %u vs %u in '%s'",
                     om, eff_machine, objs[oi].ptr->origin);
            ok = false;
            goto cleanup_early;
        }
    }
    if (eff_machine == 0) eff_machine = AK_EM_X86_64;
    if (eff_machine != AK_EM_X86_64 && eff_machine != AK_EM_AARCH64) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Unsupported ELF target machine architecture %u", eff_machine);
        ok = false;
        goto cleanup_early;
    }
    bool is_arm64 = (eff_machine == AK_EM_AARCH64);

    /* 3. Merge sections across active objects */
    SecPlacement **placements = (SecPlacement **)ak_calloc(obj_count, sizeof(SecPlacement *));
    LVec text_buf = {0}, rodata_buf = {0}, data_buf = {0};
    size_t bss_size = 0;

    for (size_t oi = 0; oi < obj_count; oi++) {
        const ElfObj *o = objs[oi].ptr;
        placements[oi] = (SecPlacement *)ak_calloc(o->sec_count, sizeof(SecPlacement));
        for (size_t si = 1; si < o->sec_count; si++) {
            const ElfObjSection *s = &o->secs[si];
            SecBucket b = classify_section(s);
            placements[oi][si].bucket = b;
            size_t align = s->align > 0 ? (size_t)s->align : 1;
            if (b == SEC_BUCKET_TEXT) {
                placements[oi][si].offset = lv_align(&text_buf, align);
                lv_append(&text_buf, s->data, s->size);
            } else if (b == SEC_BUCKET_RODATA) {
                placements[oi][si].offset = lv_align(&rodata_buf, align);
                lv_append(&rodata_buf, s->data, s->size);
            } else if (b == SEC_BUCKET_DATA) {
                placements[oi][si].offset = lv_align(&data_buf, align);
                if (s->data) {
                    lv_append(&data_buf, s->data, s->size);
                } else if (s->size > 0) {
                    uint8_t *z = (uint8_t *)ak_calloc(1, s->size);
                    lv_append(&data_buf, z, s->size);
                    free(z);
                }
            } else if (b == SEC_BUCKET_BSS) {
                bss_size = align_up_sz(bss_size, align);
                placements[oi][si].offset = bss_size;
                bss_size += s->size;
            }
        }
    }

    /* 4. Build global symbol table & check duplicate / undefined symbols */
    GlobalSym *gsyms = NULL;
    size_t gsym_count = 0, gsym_cap = 0;

    for (size_t oi = 0; oi < obj_count; oi++) {
        const ElfObj *o = objs[oi].ptr;
        for (size_t si = 1; si < o->sym_count; si++) {
            const ElfObjSym *sym = &o->syms[si];
            if (sym->bind == AK_STB_LOCAL || !sym->name || !sym->name[0]) continue;
            if (sym->sec_index == AK_SHN_UNDEF) continue;

            int existing = find_gsym(gsyms, gsym_count, sym->name);
            bool is_common = (sym->sec_index == AK_SHN_COMMON);
            if (existing >= 0) {
                GlobalSym *g = &gsyms[existing];
                if (g->defined) {
                    if (g->is_common && !is_common) {
                        /* Concrete definition overrides COMMON */
                    } else if (!g->is_common && is_common) {
                        continue;
                    } else if (g->bind == AK_STB_GLOBAL && sym->bind == AK_STB_GLOBAL) {
                        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                 "Duplicate symbol '%s' defined in '%s' and '%s'",
                                 sym->name, objs[g->obj_idx].ptr->origin, o->origin);
                        ok = false;
                        continue;
                    } else if (g->bind == AK_STB_GLOBAL && sym->bind == AK_STB_WEAK) {
                        continue;
                    }
                }
                g->bind = sym->bind;
                g->type = sym->type;
                g->obj_idx = oi;
                g->sec_idx = sym->sec_index;
                g->value = sym->value;
                g->size = sym->size;
                g->is_common = is_common;
                g->defined = true;
            } else {
                if (gsym_count == gsym_cap) {
                    gsym_cap = gsym_cap == 0 ? 64 : gsym_cap * 2;
                    gsyms = (GlobalSym *)ak_realloc(gsyms, gsym_cap * sizeof(GlobalSym));
                }
                GlobalSym *g = &gsyms[gsym_count++];
                memset(g, 0, sizeof(*g));
                g->name = ak_strdup(sym->name);
                g->bind = sym->bind;
                g->type = sym->type;
                g->obj_idx = oi;
                g->sec_idx = sym->sec_index;
                g->value = sym->value;
                g->size = sym->size;
                g->is_common = is_common;
                g->defined = true;
                g->dyn_import_idx = -1;
            }
        }
    }

    /* Dispatch custom -T linker script path before fixed-layout merging */
    if (cfg->linker_script && cfg->linker_script[0]) {
        if (cfg->kind != LINK_EXEC_STATIC) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Custom linker scripts (-T) only support static ELF executables");
            ok = false;
        } else if (ok) {
            ok = link_with_script(cfg, objs, obj_count, eff_machine, gsyms, gsym_count, entry_sym, diags);
        }
        free(placements);
        for (size_t i = 0; i < gsym_count; i++) free(gsyms[i].name);
        free(gsyms);
        goto cleanup_early;
    }

    /* Allocate COMMON symbols in .bss */
    for (size_t i = 0; i < gsym_count; i++) {
        if (gsyms[i].defined && gsyms[i].is_common) {
            size_t al = gsyms[i].value > 0 ? (size_t)gsyms[i].value : 8;
            bss_size = align_up_sz(bss_size, al);
            gsyms[i].common_bss_off = bss_size;
            bss_size += (size_t)gsyms[i].size;
        }
    }

    /* Scan relocations to collect dynamic imports or report undefined symbols */
    DynImport *dyn_imports = NULL;
    size_t dyn_import_count = 0, dyn_import_cap = 0;

    for (size_t oi = 0; oi < obj_count; oi++) {
        const ElfObj *o = objs[oi].ptr;
        for (size_t si = 1; si < o->sec_count; si++) {
            const ElfObjSection *s = &o->secs[si];
            if (placements[oi][si].bucket == SEC_BUCKET_NONE) continue;
            for (size_t ri = 0; ri < s->rela_count; ri++) {
                const ElfObjRela *r = &s->relas[ri];
                if (r->sym_index == 0 || r->sym_index >= o->sym_count) continue;
                const ElfObjSym *sym = &o->syms[r->sym_index];
                if (sym->bind == AK_STB_LOCAL || sym->sec_index != AK_SHN_UNDEF) continue;
                if (!sym->name || !sym->name[0]) continue;

                int gi = find_gsym(gsyms, gsym_count, sym->name);
                if (gi >= 0 && gsyms[gi].defined) continue;

                if (cfg->kind == LINK_EXEC_STATIC) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Undefined symbol '%s' referenced in '%s'",
                             sym->name, o->origin);
                    ok = false;
                    continue;
                }

                /* Dynamic import */
                if (gi < 0) {
                    if (gsym_count == gsym_cap) {
                        gsym_cap = gsym_cap == 0 ? 64 : gsym_cap * 2;
                        gsyms = (GlobalSym *)ak_realloc(gsyms, gsym_cap * sizeof(GlobalSym));
                    }
                    gi = (int)gsym_count++;
                    memset(&gsyms[gi], 0, sizeof(GlobalSym));
                    gsyms[gi].name = ak_strdup(sym->name);
                    gsyms[gi].bind = AK_STB_GLOBAL;
                    gsyms[gi].type = sym->type;
                    gsyms[gi].defined = false;
                    gsyms[gi].dyn_import_idx = -1;
                }
                if (gsyms[gi].dyn_import_idx < 0) {
                    if (dyn_import_count == dyn_import_cap) {
                        dyn_import_cap = dyn_import_cap == 0 ? 16 : dyn_import_cap * 2;
                        dyn_imports = (DynImport *)ak_realloc(dyn_imports, dyn_import_cap * sizeof(DynImport));
                    }
                    int idx = (int)dyn_import_count++;
                    dyn_imports[idx].name = ak_strdup(sym->name);
                    dyn_imports[idx].got_off = 0;
                    dyn_imports[idx].plt_off = 0;
                    gsyms[gi].dyn_import_idx = idx;
                }
            }
        }
    }

    if (cfg->kind != LINK_SHARED_LIB) {
        int ei = find_gsym(gsyms, gsym_count, entry_sym);
        if (ei < 0 || !gsyms[ei].defined) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Undefined entry symbol '%s'", entry_sym);
            ok = false;
        }
    }

    if (!ok) goto cleanup_full;

    /* 5. Build ELF64 image layout */
    bool is_dyn_elf = (cfg->kind == LINK_EXEC_DYNAMIC || cfg->kind == LINK_SHARED_LIB);
    uint64_t base_vaddr = (cfg->kind == LINK_SHARED_LIB) ? 0x0ULL : 0x400000ULL;

    LVec dynstr = {0}, dynsym = {0}, dynhash = {0}, rela_dyn = {0}, dynamic_sec = {0};
    LVec plt_buf = {0}, got_buf = {0};
    const char *interp_str = is_arm64 ? "/lib/ld-linux-aarch64.so.1" : "/lib64/ld-linux-x86-64.so.2";
    size_t interp_sz = strlen(interp_str) + 1;

    /* For dynamic ELF, build .dynstr, .dynsym, .hash, .plt stubs, .got */
    uint32_t *dyn_import_sym_idx = NULL;
    uint32_t *dyn_needed_offs = NULL;
    uint32_t soname_off = 0;

    if (is_dyn_elf) {
        lv_add_str(&dynstr, "");
        LinkSym64 zsym = {0};
        lv_append(&dynsym, &zsym, sizeof(zsym));

        if (cfg->shared_lib_count > 0) {
            dyn_needed_offs = (uint32_t *)ak_malloc(cfg->shared_lib_count * sizeof(uint32_t));
            for (size_t i = 0; i < cfg->shared_lib_count; i++) {
                char sbuf[512];
                const char *sn = map_shared_lib_soname(cfg->shared_libs[i], cfg->lib_dirs,
                                                       cfg->lib_dir_count, sbuf, sizeof(sbuf));
                dyn_needed_offs[i] = lv_add_str(&dynstr, sn);
            }
        }
        if (cfg->kind == LINK_SHARED_LIB && cfg->soname && cfg->soname[0]) {
            soname_off = lv_add_str(&dynstr, cfg->soname);
        }

        if (dyn_import_count > 0) {
            dyn_import_sym_idx = (uint32_t *)ak_malloc(dyn_import_count * sizeof(uint32_t));
            for (size_t i = 0; i < dyn_import_count; i++) {
                LinkSym64 ds = {0};
                ds.st_name = lv_add_str(&dynstr, dyn_imports[i].name);
                ds.st_info = (uint8_t)((AK_STB_GLOBAL << 4) | AK_STT_FUNC);
                ds.st_shndx = AK_SHN_UNDEF;
                dyn_import_sym_idx[i] = (uint32_t)(dynsym.len / sizeof(LinkSym64));
                lv_append(&dynsym, &ds, sizeof(ds));

                /* 8-byte GOT slot + PLT trampoline (8B on x86-64, 16B on AArch64) */
                dyn_imports[i].got_off = (uint32_t)got_buf.len;
                uint64_t zero64 = 0;
                lv_append(&got_buf, &zero64, 8);

                dyn_imports[i].plt_off = (uint32_t)plt_buf.len;
                if (is_arm64) {
                    uint8_t stub[16] = {0};
                    lv_append(&plt_buf, stub, 16);
                } else {
                    uint8_t stub[8] = {0xFF, 0x25, 0, 0, 0, 0, 0x90, 0x90};
                    lv_append(&plt_buf, stub, 8);
                }
            }
        }
    }

    /* Count exported symbols for ET_DYN */
    size_t export_gsym_start_dynsym = dynsym.len / sizeof(LinkSym64);
    size_t *export_gsym_indices = NULL;
    size_t export_gsym_count = 0;
    if (cfg->kind == LINK_SHARED_LIB) {
        export_gsym_indices = (size_t *)ak_malloc((gsym_count + 1) * sizeof(size_t));
        for (size_t i = 0; i < gsym_count; i++) {
            if (!gsyms[i].defined) continue;
            LinkSym64 ds = {0};
            ds.st_name = lv_add_str(&dynstr, gsyms[i].name);
            uint8_t stype = gsyms[i].type == AK_STT_NOTYPE ? AK_STT_FUNC : gsyms[i].type;
            ds.st_info = (uint8_t)((gsyms[i].bind << 4) | (stype & 0xFu));
            ds.st_shndx = 1; /* patched once addresses known */
            ds.st_size = gsyms[i].size;
            lv_append(&dynsym, &ds, sizeof(ds));
            export_gsym_indices[export_gsym_count++] = i;
        }
    }

    /* Pre-count .rela.dyn entries (GLOB_DAT for imports + RELATIVE/64 for data) */
    size_t extra_got_relas = dyn_import_count;
    size_t data_relas = 0;
    if (is_dyn_elf) {
        for (size_t oi = 0; oi < obj_count; oi++) {
            const ElfObj *o = objs[oi].ptr;
            for (size_t si = 1; si < o->sec_count; si++) {
                if (placements[oi][si].bucket != SEC_BUCKET_DATA) continue;
                const ElfObjSection *s = &o->secs[si];
                for (size_t ri = 0; ri < s->rela_count; ri++) {
                    if (s->relas[ri].type == AK_R_X86_64_64 ||
                        s->relas[ri].type == AK_R_AARCH64_ABS64) {
                        data_relas++;
                    }
                }
            }
        }
    }
    size_t total_rela_dyn_bytes = (extra_got_relas + data_relas) * sizeof(LinkRela64);

    /* Compute section & segment file/virtual offsets */
    uint16_t phnum = 2;
    if (cfg->kind == LINK_EXEC_DYNAMIC) phnum = 5; /* PT_PHDR, PT_INTERP, PT_LOAD(RX), PT_LOAD(RW), PT_DYNAMIC */
    else if (cfg->kind == LINK_SHARED_LIB) phnum = 3; /* PT_LOAD(RX), PT_LOAD(RW), PT_DYNAMIC */

    size_t hdr_end = sizeof(LinkEhdr64) + (size_t)phnum * sizeof(LinkPhdr64);
    size_t off_interp = 0, off_hash = 0, off_dynsym = 0, off_dynstr = 0, off_rela_dyn = 0, off_plt = 0;
    size_t off_text = 0, off_rodata = 0, off_dynamic = 0, off_got = 0, off_data = 0, off_bss = 0;

    size_t cur = hdr_end;
    if (!is_dyn_elf) {
        cur = align_up_sz(cur, 0x1000u);
        off_text = cur; cur += text_buf.len;
        cur = align_up_sz(cur, 16u);
        off_rodata = cur; cur += rodata_buf.len;
    } else {
        if (cfg->kind == LINK_EXEC_DYNAMIC) {
            cur = align_up_sz(cur, 8u);
            off_interp = cur; cur += interp_sz;
        }
        /* Build hash sizes */
        size_t nsyms = dynsym.len / sizeof(LinkSym64);
        size_t nbucket = nsyms > 1 ? nsyms : 1;
        size_t hash_sz = (2 + nbucket + nsyms) * 4;

        cur = align_up_sz(cur, 8u);
        off_hash = cur; cur += hash_sz;
        cur = align_up_sz(cur, 8u);
        off_dynsym = cur; cur += dynsym.len;
        off_dynstr = cur; cur += dynstr.len;
        cur = align_up_sz(cur, 8u);
        off_rela_dyn = cur; cur += total_rela_dyn_bytes;
        cur = align_up_sz(cur, 16u);
        off_plt = cur; cur += plt_buf.len;
        cur = align_up_sz(cur, 16u);
        off_text = cur; cur += text_buf.len;
        cur = align_up_sz(cur, 16u);
        off_rodata = cur; cur += rodata_buf.len;
    }

    size_t rx_end = cur;
    size_t rw_off = align_up_sz(rx_end, 0x1000u);
    if (rw_off == 0) rw_off = 0x1000u;

    size_t rw_cur = rw_off;
    size_t dynamic_sz = 0;
    if (is_dyn_elf) {
        size_t dyn_entries = cfg->shared_lib_count + (soname_off ? 1 : 0) + 12;
        dynamic_sz = dyn_entries * sizeof(LinkDyn64);
        off_dynamic = rw_cur; rw_cur += dynamic_sz;
        rw_cur = align_up_sz(rw_cur, 8u);
        off_got = rw_cur; rw_cur += got_buf.len;
    }
    rw_cur = align_up_sz(rw_cur, 8u);
    off_data = rw_cur; rw_cur += data_buf.len;
    rw_cur = align_up_sz(rw_cur, 8u);
    off_bss = rw_cur;
    size_t rw_filesz = rw_cur - rw_off;
    size_t rw_memsz = (off_bss + bss_size) - rw_off;
    if (rw_memsz == 0) rw_memsz = 16;

    uint64_t text_vaddr = base_vaddr + off_text;
    uint64_t rodata_vaddr = base_vaddr + off_rodata;
    uint64_t data_vaddr = base_vaddr + off_data;
    uint64_t bss_vaddr = base_vaddr + off_bss;
    uint64_t plt_vaddr = base_vaddr + off_plt;
    uint64_t got_vaddr = base_vaddr + off_got;

    /* Helper lambda-like resolution for symbol virtual address */
    #define RESOLVE_GSYM_VADDR(gptr) ( \
        !(gptr)->defined ? 0ULL : \
        (gptr)->is_common ? (bss_vaddr + (gptr)->common_bss_off) : \
        ((gptr)->sec_idx == AK_SHN_ABS ? (gptr)->value : \
         (placements[(gptr)->obj_idx][(gptr)->sec_idx].bucket == SEC_BUCKET_TEXT ? (text_vaddr + placements[(gptr)->obj_idx][(gptr)->sec_idx].offset + (gptr)->value) : \
          placements[(gptr)->obj_idx][(gptr)->sec_idx].bucket == SEC_BUCKET_RODATA ? (rodata_vaddr + placements[(gptr)->obj_idx][(gptr)->sec_idx].offset + (gptr)->value) : \
          placements[(gptr)->obj_idx][(gptr)->sec_idx].bucket == SEC_BUCKET_DATA ? (data_vaddr + placements[(gptr)->obj_idx][(gptr)->sec_idx].offset + (gptr)->value) : \
          (bss_vaddr + placements[(gptr)->obj_idx][(gptr)->sec_idx].offset + (gptr)->value))))

    /* 6. Patch PLT trampolines to jump through GOT slots */
    for (size_t i = 0; i < dyn_import_count; i++) {
        uint64_t slot_va = got_vaddr + dyn_imports[i].got_off;
        if (is_arm64) {
            uint64_t plt_va = plt_vaddr + dyn_imports[i].plt_off;
            int64_t pg_delta = ((int64_t)(slot_va & ~0xFFFULL) - (int64_t)(plt_va & ~0xFFFULL)) >> 12;
            uint32_t adrp = 0x90000010u | (((uint32_t)pg_delta & 3u) << 29) |
                            ((((uint32_t)pg_delta >> 2) & 0x7FFFFu) << 5); /* ADRP X16, got_page */
            uint32_t ldr = 0xF9400211u | ((((uint32_t)(slot_va & 0xFFFU) >> 3) & 0xFFFu) << 10); /* LDR X17, [X16, lo12] */
            uint32_t br = 0xD61F0220u;  /* BR X17 */
            uint32_t nop = 0xD503201Fu; /* NOP */
            uint8_t *p = plt_buf.buf + dyn_imports[i].plt_off;
            memcpy(p + 0, &adrp, 4);
            memcpy(p + 4, &ldr, 4);
            memcpy(p + 8, &br, 4);
            memcpy(p + 12, &nop, 4);
        } else {
            uint64_t stub_rip = plt_vaddr + dyn_imports[i].plt_off + 6;
            int32_t disp = (int32_t)((int64_t)slot_va - (int64_t)stub_rip);
            memcpy(plt_buf.buf + dyn_imports[i].plt_off + 2, &disp, 4);
        }

        LinkRela64 gr = {0};
        gr.r_offset = slot_va;
        gr.r_info = (((uint64_t)dyn_import_sym_idx[i]) << 32) |
                    (uint64_t)(is_arm64 ? AK_R_AARCH64_GLOB_DAT : AK_R_X86_64_GLOB_DAT);
        gr.r_addend = 0;
        lv_append(&rela_dyn, &gr, sizeof(gr));
    }

    /* 7. Apply all relocations */
    for (size_t oi = 0; oi < obj_count; oi++) {
        const ElfObj *o = objs[oi].ptr;
        for (size_t si = 1; si < o->sec_count; si++) {
            SecBucket b = placements[oi][si].bucket;
            if (b == SEC_BUCKET_NONE || b == SEC_BUCKET_BSS) continue;
            uint8_t *sec_target = (b == SEC_BUCKET_TEXT) ? text_buf.buf :
                                  (b == SEC_BUCKET_RODATA) ? rodata_buf.buf : data_buf.buf;
            uint64_t sec_base_va = (b == SEC_BUCKET_TEXT) ? text_vaddr :
                                   (b == SEC_BUCKET_RODATA) ? rodata_vaddr : data_vaddr;
            size_t sec_off = placements[oi][si].offset;

            const ElfObjSection *s = &o->secs[si];
            for (size_t ri = 0; ri < s->rela_count && ok; ri++) {
                const ElfObjRela *r = &s->relas[ri];
                if (r->sym_index >= o->sym_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Out-of-bounds relocation symbol index %u in '%s'", r->sym_index, o->origin);
                    ok = false;
                    break;
                }
                uint64_t patch_width = 4u;
                if ((!is_arm64 && r->type == AK_R_X86_64_NONE) ||
                    (is_arm64 && r->type == AK_R_AARCH64_NONE)) {
                    patch_width = 0u;
                } else if (r->type == AK_R_X86_64_64 || r->type == AK_R_X86_64_PC64 ||
                           r->type == AK_R_AARCH64_ABS64) {
                    patch_width = 8u;
                }
                if (r->offset > s->size || patch_width > s->size - r->offset) {
                    diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                             "Out-of-bounds relocation offset %llu (size %zu) in '%s:%s'",
                             (unsigned long long)r->offset, s->size, o->origin, s->name);
                    ok = false;
                    break;
                }
                const ElfObjSym *sym = &o->syms[r->sym_index];
                uint64_t P = sec_base_va + sec_off + r->offset;
                uint8_t *patch = sec_target + sec_off + r->offset;

                uint64_t S = 0;
                int dyn_imp = -1;
                if (sym->bind != AK_STB_LOCAL && sym->name && sym->name[0]) {
                    int gi = find_gsym(gsyms, gsym_count, sym->name);
                    if (gi >= 0 && gsyms[gi].defined) {
                        S = RESOLVE_GSYM_VADDR(&gsyms[gi]);
                    } else if (gi >= 0 && gsyms[gi].dyn_import_idx >= 0) {
                        dyn_imp = gsyms[gi].dyn_import_idx;
                    }
                } else if (sym->bind == AK_STB_LOCAL || sym->sec_index != AK_SHN_UNDEF) {
                    if (sym->sec_index == AK_SHN_ABS) {
                        S = sym->value;
                    } else if (sym->sec_index == AK_SHN_COMMON) {
                        int gi = find_gsym(gsyms, gsym_count, sym->name);
                        S = (gi >= 0) ? RESOLVE_GSYM_VADDR(&gsyms[gi]) : 0;
                    } else if (sym->sec_index > 0 && sym->sec_index < o->sec_count) {
                        SecBucket sb = placements[oi][sym->sec_index].bucket;
                        uint64_t sb_va = (sb == SEC_BUCKET_TEXT) ? text_vaddr :
                                         (sb == SEC_BUCKET_RODATA) ? rodata_vaddr :
                                         (sb == SEC_BUCKET_DATA) ? data_vaddr : bss_vaddr;
                        S = sb_va + placements[oi][sym->sec_index].offset + sym->value;
                    }
                }

                if (is_arm64) {
                    switch (r->type) {
                        case AK_R_AARCH64_NONE:
                            break;
                        case AK_R_AARCH64_ABS64: {
                            if (dyn_imp >= 0 && is_dyn_elf) {
                                LinkRela64 dr = {0};
                                dr.r_offset = P;
                                dr.r_info = (((uint64_t)dyn_import_sym_idx[dyn_imp]) << 32) | AK_R_AARCH64_ABS64;
                                dr.r_addend = r->addend;
                                lv_append(&rela_dyn, &dr, sizeof(dr));
                                uint64_t z64 = 0;
                                memcpy(patch, &z64, 8);
                            } else if (cfg->kind == LINK_EXEC_DYNAMIC || cfg->kind == LINK_EXEC_STATIC) {
                                uint64_t val64 = S + (uint64_t)r->addend;
                                memcpy(patch, &val64, 8);
                            } else {
                                LinkRela64 dr = {0};
                                dr.r_offset = P;
                                dr.r_info = AK_R_AARCH64_RELATIVE;
                                dr.r_addend = (int64_t)S + r->addend;
                                lv_append(&rela_dyn, &dr, sizeof(dr));
                                uint64_t val64 = S + (uint64_t)r->addend;
                                memcpy(patch, &val64, 8);
                            }
                            break;
                        }
                        case AK_R_AARCH64_PREL32: {
                            int32_t v32 = (int32_t)((int64_t)S + r->addend - (int64_t)P);
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        case AK_R_AARCH64_ADR_PREL_PG_HI21: {
                            int64_t target_va = (int64_t)S + r->addend;
                            int64_t imm = ((target_va & ~0xFFFLL) - (int64_t)(P & ~0xFFFULL)) >> 12;
                            uint32_t insn = 0;
                            memcpy(&insn, patch, 4);
                            insn = (insn & ~((3u << 29) | (0x7FFFFu << 5))) |
                                   (((uint32_t)imm & 3u) << 29) |
                                   ((((uint32_t)imm >> 2) & 0x7FFFFu) << 5);
                            memcpy(patch, &insn, 4);
                            break;
                        }
                        case AK_R_AARCH64_ADD_ABS_LO12_NC: {
                            uint32_t lo12 = (uint32_t)(((int64_t)S + r->addend) & 0xFFFLL);
                            uint32_t insn = 0;
                            memcpy(&insn, patch, 4);
                            insn = (insn & ~(0xFFFu << 10)) | (lo12 << 10);
                            memcpy(patch, &insn, 4);
                            break;
                        }
                        case AK_R_AARCH64_LDST64_ABS_LO12_NC: {
                            uint32_t lo12 = (uint32_t)((((int64_t)S + r->addend) & 0xFFFLL) >> 3);
                            uint32_t insn = 0;
                            memcpy(&insn, patch, 4);
                            insn = (insn & ~(0xFFFu << 10)) | (lo12 << 10);
                            memcpy(patch, &insn, 4);
                            break;
                        }
                        case AK_R_AARCH64_JUMP26:
                        case AK_R_AARCH64_CALL26: {
                            uint64_t target = (dyn_imp >= 0) ? (plt_vaddr + dyn_imports[dyn_imp].plt_off) : S;
                            int64_t off26 = ((int64_t)target + r->addend - (int64_t)P) >> 2;
                            uint32_t insn = 0;
                            memcpy(&insn, patch, 4);
                            insn = (insn & ~0x03FFFFFFu) | ((uint32_t)off26 & 0x03FFFFFFu);
                            memcpy(patch, &insn, 4);
                            break;
                        }
                        default:
                            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                     "Unsupported AArch64 relocation type %u in '%s'", r->type, o->origin);
                            ok = false;
                            break;
                    }
                } else {
                    switch (r->type) {
                        case AK_R_X86_64_NONE:
                            break;
                        case AK_R_X86_64_PC32:
                        case AK_R_X86_64_PLT32: {
                            uint64_t target = (dyn_imp >= 0) ? (plt_vaddr + dyn_imports[dyn_imp].plt_off) : S;
                            int64_t val = (int64_t)target + r->addend - (int64_t)P;
                            int32_t v32 = (int32_t)val;
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        case AK_R_X86_64_GOTPCREL:
                        case AK_R_X86_64_GOTPCRELX:
                        case AK_R_X86_64_REX_GOTPCRELX: {
                            if (dyn_imp >= 0) {
                                uint64_t gslot = got_vaddr + dyn_imports[dyn_imp].got_off;
                                int32_t v32 = (int32_t)((int64_t)gslot + r->addend - (int64_t)P);
                                memcpy(patch, &v32, 4);
                            } else {
                                /* Relax movq sym@GOTPCREL(%rip), %reg -> leaq sym(%rip), %reg when defined locally */
                                if (r->offset >= 2 && (sec_off + r->offset) >= 2 && patch[-2] == 0x8Bu) {
                                    patch[-2] = 0x8Du; /* mov -> lea */
                                }
                                int32_t v32 = (int32_t)((int64_t)S + r->addend - (int64_t)P);
                                memcpy(patch, &v32, 4);
                            }
                            break;
                        }
                        case AK_R_X86_64_PC64: {
                            int64_t val64 = (int64_t)S + r->addend - (int64_t)P;
                            memcpy(patch, &val64, 8);
                            break;
                        }
                        case AK_R_X86_64_64: {
                            if (dyn_imp >= 0 && is_dyn_elf) {
                                LinkRela64 dr = {0};
                                dr.r_offset = P;
                                dr.r_info = (((uint64_t)dyn_import_sym_idx[dyn_imp]) << 32) | AK_R_X86_64_64;
                                dr.r_addend = r->addend;
                                lv_append(&rela_dyn, &dr, sizeof(dr));
                                uint64_t z64 = 0;
                                memcpy(patch, &z64, 8);
                            } else if (cfg->kind == LINK_EXEC_DYNAMIC || cfg->kind == LINK_EXEC_STATIC) {
                                uint64_t val64 = S + (uint64_t)r->addend;
                                memcpy(patch, &val64, 8);
                            } else {
                                LinkRela64 dr = {0};
                                dr.r_offset = P;
                                dr.r_info = AK_R_X86_64_RELATIVE;
                                dr.r_addend = (int64_t)S + r->addend;
                                lv_append(&rela_dyn, &dr, sizeof(dr));
                                uint64_t val64 = S + (uint64_t)r->addend;
                                memcpy(patch, &val64, 8);
                            }
                            break;
                        }
                        case AK_R_X86_64_32:
                        case AK_R_X86_64_32S: {
                            uint32_t v32 = (uint32_t)((int64_t)S + r->addend);
                            memcpy(patch, &v32, 4);
                            break;
                        }
                        default:
                            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                     "Unsupported x86-64 relocation type %u in '%s'", r->type, o->origin);
                            ok = false;
                            break;
                    }
                }
            }
        }
    }
    if (!ok) goto cleanup_full;

    /* 8. Finalize .dynsym values, .hash, and .dynamic for dynamic ELFs */
    if (is_dyn_elf) {
        if (cfg->kind == LINK_SHARED_LIB) {
            for (size_t k = 0; k < export_gsym_count; k++) {
                const GlobalSym *g = &gsyms[export_gsym_indices[k]];
                uint64_t va = RESOLVE_GSYM_VADDR(g);
                size_t dy_idx = export_gsym_start_dynsym + k;
                LinkSym64 *ds = (LinkSym64 *)(dynsym.buf + dy_idx * sizeof(LinkSym64));
                ds->st_value = va;
                if (g->is_common) ds->st_shndx = 4;
                else if (g->sec_idx == AK_SHN_ABS) ds->st_shndx = AK_SHN_ABS;
                else {
                    SecBucket gb = placements[g->obj_idx][g->sec_idx].bucket;
                    ds->st_shndx = (gb == SEC_BUCKET_TEXT) ? 1 :
                                   (gb == SEC_BUCKET_RODATA) ? 2 :
                                   (gb == SEC_BUCKET_DATA) ? 3 : 4;
                }
            }
        }

        /* Build SysV .hash */
        size_t nsyms = dynsym.len / sizeof(LinkSym64);
        uint32_t nbucket = nsyms > 1 ? (uint32_t)nsyms : 1;
        uint32_t nchain = (uint32_t)nsyms;
        uint32_t *buckets = (uint32_t *)ak_calloc(nbucket, sizeof(uint32_t));
        uint32_t *chains = (uint32_t *)ak_calloc(nchain, sizeof(uint32_t));
        for (uint32_t i = 1; i < nchain; i++) {
            const LinkSym64 *ds = (const LinkSym64 *)(dynsym.buf + i * sizeof(LinkSym64));
            const char *nm = (ds->st_name < dynstr.len) ? (const char *)(dynstr.buf + ds->st_name) : "";
            uint32_t b = elf_sysv_hash(nm) % nbucket;
            chains[i] = buckets[b];
            buckets[b] = i;
        }
        lv_append(&dynhash, &nbucket, 4);
        lv_append(&dynhash, &nchain, 4);
        lv_append(&dynhash, buckets, nbucket * 4);
        lv_append(&dynhash, chains, nchain * 4);
        free(buckets);
        free(chains);

        /* Build .dynamic */
        #define ADD_DYN(tag, val) do { LinkDyn64 d = {(tag), (val)}; lv_append(&dynamic_sec, &d, sizeof(d)); } while (0)
        for (size_t i = 0; i < cfg->shared_lib_count; i++) {
            ADD_DYN(1 /* DT_NEEDED */, dyn_needed_offs[i]);
        }
        if (soname_off) ADD_DYN(14 /* DT_SONAME */, soname_off);
        ADD_DYN(4 /* DT_HASH */, base_vaddr + off_hash);
        ADD_DYN(5 /* DT_STRTAB */, base_vaddr + off_dynstr);
        ADD_DYN(6 /* DT_SYMTAB */, base_vaddr + off_dynsym);
        ADD_DYN(10 /* DT_STRSZ */, dynstr.len);
        ADD_DYN(11 /* DT_SYMENT */, sizeof(LinkSym64));
        if (rela_dyn.len > 0) {
            ADD_DYN(7 /* DT_RELA */, base_vaddr + off_rela_dyn);
            ADD_DYN(8 /* DT_RELASZ */, rela_dyn.len);
            ADD_DYN(9 /* DT_RELAENT */, sizeof(LinkRela64));
        }
        if (dyn_import_count > 0) {
            ADD_DYN(24 /* DT_BIND_NOW */, 0);
            ADD_DYN(30 /* DT_FLAGS */, 0x8 /* DF_BIND_NOW */);
        }
        ADD_DYN(0 /* DT_NULL */, 0);
        #undef ADD_DYN
    }

    /* 9. Build .symtab, .strtab, .aksum_dbg, .shstrtab */
    LVec shstr = {0}, strtab = {0}, symtab = {0};
    lv_add_str(&shstr, "");
    lv_add_str(&strtab, "");
    LinkSym64 null_sym = {0};
    lv_append(&symtab, &null_sym, sizeof(null_sym));

    for (size_t i = 0; i < gsym_count; i++) {
        if (!gsyms[i].defined) continue;
        LinkSym64 s = {0};
        s.st_name = lv_add_str(&strtab, gsyms[i].name);
        uint8_t stype = gsyms[i].type == AK_STT_NOTYPE ? AK_STT_FUNC : gsyms[i].type;
        s.st_info = (uint8_t)((gsyms[i].bind << 4) | (stype & 0xFu));
        s.st_shndx = 1;
        s.st_value = RESOLVE_GSYM_VADDR(&gsyms[i]);
        s.st_size = gsyms[i].size;
        lv_append(&symtab, &s, sizeof(s));
    }

    uint64_t entry_vaddr = 0;
    if (cfg->kind != LINK_SHARED_LIB) {
        int ei = find_gsym(gsyms, gsym_count, entry_sym);
        entry_vaddr = RESOLVE_GSYM_VADDR(&gsyms[ei]);
    }

    const uint8_t *final_dbg_buf = cfg->aksum_dbg_buf;
    size_t final_dbg_size = cfg->aksum_dbg_size;
    LVec auto_dbg = {0};
    Elf64DbgLine *rel_dbg_lines = NULL;
    Elf64SymEntry *dsyms = NULL;
    uint8_t *d_str = NULL, *d_abbrev = NULL, *d_info = NULL, *d_line = NULL;
    size_t d_str_len = 0, d_abbrev_len = 0, d_info_len = 0, d_line_len = 0;
    bool has_dwarf = false;

    if ((!final_dbg_buf || final_dbg_size == 0) &&
        (cfg->dbg_line_count > 0 || cfg->dbg_var_count > 0)) {
        uint64_t mod_text_vaddr = text_vaddr;
        if (obj_count > 0) {
            const ElfObj *mo = objs[0].ptr;
            for (size_t si = 1; si < mo->sec_count; si++) {
                if (strcmp(mo->secs[si].name, ".text") == 0 &&
                    placements[0][si].bucket == SEC_BUCKET_TEXT) {
                    mod_text_vaddr = text_vaddr + placements[0][si].offset;
                    break;
                }
            }
        }
        if (cfg->dbg_line_count > 0 && cfg->dbg_lines) {
            rel_dbg_lines = (Elf64DbgLine *)ak_malloc(cfg->dbg_line_count * sizeof(Elf64DbgLine));
            for (size_t i = 0; i < cfg->dbg_line_count; i++) {
                rel_dbg_lines[i] = cfg->dbg_lines[i];
                rel_dbg_lines[i].vaddr += mod_text_vaddr;
            }
        }
        const char magic[4] = {'A', 'K', 'D', 'B'};
        lv_append(&auto_dbg, magic, 4);
        uint32_t lcnt = (uint32_t)cfg->dbg_line_count;
        uint32_t vcnt = (uint32_t)cfg->dbg_var_count;
        lv_append(&auto_dbg, &lcnt, 4);
        lv_append(&auto_dbg, &vcnt, 4);
        for (size_t i = 0; i < cfg->dbg_line_count; i++) {
            uint64_t addr = rel_dbg_lines ? rel_dbg_lines[i].vaddr : 0;
            uint32_t ln = rel_dbg_lines ? rel_dbg_lines[i].line : 0;
            uint32_t col = rel_dbg_lines ? rel_dbg_lines[i].column : 0;
            uint32_t fni = rel_dbg_lines ? rel_dbg_lines[i].fn_index : 0;
            lv_append(&auto_dbg, &addr, 8);
            lv_append(&auto_dbg, &ln, 4);
            lv_append(&auto_dbg, &col, 4);
            lv_append(&auto_dbg, &fni, 4);
        }
        for (size_t i = 0; i < cfg->dbg_var_count; i++) {
            uint32_t name_off = lv_add_str(&strtab, cfg->dbg_vars[i].name);
            int32_t rbp_off = cfg->dbg_vars[i].rbp_offset;
            uint32_t fni = cfg->dbg_vars[i].fn_index;
            uint32_t tid = cfg->dbg_vars[i].type_id;
            lv_append(&auto_dbg, &name_off, 4);
            lv_append(&auto_dbg, &rbp_off, 4);
            lv_append(&auto_dbg, &fni, 4);
            lv_append(&auto_dbg, &tid, 4);
        }
        if (cfg->dbg_fn_files && cfg->dbg_fn_count > 0) {
            const char fmagic[4] = {'A', 'K', 'F', 'L'};
            lv_append(&auto_dbg, fmagic, 4);
            uint32_t fcnt = (uint32_t)cfg->dbg_fn_count;
            lv_append(&auto_dbg, &fcnt, 4);
            for (size_t i = 0; i < cfg->dbg_fn_count; i++) {
                const char *fp = cfg->dbg_fn_files[i] ? cfg->dbg_fn_files[i] : "";
                uint32_t foff = lv_add_str(&strtab, fp);
                lv_append(&auto_dbg, &foff, 4);
            }
        }
        final_dbg_buf = auto_dbg.buf;
        final_dbg_size = auto_dbg.len;

        if (eff_machine == AK_EM_X86_64) {
            size_t dsym_count = 1 + cfg->dbg_fn_count;
            dsyms = (Elf64SymEntry *)ak_calloc(dsym_count, sizeof(Elf64SymEntry));
            dsyms[0].name = "_start";
            int si0 = (cfg->kind != LINK_SHARED_LIB) ? find_gsym(gsyms, gsym_count, entry_sym) : -1;
            dsyms[0].vaddr = (si0 >= 0 && gsyms[si0].defined)
                                 ? RESOLVE_GSYM_VADDR(&gsyms[si0])
                                 : (entry_vaddr ? entry_vaddr : text_vaddr);
            dsyms[0].size = (si0 >= 0 && gsyms[si0].defined) ? gsyms[si0].size : 0;
            dsyms[0].is_func = true;
            for (size_t f = 0; f < cfg->dbg_fn_count; f++) {
                const char *fnm = (cfg->dbg_fn_names && cfg->dbg_fn_names[f])
                                      ? cfg->dbg_fn_names[f] : "";
                dsyms[1 + f].name = (char *)(uintptr_t)fnm;
                dsyms[1 + f].vaddr = mod_text_vaddr;
                dsyms[1 + f].size = 0;
                dsyms[1 + f].is_func = true;
                if (fnm[0]) {
                    int gi = find_gsym(gsyms, gsym_count, fnm);
                    if (gi >= 0 && gsyms[gi].defined) {
                        dsyms[1 + f].vaddr = RESOLVE_GSYM_VADDR(&gsyms[gi]);
                        dsyms[1 + f].size = gsyms[gi].size;
                    } else if (obj_count > 0) {
                        const ElfObj *mo = objs[0].ptr;
                        for (size_t osi = 1; osi < mo->sym_count; osi++) {
                            const ElfObjSym *ms = &mo->syms[osi];
                            if (ms->name && strcmp(ms->name, fnm) == 0 &&
                                ms->sec_index > 0 && ms->sec_index < mo->sec_count &&
                                placements[0][ms->sec_index].bucket == SEC_BUCKET_TEXT) {
                                dsyms[1 + f].vaddr = text_vaddr + placements[0][ms->sec_index].offset + ms->value;
                                dsyms[1 + f].size = ms->size;
                                break;
                            }
                        }
                    }
                }
            }
            Elf64ImageSpec dspec = {0};
            dspec.text_vaddr = text_vaddr;
            dspec.text_size = text_buf.len;
            dspec.syms = dsyms;
            dspec.sym_count = dsym_count;
            dspec.dbg_lines = rel_dbg_lines;
            dspec.dbg_line_count = cfg->dbg_line_count;
            dspec.dbg_vars = cfg->dbg_vars;
            dspec.dbg_var_count = cfg->dbg_var_count;
            dspec.source_file = cfg->dbg_source_file;
            elf64_build_dwarf4_sections(&dspec, &d_str, &d_str_len,
                                        &d_abbrev, &d_abbrev_len,
                                        &d_info, &d_info_len,
                                        &d_line, &d_line_len);
            has_dwarf = (d_str_len > 0 || d_abbrev_len > 0 || d_info_len > 0 || d_line_len > 0);
        }
    }

    /* 10. Assemble final ELF image */
    size_t symtab_off = align_up_sz(rw_off + rw_filesz, 8u);
    size_t strtab_off = align_up_sz(symtab_off + symtab.len, 8u);
    size_t dbg_off = align_up_sz(strtab_off + strtab.len, 8u);
    size_t dbg_str_off = align_up_sz(dbg_off + final_dbg_size, 8u);
    size_t dbg_abbrev_off = align_up_sz(dbg_str_off + (has_dwarf ? d_str_len : 0), 8u);
    size_t dbg_info_off = align_up_sz(dbg_abbrev_off + (has_dwarf ? d_abbrev_len : 0), 8u);
    size_t dbg_line_off = align_up_sz(dbg_info_off + (has_dwarf ? d_info_len : 0), 8u);
    size_t shstr_off = align_up_sz(dbg_line_off + (has_dwarf ? d_line_len : 0), 8u);

    /* Sections:
       0: NULL, 1: .text, 2: .rodata, 3: .data, 4: .bss, 5: .symtab, 6: .strtab, 7: .shstrtab
       (+ .aksum_dbg if present, + DWARF-4 if present, + dynamic sections if is_dyn_elf) */
    uint16_t num_shdrs = 8;
    if (final_dbg_size > 0) num_shdrs++;
    if (has_dwarf) num_shdrs += 4;
    if (is_dyn_elf) num_shdrs += 7; /* .hash, .dynsym, .dynstr, .rela.dyn, .plt, .dynamic, .got */
    if (cfg->kind == LINK_EXEC_DYNAMIC) num_shdrs++; /* .interp */

    uint32_t shn_text = lv_add_str(&shstr, ".text");
    uint32_t shn_rodata = lv_add_str(&shstr, ".rodata");
    uint32_t shn_data = lv_add_str(&shstr, ".data");
    uint32_t shn_bss = lv_add_str(&shstr, ".bss");
    uint32_t shn_symtab = lv_add_str(&shstr, ".symtab");
    uint32_t shn_strtab = lv_add_str(&shstr, ".strtab");
    uint32_t shn_dbg = final_dbg_size > 0 ? lv_add_str(&shstr, ".aksum_dbg") : 0;
    uint32_t shn_dbg_str = has_dwarf ? lv_add_str(&shstr, ".debug_str") : 0;
    uint32_t shn_dbg_abbrev = has_dwarf ? lv_add_str(&shstr, ".debug_abbrev") : 0;
    uint32_t shn_dbg_info = has_dwarf ? lv_add_str(&shstr, ".debug_info") : 0;
    uint32_t shn_dbg_line = has_dwarf ? lv_add_str(&shstr, ".debug_line") : 0;
    uint32_t shn_interp = (cfg->kind == LINK_EXEC_DYNAMIC) ? lv_add_str(&shstr, ".interp") : 0;
    uint32_t shn_hash = is_dyn_elf ? lv_add_str(&shstr, ".hash") : 0;
    uint32_t shn_dynsym = is_dyn_elf ? lv_add_str(&shstr, ".dynsym") : 0;
    uint32_t shn_dynstr = is_dyn_elf ? lv_add_str(&shstr, ".dynstr") : 0;
    uint32_t shn_rela_dyn = is_dyn_elf ? lv_add_str(&shstr, ".rela.dyn") : 0;
    uint32_t shn_plt = is_dyn_elf ? lv_add_str(&shstr, ".plt") : 0;
    uint32_t shn_dynamic = is_dyn_elf ? lv_add_str(&shstr, ".dynamic") : 0;
    uint32_t shn_got = is_dyn_elf ? lv_add_str(&shstr, ".got") : 0;
    uint32_t shn_shstrtab = lv_add_str(&shstr, ".shstrtab");

    size_t shdr_off = align_up_sz(shstr_off + shstr.len, 8u);
    size_t total_sz = shdr_off + (size_t)num_shdrs * sizeof(LinkShdr64);
    uint8_t *img = (uint8_t *)ak_calloc(1, total_sz);

    LinkEhdr64 eh = {0};
    eh.e_ident[0] = 0x7F; eh.e_ident[1] = 'E'; eh.e_ident[2] = 'L'; eh.e_ident[3] = 'F';
    eh.e_ident[4] = 2; eh.e_ident[5] = 1; eh.e_ident[6] = 1;
    eh.e_type = (cfg->kind == LINK_SHARED_LIB) ? AK_ET_DYN : AK_ET_EXEC;
    eh.e_machine = eff_machine;
    eh.e_version = 1;
    eh.e_entry = entry_vaddr;
    eh.e_phoff = sizeof(LinkEhdr64);
    eh.e_shoff = shdr_off;
    eh.e_ehsize = sizeof(LinkEhdr64);
    eh.e_phentsize = sizeof(LinkPhdr64);
    eh.e_phnum = phnum;
    eh.e_shentsize = sizeof(LinkShdr64);
    eh.e_shnum = num_shdrs;
    eh.e_shstrndx = num_shdrs - 1;
    memcpy(img, &eh, sizeof(eh));

    LinkPhdr64 ph[5] = {0};
    if (cfg->kind == LINK_EXEC_STATIC) {
        ph[0].p_type = 1; ph[0].p_flags = 5; ph[0].p_offset = 0; ph[0].p_vaddr = base_vaddr;
        ph[0].p_paddr = base_vaddr; ph[0].p_filesz = rx_end; ph[0].p_memsz = rx_end; ph[0].p_align = 0x1000;
        ph[1].p_type = 1; ph[1].p_flags = 6; ph[1].p_offset = rw_off; ph[1].p_vaddr = base_vaddr + rw_off;
        ph[1].p_paddr = base_vaddr + rw_off; ph[1].p_filesz = rw_filesz; ph[1].p_memsz = rw_memsz; ph[1].p_align = 0x1000;
    } else if (cfg->kind == LINK_EXEC_DYNAMIC) {
        ph[0].p_type = 6 /* PT_PHDR */; ph[0].p_flags = 4; ph[0].p_offset = sizeof(LinkEhdr64);
        ph[0].p_vaddr = base_vaddr + sizeof(LinkEhdr64); ph[0].p_paddr = ph[0].p_vaddr;
        ph[0].p_filesz = (uint64_t)phnum * sizeof(LinkPhdr64); ph[0].p_memsz = ph[0].p_filesz; ph[0].p_align = 8;

        ph[1].p_type = 3 /* PT_INTERP */; ph[1].p_flags = 4; ph[1].p_offset = off_interp;
        ph[1].p_vaddr = base_vaddr + off_interp; ph[1].p_paddr = ph[1].p_vaddr;
        ph[1].p_filesz = interp_sz; ph[1].p_memsz = interp_sz; ph[1].p_align = 1;

        ph[2].p_type = 1; ph[2].p_flags = 5; ph[2].p_offset = 0; ph[2].p_vaddr = base_vaddr;
        ph[2].p_paddr = base_vaddr; ph[2].p_filesz = rx_end; ph[2].p_memsz = rx_end; ph[2].p_align = 0x1000;

        ph[3].p_type = 1; ph[3].p_flags = 6; ph[3].p_offset = rw_off; ph[3].p_vaddr = base_vaddr + rw_off;
        ph[3].p_paddr = base_vaddr + rw_off; ph[3].p_filesz = rw_filesz; ph[3].p_memsz = rw_memsz; ph[3].p_align = 0x1000;

        ph[4].p_type = 2 /* PT_DYNAMIC */; ph[4].p_flags = 6; ph[4].p_offset = off_dynamic;
        ph[4].p_vaddr = base_vaddr + off_dynamic; ph[4].p_paddr = ph[4].p_vaddr;
        ph[4].p_filesz = dynamic_sec.len; ph[4].p_memsz = dynamic_sec.len; ph[4].p_align = 8;
    } else {
        ph[0].p_type = 1; ph[0].p_flags = 5; ph[0].p_offset = 0; ph[0].p_vaddr = base_vaddr;
        ph[0].p_paddr = base_vaddr; ph[0].p_filesz = rx_end; ph[0].p_memsz = rx_end; ph[0].p_align = 0x1000;

        ph[1].p_type = 1; ph[1].p_flags = 6; ph[1].p_offset = rw_off; ph[1].p_vaddr = base_vaddr + rw_off;
        ph[1].p_paddr = base_vaddr + rw_off; ph[1].p_filesz = rw_filesz; ph[1].p_memsz = rw_memsz; ph[1].p_align = 0x1000;

        ph[2].p_type = 2 /* PT_DYNAMIC */; ph[2].p_flags = 6; ph[2].p_offset = off_dynamic;
        ph[2].p_vaddr = base_vaddr + off_dynamic; ph[2].p_paddr = ph[2].p_vaddr;
        ph[2].p_filesz = dynamic_sec.len; ph[2].p_memsz = dynamic_sec.len; ph[2].p_align = 8;
    }
    memcpy(img + sizeof(LinkEhdr64), ph, (size_t)phnum * sizeof(LinkPhdr64));

    if (is_dyn_elf) {
        if (cfg->kind == LINK_EXEC_DYNAMIC) memcpy(img + off_interp, interp_str, interp_sz);
        if (dynhash.len > 0) memcpy(img + off_hash, dynhash.buf, dynhash.len);
        if (dynsym.len > 0) memcpy(img + off_dynsym, dynsym.buf, dynsym.len);
        if (dynstr.len > 0) memcpy(img + off_dynstr, dynstr.buf, dynstr.len);
        if (rela_dyn.len > 0) memcpy(img + off_rela_dyn, rela_dyn.buf, rela_dyn.len);
        if (plt_buf.len > 0) memcpy(img + off_plt, plt_buf.buf, plt_buf.len);
        if (dynamic_sec.len > 0) memcpy(img + off_dynamic, dynamic_sec.buf, dynamic_sec.len);
        if (got_buf.len > 0) memcpy(img + off_got, got_buf.buf, got_buf.len);
    }
    if (text_buf.len > 0) memcpy(img + off_text, text_buf.buf, text_buf.len);
    if (rodata_buf.len > 0) memcpy(img + off_rodata, rodata_buf.buf, rodata_buf.len);
    if (data_buf.len > 0) memcpy(img + off_data, data_buf.buf, data_buf.len);
    if (symtab.len > 0) memcpy(img + symtab_off, symtab.buf, symtab.len);
    if (strtab.len > 0) memcpy(img + strtab_off, strtab.buf, strtab.len);
    if (final_dbg_buf && final_dbg_size > 0) memcpy(img + dbg_off, final_dbg_buf, final_dbg_size);
    if (has_dwarf) {
        if (d_str && d_str_len > 0) memcpy(img + dbg_str_off, d_str, d_str_len);
        if (d_abbrev && d_abbrev_len > 0) memcpy(img + dbg_abbrev_off, d_abbrev, d_abbrev_len);
        if (d_info && d_info_len > 0) memcpy(img + dbg_info_off, d_info, d_info_len);
        if (d_line && d_line_len > 0) memcpy(img + dbg_line_off, d_line, d_line_len);
    }
    if (shstr.len > 0) memcpy(img + shstr_off, shstr.buf, shstr.len);

    /* Fill section headers */
    LinkShdr64 *sh = (LinkShdr64 *)ak_calloc(num_shdrs, sizeof(LinkShdr64));
    uint16_t si = 1;
    sh[si].sh_name = shn_text; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_flags = 6;
    sh[si].sh_addr = text_vaddr; sh[si].sh_offset = off_text; sh[si].sh_size = text_buf.len; sh[si].sh_addralign = 16; si++;

    sh[si].sh_name = shn_rodata; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_flags = 2;
    sh[si].sh_addr = rodata_vaddr; sh[si].sh_offset = off_rodata; sh[si].sh_size = rodata_buf.len; sh[si].sh_addralign = 16; si++;

    sh[si].sh_name = shn_data; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_flags = 3;
    sh[si].sh_addr = data_vaddr; sh[si].sh_offset = off_data; sh[si].sh_size = data_buf.len; sh[si].sh_addralign = 8; si++;

    sh[si].sh_name = shn_bss; sh[si].sh_type = AK_SHT_NOBITS; sh[si].sh_flags = 3;
    sh[si].sh_addr = bss_vaddr; sh[si].sh_offset = off_bss; sh[si].sh_size = bss_size; sh[si].sh_addralign = 8; si++;

    uint16_t sym_idx = si;
    uint16_t str_idx = si + 1;
    sh[si].sh_name = shn_symtab; sh[si].sh_type = AK_SHT_SYMTAB; sh[si].sh_offset = symtab_off;
    sh[si].sh_size = symtab.len; sh[si].sh_link = str_idx; sh[si].sh_info = 1;
    sh[si].sh_addralign = 8; sh[si].sh_entsize = sizeof(LinkSym64); si++;
    (void)sym_idx;

    sh[si].sh_name = shn_strtab; sh[si].sh_type = AK_SHT_STRTAB; sh[si].sh_offset = strtab_off;
    sh[si].sh_size = strtab.len; sh[si].sh_addralign = 1; si++;

    if (final_dbg_size > 0) {
        sh[si].sh_name = shn_dbg; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_offset = dbg_off;
        sh[si].sh_size = final_dbg_size; sh[si].sh_addralign = 8; si++;
    }
    if (has_dwarf) {
        sh[si].sh_name = shn_dbg_str; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_offset = dbg_str_off;
        sh[si].sh_size = d_str_len; sh[si].sh_addralign = 1; si++;
        sh[si].sh_name = shn_dbg_abbrev; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_offset = dbg_abbrev_off;
        sh[si].sh_size = d_abbrev_len; sh[si].sh_addralign = 1; si++;
        sh[si].sh_name = shn_dbg_info; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_offset = dbg_info_off;
        sh[si].sh_size = d_info_len; sh[si].sh_addralign = 1; si++;
        sh[si].sh_name = shn_dbg_line; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_offset = dbg_line_off;
        sh[si].sh_size = d_line_len; sh[si].sh_addralign = 1; si++;
    }
    if (cfg->kind == LINK_EXEC_DYNAMIC) {
        sh[si].sh_name = shn_interp; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_flags = 2;
        sh[si].sh_addr = base_vaddr + off_interp; sh[si].sh_offset = off_interp;
        sh[si].sh_size = interp_sz; sh[si].sh_addralign = 1; si++;
    }
    if (is_dyn_elf) {
        uint16_t ds_idx = si + 1;
        uint16_t dstr_idx = si + 2;
        sh[si].sh_name = shn_hash; sh[si].sh_type = AK_SHT_HASH; sh[si].sh_flags = 2;
        sh[si].sh_addr = base_vaddr + off_hash; sh[si].sh_offset = off_hash;
        sh[si].sh_size = dynhash.len; sh[si].sh_link = ds_idx; sh[si].sh_addralign = 8; sh[si].sh_entsize = 4; si++;

        sh[si].sh_name = shn_dynsym; sh[si].sh_type = AK_SHT_DYNSYM; sh[si].sh_flags = 2;
        sh[si].sh_addr = base_vaddr + off_dynsym; sh[si].sh_offset = off_dynsym;
        sh[si].sh_size = dynsym.len; sh[si].sh_link = dstr_idx; sh[si].sh_info = 1;
        sh[si].sh_addralign = 8; sh[si].sh_entsize = sizeof(LinkSym64); si++;

        sh[si].sh_name = shn_dynstr; sh[si].sh_type = AK_SHT_STRTAB; sh[si].sh_flags = 2;
        sh[si].sh_addr = base_vaddr + off_dynstr; sh[si].sh_offset = off_dynstr;
        sh[si].sh_size = dynstr.len; sh[si].sh_addralign = 1; si++;

        sh[si].sh_name = shn_rela_dyn; sh[si].sh_type = AK_SHT_RELA; sh[si].sh_flags = 2;
        sh[si].sh_addr = base_vaddr + off_rela_dyn; sh[si].sh_offset = off_rela_dyn;
        sh[si].sh_size = rela_dyn.len; sh[si].sh_link = ds_idx;
        sh[si].sh_addralign = 8; sh[si].sh_entsize = sizeof(LinkRela64); si++;

        sh[si].sh_name = shn_plt; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_flags = 6;
        sh[si].sh_addr = plt_vaddr; sh[si].sh_offset = off_plt;
        sh[si].sh_size = plt_buf.len; sh[si].sh_addralign = 16; sh[si].sh_entsize = is_arm64 ? 16 : 8; si++;

        sh[si].sh_name = shn_dynamic; sh[si].sh_type = AK_SHT_DYNAMIC; sh[si].sh_flags = 3;
        sh[si].sh_addr = base_vaddr + off_dynamic; sh[si].sh_offset = off_dynamic;
        sh[si].sh_size = dynamic_sec.len; sh[si].sh_link = dstr_idx;
        sh[si].sh_addralign = 8; sh[si].sh_entsize = sizeof(LinkDyn64); si++;

        sh[si].sh_name = shn_got; sh[si].sh_type = AK_SHT_PROGBITS; sh[si].sh_flags = 3;
        sh[si].sh_addr = got_vaddr; sh[si].sh_offset = off_got;
        sh[si].sh_size = got_buf.len; sh[si].sh_addralign = 8; sh[si].sh_entsize = 8; si++;
    }

    sh[si].sh_name = shn_shstrtab; sh[si].sh_type = AK_SHT_STRTAB; sh[si].sh_offset = shstr_off;
    sh[si].sh_size = shstr.len; sh[si].sh_addralign = 1;

    memcpy(img + shdr_off, sh, (size_t)num_shdrs * sizeof(LinkShdr64));
    free(sh);

    FILE *out_f = fopen(cfg->output_path, "wb");
    if (!out_f) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Cannot create linked binary '%s': %s", cfg->output_path, strerror(errno));
        ok = false;
    } else {
        size_t wr = fwrite(img, 1, total_sz, out_f);
        fclose(out_f);
        if (wr != total_sz) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Short write on linked binary '%s'", cfg->output_path);
            ok = false;
        } else {
            chmod(cfg->output_path, 0755);
        }
    }

    free(img);
    free(auto_dbg.buf);
    free(rel_dbg_lines);
    free(dsyms);
    free(d_str);
    free(d_abbrev);
    free(d_info);
    free(d_line);
    free(shstr.buf);
    free(strtab.buf);
    free(symtab.buf);
    free(dynstr.buf);
    free(dynsym.buf);
    free(dynhash.buf);
    free(rela_dyn.buf);
    free(dynamic_sec.buf);
    free(plt_buf.buf);
    free(got_buf.buf);
    free(dyn_import_sym_idx);
    free(dyn_needed_offs);
    free(export_gsym_indices);

cleanup_full:
    for (size_t i = 0; i < dyn_import_count; i++) free(dyn_imports[i].name);
    free(dyn_imports);
    for (size_t i = 0; i < gsym_count; i++) free(gsyms[i].name);
    free(gsyms);
    free(text_buf.buf);
    free(rodata_buf.buf);
    free(data_buf.buf);
    for (size_t oi = 0; oi < obj_count; oi++) free(placements[oi]);
    free(placements);

cleanup_early:
    for (size_t i = 0; i < obj_count; i++) {
        if (objs[i].owned) elf_obj_free(&objs[i].obj);
    }
    free(objs);
    for (size_t i = 0; i < ar_pool_count; i++) elf_obj_free(&ar_pool[i]);
    free(ar_pool);
    return ok;
}
