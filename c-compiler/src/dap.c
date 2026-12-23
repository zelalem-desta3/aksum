#define _XOPEN_SOURCE 700
#include "tools.h"
#include "ak_platform.h"
#include "mem.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__linux__)
#include <strings.h>
#include <sys/ptrace.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>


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
} DapShdr;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} DapSymRaw;

typedef struct {
    char *name;
    uint64_t vaddr;
    uint64_t size;
} DapFuncSym;

typedef struct {
    uint64_t vaddr;
    uint32_t line;
    uint32_t col;
    uint32_t fn_index;
} DapLineRec;

typedef struct {
    char *name;
    int32_t rbp_off;
    uint32_t fn_index;
    uint32_t type_id;
} DapVarRec;

typedef struct {
    DapFuncSym *funcs;
    size_t func_count;
    DapLineRec *lines;
    size_t line_count;
    DapVarRec *vars;
    size_t var_count;
    char **func_files;
    size_t func_file_count;
    uint64_t entry_vaddr;
} DapDbgInfo;

typedef struct {
    int id;
    uint64_t addr;
    uint32_t line;
    long orig_word;
    bool enabled;
    bool is_func_bp;
    char file[512];
    char condition[256];
} DapBp;

static int g_dap_seq = 1;
static int g_next_bp_id = 1;

static void dap_send_raw(const char *json) {
    size_t len = strlen(json);
    fprintf(stdout, "Content-Length: %zu\r\n\r\n%s", len, json);
    fflush(stdout);
}

