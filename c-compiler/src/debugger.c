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
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/user.h>
#include <sys/wait.h>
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
} Breakpoint;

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
    if (sh_str && sh_str->sh_offset + sh_str->sh_size <= (uint64_t)fsz) {
        strtab = (const char *)(buf + sh_str->sh_offset);
        strtab_sz = (size_t)sh_str->sh_size;
    }

    if (sh_sym && sh_sym->sh_offset + sh_sym->sh_size <= (uint64_t)fsz) {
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

    if (sh_dbg && sh_dbg->sh_size >= 12 && sh_dbg->sh_offset + sh_dbg->sh_size <= (uint64_t)fsz) {
        const uint8_t *p = buf + sh_dbg->sh_offset;
        if (memcmp(p, "AKDB", 4) == 0) {
            uint32_t lcnt = 0, vcnt = 0;
            memcpy(&lcnt, p + 4, 4);
            memcpy(&vcnt, p + 8, 4);
            size_t need = 12 + (size_t)lcnt * 20 + (size_t)vcnt * 16;
            if (need <= (size_t)sh_dbg->sh_size) {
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
    const DbgLineRec *best = NULL;
    for (size_t i = 0; i < d->line_count; i++) {
        if (d->lines[i].vaddr <= addr) {
            if (!best || d->lines[i].vaddr > best->vaddr) best = &d->lines[i];
        }
    }
    return best;
}

static const char *find_func_for_addr(const DbgInfo *d, uint64_t addr) {
    for (size_t i = 0; i < d->func_count; i++) {
        uint64_t lo = d->funcs[i].vaddr;
        uint64_t hi = d->funcs[i].size > 0 ? lo + d->funcs[i].size : lo + 4096;
        if (addr >= lo && addr < hi) return d->funcs[i].name;
    }
    return "<unknown>";
}

static uint64_t find_addr_for_line(const DbgInfo *d, uint32_t line) {
    for (size_t i = 0; i < d->line_count; i++) {
        if (d->lines[i].line == line) return d->lines[i].vaddr;
    }
    return 0;
}

static uint64_t find_addr_for_func(const DbgInfo *d, const char *name) {
    for (size_t i = 0; i < d->func_count; i++) {
        if (strcmp(d->funcs[i].name, name) == 0) return d->funcs[i].vaddr;
        char mangled[512];
        snprintf(mangled, sizeof(mangled), "aksum_%s", name);
        if (strcmp(d->funcs[i].name, mangled) == 0) return d->funcs[i].vaddr;
        if (strcmp(name, "main") == 0 && strcmp(d->funcs[i].name, "aksum_entry") == 0) {
            return d->funcs[i].vaddr;
        }
    }
    return 0;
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
    const char *exe = argv[2];
    DbgInfo dbg;
    if (!load_elf_debug_info(exe, &dbg)) {
        fprintf(stderr, "aksum debug error: '%s' is not a valid ELF64 executable\n", exe);
        return 1;
    }

    int prog_argc = 0;
    char *const *prog_argv = NULL;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            prog_argc = argc - (i + 1);
            prog_argv = &argv[i + 1];
            break;
        }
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

    printf("AKSUM Native Debugger (ptrace) attached to '%s' (pid %d)\n", exe, pid);
    printf("Loaded %zu symbols, %zu source line mappings, %zu variables.\n",
           dbg.func_count, dbg.line_count, dbg.var_count);
    printf("Type 'help' for commands.\n");

    Breakpoint bps[64];
    size_t bp_count = 0;
    memset(bps, 0, sizeof(bps));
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
            printf("Commands: b <line|func>, c/continue, s/step, n/next, si, regs, vars, bt, info, q/quit\n");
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
            continue;
        }
        if (strncmp(s, "b ", 2) == 0 || strncmp(s, "break ", 6) == 0) {
            const char *arg = (s[1] == ' ') ? s + 2 : s + 6;
            while (*arg && isspace((unsigned char)*arg)) arg++;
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
                enable_bp(pid, bp);
                bp_count++;
                printf("Breakpoint %d set at 0x%llx\n", bp->id, (unsigned long long)addr);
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
                            uint64_t addr = regs.rbp + (uint64_t)(int64_t)dbg.vars[i].rbp_off;
                            errno = 0;
                            long val = ptrace(PTRACE_PEEKDATA, pid, (void *)(uintptr_t)addr, NULL);
                            if (errno == 0) {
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

        /* Step past breakpoint if currently paused right on one */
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
                    printf("Hit breakpoint %d: ", hit->id);
                }
            } else {
                printf("Signal %d received: ", WSTOPSIG(status));
            }
            print_stop_location(&dbg, regs.rip);
        }
    }

    dbg_info_free(&dbg);
    return 0;
}
