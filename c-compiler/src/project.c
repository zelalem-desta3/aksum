#define _XOPEN_SOURCE 700
#include "project.h"
#include "ast.h"
#include "codegen_elf64.h"
#include "ir.h"
#include "mem.h"
#include "module.h"
#include "semantic.h"
#include "sha256.h"
#include "toolchain.h"
#include "ak_platform.h"
#include <ctype.h>
#if !defined(_WIN32)
#include <dirent.h>
#include <unistd.h>
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static char *unquote(char *s) {
    s = trim_ws(s);
    size_t n = strlen(s);
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) {
        s[n - 1] = '\0';
        return s + 1;
    }
    return s;
}

static void strip_toml_comment(char *s) {
    bool in_str = false;
    char q = 0;
    for (size_t i = 0; s[i]; i++) {
        if (!in_str && (s[i] == '"' || s[i] == '\'')) {
            in_str = true;
            q = s[i];
        } else if (in_str && s[i] == '\\' && s[i + 1]) {
            i++;
        } else if (in_str && s[i] == q) {
            in_str = false;
        } else if (!in_str && s[i] == '#') {
            s[i] = '\0';
            break;
        }
    }
}

bool project_mkdir_p(const char *path) {
    if (!path || path[0] == '\0') return false;
    char tmp[4096];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    if (len > 1 && tmp[len - 1] == '/') tmp[len - 1] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

bool project_rm_rf(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return false;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            char sub[4096];
            snprintf(sub, sizeof(sub), "%s/%s", path, de->d_name);
            if (!project_rm_rf(sub)) {
                closedir(d);
                return false;
            }
        }
        closedir(d);
        return rmdir(path) == 0;
    }
    return unlink(path) == 0;
}

static void manifest_init_defaults(AksumManifest *m) {
    memset(m, 0, sizeof(*m));
    m->name = ak_strdup("app");
    m->version = ak_strdup("0.1.0");
    m->entry = ak_strdup("src/main.ኣክ");
    m->lib_entry = ak_strdup("src/lib.ኣክ");
    m->description = ak_strdup("AKSUM Native project");
    m->license = ak_strdup("MIT");
    m->opt_level = 2;
    m->opt_size = false;
    m->freestanding = false;
    m->target = ak_strdup("x86_64-linux");
    m->test_dir = ak_strdup("tests");
}

static void parse_inline_dep(const char *val_raw, char **out_ver, char **out_path, char **out_sha) {
    *out_ver = ak_strdup("*");
    *out_path = NULL;
    *out_sha = NULL;
    char *copy = ak_strdup(val_raw);
    char *t = trim_ws(copy);
    size_t n = strlen(t);
    if (n >= 2 && t[0] == '{' && t[n - 1] == '}') {
        t[n - 1] = '\0';
        char *cur = t + 1;
        char *saveptr = NULL;
        for (char *tok = strtok_r(cur, ",", &saveptr); tok; tok = strtok_r(NULL, ",", &saveptr)) {
            char *eq = strchr(tok, '=');
            if (!eq) continue;
            *eq = '\0';
            char *k = trim_ws(tok);
            char *v = unquote(eq + 1);
            if (strcmp(k, "version") == 0) {
                free(*out_ver);
                *out_ver = ak_strdup(v);
            } else if (strcmp(k, "path") == 0) {
                free(*out_path);
                *out_path = ak_strdup(v);
            } else if (strcmp(k, "sha256") == 0) {
                free(*out_sha);
                *out_sha = ak_strdup(v);
            }
        }
    } else {
        free(*out_ver);
        *out_ver = ak_strdup(unquote(t));
    }
    free(copy);
}

bool manifest_load(const char *toml_path, AksumManifest *out, DiagList *diags) {
    manifest_init_defaults(out);
    FILE *f = fopen(toml_path, "rb");
    if (!f) {
        if (diags) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Cannot open manifest '%s': %s", toml_path, strerror(errno));
        }
        return false;
    }

    char line[4096];
    char section[128] = "";
    while (fgets(line, sizeof(line), f)) {
        strip_toml_comment(line);
        char *s = trim_ws(line);
        if (s[0] == '\0') continue;
        size_t len = strlen(s);
        if (s[0] == '[' && s[len - 1] == ']') {
            s[len - 1] = '\0';
            snprintf(section, sizeof(section), "%s", trim_ws(s + 1));
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = trim_ws(s);
        char *v_raw = trim_ws(eq + 1);
        char *v_copy = ak_strdup(v_raw);
        char *v = unquote(v_copy);

        if (strcmp(section, "package") == 0 || section[0] == '\0') {
            if (strcmp(k, "name") == 0) { free(out->name); out->name = ak_strdup(v); }
            else if (strcmp(k, "version") == 0) { free(out->version); out->version = ak_strdup(v); }
            else if (strcmp(k, "entry") == 0 || strcmp(k, "main") == 0) { free(out->entry); out->entry = ak_strdup(v); }
            else if (strcmp(k, "lib") == 0) { free(out->lib_entry); out->lib_entry = ak_strdup(v); }
            else if (strcmp(k, "description") == 0) { free(out->description); out->description = ak_strdup(v); }
            else if (strcmp(k, "license") == 0) { free(out->license); out->license = ak_strdup(v); }
        } else if (strcmp(section, "build") == 0) {
            if (strcmp(k, "opt_level") == 0) {
                if (strcmp(v, "s") == 0) { out->opt_level = 2; out->opt_size = true; }
                else out->opt_level = atoi(v);
            } else if (strcmp(k, "target") == 0) {
                free(out->target);
                out->target = ak_strdup(v);
            } else if (strcmp(k, "freestanding") == 0) {
                out->freestanding = (strcmp(v, "true") == 0 || strcmp(v, "1") == 0);
            } else if (strcmp(k, "no_stdlib") == 0) {
                out->no_stdlib = (strcmp(v, "true") == 0 || strcmp(v, "1") == 0);
            } else if (strcmp(k, "linker_script") == 0) {
                free(out->linker_script);
                out->linker_script = ak_strdup(v);
            } else if (strcmp(k, "entry_symbol") == 0 || strcmp(k, "entry") == 0) {
                free(out->entry_symbol);
                out->entry_symbol = ak_strdup(v);
            } else if (strcmp(k, "stack_size") == 0) {
                char *endp = NULL;
                unsigned long long sz = strtoull(v, &endp, 0);
                if (endp && (*endp == 'k' || *endp == 'K')) sz *= 1024ULL;
                else if (endp && (*endp == 'm' || *endp == 'M')) sz *= 1024ULL * 1024ULL;
                out->stack_size = (uint64_t)sz;
            } else if (strcmp(k, "asm_sources") == 0) {
                char *arr = ak_strdup(v_raw);
                char *t = trim_ws(arr);
                size_t tn = strlen(t);
                if (tn >= 2 && t[0] == '[' && t[tn - 1] == ']') {
                    t[tn - 1] = '\0';
                    char *sp = NULL;
                    for (char *tok = strtok_r(t + 1, ",", &sp); tok; tok = strtok_r(NULL, ",", &sp)) {
                        char *av = unquote(tok);
                        if (av[0]) {
                            out->asm_sources = (char **)ak_realloc(out->asm_sources,
                                                                   (out->asm_source_count + 1) * sizeof(char *));
                            out->asm_sources[out->asm_source_count++] = ak_strdup(av);
                        }
                    }
                }
                free(arr);
            }
        } else if (strcmp(section, "test") == 0) {
            if (strcmp(k, "dir") == 0) { free(out->test_dir); out->test_dir = ak_strdup(v); }
        } else if (strcmp(section, "dependencies") == 0) {
            char *dv = NULL, *dp = NULL, *ds = NULL;
            parse_inline_dep(v_raw, &dv, &dp, &ds);
            manifest_set_dep(out, k, dv, dp, ds);
            free(dv); free(dp); free(ds);
        } else if (strcmp(section, "workspace") == 0 && strcmp(k, "members") == 0) {
            char *arr = ak_strdup(v_raw);
            char *t = trim_ws(arr);
            size_t tn = strlen(t);
            if (tn >= 2 && t[0] == '[' && t[tn - 1] == ']') {
                t[tn - 1] = '\0';
                char *sp = NULL;
                for (char *tok = strtok_r(t + 1, ",", &sp); tok; tok = strtok_r(NULL, ",", &sp)) {
                    char *mv = unquote(tok);
                    if (mv[0]) {
                        out->workspace_members = (char **)ak_realloc(out->workspace_members,
                                                                     (out->workspace_count + 1) * sizeof(char *));
                        out->workspace_members[out->workspace_count++] = ak_strdup(mv);
                    }
                }
            }
            free(arr);
        }
        free(v_copy);
    }
    fclose(f);
    return true;
}