static char *dap_json_escape(const char *s) {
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

static void dap_send_response(const char *req_seq, const char *command, bool success, const char *body_json, const char *msg) {
    char *ecmd = dap_json_escape(command ? command : "");
    const char *rseq = req_seq ? req_seq : "0";
    if (success) {
        size_t need = strlen(rseq) + strlen(ecmd) + (body_json ? strlen(body_json) : 0) + 128;
        char *buf = (char *)ak_malloc(need);
        snprintf(buf, need,
                 "{\"seq\":%d,\"type\":\"response\",\"request_seq\":%s,\"success\":true,\"command\":\"%s\"%s%s}",
                 g_dap_seq++, rseq, ecmd,
                 body_json ? ",\"body\":" : "", body_json ? body_json : "");
        free(ecmd);
        dap_send_raw(buf);
        free(buf);
    } else {
        char *emsg = dap_json_escape(msg ? msg : "error");
        size_t need = strlen(rseq) + strlen(ecmd) + strlen(emsg) + 128;
        char *buf = (char *)ak_malloc(need);
        snprintf(buf, need,
                 "{\"seq\":%d,\"type\":\"response\",\"request_seq\":%s,\"success\":false,\"command\":\"%s\",\"message\":\"%s\"}",
                 g_dap_seq++, rseq, ecmd, emsg);
        free(emsg);
        free(ecmd);
        dap_send_raw(buf);
        free(buf);
    }
}

static void dap_send_event(const char *event_name, const char *body_json) {
    size_t blen = body_json ? strlen(body_json) : 0;
    char *buf = (char *)ak_malloc(blen + 256);
    char *eev = dap_json_escape(event_name);
    if (body_json) {
        snprintf(buf, blen + 256, "{\"seq\":%d,\"type\":\"event\",\"event\":\"%s\",\"body\":%s}",
                 g_dap_seq++, eev, body_json);
    } else {
        snprintf(buf, blen + 256, "{\"seq\":%d,\"type\":\"event\",\"event\":\"%s\"}",
                 g_dap_seq++, eev);
    }
    free(eev);
    dap_send_raw(buf);
    free(buf);
}

static const char *dap_skip_ws(const char *p) {
    while (p && *p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *dap_skip_str(const char *p) {
    if (!p || *p != '"') return p;
    p++;
    while (*p) {
        if (*p == '\\' && p[1]) p += 2;
        else if (*p == '"') return p + 1;
        else p++;
    }
    return p;
}

static const char *dap_skip_val(const char *p) {
    p = dap_skip_ws(p);
    if (!p || !*p) return p;
    if (*p == '"') return dap_skip_str(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') { p = dap_skip_str(p); continue; }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') { depth--; if (depth == 0) return p + 1; }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}

static char *dap_decode_str(const char *p, size_t max_out) {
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

static bool dap_find_key_ptr(const char *obj, const char *key, const char **out_val, bool recursive) {
    const char *p = dap_skip_ws(obj);
    if (!p || *p != '{') return false;
    p++;
    while (*p) {
        p = dap_skip_ws(p);
        if (!*p || *p == '}') return false;
        if (*p == ',') { p++; continue; }
        if (*p != '"') return false;
        char *k = dap_decode_str(p, 256);
        p = dap_skip_str(p);
        p = dap_skip_ws(p);
        if (*p != ':') { free(k); return false; }
        p = dap_skip_ws(p + 1);
        if (k && strcmp(k, key) == 0) {
            free(k);
            *out_val = p;
            return true;
        }
        free(k);
        if (recursive && (*p == '{' || *p == '[')) {
            if (*p == '{' && dap_find_key_ptr(p, key, out_val, true)) return true;
            if (*p == '[') {
                const char *ap = dap_skip_ws(p + 1);
                while (*ap && *ap != ']') {
                    if (*ap == '{' && dap_find_key_ptr(ap, key, out_val, true)) return true;
                    ap = dap_skip_val(ap);
                    ap = dap_skip_ws(ap);
                    if (*ap == ',') ap++;
                }
            }
        }
        p = dap_skip_val(p);
    }
    return false;
}

static bool dap_get_field(const char *obj, const char *key, char *buf, size_t cap, bool recursive) {
    const char *v = NULL;
    if (!dap_find_key_ptr(obj, key, &v, recursive)) return false;
    if (*v == '"') {
        char *dec = dap_decode_str(v, cap);
        if (!dec) return false;
        snprintf(buf, cap, "%s", dec);
        free(dec);
        return true;
    }
    const char *e = dap_skip_val(v);
    size_t len = (size_t)(e - v);
    if (len >= cap) len = cap - 1;
    memcpy(buf, v, len);
    buf[len] = '\0';
    return true;
}

static void dap_dbg_free(DapDbgInfo *d) {
    for (size_t i = 0; i < d->func_count; i++) free(d->funcs[i].name);
    free(d->funcs);
    free(d->lines);
    for (size_t i = 0; i < d->var_count; i++) free(d->vars[i].name);
    free(d->vars);
    for (size_t i = 0; i < d->func_file_count; i++) free(d->func_files[i]);
    free(d->func_files);
    memset(d, 0, sizeof(*d));
}

static bool dap_load_elf(const char *exe_path, DapDbgInfo *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(exe_path, "rb");
    if (!f) return false;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size < 64 || st.st_size > (64LL * 1024LL * 1024LL)) {
        fclose(f);
        return false;
    }
    size_t fsz = (size_t)st.st_size;
    uint8_t *buf = (uint8_t *)ak_malloc(fsz);
    if (fread(buf, 1, fsz, f) != fsz) { fclose(f); free(buf); return false; }
    fclose(f);
    if (memcmp(buf, "\x7F""ELF", 4) != 0 || buf[4] != 2) { free(buf); return false; }

    uint64_t entry = 0, shoff = 0;
    uint16_t shentsize = 0, shnum = 0, shstrndx = 0;
    memcpy(&entry, buf + 24, 8);
    memcpy(&shoff, buf + 40, 8);
    memcpy(&shentsize, buf + 58, 2);
    memcpy(&shnum, buf + 60, 2);
    memcpy(&shstrndx, buf + 62, 2);
    out->entry_vaddr = entry;

    if (shoff == 0 || shnum == 0 || shentsize < sizeof(DapShdr) ||
        shoff > (uint64_t)fsz ||
        (uint64_t)shnum > ((uint64_t)fsz - shoff) / shentsize) {
        free(buf);
        return true;
    }

    DapShdr *shdrs = (DapShdr *)ak_malloc((size_t)shnum * sizeof(DapShdr));
    for (uint16_t i = 0; i < shnum; i++) {
        memcpy(&shdrs[i], buf + shoff + (size_t)i * shentsize, sizeof(DapShdr));
    }
    const char *shstr = "";
    size_t shstr_sz = 0;
    if (shstrndx < shnum &&
        shdrs[shstrndx].sh_offset <= (uint64_t)fsz &&
        shdrs[shstrndx].sh_size <= (uint64_t)fsz - shdrs[shstrndx].sh_offset) {
        shstr = (const char *)(buf + shdrs[shstrndx].sh_offset);
        shstr_sz = (size_t)shdrs[shstrndx].sh_size;
    }
    const DapShdr *sh_sym = NULL, *sh_str = NULL, *sh_dbg = NULL;
    for (uint16_t i = 0; i < shnum; i++) {
        if (shdrs[i].sh_name < shstr_sz &&
            memchr(shstr + shdrs[i].sh_name, '\0', shstr_sz - shdrs[i].sh_name) != NULL) {
            const char *sname = shstr + shdrs[i].sh_name;
            if (strcmp(sname, ".symtab") == 0) sh_sym = &shdrs[i];
            else if (strcmp(sname, ".strtab") == 0) sh_str = &shdrs[i];
            else if (strcmp(sname, ".aksum_dbg") == 0) sh_dbg = &shdrs[i];
        }
    }
    const char *strtab = "";
    size_t strtab_sz = 0;
    if (sh_str && sh_str->sh_offset <= (uint64_t)fsz && sh_str->sh_size <= (uint64_t)fsz - sh_str->sh_offset) {
        strtab = (const char *)(buf + sh_str->sh_offset);
        strtab_sz = (size_t)sh_str->sh_size;
    }
    if (sh_sym && sh_sym->sh_entsize >= sizeof(DapSymRaw) &&
        sh_sym->sh_offset <= (uint64_t)fsz && sh_sym->sh_size <= (uint64_t)fsz - sh_sym->sh_offset) {
        size_t n = (size_t)(sh_sym->sh_size / sh_sym->sh_entsize);
        if (n > 65536u) n = 65536u;
        out->funcs = (DapFuncSym *)ak_calloc(n + 1, sizeof(DapFuncSym));
        for (size_t i = 0; i < n; i++) {
            DapSymRaw sym;
            memcpy(&sym, buf + sh_sym->sh_offset + i * sh_sym->sh_entsize, sizeof(DapSymRaw));
            if (sym.st_value == 0) continue;
            const char *nm = (sym.st_name < strtab_sz &&
                              memchr(strtab + sym.st_name, '\0', strtab_sz - sym.st_name) != NULL)
                             ? (strtab + sym.st_name) : "";
            out->funcs[out->func_count].name = ak_strdup(nm);
            out->funcs[out->func_count].vaddr = sym.st_value;
            out->funcs[out->func_count].size = sym.st_size;
            out->func_count++;
        }
    }
    if (sh_dbg && sh_dbg->sh_size >= 12 && sh_dbg->sh_offset <= (uint64_t)fsz && sh_dbg->sh_size <= (uint64_t)fsz - sh_dbg->sh_offset) {
        const uint8_t *p = buf + sh_dbg->sh_offset;
        if (memcmp(p, "AKDB", 4) == 0) {
            uint32_t lcnt = 0, vcnt = 0;
            memcpy(&lcnt, p + 4, 4);
            memcpy(&vcnt, p + 8, 4);
            uint64_t need = 12ULL + (uint64_t)lcnt * 20ULL + (uint64_t)vcnt * 16ULL;
            if (lcnt <= 131072u && vcnt <= 131072u && need <= sh_dbg->sh_size) {
                const uint8_t *lp = p + 12;
                out->lines = lcnt > 0 ? (DapLineRec *)ak_malloc((size_t)lcnt * sizeof(DapLineRec)) : NULL;
                out->line_count = lcnt;
                for (uint32_t i = 0; i < lcnt; i++) {
                    memcpy(&out->lines[i].vaddr, lp + i * 20 + 0, 8);
                    memcpy(&out->lines[i].line, lp + i * 20 + 8, 4);
                    memcpy(&out->lines[i].col, lp + i * 20 + 12, 4);
                    memcpy(&out->lines[i].fn_index, lp + i * 20 + 16, 4);
                }
                const uint8_t *vp = lp + (size_t)lcnt * 20;
                out->vars = vcnt > 0 ? (DapVarRec *)ak_malloc((size_t)vcnt * sizeof(DapVarRec)) : NULL;
                out->var_count = vcnt;
                for (uint32_t i = 0; i < vcnt; i++) {
                    uint32_t noff = 0;
                    memcpy(&noff, vp + i * 16 + 0, 4);
                    memcpy(&out->vars[i].rbp_off, vp + i * 16 + 4, 4);
                    memcpy(&out->vars[i].fn_index, vp + i * 16 + 8, 4);
                    memcpy(&out->vars[i].type_id, vp + i * 16 + 12, 4);
                    const char *vnm = (noff < strtab_sz &&
                                       memchr(strtab + noff, '\0', strtab_sz - noff) != NULL)
                                      ? (strtab + noff) : "?";
                    out->vars[i].name = ak_strdup(vnm);
                }
                if (need + 8ULL <= sh_dbg->sh_size && memcmp(p + need, "AKFL", 4) == 0) {
                    uint32_t fcnt = 0;
                    memcpy(&fcnt, p + need + 4, 4);
                    if (fcnt <= 131072u && need + 8ULL + (uint64_t)fcnt * 4ULL <= sh_dbg->sh_size) {
                        out->func_files = fcnt > 0 ? (char **)ak_calloc(fcnt, sizeof(char *)) : NULL;
                        out->func_file_count = fcnt;
                        const uint8_t *fp = p + need + 8;
                        for (uint32_t i = 0; i < fcnt; i++) {
                            uint32_t soff = 0;
                            memcpy(&soff, fp + i * 4, 4);
                            const char *fnm = (soff < strtab_sz &&
                                               memchr(strtab + soff, '\0', strtab_sz - soff) != NULL)
                                              ? (strtab + soff) : "";
                            out->func_files[i] = ak_strdup(fnm);
                        }
                    }
                }
            }
        }
    }
    free(shdrs);
    free(buf);
    return true;
}

static const char *dap_src_for_line(const DapDbgInfo *d, const DapLineRec *lr, const char *fallback) {
    if (lr && d && d->func_files && lr->fn_index < d->func_file_count &&
        d->func_files[lr->fn_index] && d->func_files[lr->fn_index][0]) {
        return d->func_files[lr->fn_index];
    }
    if (d && d->func_file_count > 0 && d->func_files && d->func_files[0] && d->func_files[0][0]) {
        return d->func_files[0];
    }
    return (fallback && fallback[0]) ? fallback : NULL;
}

static bool dap_path_matches(const char *req_path, const char *fn_file) {
    if (!req_path || !req_path[0]) return true;
    if (!fn_file || !fn_file[0]) return true;
    if (strcmp(req_path, fn_file) == 0) return true;
    char *rp1 = realpath(req_path, NULL);
    char *rp2 = realpath(fn_file, NULL);
    if (rp1 && rp2) {
        bool eq = (strcmp(rp1, rp2) == 0);
        free(rp1);
        free(rp2);
        return eq;
    }
    const char *a = rp1 ? rp1 : req_path;
    const char *b = rp2 ? rp2 : fn_file;
    size_t la = strlen(a), lb = strlen(b);
    bool match = false;
    if (la > lb && a[la - lb - 1] == '/' && strcmp(a + (la - lb), b) == 0) match = true;
    else if (lb > la && b[lb - la - 1] == '/' && strcmp(b + (lb - la), a) == 0) match = true;
    else if (!strchr(req_path, '/') || !strchr(fn_file, '/')) {
        const char *ba = strrchr(a, '/'); ba = ba ? ba + 1 : a;
        const char *bb = strrchr(b, '/'); bb = bb ? bb + 1 : b;
        match = (strcmp(ba, bb) == 0);
    }
    free(rp1);
    free(rp2);
    return match;
}

static const DapLineRec *dap_find_line(const DapDbgInfo *d, uint64_t addr) {
    const DapLineRec *best = NULL;
    for (size_t i = 0; i < d->line_count; i++) {
        if (d->lines[i].vaddr <= addr && (!best || d->lines[i].vaddr > best->vaddr)) {
            best = &d->lines[i];
        }
    }
    return best;
}

static const char *dap_find_func(const DapDbgInfo *d, uint64_t addr) {
    const char *best = "<unknown>";
    uint64_t best_lo = 0;
    for (size_t i = 0; i < d->func_count; i++) {
        uint64_t lo = d->funcs[i].vaddr;
        uint64_t hi = d->funcs[i].size > 0 ? lo + d->funcs[i].size : lo + 4096;
        if (addr >= lo && addr < hi && lo >= best_lo) {
            best_lo = lo;
            best = d->funcs[i].name;
        }
    }
    return best;
}

static uint64_t dap_find_entry_line_addr(const DapDbgInfo *d) {
    if (!d || d->line_count == 0) return 0;
    const char *targets[2] = {"aksum_entry", "main"};
    for (int t = 0; t < 2; t++) {
        for (size_t f = 0; f < d->func_count; f++) {
            if (!d->funcs[f].name || strcmp(d->funcs[f].name, targets[t]) != 0) continue;
            uint64_t lo = d->funcs[f].vaddr;
            uint64_t hi = d->funcs[f].size > 0 ? lo + d->funcs[f].size : lo + 65536ULL;
            uint64_t best = 0;
            for (size_t k = 0; k < d->line_count; k++) {
                if (d->lines[k].line > 0 && d->lines[k].vaddr >= lo && d->lines[k].vaddr < hi) {
                    if (best == 0 || d->lines[k].vaddr < best) best = d->lines[k].vaddr;
                }
            }
            if (best != 0) return best;
        }
    }
    uint64_t best = 0;
    for (size_t k = 0; k < d->line_count; k++) {
        if (d->lines[k].line > 0 && (best == 0 || d->lines[k].vaddr < best)) {
            best = d->lines[k].vaddr;
        }
    }
    return best;
}

static bool dap_read_reg(const struct user_regs_struct *regs, uint8_t reg_id, long *out_val) {
    switch (reg_id) {
        case 0: *out_val = (long)regs->rax; return true;
        case 1: *out_val = (long)regs->rcx; return true;
        case 2: *out_val = (long)regs->rdx; return true;
        case 3: *out_val = (long)regs->rbx; return true;
        case 4: *out_val = (long)regs->rsp; return true;
        case 5: *out_val = (long)regs->rbp; return true;
        case 6: *out_val = (long)regs->rsi; return true;
        case 7: *out_val = (long)regs->rdi; return true;
        case 8: *out_val = (long)regs->r8; return true;
        case 9: *out_val = (long)regs->r9; return true;
        case 10: *out_val = (long)regs->r10; return true;
        case 11: *out_val = (long)regs->r11; return true;
        case 12: *out_val = (long)regs->r12; return true;
        case 13: *out_val = (long)regs->r13; return true;
        case 14: *out_val = (long)regs->r14; return true;
        case 15: *out_val = (long)regs->r15; return true;
        default: return false;
    }
}

static const char *dap_ir_type_name(uint32_t type_id) {
    uint8_t vt = (uint8_t)((type_id >> 16) & 0xFFu);
    switch (vt) {
        case 1: case 2: case 3: return "i32";
        case 5: case 6: case 7: case 8: return "u64";
        case 9: return "f32";
        case 10: return "f64";
        case 11: return "bool";
        case 13: return "str";
        case 14: case 15: case 16: return "ptr";
        default: return "i64";
    }
}

static bool dap_read_cstr(pid_t pid, uint64_t addr, char *out, size_t cap) {
    if (!out || cap < 4 || addr < 0x1000ULL) return false;
    size_t pos = 0;
    while (pos + 1 < cap) {
        errno = 0;
        long w = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(addr + pos), NULL);
        if (errno != 0) return pos > 0;
        const unsigned char *bytes = (const unsigned char *)&w;
        for (size_t i = 0; i < sizeof(long) && pos + 1 < cap; i++) {
            if (bytes[i] == '\0') {
                out[pos] = '\0';
                return true;
            }
            out[pos++] = (bytes[i] >= 0x20 || (bytes[i] & 0x80u) != 0) ? (char)bytes[i] : ' ';
        }
    }
    out[pos] = '\0';
    return true;
}

static void dap_format_var_val(pid_t pid, uint32_t type_id, long raw, char *out, size_t cap) {
    uint8_t vt = (uint8_t)((type_id >> 16) & 0xFFu);
    if (vt == 10) {
        double d = 0.0;
        uint64_t u = (uint64_t)raw;
        memcpy(&d, &u, sizeof(d));
        snprintf(out, cap, "%.12g", d);
    } else if (vt == 9) {
        float f = 0.0f;
        uint32_t u = (uint32_t)(uint64_t)raw;
        memcpy(&f, &u, sizeof(f));
        snprintf(out, cap, "%.7g", (double)f);
    } else if (vt == 11) {
        snprintf(out, cap, "%s", raw != 0 ? "true" : "false");
    } else if (vt == 13 && pid > 0) {
        char preview[80];
        if (raw != 0 && dap_read_cstr(pid, (uint64_t)raw, preview, sizeof(preview))) {
            snprintf(out, cap, "\"%s\"", preview);
        } else {
            snprintf(out, cap, "0x%llx", (unsigned long long)(uint64_t)raw);
        }
    } else {
        snprintf(out, cap, "%ld", raw);
    }
}

static bool dap_resolve_expr(pid_t pid, const DapDbgInfo *dbg, const struct user_regs_struct *regs,
                             const char *tok, long *out_val, uint32_t *out_type_id) {
    if (!tok || !tok[0]) return false;
    while (*tok && isspace((unsigned char)*tok)) tok++;
    char buf[128];
    snprintf(buf, sizeof(buf), "%s", tok);
    size_t len = strlen(buf);
    while (len > 0 && isspace((unsigned char)buf[len - 1])) buf[--len] = '\0';
    if (len == 0) return false;

    if (out_type_id) *out_type_id = 0;
    if (strcmp(buf, "true") == 0) { *out_val = 1; return true; }
    if (strcmp(buf, "false") == 0) { *out_val = 0; return true; }
    if (buf[0] == '$' || strcmp(buf, "rip") == 0 || strcmp(buf, "rax") == 0 ||
        strcmp(buf, "rbp") == 0 || strcmp(buf, "rsp") == 0) {
        const char *rn = buf[0] == '$' ? buf + 1 : buf;
        if (strcmp(rn, "rip") == 0) { *out_val = (long)regs->rip; return true; }
        if (strcmp(rn, "rax") == 0) { *out_val = (long)regs->rax; return true; }
        if (strcmp(rn, "rcx") == 0) { *out_val = (long)regs->rcx; return true; }
        if (strcmp(rn, "rdx") == 0) { *out_val = (long)regs->rdx; return true; }
        if (strcmp(rn, "rbx") == 0) { *out_val = (long)regs->rbx; return true; }
        if (strcmp(rn, "rsp") == 0) { *out_val = (long)regs->rsp; return true; }
        if (strcmp(rn, "rbp") == 0) { *out_val = (long)regs->rbp; return true; }
        if (strcmp(rn, "rsi") == 0) { *out_val = (long)regs->rsi; return true; }
        if (strcmp(rn, "rdi") == 0) { *out_val = (long)regs->rdi; return true; }
        if (strcmp(rn, "r8") == 0) { *out_val = (long)regs->r8; return true; }
        if (strcmp(rn, "r9") == 0) { *out_val = (long)regs->r9; return true; }
    }

    char *endptr = NULL;
    long imm = strtol(buf, &endptr, 0);
    if (endptr && *endptr == '\0') {
        *out_val = imm;
        return true;
    }

    /* Simple infix integer expressions (e.g. a + b, a - 1, a * 2) */
    for (size_t i = 1; i + 1 < len; i++) {
        char op = buf[i];
        if (op == '+' || op == '-' || op == '*') {
            char lhs[128], rhs[128];
            memcpy(lhs, buf, i);
            lhs[i] = '\0';
            snprintf(rhs, sizeof(rhs), "%s", buf + i + 1);
            long lv = 0, rv = 0;
            if (dap_resolve_expr(pid, dbg, regs, lhs, &lv, NULL) &&
                dap_resolve_expr(pid, dbg, regs, rhs, &rv, NULL)) {
                *out_val = (op == '+') ? (lv + rv) : ((op == '-') ? (lv - rv) : (lv * rv));
                return true;
            }
        }
    }

    const DapLineRec *lr = dap_find_line(dbg, regs->rip);
    if (lr) {
        for (size_t i = 0; i < dbg->var_count; i++) {
            if (dbg->vars[i].fn_index == lr->fn_index && strcmp(dbg->vars[i].name, buf) == 0) {
                long val = 0;
                bool ok = false;
                if ((dbg->vars[i].type_id & 0x100u) != 0) {
                    ok = dap_read_reg(regs, (uint8_t)(dbg->vars[i].type_id & 0xFFu), &val);
                } else {
                    errno = 0;
                    val = ptrace(PTRACE_PEEKDATA, pid,
                                 (void *)(uintptr_t)(regs->rbp + (uint64_t)(int64_t)dbg->vars[i].rbp_off), NULL);
                    ok = (errno == 0);
                }
                if (ok) {
                    *out_val = val;
                    if (out_type_id) *out_type_id = dbg->vars[i].type_id;
                    return true;
                }
            }
        }
    }
    return false;
}

static bool dap_eval_condition(pid_t pid, const DapDbgInfo *dbg, const struct user_regs_struct *regs, const char *cond) {
    if (!cond || !cond[0]) return true;
    const char *ops[] = {"==", "!=", "<=", ">=", "<", ">"};
    const char *found_op = NULL;
    const char *op_pos = NULL;
    for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        const char *p = strstr(cond, ops[i]);
        if (p) {
            found_op = ops[i];
            op_pos = p;
            break;
        }
    }
    if (!found_op) {
        long val = 0;
        if (!dap_resolve_expr(pid, dbg, regs, cond, &val, NULL)) return true;
        return val != 0;
    }
    char lhs_buf[128], rhs_buf[128];
    size_t l_len = (size_t)(op_pos - cond);
    if (l_len >= sizeof(lhs_buf)) l_len = sizeof(lhs_buf) - 1;
    memcpy(lhs_buf, cond, l_len);
    lhs_buf[l_len] = '\0';
    snprintf(rhs_buf, sizeof(rhs_buf), "%s", op_pos + strlen(found_op));

    long lv = 0, rv = 0;
    if (!dap_resolve_expr(pid, dbg, regs, lhs_buf, &lv, NULL)) return true;
    if (!dap_resolve_expr(pid, dbg, regs, rhs_buf, &rv, NULL)) return true;

    if (strcmp(found_op, "==") == 0) return lv == rv;
    if (strcmp(found_op, "!=") == 0) return lv != rv;
    if (strcmp(found_op, "<=") == 0) return lv <= rv;
    if (strcmp(found_op, ">=") == 0) return lv >= rv;
    if (strcmp(found_op, "<") == 0) return lv < rv;
    if (strcmp(found_op, ">") == 0) return lv > rv;
    return true;
}

static void dap_enable_bp(pid_t pid, DapBp *bp) {
    if (bp->enabled) return;
    errno = 0;
    long w = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)bp->addr, NULL);
    if (errno != 0) return;
    bp->orig_word = w;
    long patched = (w & ~0xFFL) | 0xCCL;
    ptrace(PTRACE_POKEDATA, pid, (void *)(uintptr_t)bp->addr, (void *)patched);
    bp->enabled = true;
}

