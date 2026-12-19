#define _XOPEN_SOURCE 700
#include "tools.h"
#include "elf64.h"
#include "mem.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__linux__)
#include <sys/ptrace.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>


typedef struct {
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
    uint64_t e_shoff;
    uint64_t e_entry;
} DbgElfHdr;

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
} DbgShdr;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} DbgSymRaw;

typedef struct {
    char *name;
    uint64_t vaddr;
    uint64_t size;
} DbgFuncSym;

typedef struct {
    uint64_t vaddr;
    uint32_t line;
    uint32_t col;
    uint32_t fn_index;
} DbgLineRec;

typedef struct {
    char *name;
    int32_t rbp_off;
    uint32_t fn_index;
    uint32_t type_id;
} DbgVarRec;

typedef struct {
    DbgFuncSym *funcs;
    size_t func_count;
    DbgLineRec *lines;
    size_t line_count;
    DbgVarRec *vars;
    size_t var_count;
    uint64_t entry_vaddr;
} DbgInfo;

typedef struct {
    int id;
    uint64_t addr;
    uint32_t line;
    long orig_word;
    bool enabled;
    bool has_cond;
    char cond_var[64];
    char cond_op[4];
    long long cond_val;
} Breakpoint;

typedef struct {
    int id;
    char name[64];
    bool is_addr;
    uint64_t fixed_addr;
    long last_val;
    bool initialized;
} Watchpoint;

static void dbg_info_free(DbgInfo *d) {
    for (size_t i = 0; i < d->func_count; i++) free(d->funcs[i].name);
    free(d->funcs);
    free(d->lines);
    for (size_t i = 0; i < d->var_count; i++) free(d->vars[i].name);
    free(d->vars);
    memset(d, 0, sizeof(*d));
}

static bool load_elf_debug_info(const char *exe_path, DbgInfo *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(exe_path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    if (fsz < 64) { fclose(f); return false; }
    rewind(f);
    uint8_t *buf = (uint8_t *)ak_malloc((size_t)fsz);
    if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz) {
        fclose(f);
        free(buf);
        return false;
    }
    fclose(f);

    if (memcmp(buf, "\x7F""ELF", 4) != 0 || buf[4] != 2) {
        free(buf);
        return false;
    }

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

    const DbgShdr *shdrs = (const DbgShdr *)(buf + shoff);
    const char *shstr = "";
    size_t shstr_sz = 0;
    if (shstrndx < shnum && shdrs[shstrndx].sh_offset + shdrs[shstrndx].sh_size <= (uint64_t)fsz) {
        shstr = (const char *)(buf + shdrs[shstrndx].sh_offset);
        shstr_sz = (size_t)shdrs[shstrndx].sh_size;
    }

    const DbgShdr *sh_sym = NULL, *sh_str = NULL, *sh_dbg = NULL;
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
    if (sh_str && sh_str->sh_offset <= (uint64_t)fsz &&
        sh_str->sh_size <= (uint64_t)fsz - sh_str->sh_offset) {
        strtab = (const char *)(buf + sh_str->sh_offset);
        strtab_sz = (size_t)sh_str->sh_size;
    }

    if (sh_sym && sh_sym->sh_offset <= (uint64_t)fsz &&
        sh_sym->sh_size <= (uint64_t)fsz - sh_sym->sh_offset) {
        size_t n = (size_t)(sh_sym->sh_size / sizeof(DbgSymRaw));
        const DbgSymRaw *syms = (const DbgSymRaw *)(buf + sh_sym->sh_offset);
        out->funcs = (DbgFuncSym *)ak_calloc(n + 1, sizeof(DbgFuncSym));
        for (size_t i = 0; i < n; i++) {
            if (syms[i].st_value == 0) continue;
            const char *nm = syms[i].st_name < strtab_sz ? (strtab + syms[i].st_name) : "";
            out->funcs[out->func_count].name = ak_strdup(nm);
            out->funcs[out->func_count].vaddr = syms[i].st_value;
            out->funcs[out->func_count].size = syms[i].st_size;
            out->func_count++;
        }
    }

    if (sh_dbg && sh_dbg->sh_size >= 12 &&
        sh_dbg->sh_offset <= (uint64_t)fsz &&
        sh_dbg->sh_size <= (uint64_t)fsz - sh_dbg->sh_offset) {
        const uint8_t *p = buf + sh_dbg->sh_offset;
        if (memcmp(p, "AKDB", 4) == 0) {
            uint32_t lcnt = 0, vcnt = 0;
            memcpy(&lcnt, p + 4, 4);
            memcpy(&vcnt, p + 8, 4);
            uint64_t need = 12ULL + (uint64_t)lcnt * 20ULL + (uint64_t)vcnt * 16ULL;
            if (need <= sh_dbg->sh_size) {
                const uint8_t *lp = p + 12;
                out->lines = lcnt > 0 ? (DbgLineRec *)ak_malloc((size_t)lcnt * sizeof(DbgLineRec)) : NULL;
                out->line_count = lcnt;
                for (uint32_t i = 0; i < lcnt; i++) {
                    memcpy(&out->lines[i].vaddr, lp + i * 20 + 0, 8);
                    memcpy(&out->lines[i].line, lp + i * 20 + 8, 4);
                    memcpy(&out->lines[i].col, lp + i * 20 + 12, 4);
                    memcpy(&out->lines[i].fn_index, lp + i * 20 + 16, 4);
                }
                const uint8_t *vp = lp + (size_t)lcnt * 20;
                out->vars = vcnt > 0 ? (DbgVarRec *)ak_malloc((size_t)vcnt * sizeof(DbgVarRec)) : NULL;
                out->var_count = vcnt;
                for (uint32_t i = 0; i < vcnt; i++) {
                    uint32_t noff = 0;
                    memcpy(&noff, vp + i * 16 + 0, 4);
                    memcpy(&out->vars[i].rbp_off, vp + i * 16 + 4, 4);
                    memcpy(&out->vars[i].fn_index, vp + i * 16 + 8, 4);
                    memcpy(&out->vars[i].type_id, vp + i * 16 + 12, 4);
                    const char *vname = noff < strtab_sz ? (strtab + noff) : "?";
                    out->vars[i].name = ak_strdup(vname);
                }
            }
        }
    }

    free(buf);
    return true;
}