static void toml_fputs_escaped(FILE *f, const char *s) {
    if (!s) return;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '\\') fputs("\\\\", f);
        else if (*p == '"') fputs("\\\"", f);
        else if (*p == '\n' || *p == '\r' || *p == '\t' || *p < 0x20 || *p == 0x7f) fputc(' ', f);
        else fputc((int)*p, f);
    }
}

static void toml_fputs_ident(FILE *f, const char *s) {
    if (!s || !s[0]) { fputs("dep", f); return; }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (isalnum(*p) || *p == '_' || *p == '-') fputc((int)*p, f);
    }
}

bool manifest_save(const char *toml_path, const AksumManifest *m, DiagList *diags) {
    FILE *f = fopen(toml_path, "wb");
    if (!f) {
        if (diags) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Cannot write manifest '%s': %s", toml_path, strerror(errno));
        }
        return false;
    }
    fprintf(f, "[package]\n");
    fputs("name = \"", f); toml_fputs_escaped(f, m->name ? m->name : "app"); fputs("\"\n", f);
    fputs("version = \"", f); toml_fputs_escaped(f, m->version ? m->version : "0.1.0"); fputs("\"\n", f);
    fputs("entry = \"", f); toml_fputs_escaped(f, m->entry ? m->entry : "src/main.ኣክ"); fputs("\"\n", f);
    if (m->lib_entry && m->lib_entry[0]) {
        fputs("lib = \"", f); toml_fputs_escaped(f, m->lib_entry); fputs("\"\n", f);
    }
    fputs("description = \"", f); toml_fputs_escaped(f, m->description ? m->description : ""); fputs("\"\n", f);
    fputs("license = \"", f); toml_fputs_escaped(f, m->license ? m->license : "MIT"); fputs("\"\n", f);
    fprintf(f, "\n[build]\n");
    if (m->opt_size) fprintf(f, "opt_level = \"s\"\n");
    else fprintf(f, "opt_level = %d\n", m->opt_level);
    fputs("target = \"", f); toml_fputs_escaped(f, m->target ? m->target : "x86_64-linux"); fputs("\"\n", f);
    if (m->freestanding) fprintf(f, "freestanding = true\n");
    if (m->no_stdlib) fprintf(f, "no_stdlib = true\n");
    if (m->linker_script && m->linker_script[0]) {
        fputs("linker_script = \"", f); toml_fputs_escaped(f, m->linker_script); fputs("\"\n", f);
    }
    if (m->entry_symbol && m->entry_symbol[0]) {
        fputs("entry_symbol = \"", f); toml_fputs_escaped(f, m->entry_symbol); fputs("\"\n", f);
    }
    if (m->stack_size > 0) fprintf(f, "stack_size = %llu\n", (unsigned long long)m->stack_size);
    if (m->asm_source_count > 0) {
        fprintf(f, "asm_sources = [");
        for (size_t i = 0; i < m->asm_source_count; i++) {
            if (i > 0) fputs(", ", f);
            fputc('"', f); toml_fputs_escaped(f, m->asm_sources[i]); fputc('"', f);
        }
        fprintf(f, "]\n");
    }
    fprintf(f, "\n[test]\n");
    fputs("dir = \"", f); toml_fputs_escaped(f, m->test_dir ? m->test_dir : "tests"); fputs("\"\n", f);
    fprintf(f, "\n[dependencies]\n");
    for (size_t i = 0; i < m->dep_count; i++) {
        const AksumDep *d = &m->deps[i];
        toml_fputs_ident(f, d->name);
        if (d->path && d->path[0]) {
            fputs(" = { version = \"", f); toml_fputs_escaped(f, d->version ? d->version : "0.1.0");
            fputs("\", path = \"", f); toml_fputs_escaped(f, d->path);
            if (d->sha256 && d->sha256[0]) {
                fputs("\", sha256 = \"", f); toml_fputs_escaped(f, d->sha256);
            }
            fputs("\" }\n", f);
        } else if (d->sha256 && d->sha256[0]) {
            fputs(" = { version = \"", f); toml_fputs_escaped(f, d->version ? d->version : "0.1.0");
            fputs("\", sha256 = \"", f); toml_fputs_escaped(f, d->sha256);
            fputs("\" }\n", f);
        } else {
            fputs(" = \"", f); toml_fputs_escaped(f, d->version ? d->version : "0.1.0");
            fputs("\"\n", f);
        }
    }
    if (m->workspace_count > 0) {
        fprintf(f, "\n[workspace]\nmembers = [");
        for (size_t i = 0; i < m->workspace_count; i++) {
            if (i > 0) fputs(", ", f);
            fputc('"', f); toml_fputs_escaped(f, m->workspace_members[i]); fputc('"', f);
        }
        fprintf(f, "]\n");
    }
    fclose(f);
    return true;
}