static void dap_disable_bp(pid_t pid, DapBp *bp) {
    if (!bp->enabled) return;
    ptrace(PTRACE_POKEDATA, pid, (void *)(uintptr_t)bp->addr, (void *)bp->orig_word);
    bp->enabled = false;
}

static void dap_step_past_bp(pid_t pid, DapBp *bp, int *out_st) {
    dap_disable_bp(pid, bp);
    ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
    int st = 0;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) && !WIFSIGNALED(st)) {
        dap_enable_bp(pid, bp);
    }
    if (out_st) *out_st = st;
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    bool eof;
} DapInBuf;

static void dap_drain_output(int out_fd) {
    if (out_fd < 0) return;
    char tmp[2048];
    for (;;) {
        ssize_t n = read(out_fd, tmp, sizeof(tmp) - 1);
        if (n > 0) {
            tmp[n] = '\0';
            char *esc = dap_json_escape(tmp);
            size_t need = strlen(esc) + 64;
            char *ev = (char *)ak_malloc(need);
            snprintf(ev, need, "{\"category\":\"stdout\",\"output\":\"%s\"}", esc);
            dap_send_event("output", ev);
            free(ev);
            free(esc);
        } else {
            break;
        }
    }
}

static char *dap_try_pop_frame(DapInBuf *in) {
    if (!in || in->len == 0) return NULL;
    char *sep = NULL;
    size_t sep_len = 0;
    for (size_t i = 0; i + 1 < in->len; i++) {
        if (in->buf[i] == '\r' && i + 3 < in->len &&
            in->buf[i + 1] == '\n' && in->buf[i + 2] == '\r' && in->buf[i + 3] == '\n') {
            sep = in->buf + i;
            sep_len = 4;
            break;
        }
        if (in->buf[i] == '\n' && in->buf[i + 1] == '\n') {
            sep = in->buf + i;
            sep_len = 2;
            break;
        }
    }
    if (!sep) return NULL;
    size_t hdr_len = (size_t)(sep - in->buf);
    long clen = -1;
    const char *p = in->buf;
    while (p < sep) {
        if (strncasecmp(p, "Content-Length:", 15) == 0) {
            clen = atol(p + 15);
            break;
        }
        const char *nl = (const char *)memchr(p, '\n', (size_t)(sep - p));
        if (!nl) break;
        p = nl + 1;
    }
    if (clen <= 0 || clen > (8L * 1024L * 1024L)) {
        size_t drop = hdr_len + sep_len;
        memmove(in->buf, in->buf + drop, in->len - drop);
        in->len -= drop;
        return NULL;
    }
    size_t total = hdr_len + sep_len + (size_t)clen;
    if (in->len < total) return NULL;
    char *body = (char *)ak_malloc((size_t)clen + 1);
    memcpy(body, in->buf + hdr_len + sep_len, (size_t)clen);
    body[clen] = '\0';
    if (in->len > total) {
        memmove(in->buf, in->buf + total, in->len - total);
    }
    in->len -= total;
    return body;
}

