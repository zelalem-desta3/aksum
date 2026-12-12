#define _XOPEN_SOURCE 700
#include "tools.h"
#include "mem.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ptrace.h>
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
    uint64_t entry_vaddr;
} DapDbgInfo;

typedef struct {
    int id;
    uint64_t addr;
    uint32_t line;
    long orig_word;
    bool enabled;
} DapBp;

static int g_dap_seq = 1;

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
    char buf[16384];
    char *ecmd = dap_json_escape(command ? command : "");
    if (success) {
        snprintf(buf, sizeof(buf),
                 "{\"seq\":%d,\"type\":\"response\",\"request_seq\":%s,\"success\":true,\"command\":\"%s\"%s%s}",
                 g_dap_seq++, req_seq ? req_seq : "0", ecmd,
                 body_json ? ",\"body\":" : "", body_json ? body_json : "");
    } else {
        char *emsg = dap_json_escape(msg ? msg : "error");
        snprintf(buf, sizeof(buf),
                 "{\"seq\":%d,\"type\":\"response\",\"request_seq\":%s,\"success\":false,\"command\":\"%s\",\"message\":\"%s\"}",
                 g_dap_seq++, req_seq ? req_seq : "0", ecmd, emsg);
        free(emsg);
    }
    free(ecmd);
    dap_send_raw(buf);
}

static void dap_send_event(const char *event_name, const char *body_json) {
    char buf[4096];
    char *eev = dap_json_escape(event_name);
    if (body_json) {
        snprintf(buf, sizeof(buf), "{\"seq\":%d,\"type\":\"event\",\"event\":\"%s\",\"body\":%s}",
                 g_dap_seq++, eev, body_json);
    } else {
        snprintf(buf, sizeof(buf), "{\"seq\":%d,\"type\":\"event\",\"event\":\"%s\"}",
                 g_dap_seq++, eev);
    }
    free(eev);
    dap_send_raw(buf);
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
    memset(d, 0, sizeof(*d));
}