void manifest_set_dep(AksumManifest *m, const char *name, const char *version, const char *path, const char *sha256) {
    for (size_t i = 0; i < m->dep_count; i++) {
        if (strcmp(m->deps[i].name, name) == 0) {
            free(m->deps[i].version);
            free(m->deps[i].path);
            free(m->deps[i].sha256);
            m->deps[i].version = ak_strdup(version ? version : "0.1.0");
            m->deps[i].path = path ? ak_strdup(path) : NULL;
            m->deps[i].sha256 = sha256 ? ak_strdup(sha256) : NULL;
            return;
        }
    }
    m->deps = (AksumDep *)ak_realloc(m->deps, (m->dep_count + 1) * sizeof(AksumDep));
    m->deps[m->dep_count].name = ak_strdup(name);
    m->deps[m->dep_count].version = ak_strdup(version ? version : "0.1.0");
    m->deps[m->dep_count].path = path ? ak_strdup(path) : NULL;
    m->deps[m->dep_count].sha256 = sha256 ? ak_strdup(sha256) : NULL;
    m->dep_count++;
}

bool manifest_remove_dep(AksumManifest *m, const char *name) {
    for (size_t i = 0; i < m->dep_count; i++) {
        if (strcmp(m->deps[i].name, name) == 0) {
            free(m->deps[i].name);
            free(m->deps[i].version);
            free(m->deps[i].path);
            free(m->deps[i].sha256);
            for (size_t j = i + 1; j < m->dep_count; j++) {
                m->deps[j - 1] = m->deps[j];
            }
            m->dep_count--;
            return true;
        }
    }
    return false;
}

void manifest_free(AksumManifest *m) {
    if (!m) return;
    free(m->name);
    free(m->version);
    free(m->entry);
    free(m->lib_entry);
    free(m->description);
    free(m->license);
    free(m->target);
    free(m->linker_script);
    free(m->entry_symbol);
    free(m->test_dir);
    for (size_t i = 0; i < m->dep_count; i++) {
        free(m->deps[i].name);
        free(m->deps[i].version);
        free(m->deps[i].path);
        free(m->deps[i].sha256);
    }
    free(m->deps);
    for (size_t i = 0; i < m->workspace_count; i++) {
        free(m->workspace_members[i]);
    }
    free(m->workspace_members);
    for (size_t i = 0; i < m->asm_source_count; i++) {
        free(m->asm_sources[i]);
    }
    free(m->asm_sources);
    memset(m, 0, sizeof(*m));
}

static bool write_if_missing(const char *path, const char *content) {
    struct stat st;
    if (stat(path, &st) == 0) return true;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fwrite(content, 1, strlen(content), f);
    fclose(f);
    return true;
}

static bool is_valid_proj_name_seg(const char *s) {
    if (!s || !s[0]) return false;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return false;
    for (const char *p = s; *p; p++) {
        if (*p == '"' || *p == '\'' || *p == '\\' || isspace((unsigned char)*p)) return false;
    }
    return true;
}