static bool dap_peek_frame_cmd(const DapInBuf *in, char *cmd_out, size_t cmd_cap) {
    if (!in || in->len == 0 || !cmd_out || cmd_cap == 0) return false;
    const char *sep = NULL;
    size_t sep_len = 0;
    for (size_t i = 0; i + 1 < in->len; i++) {
        if (in->buf[i] == '\r' && i + 3 < in->len &&
            in->buf[i + 1] == '\n' && in->buf[i + 2] == '\r' && in->buf[i + 3] == '\n') {
            sep = in->buf + i;
            sep_len = 4;
            break;
        }
        if (in->buf[i] == '\n' && in->buf[i + 1] == '\n') {
            sep = in->buf + i;
            sep_len = 2;
            break;
        }
    }
    if (!sep) return false;
    size_t hdr_len = (size_t)(sep - in->buf);
    long clen = -1;
    const char *p = in->buf;
    while (p < sep) {
        if (strncasecmp(p, "Content-Length:", 15) == 0) {
            clen = atol(p + 15);
            break;
        }
        const char *nl = (const char *)memchr(p, '\n', (size_t)(sep - p));
        if (!nl) break;
        p = nl + 1;
    }
    if (clen <= 0 || clen > (8L * 1024L * 1024L)) return false;
    size_t total = hdr_len + sep_len + (size_t)clen;
    if (in->len < total) return false;
    char *tmp = (char *)ak_malloc((size_t)clen + 1);
    memcpy(tmp, in->buf + hdr_len + sep_len, (size_t)clen);
    tmp[clen] = '\0';
    cmd_out[0] = '\0';
    dap_get_field(tmp, "command", cmd_out, cmd_cap, false);
    free(tmp);
    return cmd_out[0] != '\0';
}

static char *dap_read_frame(DapInBuf *in, int out_fd) {
    for (;;) {
        dap_drain_output(out_fd);
        char *frame = dap_try_pop_frame(in);
        if (frame) return frame;
        if (in->eof) return NULL;

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        int maxfd = STDIN_FILENO;
        if (out_fd >= 0) {
            FD_SET(out_fd, &rfds);
            if (out_fd > maxfd) maxfd = out_fd;
        }
        struct timeval tv = {0, 50000};
        int rc = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0 && errno == EINTR) continue;
        if (out_fd >= 0 && rc > 0 && FD_ISSET(out_fd, &rfds)) {
            dap_drain_output(out_fd);
        }
        if (rc > 0 && FD_ISSET(STDIN_FILENO, &rfds)) {
            if (in->len + 4096 + 1 > in->cap) {
                in->cap = in->cap == 0 ? 16384 : in->cap * 2;
                in->buf = (char *)ak_realloc(in->buf, in->cap);
            }
            ssize_t nr = read(STDIN_FILENO, in->buf + in->len, in->cap - in->len - 1);
            if (nr > 0) {
                in->len += (size_t)nr;
                in->buf[in->len] = '\0';
            } else if (nr == 0) {
                in->eof = true;
                return NULL;
            }
        }
    }
}

static void dap_poll_stdin_nonblock(DapInBuf *in, int out_fd) {
    fd_set rfds;
    FD_ZERO(&rfds);
    int maxfd = -1;
    if (!in->eof) {
        FD_SET(STDIN_FILENO, &rfds);
        if (STDIN_FILENO > maxfd) maxfd = STDIN_FILENO;
    }
    if (out_fd >= 0) {
        FD_SET(out_fd, &rfds);
        if (out_fd > maxfd) maxfd = out_fd;
    }
    struct timeval tv = {0, 2000}; /* 2ms tick */
    int rc = select(maxfd >= 0 ? (maxfd + 1) : 0, maxfd >= 0 ? &rfds : NULL, NULL, NULL, &tv);
    if (out_fd >= 0) dap_drain_output(out_fd);
    if (!in->eof && rc > 0 && FD_ISSET(STDIN_FILENO, &rfds)) {
        if (in->len + 4096 + 1 > in->cap) {
            in->cap = in->cap == 0 ? 16384 : in->cap * 2;
            in->buf = (char *)ak_realloc(in->buf, in->cap);
        }
        ssize_t nr = read(STDIN_FILENO, in->buf + in->len, in->cap - in->len - 1);
        if (nr > 0) {
            in->len += (size_t)nr;
            in->buf[in->len] = '\0';
        } else if (nr == 0) {
            in->eof = true;
        }
    }
}

static size_t dap_clear_bp_kind_for_file(pid_t pid, bool alive, DapBp *bps, size_t bp_cnt,
                                         bool is_func, const char *file_filter) {
    size_t keep = 0;
    for (size_t i = 0; i < bp_cnt; i++) {
        bool drop = false;
        if (bps[i].is_func_bp == is_func) {
            if (!file_filter || !file_filter[0] || !bps[i].file[0] ||
                dap_path_matches(file_filter, bps[i].file)) {
                drop = true;
            }
        }
        if (drop) {
            if (alive) dap_disable_bp(pid, &bps[i]);
        } else {
            if (keep != i) bps[keep] = bps[i];
            keep++;
        }
    }
    return keep;
}

static void dap_handle_set_breakpoints(const char *seq_buf, const char *cmd, const char *body,
                                       pid_t pid, bool alive, const DapDbgInfo *dbg,
                                       DapBp *bps, size_t *bp_cnt) {
    char src_path[512] = "";
    const char *src_obj = NULL;
    if (dap_find_key_ptr(body, "source", &src_obj, true) && *src_obj == '{') {
        dap_get_field(src_obj, "path", src_path, sizeof(src_path), false);
    }
    *bp_cnt = dap_clear_bp_kind_for_file(pid, alive, bps, *bp_cnt, false, src_path);

    const char *arr = NULL;
    char resp[16384];
    size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"breakpoints\":[");
    bool first = true;
    if (dap_find_key_ptr(body, "breakpoints", &arr, true) && *arr == '[') {
        const char *p = dap_skip_ws(arr + 1);
        while (*p && *p != ']' && *bp_cnt < 128) {
            if (*p == '{') {
                char lbuf[32] = "0", cond[256] = "";
                dap_get_field(p, "line", lbuf, sizeof(lbuf), false);
                dap_get_field(p, "condition", cond, sizeof(cond), false);
                uint32_t req_line = (uint32_t)strtoul(lbuf, NULL, 10);
                uint64_t addr = 0;
                uint32_t actual_line = req_line;
                for (size_t k = 0; k < dbg->line_count; k++) {
                    if (src_path[0]) {
                        const char *lfile = dap_src_for_line(dbg, &dbg->lines[k], NULL);
                        if (!dap_path_matches(src_path, lfile)) continue;
                    }
                    if (dbg->lines[k].line >= req_line &&
                        (addr == 0 || dbg->lines[k].line < actual_line ||
                         (dbg->lines[k].line == actual_line && dbg->lines[k].vaddr < addr))) {
                        addr = dbg->lines[k].vaddr;
                        actual_line = dbg->lines[k].line;
                    }
                }
                bool verified = false;
                int assigned_id = g_next_bp_id++;
                if (addr != 0 && alive) {
                    bps[*bp_cnt].id = assigned_id;
                    bps[*bp_cnt].addr = addr;
                    bps[*bp_cnt].line = actual_line;
                    bps[*bp_cnt].enabled = false;
                    bps[*bp_cnt].is_func_bp = false;
                    snprintf(bps[*bp_cnt].file, sizeof(bps[*bp_cnt].file), "%s", src_path);
                    snprintf(bps[*bp_cnt].condition, sizeof(bps[*bp_cnt].condition), "%s", cond);
                    dap_enable_bp(pid, &bps[*bp_cnt]);
                    verified = bps[*bp_cnt].enabled;
                    (*bp_cnt)++;
                }
                pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                    "%s{\"id\":%d,\"verified\":%s,\"line\":%u}",
                    first ? "" : ",", assigned_id, verified ? "true" : "false", actual_line);
                first = false;
            }
            p = dap_skip_val(p);
            p = dap_skip_ws(p);
            if (*p == ',') p = dap_skip_ws(p + 1);
        }
    }
    snprintf(resp + pos, sizeof(resp) - pos, "]}");
    dap_send_response(seq_buf, cmd, true, resp, NULL);
}