static const DbgLineRec *find_line_for_addr(const DbgInfo *d, uint64_t addr) {
    uint64_t fn_lo = 0, fn_hi = UINT64_MAX;
    bool have_fn = false;
    for (size_t i = 0; i < d->func_count; i++) {
        uint64_t lo = d->funcs[i].vaddr;
        uint64_t hi = d->funcs[i].size > 0 ? lo + d->funcs[i].size : lo + 4096;
        if (addr >= lo && addr < hi && (!have_fn || lo >= fn_lo)) {
            fn_lo = lo;
            fn_hi = hi;
            have_fn = true;
        }
    }
    const DbgLineRec *best = NULL;
    for (size_t i = 0; i < d->line_count; i++) {
        uint64_t la = d->lines[i].vaddr;
        if (la <= addr && (!have_fn || (la >= fn_lo && la < fn_hi))) {
            if (!best || la > best->vaddr) best = &d->lines[i];
        }
    }
    return best;
}

static const char *find_func_for_addr(const DbgInfo *d, uint64_t addr) {
    const char *best_name = NULL;
    uint64_t best_lo = 0;
    for (size_t i = 0; i < d->func_count; i++) {
        uint64_t lo = d->funcs[i].vaddr;
        uint64_t hi = d->funcs[i].size > 0 ? lo + d->funcs[i].size : lo + 4096;
        if (addr >= lo && addr < hi && lo >= best_lo) {
            best_lo = lo;
            best_name = d->funcs[i].name;
        }
    }
    return best_name ? best_name : "<unknown>";
}

static uint64_t find_addr_for_line(const DbgInfo *d, uint32_t line) {
    for (size_t i = 0; i < d->line_count; i++) {
        if (d->lines[i].line == line) return d->lines[i].vaddr;
    }
    return 0;
}

static uint64_t post_prologue_addr(const DbgInfo *d, const DbgFuncSym *fn) {
    uint64_t lo = fn->vaddr;
    uint64_t hi = fn->size > 0 ? lo + fn->size : lo + 4096;
    uint64_t best = 0;
    for (size_t i = 0; i < d->line_count; i++) {
        uint64_t a = d->lines[i].vaddr;
        if (a >= lo && a < hi) {
            if (best == 0 || a < best) best = a;
        }
    }
    return best != 0 ? best : lo;
}

static uint64_t find_addr_for_func(const DbgInfo *d, const char *name) {
    char fn_mangled[512];
    snprintf(fn_mangled, sizeof(fn_mangled), "aksum_fn_%s", name);
    char u_mangled[512] = "aksum_u_";
    size_t u_pos = 8;
    for (const unsigned char *p = (const unsigned char *)name; *p && u_pos + 3 < sizeof(u_mangled); p++) {
        snprintf(u_mangled + u_pos, 3, "%02x", *p);
        u_pos += 2;
    }
    for (size_t i = 0; i < d->func_count; i++) {
        if (strcmp(d->funcs[i].name, name) == 0 ||
            strcmp(d->funcs[i].name, fn_mangled) == 0 ||
            strcmp(d->funcs[i].name, u_mangled) == 0 ||
            ((strcmp(name, "main") == 0 || strcmp(name, "ዋና") == 0) &&
             strcmp(d->funcs[i].name, "aksum_entry") == 0)) {
            return post_prologue_addr(d, &d->funcs[i]);
        }
    }
    return 0;
}