int project_cmd_new_ex(const char *name, const char *tmpl) {
    if (!name || !name[0] || strstr(name, "..") != NULL) {
        fprintf(stderr, "Error: invalid project name '%s'\n", name ? name : "");
        return 1;
    }
    const char *pkg_name = strrchr(name, '/');
    pkg_name = pkg_name ? (pkg_name + 1) : name;
    if (!is_valid_proj_name_seg(pkg_name)) {
        fprintf(stderr, "Error: invalid project name '%s'\n", name);
        return 1;
    }

    const char *t = (tmpl && tmpl[0]) ? tmpl : "cli";
    bool is_cli = strcmp(t, "cli") == 0;
    bool is_lib = strcmp(t, "lib") == 0;
    bool is_net = strcmp(t, "net") == 0;
    bool is_gui = strcmp(t, "gui") == 0;
    bool is_sys = strcmp(t, "sys") == 0;
    bool is_shared = strcmp(t, "shared") == 0;
    if (!is_cli && !is_lib && !is_net && !is_gui && !is_sys && !is_shared) {
        fprintf(stderr, "Error: unknown template '%s' (supported: cli, lib, net, gui, sys, shared)\n", t);
        return 1;
    }

    char src_dir[4096], tst_dir[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", name);
    snprintf(tst_dir, sizeof(tst_dir), "%s/tests", name);
    if (!project_mkdir_p(src_dir) || !project_mkdir_p(tst_dir)) {
        fprintf(stderr, "Error: failed to create project directory '%s'\n", name);
        return 1;
    }

    AksumManifest m;
    manifest_init_defaults(&m);
    free(m.name);
    m.name = ak_strdup(pkg_name);
    if (is_lib || is_shared) {
        free(m.entry);
        m.entry = ak_strdup("src/main.ኣክ");
        free(m.lib_entry);
        m.lib_entry = ak_strdup("src/lib.ኣክ");
    }
    if (is_sys) {
        m.freestanding = true;
    }

    char toml_path[4096], main_path[4096], lib_path[4096], test_path[4096], readme_path[4096];
    snprintf(toml_path, sizeof(toml_path), "%s/aksum.toml", name);
    snprintf(main_path, sizeof(main_path), "%s/src/main.ኣክ", name);
    snprintf(lib_path, sizeof(lib_path), "%s/src/lib.ኣክ", name);
    snprintf(test_path, sizeof(test_path), "%s/tests/basic_test.ኣክ", name);
    snprintf(readme_path, sizeof(readme_path), "%s/README.md", name);

    DiagList diags;
    diag_list_init(&diags);
    manifest_save(toml_path, &m, &diags);
    manifest_free(&m);
    diag_list_free(&diags);

    if (is_lib) {
        write_if_missing(lib_path,
            "/// Public library module\n"
            "func lib_add(a: int, b: int): int {\n"
            "    return a + b;\n"
            "}\n\n"
            "func lib_greet(who: str): str {\n"
            "    return \"ሰላም \" + who;\n"
            "}\n");
        write_if_missing(main_path,
            "import \"std/io\";\n"
            "import \"./lib.ኣክ\";\n\n"
            "func main(): int {\n"
            "    io_println(lib_greet(\"Library\"));\n"
            "    println(\"lib_add(20, 22) =\", lib_add(20, 22));\n"
            "    return 0;\n"
            "}\n");
        write_if_missing(test_path,
            "import \"std/test\";\n"
            "import \"../src/lib.ኣክ\";\n\n"
            "func main(): int {\n"
            "    test_suite_begin(\"lib_unit\");\n"
            "    test_eq_i(\"lib_add\", lib_add(20, 22), 42);\n"
            "    return 0;\n"
            "}\n");
    } else if (is_net) {
        write_if_missing(main_path,
            "import \"std/io\";\n"
            "import \"std/net\";\n"
            "import \"std/async\";\n"
            "import \"std/time\";\n\n"
            "func main(): int {\n"
            "    var lp = async_loop_new();\n"
            "    var lst = async_listen(lp, \"127.0.0.1\", 0, 16);\n"
            "    var port = async_listener_port(lst);\n"
            "    var cli = async_connect(lp, \"127.0.0.1\", port);\n"
            "    var srv = 0;\n"
            "    var dl = time_monotonic_ms() + 1000;\n"
            "    while (srv == 0 && time_monotonic_ms() < dl) {\n"
            "        async_loop_poll(lp, 5);\n"
            "        srv = async_accept(lst);\n"
            "    }\n"
            "    async_conn_write(cli, \"HELLO_ASYNC\");\n"
            "    var msg = \"\";\n"
            "    dl = time_monotonic_ms() + 1000;\n"
            "    while (msg == \"\" && time_monotonic_ms() < dl) {\n"
            "        async_loop_poll(lp, 5);\n"
            "        msg = async_conn_try_read(srv, 64);\n"
            "    }\n"
            "    io_println(\"Echoed: \" + msg);\n"
            "    async_loop_free(lp);\n"
            "    return 0;\n"
            "}\n");
        write_if_missing(test_path,
            "import \"std/test\";\n"
            "import \"std/async\";\n"
            "import \"std/time\";\n\n"
            "func main(): int {\n"
            "    test_suite_begin(\"net_unit\");\n"
            "    var lp = async_loop_new();\n"
            "    test_check(\"loop_ok\", lp != 0);\n"
            "    var lst = async_listen(lp, \"127.0.0.1\", 0, 8);\n"
            "    test_check(\"listen_ok\", lst != 0);\n"
            "    var cli = async_connect(lp, \"127.0.0.1\", async_listener_port(lst));\n"
            "    var srv = 0;\n"
            "    var dl = time_monotonic_ms() + 1000;\n"
            "    while (srv == 0 && time_monotonic_ms() < dl) {\n"
            "        async_loop_poll(lp, 5);\n"
            "        srv = async_accept(lst);\n"
            "    }\n"
            "    test_check(\"accept_ok\", srv != 0);\n"
            "    async_conn_write(cli, \"PING\");\n"
            "    dl = time_monotonic_ms() + 1000;\n"
            "    while (async_conn_available(srv) == 0 && time_monotonic_ms() < dl) {\n"
            "        async_loop_poll(lp, 5);\n"
            "    }\n"
            "    test_eq_s(\"roundtrip\", async_conn_try_read(srv, 16), \"PING\");\n"
            "    async_loop_free(lp);\n"
            "    return 0;\n"
            "}\n");
    } else if (is_gui) {
        write_if_missing(main_path,
            "import \"std/io\";\n"
            "import \"std/gui\";\n\n"
            "func render_banner(): str {\n"
            "    var c = gui_canvas_new(40, 7);\n"
            "    gui_draw_box(c, 0, 0, 40, 7, \"AKSUM GUI App\");\n"
            "    gui_draw_text(c, 2, 2, \"Status: Ready\");\n"
            "    gui_draw_progress(c, 2, 4, 36, 100);\n"
            "    var s = gui_render_str(c);\n"
            "    gui_canvas_free(c);\n"
            "    return s;\n"
            "}\n\n"
            "func main(): int {\n"
            "    io_print(render_banner());\n"
            "    return 0;\n"
            "}\n");
        write_if_missing(test_path,
            "import \"std/test\";\n"
            "import \"std/gui\";\n"
            "import \"std/str\";\n\n"
            "func main(): int {\n"
            "    test_suite_begin(\"gui_unit\");\n"
            "    var c = gui_canvas_new(32, 6);\n"
            "    gui_draw_box(c, 0, 0, 32, 6, \"Panel\");\n"
            "    gui_draw_text(c, 2, 2, \"Hello\");\n"
            "    var out = gui_render_str(c);\n"
            "    gui_canvas_free(c);\n"
            "    test_check(\"canvas_contains_text\", str_contains(out, \"Hello\"));\n"
            "    return 0;\n"
            "}\n");
    } else if (is_sys) {
        write_if_missing(main_path,
            "/// Freestanding Linux x86-64 binary (aksum build --freestanding)\n\n"
            "func fs_checksum(n: i64): i64 {\n"
            "    return n * 3 + 7;\n"
            "}\n\n"
            "func _start(): void {\n"
            "    unsafe {\n"
            "        var msg = \"AKSUM sys template OK\\n\";\n"
            "        __ak_syscall6(1, 1, (msg as *u8) as i64, 22, 0, 0, 0);\n"
            "        var code = fs_checksum(1) - 10;\n"
            "        __ak_syscall6(60, code, 0, 0, 0, 0, 0);\n"
            "    }\n"
            "}\n");
        write_if_missing(test_path,
            "import \"std/test\";\n\n"
            "func sys_checksum(n: i64): i64 {\n"
            "    return n * 3 + 7;\n"
            "}\n\n"
            "func main(): int {\n"
            "    test_suite_begin(\"sys_unit\");\n"
            "    test_eq_i(\"checksum\", sys_checksum(5), 22);\n"
            "    return 0;\n"
            "}\n");
    } else if (is_shared) {
        write_if_missing(lib_path,
            "/// Shared library exports (`aksum build --shared src/lib.ኣክ --emit-header target/api.h`)\n\n"
            "@repr(C)\n"
            "struct AkPair {\n"
            "    a: i64,\n"
            "    b: i64,\n"
            "}\n\n"
            "@export\n"
            "func ak_exported_sum(a: i64, b: i64): i64 {\n"
            "    return a + b;\n"
            "}\n");
        write_if_missing(main_path,
            "import \"std/io\";\n"
            "import \"./lib.ኣክ\";\n\n"
            "func main(): int {\n"
            "    println(\"ak_exported_sum(19, 23) =\", ak_exported_sum(19, 23));\n"
            "    return 0;\n"
            "}\n");
        write_if_missing(test_path,
            "import \"std/test\";\n"
            "import \"../src/lib.ኣክ\";\n\n"
            "func main(): int {\n"
            "    test_suite_begin(\"shared_unit\");\n"
            "    test_eq_i(\"exported_sum\", ak_exported_sum(19, 23), 42);\n"
            "    return 0;\n"
            "}\n");
    } else {
        write_if_missing(main_path,
            "import \"std/io\";\n\n"
            "func greet(who: str): str {\n"
            "    return \"ሰላም \" + who + \"!\";\n"
            "}\n\n"
            "func main(): int {\n"
            "    io_println(greet(\"AKSUM\"));\n"
            "    return 0;\n"
            "}\n");
        write_if_missing(test_path,
            "import \"std/test\";\n\n"
            "func main(): int {\n"
            "    test_suite_begin(\"basic\");\n"
            "    test_eq_i(\"arithmetic\", 2 + 2, 4);\n"
            "    return 0;\n"
            "}\n");
    }

    char readme[4096];
    snprintf(readme, sizeof(readme),
             "# %s\n\nAKSUM Native project (template: `%s`).\n\n```sh\naksum build\naksum run\naksum test\n```\n",
             pkg_name, t);
    write_if_missing(readme_path, readme);

    printf("Created AKSUM project '%s' (template: %s)\n", name, t);
    return 0;
}

int project_cmd_new(const char *name) {
    return project_cmd_new_ex(name, "cli");
}

int project_cmd_new_template(const char *name, const char *tmpl) {
    return project_cmd_new_ex(name, tmpl);
}

int project_cmd_init(const char *dir) {
    const char *base = (dir && dir[0]) ? dir : ".";
    char src_dir[4096], tst_dir[4096], toml_path[4096], main_path[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", base);
    snprintf(tst_dir, sizeof(tst_dir), "%s/tests", base);
    snprintf(toml_path, sizeof(toml_path), "%s/aksum.toml", base);
    snprintf(main_path, sizeof(main_path), "%s/src/main.ኣክ", base);

    project_mkdir_p(src_dir);
    project_mkdir_p(tst_dir);

    struct stat st;
    if (stat(toml_path, &st) != 0) {
        char cwd[4096];
        const char *proj_name = "app";
        if (getcwd(cwd, sizeof(cwd))) {
            const char *sl = strrchr(cwd, '/');
            if (sl && sl[1]) proj_name = sl + 1;
        }
        AksumManifest m;
        manifest_init_defaults(&m);
        free(m.name);
        m.name = ak_strdup(proj_name);
        DiagList diags;
        diag_list_init(&diags);
        manifest_save(toml_path, &m, &diags);
        manifest_free(&m);
        diag_list_free(&diags);
    }
    write_if_missing(main_path,
        "import \"std/io\";\n\n"
        "func main(): int {\n"
        "    io_println(\"AKSUM Native ready\");\n"
        "    return 0;\n"
        "}\n");
    printf("Initialized AKSUM project in '%s'\n", base);
    return 0;
}

int project_cmd_clean(const char *dir) {
    const char *base = (dir && dir[0]) ? dir : ".";
    char p1[4096], p2[4096];
    snprintf(p1, sizeof(p1), "%s/target", base);
    snprintf(p2, sizeof(p2), "%s/.aksum/cache", base);
    project_rm_rf(p1);
    project_rm_rf(p2);
    printf("Cleaned build artifacts in '%s'\n", base);
    return 0;
}

static long long max_mtime_recursive(const char *dir_path) {
    struct stat st;
    long long best = 0;
    if (stat(dir_path, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) return (long long)st.st_mtime;
        best = (long long)st.st_mtime;
    } else {
        return 0;
    }
    DIR *d = opendir(dir_path);
    if (!d) return best;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sub[4096];
        snprintf(sub, sizeof(sub), "%s/%s", dir_path, de->d_name);
        long long m = max_mtime_recursive(sub);
        if (m > best) best = m;
    }
    closedir(d);
    return best;
}

static void hash_file_into(AksumSha256 *ctx, const char *path) {
    if (!path || !path[0]) return;
    FILE *f = fopen(path, "rb");
    if (!f) {
        aksum_sha256_update(ctx, (const uint8_t *)"MISSING:", 8);
        aksum_sha256_update(ctx, (const uint8_t *)path, strlen(path) + 1);
        return;
    }
    aksum_sha256_update(ctx, (const uint8_t *)"FILE:", 5);
    aksum_sha256_update(ctx, (const uint8_t *)path, strlen(path) + 1);
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        aksum_sha256_update(ctx, buf, n);
    }
    fclose(f);
}