static bool dap_wait_running_child(pid_t pid, bool attached, int out_fd, DapInBuf *in,
                                   const DapDbgInfo *dbg, DapBp *bps, size_t *bp_cnt,
                                   bool *alive, bool *running, int *out_st) {
    for (;;) {
        int st = 0;
        pid_t wr = waitpid(pid, &st, WNOHANG);
        if (wr > 0) {
            dap_drain_output(out_fd);
            *out_st = st;
            return true;
        }
        if (wr < 0) {
            dap_drain_output(out_fd);
            *out_st = 0;
            return false;
        }

        dap_poll_stdin_nonblock(in, out_fd);
        for (;;) {
            char peek_cmd[128] = "";
            if (!dap_peek_frame_cmd(in, peek_cmd, sizeof(peek_cmd))) break;
            if (strcmp(peek_cmd, "pause") != 0 &&
                strcmp(peek_cmd, "terminate") != 0 &&
                strcmp(peek_cmd, "setBreakpoints") != 0 &&
                strcmp(peek_cmd, "threads") != 0) {
                /* Leave sequential post-stop commands queued until target stops */
                break;
            }
            char *cmd_body = dap_try_pop_frame(in);
            if (!cmd_body) break;
            char seq_buf[64] = "0", cmd[128] = "";
            dap_get_field(cmd_body, "seq", seq_buf, sizeof(seq_buf), false);
            dap_get_field(cmd_body, "command", cmd, sizeof(cmd), false);
            if (strcmp(cmd, "pause") == 0) {
                kill(pid, SIGSTOP);
                int pst = 0;
                waitpid(pid, &pst, 0);
                dap_drain_output(out_fd);
                dap_send_response(seq_buf, cmd, true, NULL, NULL);
                if (WIFEXITED(pst) || WIFSIGNALED(pst)) {
                    int code = WIFEXITED(pst) ? WEXITSTATUS(pst) : 128;
                    char eb[128];
                    snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
                    dap_send_event("exited", eb);
                    dap_send_event("terminated", NULL);
                    *alive = false;
                } else {
                    dap_send_event("stopped", "{\"reason\":\"pause\",\"threadId\":1,\"allThreadsStopped\":true}");
                }
                free(cmd_body);
                return false;
            } else if (strcmp(cmd, "terminate") == 0) {
                kill(pid, SIGSTOP);
                int pst = 0;
                waitpid(pid, &pst, 0);
                for (size_t i = 0; i < *bp_cnt; i++) dap_disable_bp(pid, &bps[i]);
                if (attached) {
                    ptrace(PTRACE_DETACH, pid, NULL, NULL);
                } else {
                    ptrace(PTRACE_KILL, pid, NULL, NULL);
                    waitpid(pid, &pst, 0);
                }
                dap_drain_output(out_fd);
                *alive = false;
                dap_send_response(seq_buf, cmd, true, NULL, NULL);
                dap_send_event("terminated", NULL);
                (void)running;
                free(cmd_body);
                return false;
            } else if (strcmp(cmd, "setBreakpoints") == 0) {
                kill(pid, SIGSTOP);
                int pst = 0;
                waitpid(pid, &pst, 0);
                if (!WIFEXITED(pst) && !WIFSIGNALED(pst)) {
                    dap_handle_set_breakpoints(seq_buf, cmd, cmd_body, pid, true, dbg, bps, bp_cnt);
                    ptrace(PTRACE_CONT, pid, NULL, NULL);
                } else {
                    dap_send_response(seq_buf, cmd, false, NULL, "Target exited");
                    *out_st = pst;
                    free(cmd_body);
                    return true;
                }
            } else if (strcmp(cmd, "threads") == 0) {
                dap_send_response(seq_buf, cmd, true, "{\"threads\":[{\"id\":1,\"name\":\"main\"}]}", NULL);
            }
            free(cmd_body);
        }
    }
}

static void dap_continue_child(pid_t pid, bool attached, int out_fd, DapInBuf *in,
                               const DapDbgInfo *dbg, DapBp *bps, size_t *bp_cnt,
                               bool *alive, bool *running, bool step_one, bool break_on_exc) {
    if (!*alive) return;
    for (;;) {
        struct user_regs_struct regs;
        if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
            for (size_t i = 0; i < *bp_cnt; i++) {
                if (bps[i].enabled && bps[i].addr == regs.rip) {
                    int st = 0;
                    dap_step_past_bp(pid, &bps[i], &st);
                    dap_drain_output(out_fd);
                    if (WIFEXITED(st)) {
                        char eb[128];
                        snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", WEXITSTATUS(st));
                        dap_send_event("exited", eb);
                        dap_send_event("terminated", NULL);
                        *alive = false;
                        return;
                    }
                    if (WIFSIGNALED(st)) {
                        dap_send_event("exited", "{\"exitCode\":128}");
                        dap_send_event("terminated", NULL);
                        *alive = false;
                        return;
                    }
                    if (step_one) {
                        dap_send_event("stopped", "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}");
                        return;
                    }
                    break;
                }
            }
        }
        ptrace(step_one ? PTRACE_SINGLESTEP : PTRACE_CONT, pid, NULL, NULL);
        int st = 0;
        if (step_one) {
            if (waitpid(pid, &st, 0) < 0 || WIFEXITED(st)) {
                dap_drain_output(out_fd);
                int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
                char eb[128];
                snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
                dap_send_event("exited", eb);
                dap_send_event("terminated", NULL);
                *alive = false;
                return;
            }
            dap_drain_output(out_fd);
        } else {
            if (!dap_wait_running_child(pid, attached, out_fd, in, dbg, bps, bp_cnt, alive, running, &st)) {
                return;
            }
            if (WIFEXITED(st)) {
                int code = WEXITSTATUS(st);
                char eb[128];
                snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
                dap_send_event("exited", eb);
                dap_send_event("terminated", NULL);
                *alive = false;
                return;
            }
        }
        if (WIFSIGNALED(st)) {
            dap_send_event("exited", "{\"exitCode\":128}");
            dap_send_event("terminated", NULL);
            *alive = false;
            return;
        }
        if (WIFSTOPPED(st)) {
            int sig = WSTOPSIG(st);
            if (sig == SIGTRAP && ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                uint64_t hit = step_one ? regs.rip : (regs.rip - 1);
                DapBp *hit_bp = NULL;
                for (size_t i = 0; i < *bp_cnt; i++) {
                    if (bps[i].enabled && bps[i].addr == hit) {
                        hit_bp = &bps[i];
                        break;
                    }
                }
                if (hit_bp) {
                    if (!step_one) {
                        regs.rip = hit;
                        ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                    }
                    if (!step_one && hit_bp->condition[0] &&
                        !dap_eval_condition(pid, dbg, &regs, hit_bp->condition)) {
                        continue;
                    }
                    char sb[256];
                    snprintf(sb, sizeof(sb),
                             "{\"reason\":\"breakpoint\",\"threadId\":1,\"allThreadsStopped\":true,\"hitBreakpointIds\":[%d]}",
                             hit_bp->id);
                    dap_send_event("stopped", sb);
                    return;
                }
                dap_send_event("stopped", step_one
                    ? "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}"
                    : "{\"reason\":\"pause\",\"threadId\":1,\"allThreadsStopped\":true}");
                return;
            } else if (!break_on_exc && (sig == SIGSTOP || sig == SIGCHLD || sig == SIGCONT)) {
                continue;
            } else {
                dap_send_event("stopped", "{\"reason\":\"exception\",\"threadId\":1,\"allThreadsStopped\":true}");
                return;
            }
        }
    }
}

static void dap_step_out_child(pid_t pid, bool attached, int out_fd, DapInBuf *in,
                               const DapDbgInfo *dbg, DapBp *bps, size_t *bp_cnt,
                               bool *alive, bool *running, bool break_on_exc) {
    if (!*alive) return;
    struct user_regs_struct regs;
    if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0 && regs.rbp >= 0x1000ULL) {
        errno = 0;
        long ret_ip = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(regs.rbp + 8), NULL);
        if (errno == 0 && (uint64_t)ret_ip >= 0x400000ULL) {
            uint64_t ret_addr = (uint64_t)ret_ip;
            for (size_t i = 0; i < *bp_cnt; i++) {
                if (bps[i].enabled && bps[i].addr == regs.rip) {
                    int st = 0;
                    dap_step_past_bp(pid, &bps[i], &st);
                    dap_drain_output(out_fd);
                    if (WIFEXITED(st)) {
                        char eb[128];
                        snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", WEXITSTATUS(st));
                        dap_send_event("exited", eb);
                        dap_send_event("terminated", NULL);
                        *alive = false;
                        return;
                    }
                    if (WIFSIGNALED(st)) {
                        dap_send_event("exited", "{\"exitCode\":128}");
                        dap_send_event("terminated", NULL);
                        *alive = false;
                        return;
                    }
                    break;
                }
            }

            for (int iter = 0; iter < 1024; iter++) {
                bool existing = false;
                for (size_t i = 0; i < *bp_cnt; i++) {
                    if (bps[i].enabled && bps[i].addr == ret_addr) { existing = true; break; }
                }
                DapBp temp_bp = {0};
                if (!existing) {
                    temp_bp.addr = ret_addr;
                    dap_enable_bp(pid, &temp_bp);
                }
                ptrace(PTRACE_CONT, pid, NULL, NULL);
                int st = 0;
                bool ok_wait = dap_wait_running_child(pid, attached, out_fd, in, dbg, bps, bp_cnt, alive, running, &st);
                if (!ok_wait) {
                    if (temp_bp.enabled && *alive) dap_disable_bp(pid, &temp_bp);
                    return;
                }
                if (WIFEXITED(st)) {
                    int code = WEXITSTATUS(st);
                    char eb[128];
                    snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
                    dap_send_event("exited", eb);
                    dap_send_event("terminated", NULL);
                    *alive = false;
                    return;
                }
                if (temp_bp.enabled) dap_disable_bp(pid, &temp_bp);
                if (WIFSIGNALED(st)) {
                    dap_send_event("exited", "{\"exitCode\":128}");
                    dap_send_event("terminated", NULL);
                    *alive = false;
                    return;
                }
                if (WIFSTOPPED(st)) {
                    int sig = WSTOPSIG(st);
                    if (sig == SIGTRAP && ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                        uint64_t hit = regs.rip - 1;
                        if (hit == ret_addr) {
                            regs.rip = ret_addr;
                            ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                            dap_send_event("stopped", "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}");
                            return;
                        }
                        DapBp *hit_bp = NULL;
                        for (size_t i = 0; i < *bp_cnt; i++) {
                            if (bps[i].enabled && bps[i].addr == hit) {
                                hit_bp = &bps[i];
                                break;
                            }
                        }
                        if (hit_bp) {
                            regs.rip = hit;
                            ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                            if (hit_bp->condition[0] &&
                                !dap_eval_condition(pid, dbg, &regs, hit_bp->condition)) {
                                int pst = 0;
                                dap_step_past_bp(pid, hit_bp, &pst);
                                dap_drain_output(out_fd);
                                if (WIFEXITED(pst)) {
                                    char eb[128];
                                    snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", WEXITSTATUS(pst));
                                    dap_send_event("exited", eb);
                                    dap_send_event("terminated", NULL);
                                    *alive = false;
                                    return;
                                }
                                if (WIFSIGNALED(pst)) {
                                    dap_send_event("exited", "{\"exitCode\":128}");
                                    dap_send_event("terminated", NULL);
                                    *alive = false;
                                    return;
                                }
                                continue;
                            }
                            char sb[256];
                            snprintf(sb, sizeof(sb),
                                     "{\"reason\":\"breakpoint\",\"threadId\":1,\"allThreadsStopped\":true,\"hitBreakpointIds\":[%d]}",
                                     hit_bp->id);
                            dap_send_event("stopped", sb);
                            return;
                        }
                    } else if (!break_on_exc && (sig == SIGSTOP || sig == SIGCHLD || sig == SIGCONT)) {
                        continue;
                    } else {
                        dap_send_event("stopped", "{\"reason\":\"exception\",\"threadId\":1,\"allThreadsStopped\":true}");
                        return;
                    }
                }
                break;
            }
            dap_send_event("stopped", "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}");
            return;
        }
    }
    dap_continue_child(pid, attached, out_fd, in, dbg, bps, bp_cnt, alive, running, true, break_on_exc);
}