static bool dap_load_elf(const char *exe_path, DapDbgInfo *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(exe_path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    if (fsz < 64) { fclose(f); return false; }
    rewind(f);
    uint8_t *buf = (uint8_t *)ak_malloc((size_t)fsz);
    if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz) { fclose(f); free(buf); return false; }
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

    if (shoff == 0 || shnum == 0 || shoff + (uint64_t)shnum * shentsize > (uint64_t)fsz) {
        free(buf);
        return true;
    }

    const DapShdr *shdrs = (const DapShdr *)(buf + shoff);
    const char *shstr = "";
    size_t shstr_sz = 0;
    if (shstrndx < shnum && shdrs[shstrndx].sh_offset + shdrs[shstrndx].sh_size <= (uint64_t)fsz) {
        shstr = (const char *)(buf + shdrs[shstrndx].sh_offset);
        shstr_sz = (size_t)shdrs[shstrndx].sh_size;
    }
    const DapShdr *sh_sym = NULL, *sh_str = NULL, *sh_dbg = NULL;
    for (uint16_t i = 0; i < shnum; i++) {
        if (shdrs[i].sh_name < shstr_sz) {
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
    if (sh_sym && sh_sym->sh_offset <= (uint64_t)fsz && sh_sym->sh_size <= (uint64_t)fsz - sh_sym->sh_offset) {
        size_t n = (size_t)(sh_sym->sh_size / sizeof(DapSymRaw));
        const DapSymRaw *syms = (const DapSymRaw *)(buf + sh_sym->sh_offset);
        out->funcs = (DapFuncSym *)ak_calloc(n + 1, sizeof(DapFuncSym));
        for (size_t i = 0; i < n; i++) {
            if (syms[i].st_value == 0) continue;
            const char *nm = syms[i].st_name < strtab_sz ? (strtab + syms[i].st_name) : "";
            out->funcs[out->func_count].name = ak_strdup(nm);
            out->funcs[out->func_count].vaddr = syms[i].st_value;
            out->funcs[out->func_count].size = syms[i].st_size;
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
            if (need <= sh_dbg->sh_size) {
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
                    out->vars[i].name = ak_strdup(noff < strtab_sz ? (strtab + noff) : "?");
                }
            }
        }
    }
    free(buf);
    return true;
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

static void dap_continue_child(pid_t pid, DapBp *bps, size_t bp_cnt, bool *alive, bool step_one) {
    if (!*alive) return;
    struct user_regs_struct regs;
    if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
        for (size_t i = 0; i < bp_cnt; i++) {
            if (bps[i].enabled && bps[i].addr == regs.rip) {
                dap_disable_bp(pid, &bps[i]);
                ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
                int st = 0;
                waitpid(pid, &st, 0);
                dap_enable_bp(pid, &bps[i]);
                if (step_one) {
                    if (WIFEXITED(st)) {
                        char eb[128];
                        snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", WEXITSTATUS(st));
                        dap_send_event("exited", eb);
                        dap_send_event("terminated", NULL);
                        *alive = false;
                    } else {
                        dap_send_event("stopped", "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}");
                    }
                    return;
                }
                break;
            }
        }
    }
    ptrace(step_one ? PTRACE_SINGLESTEP : PTRACE_CONT, pid, NULL, NULL);
    int st = 0;
    if (waitpid(pid, &st, 0) < 0 || WIFEXITED(st)) {
        int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        char eb[128];
        snprintf(eb, sizeof(eb), "{\"exitCode\":%d}", code);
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
        if (sig == SIGTRAP && ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
            uint64_t hit = step_one ? regs.rip : (regs.rip - 1);
            for (size_t i = 0; i < bp_cnt; i++) {
                if (bps[i].enabled && bps[i].addr == hit) {
                    if (!step_one) {
                        regs.rip = hit;
                        ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                    }
                    dap_send_event("stopped", "{\"reason\":\"breakpoint\",\"threadId\":1,\"allThreadsStopped\":true}");
                    return;
                }
            }
            dap_send_event("stopped", step_one
                ? "{\"reason\":\"step\",\"threadId\":1,\"allThreadsStopped\":true}"
                : "{\"reason\":\"pause\",\"threadId\":1,\"allThreadsStopped\":true}");
        } else {
            dap_send_event("stopped", "{\"reason\":\"exception\",\"threadId\":1,\"allThreadsStopped\":true}");
        }
    }
}

int dap_cmd(int argc, char **argv) {
    (void)argc;
    (void)argv;
    g_dap_seq = 1;
    DapDbgInfo dbg = {0};
    DapBp bps[64];
    size_t bp_cnt = 0;
    memset(bps, 0, sizeof(bps));
    pid_t pid = -1;
    bool alive = false;
    bool stop_on_entry = false;
    char program_path[1024] = "";

    bool running = true;
    while (running) {
        char line[1024];
        long clen = -1;
        while (fgets(line, sizeof(line), stdin)) {
            if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) break;
            if (strncasecmp(line, "Content-Length:", 15) == 0) clen = atol(line + 15);
        }
        if (clen <= 0 || clen > (8L * 1024L * 1024L)) break;

        char *body = (char *)ak_malloc((size_t)clen + 1);
        size_t got = 0;
        while (got < (size_t)clen) {
            size_t n = fread(body + got, 1, (size_t)clen - got, stdin);
            if (n == 0) break;
            got += n;
        }
        if (got != (size_t)clen) { free(body); break; }
        body[got] = '\0';

        char seq_buf[64] = "0", cmd[128] = "";
        dap_get_field(body, "seq", seq_buf, sizeof(seq_buf), false);
        dap_get_field(body, "command", cmd, sizeof(cmd), false);

        if (strcmp(cmd, "initialize") == 0) {
            dap_send_response(seq_buf, cmd, true,
                "{\"supportsConfigurationDoneRequest\":true,"
                "\"supportsEvaluateForHovers\":true,"
                "\"supportsTerminateRequest\":true,"
                "\"supportsSingleThreadExecutionRequests\":true}", NULL);
            dap_send_event("initialized", NULL);
        } else if (strcmp(cmd, "launch") == 0) {
            char prog[1024] = "", soe[32] = "";
            dap_get_field(body, "program", prog, sizeof(prog), true);
            dap_get_field(body, "stopOnEntry", soe, sizeof(soe), true);
            stop_on_entry = (strcmp(soe, "true") == 0);
            snprintf(program_path, sizeof(program_path), "%s", prog);

            if (!prog[0] || !dap_load_elf(prog, &dbg)) {
                dap_send_response(seq_buf, cmd, false, NULL, "Failed to load ELF64 executable");
            } else {
                pid = fork();
                if (pid == 0) {
                    if (ptrace(PTRACE_TRACEME, 0, NULL, NULL) != 0) _exit(127);
                    char *cargv[] = {prog, NULL};
                    execv(prog, cargv);
                    _exit(127);
                }
                int st = 0;
                if (pid > 0 && waitpid(pid, &st, 0) >= 0 && WIFSTOPPED(st)) {
                    alive = true;
                    dap_send_response(seq_buf, cmd, true, NULL, NULL);
                } else {
                    dap_send_response(seq_buf, cmd, false, NULL, "Failed to trace child process");
                }
            }
        } else if (strcmp(cmd, "setBreakpoints") == 0) {
            if (alive) {
                for (size_t i = 0; i < bp_cnt; i++) dap_disable_bp(pid, &bps[i]);
            }
            bp_cnt = 0;
            const char *arr = NULL;
            char resp[8192];
            size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"breakpoints\":[");
            bool first = true;
            if (dap_find_key_ptr(body, "breakpoints", &arr, true) && *arr == '[') {
                const char *p = dap_skip_ws(arr + 1);
                while (*p && *p != ']' && bp_cnt < 64) {
                    if (*p == '{') {
                        char lbuf[32] = "0";
                        dap_get_field(p, "line", lbuf, sizeof(lbuf), false);
                        uint32_t req_line = (uint32_t)strtoul(lbuf, NULL, 10);
                        uint64_t addr = 0;
                        uint32_t actual_line = req_line;
                        for (size_t k = 0; k < dbg.line_count; k++) {
                            if (dbg.lines[k].line >= req_line &&
                                (addr == 0 || dbg.lines[k].line < actual_line ||
                                 (dbg.lines[k].line == actual_line && dbg.lines[k].vaddr < addr))) {
                                addr = dbg.lines[k].vaddr;
                                actual_line = dbg.lines[k].line;
                            }
                        }
                        bool verified = false;
                        if (addr != 0 && alive) {
                            bps[bp_cnt].id = (int)(bp_cnt + 1);
                            bps[bp_cnt].addr = addr;
                            bps[bp_cnt].line = actual_line;
                            bps[bp_cnt].enabled = false;
                            dap_enable_bp(pid, &bps[bp_cnt]);
                            verified = bps[bp_cnt].enabled;
                            bp_cnt++;
                        }
                        pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                            "%s{\"id\":%zu,\"verified\":%s,\"line\":%u}",
                            first ? "" : ",", bp_cnt, verified ? "true" : "false", actual_line);
                        first = false;
                    }
                    p = dap_skip_val(p);
                    p = dap_skip_ws(p);
                    if (*p == ',') p = dap_skip_ws(p + 1);
                }
            }
            snprintf(resp + pos, sizeof(resp) - pos, "]}");
            dap_send_response(seq_buf, cmd, true, resp, NULL);
        } else if (strcmp(cmd, "configurationDone") == 0) {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            if (alive) {
                if (stop_on_entry) {
                    dap_send_event("stopped", "{\"reason\":\"entry\",\"threadId\":1,\"allThreadsStopped\":true}");
                } else {
                    dap_continue_child(pid, bps, bp_cnt, &alive, false);
                }
            }
        } else if (strcmp(cmd, "threads") == 0) {
            dap_send_response(seq_buf, cmd, true, "{\"threads\":[{\"id\":1,\"name\":\"main\"}]}", NULL);
        } else if (strcmp(cmd, "stackTrace") == 0) {
            char resp[8192];
            size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"stackFrames\":[");
            int total = 0;
            if (alive) {
                struct user_regs_struct regs;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    uint64_t ip = regs.rip, bp = regs.rbp;
                    char *epath = dap_json_escape(program_path);
                    for (int fr = 0; fr < 16 && ip != 0; fr++) {
                        const char *fn = dap_find_func(&dbg, ip);
                        const DapLineRec *lr = dap_find_line(&dbg, ip);
                        char *efn = dap_json_escape(fn);
                        pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                            "%s{\"id\":%d,\"name\":\"%s\",\"line\":%u,\"column\":%u,"
                            "\"instructionPointerReference\":\"0x%llx\",\"source\":{\"name\":\"%s\",\"path\":\"%s\"}}",
                            fr > 0 ? "," : "", fr, efn, lr ? lr->line : 0u, lr ? lr->col : 0u,
                            (unsigned long long)ip, epath, epath);
                        free(efn);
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
                    free(epath);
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
            char resp[16384];
            size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"variables\":[");
            bool first = true;
            if (alive) {
                struct user_regs_struct regs;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    if (vref == 1000) {
                        const DapLineRec *lr = dap_find_line(&dbg, regs.rip);
                        if (lr) {
                            for (size_t i = 0; i < dbg.var_count && pos + 256 < sizeof(resp); i++) {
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
                                    pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos,
                                        "%s{\"name\":\"%s\",\"value\":\"%ld\",\"type\":\"i64\",\"variablesReference\":0}",
                                        first ? "" : ",", en, val);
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
                            "{\"name\":\"rax\",\"value\":\"%lld\",\"variablesReference\":0}",
                            (unsigned long long)regs.rip, (unsigned long long)regs.rsp,
                            (unsigned long long)regs.rbp, (long long)regs.rax);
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
                    if (strcmp(expr, "$rip") == 0 || strcmp(expr, "rip") == 0) {
                        snprintf(val_str, sizeof(val_str), "0x%llx", (unsigned long long)regs.rip);
                        found = true;
                    } else if (strcmp(expr, "$rax") == 0 || strcmp(expr, "rax") == 0) {
                        snprintf(val_str, sizeof(val_str), "%lld", (long long)regs.rax);
                        found = true;
                    } else {
                        const DapLineRec *lr = dap_find_line(&dbg, regs.rip);
                        if (lr) {
                            for (size_t i = 0; i < dbg.var_count; i++) {
                                if (dbg.vars[i].fn_index == lr->fn_index && strcmp(dbg.vars[i].name, expr) == 0) {
                                    long val = 0;
                                    if ((dbg.vars[i].type_id & 0x100u) != 0) {
                                        found = dap_read_reg(&regs, (uint8_t)(dbg.vars[i].type_id & 0xFFu), &val);
                                    } else {
                                        errno = 0;
                                        val = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(regs.rbp + (uint64_t)(int64_t)dbg.vars[i].rbp_off), NULL);
                                        found = (errno == 0);
                                    }
                                    if (found) snprintf(val_str, sizeof(val_str), "%ld", val);
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            if (found) {
                char resp[256];
                snprintf(resp, sizeof(resp), "{\"result\":\"%s\",\"variablesReference\":0}", val_str);
                dap_send_response(seq_buf, cmd, true, resp, NULL);
            } else {
                dap_send_response(seq_buf, cmd, false, NULL, "Unknown symbol or expression");
            }
        } else if (strcmp(cmd, "continue") == 0) {
            dap_send_response(seq_buf, cmd, true, "{\"allThreadsContinued\":true}", NULL);
            dap_continue_child(pid, bps, bp_cnt, &alive, false);
        } else if (strcmp(cmd, "next") == 0 || strcmp(cmd, "stepIn") == 0) {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            dap_continue_child(pid, bps, bp_cnt, &alive, true);
        } else if (strcmp(cmd, "terminate") == 0 || strcmp(cmd, "disconnect") == 0) {
            if (alive && pid > 0) {
                ptrace(PTRACE_KILL, pid, NULL, NULL);
                int st = 0;
                waitpid(pid, &st, 0);
                alive = false;
            }
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
            if (strcmp(cmd, "disconnect") == 0) running = false;
        } else {
            dap_send_response(seq_buf, cmd, true, NULL, NULL);
        }

        free(body);
    }

    if (alive && pid > 0) {
        ptrace(PTRACE_KILL, pid, NULL, NULL);
        int st = 0;
        waitpid(pid, &st, 0);
    }
    dap_dbg_free(&dbg);
    return 0;
}