typedef struct {
    char **paths;
    size_t count;
    size_t cap;
} PathVec;

static void path_vec_push(PathVec *pv, const char *p) {
    if (pv->count == pv->cap) {
        pv->cap = pv->cap == 0 ? 16 : pv->cap * 2;
        pv->paths = (char **)ak_realloc(pv->paths, pv->cap * sizeof(char *));
    }
    pv->paths[pv->count++] = ak_strdup(p);
}

static void path_vec_free(PathVec *pv) {
    for (size_t i = 0; i < pv->count; i++) free(pv->paths[i]);
    free(pv->paths);
    memset(pv, 0, sizeof(*pv));
}

static int cmp_path_ptr(const void *a, const void *b) {
    const char *pa = *(const char *const *)a;
    const char *pb = *(const char *const *)b;
    return strcmp(pa, pb);
}

static void collect_paths_recursive(const char *dir_path, PathVec *pv) {
    if (!dir_path || !dir_path[0]) return;
    struct stat st;
    if (stat(dir_path, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {
        path_vec_push(pv, dir_path);
        return;
    }
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sub[4096];
        snprintf(sub, sizeof(sub), "%s/%s", dir_path, de->d_name);
        collect_paths_recursive(sub, pv);
    }
    closedir(d);
}

static void hash_dir_deterministic(AksumSha256 *ctx, const char *dir_path) {
    PathVec pv = {0};
    collect_paths_recursive(dir_path, &pv);
    if (pv.count > 1) qsort(pv.paths, pv.count, sizeof(char *), cmp_path_ptr);
    aksum_sha256_update(ctx, (const uint8_t *)"DIR:", 4);
    aksum_sha256_update(ctx, (const uint8_t *)(dir_path ? dir_path : ""), dir_path ? strlen(dir_path) + 1 : 1);
    for (size_t i = 0; i < pv.count; i++) {
        hash_file_into(ctx, pv.paths[i]);
    }
    path_vec_free(&pv);
}

static void sha256_final_hex(AksumSha256 *ctx, char out_hex[65]) {
    uint8_t digest[32];
    aksum_sha256_final(ctx, digest);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2] = hex[(digest[i] >> 4) & 0xf];
        out_hex[i * 2 + 1] = hex[digest[i] & 0xf];
    }
    out_hex[64] = '\0';
}