static void dap_step_line(pid_t pid, int out_fd, const DapDbgInfo *dbg, DapBp *bps, size_t bp_cnt,
                          bool *alive, bool step_over, bool break_on_exc) {
    if (!*alive) return;
    struct user_regs_struct start_regs;
    if (ptrace(PTRACE_GETREGS, pid, NULL, &start_regs) != 0) return;
    const DapLineRec *start_lr = dap_find_line(dbg, start_regs.rip);
    uint64_t start_rbp = start_regs.rbp;

    for (int step_i = 0; step_i < 2048; step_i++) {
        struct user_regs_struct regs;
        if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) != 0) break;

        bool stepped = false;
        int st = 0;
        for (size_t i = 0; i < bp_cnt; i++) {
            if (bps[i].enabled && bps[i].addr == regs.rip) {
                dap_step_past_bp(pid, &bps[i], &st);
                stepped = true;
                break;
            }
        }
        if (!stepped) {
            ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
            if (waitpid(pid, &st, 0) < 0) break;
        }
        dap_drain_output(out_fd);
        if (WIFEXITED(st)) {
            char eb[128];
            snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", WEXITSTATUS(st));
            dap_send_event("exited", eb);
            dap_send_event("terminated", NULL);
            *alive = false;
            return;
        }
        if (WIFSIGNALED(st)) {
            dap_send_event("exited", "{\"exitCode\":128}");
            dap_send_event("terminated", NULL);
            *alive = false;
            return;
        }
        if (WIFSTOPPED(st)) {
            int sig = WSTOPSIG(st);
            if (sig != SIGTRAP) {
                if (!break_on_exc && (sig == SIGSTOP || sig == SIGCHLD || sig == SIGCONT)) continue;
                dap_send_event("stopped", "{\"reason\":\"exception\",\"threadId\":1,\"allThreadsStopped\":true}");
                return;
            }
        }
        if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) != 0) break;

        for (size_t i = 0; i < bp_cnt; i++) {
            if (bps[i].enabled && bps[i].addr == regs.rip) {
                if (!bps[i].condition[0] || dap_eval_condition(pid, dbg, &regs, bps[i].condition)) {
                    char sb[256];
                    snprintf(sb, sizeof(sb),
                             "{\"reason\":\"breakpoint\",\"threadId\":1,\"allThreadsStopped\":true,\"hitBreakpointIds\":[%d]}",
                             bps[i].id);
                    dap_send_event("stopped", sb);
                    return;
                }
            }
        }

        if (step_over && start_lr && regs.rbp < start_rbp && regs.rbp >= 0x1000ULL) {
            errno = 0;
            long ret_ip = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(regs.rbp + 8), NULL);
            if (errno == 0 && (uint64_t)ret_ip >= 0x400000ULL) {
                uint64_t ret_addr = (uint64_t)ret_ip;
                for (int riter = 0; riter < 1024; riter++) {
                    bool existing = false;
                    for (size_t i = 0; i < bp_cnt; i++) {
                        if (bps[i].enabled && bps[i].addr == ret_addr) { existing = true; break; }
                    }
                    DapBp tmp = {0};
                    if (!existing) {
                        tmp.addr = ret_addr;
                        dap_enable_bp(pid, &tmp);
                    }
                    ptrace(PTRACE_CONT, pid, NULL, NULL);
                    int cst = 0;
                    if (waitpid(pid, &cst, 0) < 0 || WIFEXITED(cst)) {
                        dap_drain_output(out_fd);
                        int code = WIFEXITED(cst) ? WEXITSTATUS(cst) : -1;
                        char eb[128];
                        snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
                        dap_send_event("exited", eb);
                        dap_send_event("terminated", NULL);
                        *alive = false;
                        return;
                    }
                    dap_drain_output(out_fd);
                    if (tmp.enabled) dap_disable_bp(pid, &tmp);
                    if (WIFSIGNALED(cst)) {
                        dap_send_event("exited", "{\"exitCode\":128}");
                        dap_send_event("terminated", NULL);
                        *alive = false;
                        return;
                    }
                    if (WIFSTOPPED(cst)) {
                        int csig = WSTOPSIG(cst);
                        if (csig == SIGTRAP && ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                            uint64_t hit = regs.rip - 1;
                            if (hit == ret_addr) {
                                regs.rip = ret_addr;
                                ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                                break;
                            }
                            DapBp *hit_bp = NULL;
                            for (size_t i = 0; i < bp_cnt; i++) {
                                if (bps[i].enabled && bps[i].addr == hit) {
                                    hit_bp = &bps[i];
                                    break;
                                }
                            }
                            if (hit_bp) {
                                regs.rip = hit;
                                ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                                if (hit_bp->condition[0] &&
                                    !dap_eval_condition(pid, dbg, &regs, hit_bp->condition)) {
                                    int pst = 0;
                                    dap_step_past_bp(pid, hit_bp, &pst);
                                    dap_drain_output(out_fd);
                                    if (WIFEXITED(pst)) {
                                        char eb[128];
                                        snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", WEXITSTATUS(pst));
                                        dap_send_event("exited", eb);
                                        dap_send_event("terminated", NULL);
                                        *alive = false;
                                        return;
                                    }
                                    if (WIFSIGNALED(pst)) {
                                        dap_send_event("exited", "{\"exitCode\":128}");
                                        dap_send_event("terminated", NULL);
                                        *alive = false;
                                        return;
                                    }
                                    continue;
                                }
                                char sb[256];
                                snprintf(sb, sizeof(sb),
                                         "{\"reason\":\"breakpoint\",\"threadId\":1,\"allThreadsStopped\":true,\"hitBreakpointIds\":[%d]}",
                                         hit_bp->id);
                                dap_send_event("stopped", sb);
                                return;
                            }
                        } else if (!break_on_exc && (csig == SIGSTOP || csig == SIGCHLD || csig == SIGCONT)) {
                            continue;
                        } else {
                            dap_send_event("stopped", "{\"reason\":\"exception\",\"threadId\":1,\"allThreadsStopped\":true}");
                            return;
                        }
                    }
                    break;
                }
            }
        }

        const DapLineRec *cur_lr = dap_find_line(dbg, regs.rip);
        if (start_lr) {
            if (cur_lr && (cur_lr->line != start_lr->line || cur_lr->fn_index != start_lr->fn_index) &&
                (!step_over || regs.rbp >= start_rbp)) {
                break;
            }
        } else if (cur_lr || step_i >= 16) {
            break;
        }
    }
    dap_send_event("stopped", "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}");
}

static void dap_advance_to_entry_line(pid_t pid, int out_fd, const DapDbgInfo *dbg,
                                      DapBp *bps, size_t bp_cnt, bool *alive) {
    if (!*alive || pid <= 0) return;
    uint64_t target = dap_find_entry_line_addr(dbg);
    if (target == 0) {
        dap_send_event("stopped", "{\"reason\":\"entry\",\"threadId\":1,\"allThreadsStopped\":true}");
        return;
    }
    struct user_regs_struct regs;
    if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0 && regs.rip == target) {
        dap_send_event("stopped", "{\"reason\":\"entry\",\"threadId\":1,\"allThreadsStopped\":true}");
        return;
    }
    bool has_bp = false;
    for (size_t i = 0; i < bp_cnt; i++) {
        if (bps[i].enabled && bps[i].addr == target) { has_bp = true; break; }
    }
    DapBp tmp = {0};
    if (!has_bp) {
        tmp.addr = target;
        dap_enable_bp(pid, &tmp);
    }
    for (int iter = 0; iter < 64; iter++) {
        ptrace(PTRACE_CONT, pid, NULL, NULL);
        int st = 0;
        if (waitpid(pid, &st, 0) < 0 || WIFEXITED(st)) {
            dap_drain_output(out_fd);
            if (tmp.enabled) dap_disable_bp(pid, &tmp);
            int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
            char eb[128];
            snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
            dap_send_event("exited", eb);
            dap_send_event("terminated", NULL);
            *alive = false;
            return;
        }
        dap_drain_output(out_fd);
        if (WIFSIGNALED(st)) {
            if (tmp.enabled) dap_disable_bp(pid, &tmp);
            dap_send_event("exited", "{\"exitCode\":128}");
            dap_send_event("terminated", NULL);
            *alive = false;
            return;
        }
        if (WIFSTOPPED(st)) {
            int sig = WSTOPSIG(st);
            if (sig == SIGTRAP && ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                uint64_t hit = regs.rip - 1;
                if (tmp.enabled) dap_disable_bp(pid, &tmp);
                regs.rip = hit;
                ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                dap_send_event("stopped", "{\"reason\":\"entry\",\"threadId\":1,\"allThreadsStopped\":true}");
                return;
            }
            if (sig == SIGSTOP || sig == SIGCHLD || sig == SIGCONT) continue;
            if (tmp.enabled) dap_disable_bp(pid, &tmp);
            dap_send_event("stopped", "{\"reason\":\"entry\",\"threadId\":1,\"allThreadsStopped\":true}");
            return;
        }
    }
    if (tmp.enabled) dap_disable_bp(pid, &tmp);
    dap_send_event("stopped", "{\"reason\":\"entry\",\"threadId\":1,\"allThreadsStopped\":true}");
}