static bool read_x64_reg(const struct user_regs_struct *regs, uint8_t reg_id, long *out_val) {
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

static bool write_x64_reg(struct user_regs_struct *regs, uint8_t reg_id, long val) {
    switch (reg_id) {
        case 0: regs->rax = (unsigned long long)val; return true;
        case 1: regs->rcx = (unsigned long long)val; return true;
        case 2: regs->rdx = (unsigned long long)val; return true;
        case 3: regs->rbx = (unsigned long long)val; return true;
        case 4: regs->rsp = (unsigned long long)val; return true;
        case 5: regs->rbp = (unsigned long long)val; return true;
        case 6: regs->rsi = (unsigned long long)val; return true;
        case 7: regs->rdi = (unsigned long long)val; return true;
        case 8: regs->r8  = (unsigned long long)val; return true;
        case 9: regs->r9  = (unsigned long long)val; return true;
        case 10: regs->r10 = (unsigned long long)val; return true;
        case 11: regs->r11 = (unsigned long long)val; return true;
        case 12: regs->r12 = (unsigned long long)val; return true;
        case 13: regs->r13 = (unsigned long long)val; return true;
        case 14: regs->r14 = (unsigned long long)val; return true;
        case 15: regs->r15 = (unsigned long long)val; return true;
        default: return false;
    }
}

static bool read_var_record(pid_t pid, const struct user_regs_struct *regs,
                            const DbgVarRec *vr, uint64_t *out_addr, long *out_val) {
    if ((vr->type_id & 0x100u) != 0) {
        long val = 0;
        if (!read_x64_reg(regs, (uint8_t)(vr->type_id & 0xFFu), &val)) return false;
        if (out_addr) *out_addr = 0;
        if (out_val) *out_val = val;
        return true;
    }
    uint64_t addr = regs->rbp + (uint64_t)(int64_t)vr->rbp_off;
    errno = 0;
    long val = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)addr, NULL);
    if (errno != 0) return false;
    if (out_addr) *out_addr = addr;
    if (out_val) *out_val = val;
    return true;
}

static bool find_var_addr_in_frame(const DbgInfo *d, pid_t pid, const char *var_name,
                                   uint64_t *out_addr, long *out_val) {
    struct user_regs_struct regs;
    if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) != 0) return false;
    const DbgLineRec *lr = find_line_for_addr(d, regs.rip);
    if (!lr) return false;
    for (size_t i = 0; i < d->var_count; i++) {
        if (d->vars[i].fn_index == lr->fn_index && strcmp(d->vars[i].name, var_name) == 0) {
            return read_var_record(pid, &regs, &d->vars[i], out_addr, out_val);
        }
    }
    return false;
}

static bool eval_bp_condition(const DbgInfo *d, pid_t pid, const Breakpoint *bp) {
    if (!bp->has_cond) return true;
    long val = 0;
    if (!find_var_addr_in_frame(d, pid, bp->cond_var, NULL, &val)) {
        return true; /* Variable not in current frame; stop safely */
    }
    if (strcmp(bp->cond_op, "==") == 0) return val == bp->cond_val;
    if (strcmp(bp->cond_op, "!=") == 0) return val != bp->cond_val;
    if (strcmp(bp->cond_op, "<") == 0) return val < bp->cond_val;
    if (strcmp(bp->cond_op, ">") == 0) return val > bp->cond_val;
    if (strcmp(bp->cond_op, "<=") == 0) return val <= bp->cond_val;
    if (strcmp(bp->cond_op, ">=") == 0) return val >= bp->cond_val;
    return true;
}

static void check_watchpoints(const DbgInfo *d, pid_t pid, Watchpoint *wps, size_t wp_cnt) {
    for (size_t i = 0; i < wp_cnt; i++) {
        long val = 0;
        bool ok = false;
        if (wps[i].is_addr) {
            errno = 0;
            val = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)wps[i].fixed_addr, NULL);
            ok = (errno == 0);
        } else {
            ok = find_var_addr_in_frame(d, pid, wps[i].name, NULL, &val);
        }
        if (ok) {
            if (!wps[i].initialized) {
                wps[i].last_val = val;
                wps[i].initialized = true;
            } else if (wps[i].last_val != val) {
                printf("Watchpoint %d (%s) changed: %ld -> %ld (0x%lx)\n",
                       wps[i].id, wps[i].name, wps[i].last_val, val, (unsigned long)val);
                wps[i].last_val = val;
            }
        }
    }
}

static void enable_bp(pid_t pid, Breakpoint *bp) {
    errno = 0;
    long w = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)bp->addr, NULL);
    if (errno != 0) return;
    bp->orig_word = w;
    long patched = (w & ~0xFFL) | 0xCCL;
    ptrace(PTRACE_POKEDATA, pid, (void *)(uintptr_t)bp->addr, (void *)patched);
    bp->enabled = true;
}

static void disable_bp(pid_t pid, Breakpoint *bp) {
    if (!bp->enabled) return;
    ptrace(PTRACE_POKEDATA, pid, (void *)(uintptr_t)bp->addr, (void *)bp->orig_word);
    bp->enabled = false;
}