static bool is_valid_hex64(const char *s) {
    if (!s || strlen(s) != 64) return false;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

static void resolve_cache_std_dir(const char *project_root, const ProjectCacheOpts *opts, char *out, size_t out_sz) {
    out[0] = '\0';
    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = project_root;
    if (opts) {
        mcfg.std_dir = opts->std_dir;
        mcfg.extra_dirs = opts->extra_dirs;
        mcfg.extra_dir_count = opts->extra_dir_count;
    }
    if (!module_find_std_dir(&mcfg, out, out_sz)) {
        if (opts && opts->std_dir) snprintf(out, out_sz, "%s", opts->std_dir);
    }
}

static void compute_project_cache_state(const char *project_root,
                                        const char *entry_path,
                                        const char *output_path,
                                        const ProjectCacheOpts *opts,
                                        char out_input_hex[65],
                                        char out_cfg_hex[65],
                                        long long *out_max_mtime) {
    char std_dir[4096] = "";
    resolve_cache_std_dir(project_root, opts, std_dir, sizeof(std_dir));

    char src_dir[4096], toml_p[4096], pkgs_dir[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", project_root);
    snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", project_root);
    snprintf(pkgs_dir, sizeof(pkgs_dir), "%s/.aksum/pkgs", project_root);

    AksumSha256 ictx;
    aksum_sha256_init(&ictx);
    hash_file_into(&ictx, entry_path);
    hash_dir_deterministic(&ictx, src_dir);
    hash_file_into(&ictx, toml_p);
    if (opts && opts->linker_script && opts->linker_script[0]) {
        hash_file_into(&ictx, opts->linker_script);
    }
    hash_dir_deterministic(&ictx, pkgs_dir);
    if (std_dir[0]) hash_dir_deterministic(&ictx, std_dir);
    if (opts) {
        for (size_t i = 0; i < opts->extra_dir_count; i++) {
            if (opts->extra_dirs[i] && opts->extra_dirs[i][0]) {
                hash_dir_deterministic(&ictx, opts->extra_dirs[i]);
            }
        }
    }
    sha256_final_hex(&ictx, out_input_hex);

    const char *ver = (opts && opts->compiler_version && opts->compiler_version[0]) ? opts->compiler_version : "3.0.1";
    const char *tgt = (opts && opts->target && opts->target[0]) ? opts->target : "";
    const char *ls = (opts && opts->linker_script && opts->linker_script[0]) ? opts->linker_script : "";
    const char *es = (opts && opts->entry_symbol && opts->entry_symbol[0]) ? opts->entry_symbol : "";
    AksumSha256 cctx;
    aksum_sha256_init(&cctx);
    char cfg_hdr[256];
    snprintf(cfg_hdr, sizeof(cfg_hdr), "v3|opt=%d|sz=%d|fs=%d|ns=%d|stk=%llu|",
             opts ? opts->opt_level : 2,
             (opts && opts->opt_size) ? 1 : 0,
             (opts && opts->freestanding) ? 1 : 0,
             (opts && opts->no_stdlib) ? 1 : 0,
             (unsigned long long)(opts ? opts->stack_size : 0));
    aksum_sha256_update(&cctx, (const uint8_t *)cfg_hdr, strlen(cfg_hdr));
    aksum_sha256_update(&cctx, (const uint8_t *)tgt, strlen(tgt) + 1);
    aksum_sha256_update(&cctx, (const uint8_t *)ls, strlen(ls) + 1);
    aksum_sha256_update(&cctx, (const uint8_t *)es, strlen(es) + 1);
    aksum_sha256_update(&cctx, (const uint8_t *)entry_path, strlen(entry_path) + 1);
    aksum_sha256_update(&cctx, (const uint8_t *)output_path, strlen(output_path) + 1);
    aksum_sha256_update(&cctx, (const uint8_t *)ver, strlen(ver) + 1);
    aksum_sha256_update(&cctx, (const uint8_t *)std_dir, strlen(std_dir) + 1);
    if (opts) {
        for (size_t i = 0; i < opts->extra_dir_count; i++) {
            const char *d = opts->extra_dirs[i] ? opts->extra_dirs[i] : "";
            aksum_sha256_update(&cctx, (const uint8_t *)d, strlen(d) + 1);
        }
    }
    sha256_final_hex(&cctx, out_cfg_hex);

    long long best = max_mtime_recursive(entry_path);
    long long m1 = max_mtime_recursive(src_dir);
    long long m2 = max_mtime_recursive(toml_p);
    long long m3 = max_mtime_recursive(pkgs_dir);
    if (m1 > best) best = m1;
    if (m2 > best) best = m2;
    if (m3 > best) best = m3;
    if (opts && opts->linker_script && opts->linker_script[0]) {
        long long ml = max_mtime_recursive(opts->linker_script);
        if (ml > best) best = ml;
    }
    if (std_dir[0]) {
        long long ms = max_mtime_recursive(std_dir);
        if (ms > best) best = ms;
    }
    if (opts) {
        for (size_t i = 0; i < opts->extra_dir_count; i++) {
            if (opts->extra_dirs[i] && opts->extra_dirs[i][0]) {
                long long me = max_mtime_recursive(opts->extra_dirs[i]);
                if (me > best) best = me;
            }
        }
    }
    *out_max_mtime = best;
}

bool project_cache_is_fresh_ex(const char *project_root,
                               const char *entry_path,
                               const char *output_path,
                               const ProjectCacheOpts *opts) {
    struct stat out_st;
    if (stat(output_path, &out_st) != 0 || !S_ISREG(out_st.st_mode)) return false;

    char cache_path[4096];
    snprintf(cache_path, sizeof(cache_path), "%s/.aksum/cache/build.cache", project_root);
    FILE *f = fopen(cache_path, "rb");
    if (!f) return false;

    int cache_v = 0, cached_opt = -1, cached_sz = -1, cached_fs = -1;
    long long cached_mtime = -1;
    char cached_entry[4096] = "", cached_out[4096] = "", cached_ver[256] = "";
    char cached_cfg[128] = "", cached_hash[128] = "";
    unsigned mask = 0;

    char line[4608];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0) continue;
        char *eq = strchr(line, '=');
        if (!eq) { fclose(f); return false; }
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "cache_v") == 0) { cache_v = atoi(v); mask |= 1u; }
        else if (strcmp(k, "entry") == 0) { snprintf(cached_entry, sizeof(cached_entry), "%s", v); mask |= 2u; }
        else if (strcmp(k, "out") == 0) { snprintf(cached_out, sizeof(cached_out), "%s", v); mask |= 4u; }
        else if (strcmp(k, "opt") == 0) { cached_opt = atoi(v); mask |= 8u; }
        else if (strcmp(k, "size") == 0) { cached_sz = atoi(v); mask |= 16u; }
        else if (strcmp(k, "freestanding") == 0) { cached_fs = atoi(v); mask |= 32u; }
        else if (strcmp(k, "ver") == 0) { snprintf(cached_ver, sizeof(cached_ver), "%s", v); mask |= 64u; }
        else if (strcmp(k, "mtime") == 0) { cached_mtime = strtoll(v, NULL, 10); mask |= 128u; }
        else if (strcmp(k, "cfg_hash") == 0) { snprintf(cached_cfg, sizeof(cached_cfg), "%s", v); mask |= 256u; }
        else if (strcmp(k, "hash") == 0) { snprintf(cached_hash, sizeof(cached_hash), "%s", v); mask |= 512u; }
        else { fclose(f); return false; }
    }
    fclose(f);

    if (mask != 1023u || cache_v != 2) return false;
    if (!is_valid_hex64(cached_cfg) || !is_valid_hex64(cached_hash)) return false;

    const char *exp_ver = (opts && opts->compiler_version && opts->compiler_version[0]) ? opts->compiler_version : "3.0.1";
    int exp_opt = opts ? opts->opt_level : 2;
    int exp_sz = (opts && opts->opt_size) ? 1 : 0;
    int exp_fs = (opts && opts->freestanding) ? 1 : 0;

    if (strcmp(cached_entry, entry_path) != 0 || strcmp(cached_out, output_path) != 0 ||
        cached_opt != exp_opt || cached_sz != exp_sz || cached_fs != exp_fs ||
        strcmp(cached_ver, exp_ver) != 0) {
        return false;
    }

    char cur_input[65], cur_cfg[65];
    long long src_mtime = 0;
    compute_project_cache_state(project_root, entry_path, output_path, opts, cur_input, cur_cfg, &src_mtime);
    if (strcmp(cur_cfg, cached_cfg) != 0) return false;
    if (strcmp(cur_input, cached_hash) != 0) return false;

    return src_mtime <= cached_mtime && (long long)out_st.st_mtime >= cached_mtime;
}