int dap_cmd(int argc, char **argv) {
    (void)argc;
    (void)argv;
    g_dap_seq = 1;
    g_next_bp_id = 1;
    DapDbgInfo dbg = {0};
    DapBp bps[128];
    size_t bp_cnt = 0;
    memset(bps, 0, sizeof(bps));
    pid_t pid = -1;
    int child_out_fd = -1;
    bool alive = false;
    bool attached = false;
    bool stop_on_entry = false;
    bool break_on_exc = true;
    char program_path[1024] = "";
    DapInBuf inbuf = {0};

    bool running = true;
    while (running) {
        char *body = dap_read_frame(&inbuf, child_out_fd);
        if (!body) break;

        char seq_buf[64] = "0", cmd[128] = "";
        dap_get_field(body, "seq", seq_buf, sizeof(seq_buf), false);
        dap_get_field(body, "command", cmd, sizeof(cmd), false);

        if (strcmp(cmd, "initialize") == 0) {
            dap_send_response(seq_buf, cmd, true,
                "{\"supportsConfigurationDoneRequest\":true,"
                "\"supportsConditionalBreakpoints\":true,"
                "\"supportsFunctionBreakpoints\":true,"
                "\"supportsEvaluateForHovers\":true,"
                "\"supportsTerminateRequest\":true,"
                "\"supportsSingleThreadExecutionRequests\":true,"
                "\"exceptionBreakpointFilters\":[{\"filter\":\"uncaught\",\"label\":\"Uncaught Exceptions\",\"default\":true}]}",
                NULL);
            dap_send_event("initialized", NULL);
        } else if (strcmp(cmd, "launch") == 0) {
            char prog[1024] = "", soe[32] = "";
            dap_get_field(body, "program", prog, sizeof(prog), true);
            dap_get_field(body, "stopOnEntry", soe, sizeof(soe), true);
            stop_on_entry = (strcmp(soe, "true") == 0);
            snprintf(program_path, sizeof(program_path), "%s", prog);

            if (child_out_fd >= 0) { close(child_out_fd); child_out_fd = -1; }
            dap_dbg_free(&dbg);
            if (!prog[0] || !dap_load_elf(prog, &dbg)) {
                dap_send_response(seq_buf, cmd, false, NULL, "Failed to load ELF64 executable");
            } else {
                char *launch_args[32];
                for (size_t ai = 0; ai < 32; ai++) launch_args[ai] = NULL;
                launch_args[0] = prog;
                size_t largc = 1;
                const char *aarr = NULL;
                if (dap_find_key_ptr(body, "args", &aarr, true) && *aarr == '[') {
                    const char *ap = dap_skip_ws(aarr + 1);
                    while (*ap && *ap != ']' && largc < 31) {
                        if (*ap == '"') {
                            char *s = dap_decode_str(ap, 512);
                            if (s) launch_args[largc++] = s;
                        }
                        ap = dap_skip_val(ap);
                        ap = dap_skip_ws(ap);
                        if (*ap == ',') ap = dap_skip_ws(ap + 1);
                    }
                }
                int pipefd[2] = {-1, -1};
                bool has_pipe = (pipe(pipefd) == 0);
                pid = fork();
                if (pid == 0) {
                    if (has_pipe) {
                        close(pipefd[0]);
                        dup2(pipefd[1], STDOUT_FILENO);
                        dup2(pipefd[1], STDERR_FILENO);
                        close(pipefd[1]);
                    } else {
                        dup2(STDERR_FILENO, STDOUT_FILENO);
                    }
                    if (ptrace(PTRACE_TRACEME, 0, NULL, NULL) != 0) _exit(127);
                    execv(prog, launch_args);
                    _exit(127);
                }
                if (has_pipe) {
                    close(pipefd[1]);
                    int flags = fcntl(pipefd[0], F_GETFL, 0);
                    if (flags >= 0) fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
                    child_out_fd = pipefd[0];
                }
                for (size_t ai = 1; ai < largc; ai++) free(launch_args[ai]);
                int st = 0;
                if (pid > 0 && waitpid(pid, &st, 0) >= 0 && WIFSTOPPED(st)) {
                    ptrace(PTRACE_SETOPTIONS, pid, 0, PTRACE_O_EXITKILL);
                    alive = true;
                    attached = false;
                    dap_send_response(seq_buf, cmd, true, NULL, NULL);
                } else {
                    if (child_out_fd >= 0) { close(child_out_fd); child_out_fd = -1; }
                    dap_send_response(seq_buf, cmd, false, NULL, "Failed to trace child process");
                }
            }
        } else if (strcmp(cmd, "attach") == 0) {
            char pid_s[32] = "", prog[1024] = "";
            if (!dap_get_field(body, "pid", pid_s, sizeof(pid_s), true)) {
                dap_get_field(body, "processId", pid_s, sizeof(pid_s), true);
            }
            dap_get_field(body, "program", prog, sizeof(prog), true);
            long tpid = atol(pid_s);
            if (tpid <= 0) {
                dap_send_response(seq_buf, cmd, false, NULL, "attach requires a positive pid");
            } else if (ptrace(PTRACE_ATTACH, (pid_t)tpid, NULL, NULL) != 0) {
                char errb[256];
                snprintf(errb, sizeof(errb), "PTRACE_ATTACH failed: %s", strerror(errno));
                dap_send_response(seq_buf, cmd, false, NULL, errb);
            } else {
                int st = 0;
                waitpid((pid_t)tpid, &st, 0);
                pid = (pid_t)tpid;
                alive = true;
                attached = true;
                if (!prog[0]) {
                    char proc_exe[128];
                    snprintf(proc_exe, sizeof(proc_exe), "/proc/%ld/exe", tpid);
                    ssize_t rl = readlink(proc_exe, prog, sizeof(prog) - 1);
                    if (rl > 0) prog[rl] = '\0';
                }
                if (prog[0]) {
                    snprintf(program_path, sizeof(program_path), "%s", prog);
                    dap_dbg_free(&dbg);
                    dap_load_elf(prog, &dbg);
                }
                dap_send_response(seq_buf, cmd, true, NULL, NULL);
                dap_send_event("stopped", "{\"reason\":\"attach\",\"threadId\":1,\"allThreadsStopped\":true}");
            }
        } else if (strcmp(cmd, "setBreakpoints") == 0) {
            dap_handle_set_breakpoints(seq_buf, cmd, body, pid, alive, &dbg, bps, &bp_cnt);
        } else if (strcmp(cmd, "setFunctionBreakpoints") == 0) {
            bp_cnt = dap_clear_bp_kind_for_file(pid, alive, bps, bp_cnt, true, NULL);
            const char *arr = NULL;
            char resp[16384];
            size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"breakpoints\":[");
            bool first = true;
            if (dap_find_key_ptr(body, "breakpoints", &arr, true) && *arr == '[') {
                const char *p = dap_skip_ws(arr + 1);
                while (*p && *p != ']' && bp_cnt < 128) {
                    if (*p == '{') {
                        char fn_req[256] = "", cond[256] = "";
                        dap_get_field(p, "name", fn_req, sizeof(fn_req), false);
                        dap_get_field(p, "condition", cond, sizeof(cond), false);
                        uint64_t addr = 0;
                        uint32_t actual_line = 0;
                        for (size_t f = 0; f < dbg.func_count; f++) {
                            const char *sym = dbg.funcs[f].name;
                            if (!sym) continue;
                            bool match = (strcmp(sym, fn_req) == 0);
                            if (!match && strncmp(sym, "aksum_fn_", 9) == 0 && strcmp(sym + 9, fn_req) == 0) {
                                match = true;
                            }
                            if (match) {
                                uint64_t lo = dbg.funcs[f].vaddr;
                                uint64_t hi = dbg.funcs[f].size > 0 ? lo + dbg.funcs[f].size : lo + 4096;
                                uint64_t best_addr = 0;
                                for (size_t k = 0; k < dbg.line_count; k++) {
                                    if (dbg.lines[k].vaddr >= lo && dbg.lines[k].vaddr < hi &&
                                        (best_addr == 0 || dbg.lines[k].vaddr < best_addr)) {
                                        best_addr = dbg.lines[k].vaddr;
                                        actual_line = dbg.lines[k].line;
                                    }
                                }
                                addr = best_addr ? best_addr : lo;
                                break;
                            }
                        }
                        bool verified = false;
                        int assigned_id = g_next_bp_id++;
                        if (addr != 0 && alive) {
                            bps[bp_cnt].id = assigned_id;
                            bps[bp_cnt].addr = addr;
                            bps[bp_cnt].line = actual_line;
                            bps[bp_cnt].enabled = false;
                            bps[bp_cnt].is_func_bp = true;
                            bps[bp_cnt].file[0] = '\0';
                            snprintf(bps[bp_cnt].condition, sizeof(bps[bp_cnt].condition), "%s", cond);
                            dap_enable_bp(pid, &bps[bp_cnt]);
                            verified = bps[bp_cnt].enabled;
                            bp_cnt++;
                        }
                        pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                            "%s{\"id\":%d,\"verified\":%s,\"line\":%u}",
                            first ? "" : ",", assigned_id, verified ? "true" : "false", actual_line);
                        first = false;
                    }
                    p = dap_skip_val(p);
                    p = dap_skip_ws(p);
                    if (*p == ',') p = dap_skip_ws(p + 1);
                }
            }
            snprintf(resp + pos, sizeof(resp) - pos, "]}");
            dap_send_response(seq_buf, cmd, true, resp, NULL);
        } else if (strcmp(cmd, "setExceptionBreakpoints") == 0) {
            const char *arr = NULL;
            break_on_exc = false;
            if (dap_find_key_ptr(body, "filters", &arr, true) && *arr == '[') {
                const char *p = dap_skip_ws(arr + 1);
                while (*p && *p != ']') {
                    if (*p == '"') {
                        char *flt = dap_decode_str(p, 64);
                        if (flt && (strcmp(flt, "all") == 0 || strcmp(flt, "uncaught") == 0)) {
                            break_on_exc = true;
                        }
                        free(flt);
                    }
                    p = dap_skip_val(p);
                    p = dap_skip_ws(p);
                    if (*p == ',') p = dap_skip_ws(p + 1);
                }
            }
            dap_send_response(seq_buf, cmd, true, "{\"breakpoints\":[]}", NULL);
        } else if (strcmp(cmd, "exceptionInfo") == 0) {
            dap_send_response(seq_buf, cmd, true,
                "{\"exceptionId\":\"SIGSEGV/TRAP\",\"breakMode\":\"always\"}", NULL);
        } else if (strcmp(cmd, "configurationDone") == 0) {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            if (alive) {
                if (stop_on_entry) {
                    dap_advance_to_entry_line(pid, child_out_fd, &dbg, bps, bp_cnt, &alive);
                } else {
                    dap_continue_child(pid, attached, child_out_fd, &inbuf, &dbg, bps, &bp_cnt,
                                       &alive, &running, false, break_on_exc);
                }
            }
        } else if (strcmp(cmd, "threads") == 0) {
            dap_send_response(seq_buf, cmd, true, "{\"threads\":[{\"id\":1,\"name\":\"main\"}]}", NULL);
        } else if (strcmp(cmd, "stackTrace") == 0) {
            char resp[16384];
            size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"stackFrames\":[");
            int total = 0;
            if (alive) {
                struct user_regs_struct regs;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    uint64_t ip = regs.rip, bp = regs.rbp;
                    for (int fr = 0; fr < 32 && ip != 0 && pos + 768 < sizeof(resp); fr++) {
                        uint64_t lookup_ip = (fr > 0 && ip > 0) ? (ip - 1) : ip;
                        const char *fn = dap_find_func(&dbg, lookup_ip);
                        const DapLineRec *lr = dap_find_line(&dbg, lookup_ip);
                        const char *src_full = dap_src_for_line(&dbg, lr, program_path);
                        if (!src_full || !src_full[0]) src_full = "<unknown>";
                        const char *slash = strrchr(src_full, '/');
                        const char *src_base = slash ? slash + 1 : src_full;
                        char *esrc_full = dap_json_escape(src_full);
                        char *esrc_base = dap_json_escape(src_base);
                        char *efn = dap_json_escape(fn);
                        pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                            "%s{\"id\":%d,\"name\":\"%s\",\"line\":%u,\"column\":%u,"
                            "\"instructionPointerReference\":\"0x%llx\",\"source\":{\"name\":\"%s\",\"path\":\"%s\"}}",
                            fr > 0 ? "," : "", fr, efn, lr ? lr->line : 0u, lr ? lr->col : 0u,
                            (unsigned long long)ip, esrc_base, esrc_full);
                        free(efn);
                        free(esrc_base);
                        free(esrc_full);
                        total++;
                        if (bp == 0 || bp < 0x1000) break;
                        errno = 0;
                        long next_bp = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)bp, NULL);
                        if (errno != 0) break;
                        long ret_ip = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(bp + 8), NULL);
                        if (errno != 0 || ret_ip <= 0) break;
                        ip = (uint64_t)ret_ip;
                        bp = (uint64_t)next_bp;
                    }
                }
            }
            snprintf(resp + pos, sizeof(resp) - pos, "],\"totalFrames\":%d}", total);
            dap_send_response(seq_buf, cmd, true, resp, NULL);
        } else if (strcmp(cmd, "scopes") == 0) {
            dap_send_response(seq_buf, cmd, true,
                "{\"scopes\":[{\"name\":\"Locals\",\"variablesReference\":1000,\"expensive\":false},"
                "{\"name\":\"Registers\",\"variablesReference\":2000,\"expensive\":false}]}", NULL);
        } else if (strcmp(cmd, "variables") == 0) {
            char vref_s[32] = "0";
            dap_get_field(body, "variablesReference", vref_s, sizeof(vref_s), true);
            long vref = atol(vref_s);
            char resp[24576];
            size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"variables\":[");
            bool first = true;
            if (alive) {
                struct user_regs_struct regs;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    if (vref == 1000) {
                        const DapLineRec *lr = dap_find_line(&dbg, regs.rip);
                        if (lr) {
                            for (size_t i = 0; i < dbg.var_count && pos + 320 < sizeof(resp); i++) {
                                if (dbg.vars[i].fn_index != lr->fn_index) continue;
                                long val = 0;
                                bool ok = false;
                                if ((dbg.vars[i].type_id & 0x100u) != 0) {
                                    ok = dap_read_reg(&regs, (uint8_t)(dbg.vars[i].type_id & 0xFFu), &val);
                                } else {
                                    errno = 0;
                                    val = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(regs.rbp + (uint64_t)(int64_t)dbg.vars[i].rbp_off), NULL);
                                    ok = (errno == 0);
                                }
                                if (ok) {
                                    char *en = dap_json_escape(dbg.vars[i].name);
                                    char val_buf[128];
                                    dap_format_var_val(pid, dbg.vars[i].type_id, val, val_buf, sizeof(val_buf));
                                    char *ev = dap_json_escape(val_buf);
                                    pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                                        "%s{\"name\":\"%s\",\"value\":\"%s\",\"type\":\"%s\",\"variablesReference\":0}",
                                        first ? "" : ",", en, ev, dap_ir_type_name(dbg.vars[i].type_id));
                                    free(ev);
                                    free(en);
                                    first = false;
                                }
                            }
                        }
                    } else if (vref == 2000) {
                        pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                            "{\"name\":\"rip\",\"value\":\"0x%llx\",\"variablesReference\":0},"
                            "{\"name\":\"rsp\",\"value\":\"0x%llx\",\"variablesReference\":0},"
                            "{\"name\":\"rbp\",\"value\":\"0x%llx\",\"variablesReference\":0},"
                            "{\"name\":\"rax\",\"value\":\"%lld\",\"variablesReference\":0},"
                            "{\"name\":\"rdi\",\"value\":\"%lld\",\"variablesReference\":0},"
                            "{\"name\":\"rsi\",\"value\":\"%lld\",\"variablesReference\":0},"
                            "{\"name\":\"rdx\",\"value\":\"%lld\",\"variablesReference\":0},"
                            "{\"name\":\"rcx\",\"value\":\"%lld\",\"variablesReference\":0},"
                            "{\"name\":\"r8\",\"value\":\"%lld\",\"variablesReference\":0},"
                            "{\"name\":\"r9\",\"value\":\"%lld\",\"variablesReference\":0}",
                            (unsigned long long)regs.rip, (unsigned long long)regs.rsp,
                            (unsigned long long)regs.rbp, (long long)regs.rax,
                            (long long)regs.rdi, (long long)regs.rsi,
                            (long long)regs.rdx, (long long)regs.rcx,
                            (long long)regs.r8, (long long)regs.r9);
                    }
                }
            }
            snprintf(resp + pos, sizeof(resp) - pos, "]}");
            dap_send_response(seq_buf, cmd, true, resp, NULL);
        } else if (strcmp(cmd, "evaluate") == 0) {
            char expr[256] = "";
            dap_get_field(body, "expression", expr, sizeof(expr), true);
            bool found = false;
            char val_str[128] = "";
            if (alive && expr[0]) {
                struct user_regs_struct regs;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    if (strcmp(expr, "$rip") == 0 || strcmp(expr, "rip") == 0 ||
                        strcmp(expr, "$rsp") == 0 || strcmp(expr, "$rbp") == 0) {
                        long v = 0;
                        if (dap_resolve_expr(pid, &dbg, &regs, expr, &v, NULL)) {
                            snprintf(val_str, sizeof(val_str), "0x%llx", (unsigned long long)(uint64_t)v);
                            found = true;
                        }
                    } else {
                        long v = 0;
                        uint32_t tid = 0;
                        if (dap_resolve_expr(pid, &dbg, &regs, expr, &v, &tid)) {
                            dap_format_var_val(pid, tid, v, val_str, sizeof(val_str));
                            found = true;
                        }
                    }
                }
            }
            if (found) {
                char resp[512];
                char *ev = dap_json_escape(val_str);
                snprintf(resp, sizeof(resp), "{\"result\":\"%s\",\"variablesReference\":0}", ev);
                free(ev);
                dap_send_response(seq_buf, cmd, true, resp, NULL);
            } else {
                dap_send_response(seq_buf, cmd, false, NULL, "Unknown symbol or expression");
            }
        } else if (strcmp(cmd, "continue") == 0) {
            dap_send_response(seq_buf, cmd, true, "{\"allThreadsContinued\":true}", NULL);
            dap_continue_child(pid, attached, child_out_fd, &inbuf, &dbg, bps, &bp_cnt,
                               &alive, &running, false, break_on_exc);
        } else if (strcmp(cmd, "next") == 0) {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            dap_step_line(pid, child_out_fd, &dbg, bps, bp_cnt, &alive, true, break_on_exc);
        } else if (strcmp(cmd, "stepIn") == 0) {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            dap_step_line(pid, child_out_fd, &dbg, bps, bp_cnt, &alive, false, break_on_exc);
        } else if (strcmp(cmd, "stepOut") == 0) {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            dap_step_out_child(pid, attached, child_out_fd, &inbuf, &dbg, bps, &bp_cnt,
                               &alive, &running, break_on_exc);
        } else if (strcmp(cmd, "pause") == 0) {
            if (alive && pid > 0) kill(pid, SIGSTOP);
            dap_drain_output(child_out_fd);
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            if (alive) dap_send_event("stopped", "{\"reason\":\"pause\",\"threadId\":1,\"allThreadsStopped\":true}");
        } else if (strcmp(cmd, "terminate") == 0 || strcmp(cmd, "disconnect") == 0) {
            if (alive && pid > 0) {
                for (size_t i = 0; i < bp_cnt; i++) dap_disable_bp(pid, &bps[i]);
                if (attached) {
                    ptrace(PTRACE_DETACH, pid, NULL, NULL);
                } else {
                    ptrace(PTRACE_KILL, pid, NULL, NULL);
                    int st = 0;
                    waitpid(pid, &st, 0);
                }
                dap_drain_output(child_out_fd);
                alive = false;
            }
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            if (strcmp(cmd, "disconnect") == 0) running = false;
        } else {
            dap_send_response(seq_buf, cmd, false, NULL, "Unsupported DAP command");
        }

        free(body);
    }

    if (alive && pid > 0) {
        if (attached) {
            ptrace(PTRACE_DETACH, pid, NULL, NULL);
        } else {
            ptrace(PTRACE_KILL, pid, NULL, NULL);
            int st = 0;
            waitpid(pid, &st, 0);
        }
    }
    if (child_out_fd >= 0) close(child_out_fd);
    free(inbuf.buf);
    dap_dbg_free(&dbg);
    return 0;
}
#else
int dap_cmd(int argc, char **argv) {
    (void)argc; (void)argv;
    fprintf(stderr, "aksum dap error: ptrace debug adapter requires Linux x86-64 host\n");
    return 1;
}
#endif