static Breakpoint *find_bp_at(Breakpoint *bps, size_t n, uint64_t addr) {
    for (size_t i = 0; i < n; i++) {
        if (bps[i].addr == addr && bps[i].enabled) return &bps[i];
    }
    return NULL;
}

static void print_stop_location(const DbgInfo *d, uint64_t rip) {
    const DbgLineRec *lr = find_line_for_addr(d, rip);
    const char *fn = find_func_for_addr(d, rip);
    if (lr) {
        printf("Stopped at %s line %u:%u (0x%llx)\n", fn, lr->line, lr->col, (unsigned long long)rip);
    } else {
        printf("Stopped at %s (0x%llx)\n", fn, (unsigned long long)rip);
    }
}

int debug_cmd(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: aksum debug <executable> [-- <args...>]\n");
        return 1;
    }
    const char *exe = NULL;
    int prog_argc = 0;
    char *const *prog_argv = NULL;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            prog_argc = argc - (i + 1);
            prog_argv = &argv[i + 1];
            break;
        } else if (!exe) {
            exe = argv[i];
        }
    }
    if (!exe) {
        fprintf(stderr, "Usage: aksum debug <executable> [-- <args...>]\n");
        return 1;
    }
    DbgInfo dbg;
    if (!load_elf_debug_info(exe, &dbg)) {
        fprintf(stderr, "aksum debug error: '%s' is not a valid ELF64 executable\n", exe);
        return 1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        dbg_info_free(&dbg);
        return 1;
    }
    if (pid == 0) {
        if (ptrace(PTRACE_TRACEME, 0, NULL, NULL) != 0) _exit(127);
        char **cargv = (char **)ak_malloc((size_t)(prog_argc + 2) * sizeof(char *));
        cargv[0] = (char *)exe;
        for (int i = 0; i < prog_argc; i++) cargv[i + 1] = prog_argv[i];
        cargv[prog_argc + 1] = NULL;
        execv(exe, cargv);
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status)) {
        fprintf(stderr, "aksum debug error: failed to attach to '%s'\n", exe);
        dbg_info_free(&dbg);
        return 1;
    }

    printf("AKSUM Native Debugger 2.0 (ptrace) attached to '%s' (pid %d)\n", exe, pid);
    printf("Loaded %zu symbols, %zu source line mappings, %zu variables.\n",
           dbg.func_count, dbg.line_count, dbg.var_count);
    printf("Type 'help' for commands.\n");

    Breakpoint bps[64];
    size_t bp_count = 0;
    memset(bps, 0, sizeof(bps));
    Watchpoint wps[32];
    size_t wp_count = 0;
    memset(wps, 0, sizeof(wps));
    bool alive = true;

    char cmd_buf[512];
    while (alive) {
        printf("(akdb) ");
        fflush(stdout);
        if (!fgets(cmd_buf, sizeof(cmd_buf), stdin)) {
            if (alive) ptrace(PTRACE_KILL, pid, NULL, NULL);
            break;
        }
        char *s = cmd_buf;
        while (*s && isspace((unsigned char)*s)) s++;
        size_t slen = strlen(s);
        while (slen > 0 && isspace((unsigned char)s[slen - 1])) s[--slen] = '\0';
        if (s[0] == '\0') continue;

        if (strcmp(s, "help") == 0 || strcmp(s, "h") == 0) {
            printf("Commands:\n"
                   "  b <line|func> [if <var> <op> <val>]  Set (optional conditional) breakpoint\n"
                   "  watch <var|0xaddr>                    Watch variable or memory address\n"
                   "  x/<n> <0xaddr|var|$rsp|$rbp|$rip>     Hex + ASCII memory dump\n"
                   "  set <var> = <val>                     Modify local variable\n"
                   "  c/continue, s/step, n/next, si        Execution control\n"
                   "  regs, vars, bt, info, q/quit          Inspect state / exit\n");
            continue;
        }
        if (strcmp(s, "q") == 0 || strcmp(s, "quit") == 0) {
            ptrace(PTRACE_KILL, pid, NULL, NULL);
            waitpid(pid, &status, 0);
            break;
        }
        if (strcmp(s, "info") == 0) {
            printf("Functions:\n");
            for (size_t i = 0; i < dbg.func_count; i++) {
                printf("  [%zu] %s @ 0x%llx (size %llu)\n", i, dbg.funcs[i].name,
                       (unsigned long long)dbg.funcs[i].vaddr, (unsigned long long)dbg.funcs[i].size);
            }
            if (wp_count > 0) {
                printf("Watchpoints:\n");
                for (size_t i = 0; i < wp_count; i++) {
                    printf("  #%d %s (last=%ld)\n", wps[i].id, wps[i].name, wps[i].last_val);
                }
            }
            continue;
        }
        if (strncmp(s, "watch ", 6) == 0) {
            const char *arg = s + 6;
            while (*arg && isspace((unsigned char)*arg)) arg++;
            if (wp_count < 32 && arg[0]) {
                Watchpoint *wp = &wps[wp_count];
                wp->id = (int)(wp_count + 1);
                snprintf(wp->name, sizeof(wp->name), "%s", arg);
                if (arg[0] == '0' && (arg[1] == 'x' || arg[1] == 'X')) {
                    wp->is_addr = true;
                    wp->fixed_addr = (uint64_t)strtoull(arg, NULL, 16);
                    errno = 0;
                    wp->last_val = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)wp->fixed_addr, NULL);
                    wp->initialized = (errno == 0);
                } else {
                    wp->is_addr = false;
                    wp->initialized = find_var_addr_in_frame(&dbg, pid, arg, NULL, &wp->last_val);
                }
                wp_count++;
                printf("Watchpoint %d set on '%s'\n", wp->id, wp->name);
            }
            continue;
        }
        if (strncmp(s, "x/", 2) == 0 || strncmp(s, "x ", 2) == 0) {
            size_t cnt = 4;
            const char *arg = s + 2;
            if (s[1] == '/') {
                cnt = (size_t)strtoul(s + 2, (char **)&arg, 10);
                if (cnt == 0) cnt = 4;
                if (cnt > 64) cnt = 64;
            }
            while (*arg && isspace((unsigned char)*arg)) arg++;
            uint64_t addr = 0;
            if (strcmp(arg, "$rsp") == 0 || strcmp(arg, "$rbp") == 0 || strcmp(arg, "$rip") == 0) {
                struct user_regs_struct regs;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    if (strcmp(arg, "$rsp") == 0) addr = regs.rsp;
                    else if (strcmp(arg, "$rbp") == 0) addr = regs.rbp;
                    else addr = regs.rip;
                }
            } else if (arg[0] == '0' && (arg[1] == 'x' || arg[1] == 'X')) {
                addr = (uint64_t)strtoull(arg, NULL, 16);
            } else {
                find_var_addr_in_frame(&dbg, pid, arg, &addr, NULL);
            }
            if (addr == 0) {
                printf("Cannot resolve address '%s'\n", arg);
            } else {
                for (size_t k = 0; k < cnt; k++) {
                    uint64_t cur = addr + k * 8;
                    errno = 0;
                    long w = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)cur, NULL);
                    if (errno != 0) {
                        printf("0x%llx: <unreadable>\n", (unsigned long long)cur);
                        break;
                    }
                    uint8_t bytes[8];
                    memcpy(bytes, &w, 8);
                    char ascii[9];
                    for (int b = 0; b < 8; b++) ascii[b] = isprint(bytes[b]) ? (char)bytes[b] : '.';
                    ascii[8] = '\0';
                    printf("0x%016llx: 0x%016lx  %s\n", (unsigned long long)cur, (unsigned long)w, ascii);
                }
            }
            continue;
        }
        if (strncmp(s, "set ", 4) == 0) {
            char vname[64] = "";
            long long new_val = 0;
            if (sscanf(s + 4, "%63s = %lld", vname, &new_val) == 2) {
                struct user_regs_struct regs;
                bool updated = false;
                if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                    const DbgLineRec *lr = find_line_for_addr(&dbg, regs.rip);
                    if (lr) {
                        for (size_t i = 0; i < dbg.var_count; i++) {
                            if (dbg.vars[i].fn_index == lr->fn_index && strcmp(dbg.vars[i].name, vname) == 0) {
                                if ((dbg.vars[i].type_id & 0x100u) != 0) {
                                    if (write_x64_reg(&regs, (uint8_t)(dbg.vars[i].type_id & 0xFFu), (long)new_val) &&
                                        ptrace(PTRACE_SETREGS, pid, NULL, &regs) == 0) {
                                        updated = true;
                                    }
                                } else {
                                    uint64_t addr = regs.rbp + (uint64_t)(int64_t)dbg.vars[i].rbp_off;
                                    if (ptrace(PTRACE_POKEDATA, pid, (void *)(uintptr_t)addr, (void *)(uintptr_t)new_val) == 0) {
                                        updated = true;
                                    }
                                }
                                break;
                            }
                        }
                    }
                }
                if (updated) {
                    printf("Updated %s = %lld\n", vname, new_val);
                } else {
                    printf("Variable '%s' not found in current frame.\n", vname);
                }
            } else {
                printf("Usage: set <var> = <int_val>\n");
            }
            continue;
        }
        if (strncmp(s, "b ", 2) == 0 || strncmp(s, "break ", 6) == 0) {
            char arg_buf[256];
            snprintf(arg_buf, sizeof(arg_buf), "%s", (s[1] == ' ') ? s + 2 : s + 6);
            char *if_pos = strstr(arg_buf, " if ");
            char cond_var[64] = "", cond_op[4] = "";
            long long cond_val = 0;
            bool has_cond = false;
            if (if_pos) {
                *if_pos = '\0';
                if (sscanf(if_pos + 4, "%63s %3s %lld", cond_var, cond_op, &cond_val) == 3) {
                    has_cond = true;
                }
            }
            char *arg = arg_buf;
            while (*arg && isspace((unsigned char)*arg)) arg++;
            size_t al = strlen(arg);
            while (al > 0 && isspace((unsigned char)arg[al - 1])) arg[--al] = '\0';

            uint64_t addr = 0;
            uint32_t ln = 0;
            if (isdigit((unsigned char)arg[0])) {
                ln = (uint32_t)atoi(arg);
                addr = find_addr_for_line(&dbg, ln);
            } else {
                addr = find_addr_for_func(&dbg, arg);
            }
            if (addr == 0) {
                printf("Breakpoint target '%s' not found.\n", arg);
            } else if (bp_count < 64) {
                Breakpoint *bp = &bps[bp_count];
                bp->id = (int)(bp_count + 1);
                bp->addr = addr;
                bp->line = ln;
                bp->has_cond = has_cond;
                if (has_cond) {
                    snprintf(bp->cond_var, sizeof(bp->cond_var), "%s", cond_var);
                    snprintf(bp->cond_op, sizeof(bp->cond_op), "%s", cond_op);
                    bp->cond_val = cond_val;
                }
                enable_bp(pid, bp);
                bp_count++;
                printf("Breakpoint %d set at 0x%llx%s\n", bp->id, (unsigned long long)addr,
                       has_cond ? " (conditional)" : "");
            }
            continue;
        }
        if (strcmp(s, "regs") == 0) {
            struct user_regs_struct regs;
            if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                printf("RIP=0x%llx RSP=0x%llx RBP=0x%llx\nRAX=0x%llx RDI=0x%llx RSI=0x%llx RDX=0x%llx RCX=0x%llx\n",
                       (unsigned long long)regs.rip, (unsigned long long)regs.rsp, (unsigned long long)regs.rbp,
                       (unsigned long long)regs.rax, (unsigned long long)regs.rdi, (unsigned long long)regs.rsi,
                       (unsigned long long)regs.rdx, (unsigned long long)regs.rcx);
            }
            continue;
        }
        if (strcmp(s, "vars") == 0) {
            struct user_regs_struct regs;
            if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                const DbgLineRec *lr = find_line_for_addr(&dbg, regs.rip);
                if (!lr) {
                    printf("No active source frame at 0x%llx\n", (unsigned long long)regs.rip);
                } else {
                    for (size_t i = 0; i < dbg.var_count; i++) {
                        if (dbg.vars[i].fn_index == lr->fn_index) {
                            long val = 0;
                            if (read_var_record(pid, &regs, &dbg.vars[i], NULL, &val)) {
                                printf("  %s = %ld (0x%lx)\n", dbg.vars[i].name, val, (unsigned long)val);
                            }
                        }
                    }
                }
            }
            continue;
        }
        if (strcmp(s, "bt") == 0) {
            struct user_regs_struct regs;
            if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
                uint64_t rip = regs.rip;
                uint64_t rbp = regs.rbp;
                for (int frame = 0; frame < 16 && rip != 0; frame++) {
                    const DbgLineRec *lr = find_line_for_addr(&dbg, rip);
                    const char *fn = find_func_for_addr(&dbg, rip);
                    printf("  #%d 0x%llx in %s", frame, (unsigned long long)rip, fn);
                    if (lr) printf(" (line %u:%u)", lr->line, lr->col);
                    printf("\n");
                    if (rbp == 0 || rbp < 0x1000) break;
                    errno = 0;
                    uint64_t next_rbp = (uint64_t)ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)rbp, NULL);
                    if (errno != 0) break;
                    uint64_t ret_rip = (uint64_t)ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)(rbp + 8), NULL);
                    if (errno != 0) break;
                    rip = ret_rip;
                    rbp = next_rbp;
                }
            }
            continue;
        }

        bool is_cont = (strcmp(s, "c") == 0 || strcmp(s, "continue") == 0);
        bool is_si = (strcmp(s, "si") == 0);
        bool is_step = (strcmp(s, "s") == 0 || strcmp(s, "step") == 0 ||
                        strcmp(s, "n") == 0 || strcmp(s, "next") == 0);
        if (!is_cont && !is_si && !is_step) {
            printf("Unknown command '%s'. Type 'help'.\n", s);
            continue;
        }

        struct user_regs_struct regs;
        ptrace(PTRACE_GETREGS, pid, NULL, &regs);
        uint32_t start_line = 0;
        const DbgLineRec *slr = find_line_for_addr(&dbg, regs.rip);
        if (slr) start_line = slr->line;

    resume_exec:
        ptrace(PTRACE_GETREGS, pid, NULL, &regs);
        Breakpoint *cur_bp = find_bp_at(bps, bp_count, regs.rip);
        if (cur_bp) {
            disable_bp(pid, cur_bp);
            ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
            waitpid(pid, &status, 0);
            enable_bp(pid, cur_bp);
            if (!WIFSTOPPED(status)) {
                if (WIFEXITED(status)) printf("Process exited with code %d\n", WEXITSTATUS(status));
                alive = false;
                continue;
            }
            if (is_si) {
                ptrace(PTRACE_GETREGS, pid, NULL, &regs);
                check_watchpoints(&dbg, pid, wps, wp_count);
                print_stop_location(&dbg, regs.rip);
                continue;
            }
        }

        if (is_cont) {
            ptrace(PTRACE_CONT, pid, NULL, NULL);
            waitpid(pid, &status, 0);
        } else if (is_si) {
            ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
            waitpid(pid, &status, 0);
        } else {
            for (int iter = 0; iter < 10000; iter++) {
                ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
                if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status)) break;
                ptrace(PTRACE_GETREGS, pid, NULL, &regs);
                if (find_bp_at(bps, bp_count, regs.rip - 1)) {
                    regs.rip -= 1;
                    ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                    break;
                }
                const DbgLineRec *nlr = find_line_for_addr(&dbg, regs.rip);
                if (nlr && nlr->line != start_line) break;
            }
        }

        if (WIFEXITED(status)) {
            printf("Process exited with code %d\n", WEXITSTATUS(status));
            alive = false;
        } else if (WIFSIGNALED(status)) {
            printf("Process terminated by signal %d\n", WTERMSIG(status));
            alive = false;
        } else if (WIFSTOPPED(status)) {
            ptrace(PTRACE_GETREGS, pid, NULL, &regs);
            if (WSTOPSIG(status) == SIGTRAP) {
                Breakpoint *hit = find_bp_at(bps, bp_count, regs.rip - 1);
                if (hit) {
                    regs.rip -= 1;
                    ptrace(PTRACE_SETREGS, pid, NULL, &regs);
                    if (hit->has_cond && !eval_bp_condition(&dbg, pid, hit)) {
                        goto resume_exec;
                    }
                    printf("Hit breakpoint %d: ", hit->id);
                }
            } else {
                printf("Signal %d received: ", WSTOPSIG(status));
            }
            check_watchpoints(&dbg, pid, wps, wp_count);
            print_stop_location(&dbg, regs.rip);
        }
    }

    dbg_info_free(&dbg);
    return 0;
}