void project_cache_record_ex(const char *project_root,
                             const char *entry_path,
                             const char *output_path,
                             const ProjectCacheOpts *opts) {
    char cache_dir[4096], cache_path[4160];
    snprintf(cache_dir, sizeof(cache_dir), "%s/.aksum/cache", project_root);
    project_mkdir_p(cache_dir);
    snprintf(cache_path, sizeof(cache_path), "%s/build.cache", cache_dir);

    char cur_input[65], cur_cfg[65];
    long long src_mtime = 0;
    compute_project_cache_state(project_root, entry_path, output_path, opts, cur_input, cur_cfg, &src_mtime);

    const char *ver = (opts && opts->compiler_version && opts->compiler_version[0]) ? opts->compiler_version : "3.0.1";
    FILE *f = fopen(cache_path, "wb");
    if (!f) return;
    fprintf(f,
            "cache_v=2\nentry=%s\nout=%s\nopt=%d\nsize=%d\nfreestanding=%d\nver=%s\nmtime=%lld\ncfg_hash=%s\nhash=%s\n",
            entry_path, output_path,
            opts ? opts->opt_level : 2,
            (opts && opts->opt_size) ? 1 : 0,
            (opts && opts->freestanding) ? 1 : 0,
            ver, src_mtime, cur_cfg, cur_input);
    fclose(f);
}

bool project_cache_is_fresh(const char *project_root,
                            const char *entry_path,
                            const char *output_path,
                            int opt_level,
                            bool opt_size) {
    ProjectCacheOpts opts = {0};
    opts.opt_level = opt_level;
    opts.opt_size = opt_size;
    return project_cache_is_fresh_ex(project_root, entry_path, output_path, &opts);
}

void project_cache_record(const char *project_root,
                          const char *entry_path,
                          const char *output_path,
                          int opt_level,
                          bool opt_size) {
    ProjectCacheOpts opts = {0};
    opts.opt_level = opt_level;
    opts.opt_size = opt_size;
    project_cache_record_ex(project_root, entry_path, output_path, &opts);
}

static bool has_ak_ext(const char *name) {
    size_t n = strlen(name);
    if (n > 7 && strcmp(name + n - 7, ".ኣክ") == 0) return true;
    if (n > 3 && strcmp(name + n - 3, ".ak") == 0) return true;
    if (n > 4 && strcmp(name + n - 4, ".aks") == 0) return true;
    if (n > 6 && strcmp(name + n - 6, ".aksum") == 0) return true;
    if (n > 7 && strcmp(name + n - 7, ".አክ") == 0) return true;
    return false;
}