typedef struct {
    char *name;
    size_t samples;
} ProfBucket;

static int cmp_prof_bucket(const void *a, const void *b) {
    const ProfBucket *pa = (const ProfBucket *)a;
    const ProfBucket *pb = (const ProfBucket *)b;
    if (pb->samples > pa->samples) return 1;
    if (pb->samples < pa->samples) return -1;
    return strcmp(pa->name, pb->name);
}

int prof_cmd(int argc, char **argv) {
    const char *exe = NULL;
    int freq_hz = 1000;
    const char *out_prof = NULL;
    int prog_argc = 0;
    char *const *prog_argv = NULL;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            prog_argc = argc - (i + 1);
            prog_argv = &argv[i + 1];
            break;
        } else if (strcmp(argv[i], "--freq") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Usage: aksum prof <executable> [--freq <hz>] [--out <file.prof>] [-- <args...>]\n");
                return 1;
            }
            freq_hz = atoi(argv[++i]);
            if (freq_hz < 50) freq_hz = 50;
            if (freq_hz > 10000) freq_hz = 10000;
        } else if (strcmp(argv[i], "--out") == 0 || strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Usage: aksum prof <executable> [--freq <hz>] [--out <file.prof>] [-- <args...>]\n");
                return 1;
            }
            out_prof = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "aksum prof error: unknown option '%s'\n", argv[i]);
            return 1;
        } else if (!exe) {
            exe = argv[i];
        } else {
            fprintf(stderr, "aksum prof error: unexpected argument '%s'\n", argv[i]);
            return 1;
        }
    }

    if (!exe) {
        fprintf(stderr, "Usage: aksum prof <executable> [--freq <hz>] [--out <file.prof>] [-- <args...>]\n");
        return 1;
    }

    DbgInfo dbg;
    if (!load_elf_debug_info(exe, &dbg)) {
        fprintf(stderr, "aksum prof error: '%s' is not a valid ELF64 executable\n", exe);
        return 1;
    }

    struct timespec ts_start, ts_end;
    clock_gettime(CLOCK_MONOTONIC, &ts_start);

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        dbg_info_free(&dbg);
        return 1;
    }
    if (pid == 0) {
        if (ptrace(PTRACE_TRACEME, 0, NULL, NULL) != 0) _exit(127);
        char **cargv = (char **)ak_malloc((size_t)(prog_argc + 2) * sizeof(char *));
        cargv[0] = (char *)exe;
        for (int i = 0; i < prog_argc; i++) cargv[i + 1] = prog_argv[i];
        cargv[prog_argc + 1] = NULL;
        execv(exe, cargv);
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status)) {
        dbg_info_free(&dbg);
        return 1;
    }

    ProfBucket *buckets = NULL;
    size_t bucket_cnt = 0, bucket_cap = 0;
    size_t total_samples = 0;
    long sleep_ns = 1000000000L / (long)freq_hz;
    struct timespec sl = {0, sleep_ns};

    ptrace(PTRACE_CONT, pid, NULL, NULL);
    int exit_code = 0;
    while (1) {
        nanosleep(&sl, NULL);
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            if (WIFEXITED(status)) { exit_code = WEXITSTATUS(status); break; }
            if (WIFSIGNALED(status)) { exit_code = 128 + WTERMSIG(status); break; }
            if (WIFSTOPPED(status)) {
                ptrace(PTRACE_CONT, pid, NULL, (void *)(uintptr_t)(WSTOPSIG(status) == SIGTRAP ? 0 : WSTOPSIG(status)));
                continue;
            }
        }
        if (kill(pid, SIGSTOP) != 0) {
            if (waitpid(pid, &status, 0) == pid) {
                if (WIFEXITED(status)) exit_code = WEXITSTATUS(status);
                else if (WIFSIGNALED(status)) exit_code = 128 + WTERMSIG(status);
            }
            break;
        }
        if (waitpid(pid, &status, 0) != pid) break;
        if (WIFEXITED(status)) { exit_code = WEXITSTATUS(status); break; }
        if (WIFSIGNALED(status)) { exit_code = 128 + WTERMSIG(status); break; }

        struct user_regs_struct regs;
        if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) == 0) {
            const char *fn = find_func_for_addr(&dbg, regs.rip);
            total_samples++;
            bool found = false;
            for (size_t i = 0; i < bucket_cnt; i++) {
                if (strcmp(buckets[i].name, fn) == 0) {
                    buckets[i].samples++;
                    found = true;
                    break;
                }
            }
            if (!found) {
                if (bucket_cnt == bucket_cap) {
                    bucket_cap = bucket_cap == 0 ? 16 : bucket_cap * 2;
                    buckets = (ProfBucket *)ak_realloc(buckets, bucket_cap * sizeof(ProfBucket));
                }
                buckets[bucket_cnt].name = ak_strdup(fn);
                buckets[bucket_cnt].samples = 1;
                bucket_cnt++;
            }
        }
        ptrace(PTRACE_CONT, pid, NULL, NULL);
    }

    clock_gettime(CLOCK_MONOTONIC, &ts_end);
    double wall_ms = ((double)(ts_end.tv_sec - ts_start.tv_sec) * 1000.0) +
                     ((double)(ts_end.tv_nsec - ts_start.tv_nsec) / 1e6);

    struct rusage ru;
    memset(&ru, 0, sizeof(ru));
    getrusage(RUSAGE_CHILDREN, &ru);
    double user_ms = (double)ru.ru_utime.tv_sec * 1000.0 + (double)ru.ru_utime.tv_usec / 1000.0;
    double sys_ms  = (double)ru.ru_stime.tv_sec * 1000.0 + (double)ru.ru_stime.tv_usec / 1000.0;

    if (bucket_cnt > 1) {
        qsort(buckets, bucket_cnt, sizeof(ProfBucket), cmp_prof_bucket);
    }

    FILE *out_f = out_prof ? fopen(out_prof, "wb") : stdout;
    if (!out_f) out_f = stdout;
    fprintf(out_f, "AKSUM Profile Report for '%s' (exit=%d)\n", exe, exit_code);
    fprintf(out_f, "  Wall time   : %.2f ms\n", wall_ms);
    fprintf(out_f, "  CPU time    : %.2f ms user + %.2f ms sys\n", user_ms, sys_ms);
    fprintf(out_f, "  Peak RSS    : %ld KB (minor_flt=%ld)\n", ru.ru_maxrss, ru.ru_minflt);
    fprintf(out_f, "  PC Samples  : %zu (@ %d Hz)\n", total_samples, freq_hz);
    if (total_samples > 0) {
        fprintf(out_f, "  %-8s %-8s %s\n", "%Time", "Samples", "Function");
        for (size_t i = 0; i < bucket_cnt; i++) {
            double pct = (100.0 * (double)buckets[i].samples) / (double)total_samples;
            fprintf(out_f, "  %6.1f%%  %-8zu %s\n", pct, buckets[i].samples, buckets[i].name);
        }
    }
    if (out_f != stdout) {
        fclose(out_f);
        printf("Wrote profile report to '%s' (wall=%.2f ms, samples=%zu)\n", out_prof, wall_ms, total_samples);
    }

    for (size_t i = 0; i < bucket_cnt; i++) free(buckets[i].name);
    free(buckets);
    dbg_info_free(&dbg);
    return exit_code;
}
#else
int debug_cmd(int argc, char **argv) {
    (void)argc; (void)argv;
    fprintf(stderr, "aksum debug error: interactive ptrace debugger requires Linux x86-64 host\n");
    return 1;
}

int prof_cmd(int argc, char **argv) {
    (void)argc; (void)argv;
    fprintf(stderr, "aksum prof error: ptrace sampling profiler requires Linux x86-64 host\n");
    return 1;
}
#endif