static void collect_tests_in_dir(const char *dir_path, char ***files, size_t *cnt, size_t *cap) {
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char full[4096];
        snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            collect_tests_in_dir(full, files, cnt, cap);
        } else if (S_ISREG(st.st_mode) && has_ak_ext(de->d_name)) {
            if (*cnt == *cap) {
                *cap = *cap == 0 ? 16 : (*cap) * 2;
                *files = (char **)ak_realloc(*files, (*cap) * sizeof(char *));
            }
            (*files)[(*cnt)++] = ak_strdup(full);
        }
    }
    closedir(d);
}

static int run_single_test_file(const char *test_file,
                                const char *std_dir,
                                const char *const *extra_dirs,
                                size_t extra_dir_count,
                                int opt_level) {
    DiagList diags;
    diag_list_init(&diags);

    char proj_root[4096] = ".";
    {
        char probe[4096];
        snprintf(probe, sizeof(probe), "%s", test_file);
        for (int up = 0; up < 3; up++) {
            char *sl = strrchr(probe, '/');
            if (!sl) break;
            *sl = '\0';
            char toml[4160];
            snprintf(toml, sizeof(toml), "%s/aksum.toml", probe[0] ? probe : "/");
            struct stat tst;
            if (stat(toml, &tst) == 0) {
                snprintf(proj_root, sizeof(proj_root), "%s", probe[0] ? probe : "/");
                break;
            }
        }
    }

    char entry_dir[4096] = "";
    if (test_file && test_file[0]) {
        char *rp = realpath(test_file, NULL);
        snprintf(entry_dir, sizeof(entry_dir), "%s", rp ? rp : test_file);
        char *sl = strrchr(entry_dir, '/');
        if (sl) {
            if (sl == entry_dir) entry_dir[1] = '\0';
            else *sl = '\0';
        } else {
            snprintf(entry_dir, sizeof(entry_dir), ".");
        }
        free(rp);
    }

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = proj_root;
    mcfg.entry_dir = entry_dir[0] ? entry_dir : NULL;
    mcfg.workspace_root = getenv("AKSUM_WORKSPACE_ROOT");
    mcfg.std_dir = std_dir;
    mcfg.extra_dirs = extra_dirs;
    mcfg.extra_dir_count = extra_dir_count;

    ASTNode *prog = module_load_program(test_file, &mcfg, &diags);
    if (!prog || diag_has_errors(&diags)) {
        diag_print_all(&diags, test_file);
        ast_free(prog);
        diag_list_free(&diags);
        return 1;
    }
    SemanticContext sctx = {0};
    if (!semantic_analyze(prog, &sctx, &diags) || diag_has_errors(&diags)) {
        diag_print_all(&diags, test_file);
        semantic_context_free(&sctx);
        ast_free(prog);
        diag_list_free(&diags);
        return 1;
    }
    IRModule *mod = ir_lower(prog, &sctx, &diags);
    if (!mod || diag_has_errors(&diags)) {
        diag_print_all(&diags, test_file);
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        diag_list_free(&diags);
        return 1;
    }
    if (opt_level > 0) ir_optimize_level(mod, opt_level, false);
    if (!ir_verify(mod, &diags)) {
        diag_print_all(&diags, test_file);
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        diag_list_free(&diags);
        return 1;
    }

    char tmp_dir[256] = {0};
    if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags)) {
        diag_print_all(&diags, test_file);
        ir_module_free(mod);
        semantic_context_free(&sctx);
        ast_free(prog);
        diag_list_free(&diags);
        return 1;
    }
    char exe_path[4096];
    snprintf(exe_path, sizeof(exe_path), "%s/test_bin", tmp_dir);
    bool built = codegen_elf64_build_executable(mod, exe_path, &diags);
    ir_module_free(mod);
    semantic_context_free(&sctx);
    ast_free(prog);

    if (!built) {
        const char *cleanup[] = {exe_path};
        toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
        diag_print_all(&diags, test_file);
        diag_list_free(&diags);
        return 1;
    }

    int code = 0;
    bool ran = toolchain_run_binary(exe_path, &code, &diags);
    const char *cleanup[] = {exe_path};
    toolchain_cleanup_temp_dir(tmp_dir, cleanup, 1);
    if (!ran || code != 0) {
        if (diag_has_errors(&diags)) diag_print_all(&diags, test_file);
        diag_list_free(&diags);
        return 1;
    }
    diag_list_free(&diags);
    return 0;
}

int project_cmd_test(const char *target_path,
                     const char *std_dir,
                     const char *const *extra_dirs,
                     size_t extra_dir_count,
                     int opt_level) {
    char **files = NULL;
    size_t count = 0, cap = 0;

    char default_dir[4096] = "tests";
    if (!target_path) {
        struct stat tst;
        if (stat("aksum.toml", &tst) == 0) {
            AksumManifest m;
            if (manifest_load("aksum.toml", &m, NULL)) {
                if (m.test_dir && m.test_dir[0]) snprintf(default_dir, sizeof(default_dir), "%s", m.test_dir);
                manifest_free(&m);
            }
        }
        target_path = default_dir;
    }

    struct stat st;
    if (stat(target_path, &st) != 0) {
        fprintf(stderr, "aksum test: path '%s' not found\n", target_path);
        return 1;
    }
    if (S_ISDIR(st.st_mode)) {
        collect_tests_in_dir(target_path, &files, &count, &cap);
    } else {
        files = (char **)ak_malloc(sizeof(char *));
        files[0] = ak_strdup(target_path);
        count = 1;
    }

    if (count == 0) {
        printf("aksum test: no test files found in '%s'\n", target_path);
        free(files);
        return 0;
    }

    size_t passed = 0, failed = 0;
    printf("Running %zu AKSUM test file(s)...\n", count);
    for (size_t i = 0; i < count; i++) {
        printf("[TEST] %s\n", files[i]);
        int rc = run_single_test_file(files[i], std_dir, extra_dirs, extra_dir_count, opt_level);
        if (rc == 0) {
            passed++;
            printf("[PASS] %s\n", files[i]);
        } else {
            failed++;
            printf("[FAIL] %s\n", files[i]);
        }
        free(files[i]);
    }
    free(files);

    printf("Test summary: %zu passed, %zu failed (total %zu)\n", passed, failed, count);
    return failed == 0 ? 0 : 1;
}
