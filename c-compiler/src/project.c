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
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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
    m->entry = ak_strdup("src/main.ak");
    m->lib_entry = ak_strdup("src/lib.ak");
    m->description = ak_strdup("AKSUM Native project");
    m->license = ak_strdup("MIT");
    m->opt_level = 2;
    m->opt_size = false;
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
    fprintf(f, "name = \"%s\"\n", m->name ? m->name : "app");
    fprintf(f, "version = \"%s\"\n", m->version ? m->version : "0.1.0");
    fprintf(f, "entry = \"%s\"\n", m->entry ? m->entry : "src/main.ak");
    if (m->lib_entry && m->lib_entry[0]) fprintf(f, "lib = \"%s\"\n", m->lib_entry);
    fprintf(f, "description = \"%s\"\n", m->description ? m->description : "");
    fprintf(f, "license = \"%s\"\n", m->license ? m->license : "MIT");
    fprintf(f, "\n[build]\n");
    if (m->opt_size) fprintf(f, "opt_level = \"s\"\n");
    else fprintf(f, "opt_level = %d\n", m->opt_level);
    fprintf(f, "target = \"%s\"\n", m->target ? m->target : "x86_64-linux");
    fprintf(f, "\n[test]\n");
    fprintf(f, "dir = \"%s\"\n", m->test_dir ? m->test_dir : "tests");
    fprintf(f, "\n[dependencies]\n");
    for (size_t i = 0; i < m->dep_count; i++) {
        const AksumDep *d = &m->deps[i];
        if (d->path && d->path[0]) {
            if (d->sha256 && d->sha256[0]) {
                fprintf(f, "%s = { version = \"%s\", path = \"%s\", sha256 = \"%s\" }\n",
                        d->name, d->version ? d->version : "0.1.0", d->path, d->sha256);
            } else {
                fprintf(f, "%s = { version = \"%s\", path = \"%s\" }\n",
                        d->name, d->version ? d->version : "0.1.0", d->path);
            }
        } else if (d->sha256 && d->sha256[0]) {
            fprintf(f, "%s = { version = \"%s\", sha256 = \"%s\" }\n",
                    d->name, d->version ? d->version : "0.1.0", d->sha256);
        } else {
            fprintf(f, "%s = \"%s\"\n", d->name, d->version ? d->version : "0.1.0");
        }
    }
    if (m->workspace_count > 0) {
        fprintf(f, "\n[workspace]\nmembers = [");
        for (size_t i = 0; i < m->workspace_count; i++) {
            fprintf(f, "%s\"%s\"", i > 0 ? ", " : "", m->workspace_members[i]);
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

int project_cmd_new(const char *name) {
    if (!name || !name[0] || strchr(name, '/') || strcmp(name, "..") == 0) {
        fprintf(stderr, "Error: invalid project name '%s'\n", name ? name : "");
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
    m.name = ak_strdup(name);
    char toml_path[4096], main_path[4096], test_path[4096], readme_path[4096];
    snprintf(toml_path, sizeof(toml_path), "%s/aksum.toml", name);
    snprintf(main_path, sizeof(main_path), "%s/src/main.ak", name);
    snprintf(test_path, sizeof(test_path), "%s/tests/basic_test.ak", name);
    snprintf(readme_path, sizeof(readme_path), "%s/README.md", name);

    DiagList diags;
    diag_list_init(&diags);
    manifest_save(toml_path, &m, &diags);
    manifest_free(&m);
    diag_list_free(&diags);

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

    char readme[4096];
    snprintf(readme, sizeof(readme), "# %s\n\nAKSUM Native project.\n\n```sh\naksum build\naksum run\naksum test\n```\n", name);
    write_if_missing(readme_path, readme);

    printf("Created AKSUM project '%s'\n", name);
    return 0;
}

int project_cmd_init(const char *dir) {
    const char *base = (dir && dir[0]) ? dir : ".";
    char src_dir[4096], tst_dir[4096], toml_path[4096], main_path[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", base);
    snprintf(tst_dir, sizeof(tst_dir), "%s/tests", base);
    snprintf(toml_path, sizeof(toml_path), "%s/aksum.toml", base);
    snprintf(main_path, sizeof(main_path), "%s/src/main.ak", base);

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
    FILE *f = fopen(path, "rb");
    if (!f) return;
    aksum_sha256_update(ctx, (const uint8_t *)path, strlen(path) + 1);
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        aksum_sha256_update(ctx, buf, n);
    }
    fclose(f);
}

static void hash_dir_recursive(AksumSha256 *ctx, const char *dir_path) {
    struct stat st;
    if (stat(dir_path, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {
        hash_file_into(ctx, dir_path);
        return;
    }
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sub[4096];
        snprintf(sub, sizeof(sub), "%s/%s", dir_path, de->d_name);
        hash_dir_recursive(ctx, sub);
    }
    closedir(d);
}

static void compute_project_input_sha256(const char *project_root, const char *entry_path, char out_hex[65]) {
    AksumSha256 ctx;
    aksum_sha256_init(&ctx);
    hash_file_into(&ctx, entry_path);
    char src_dir[4096], toml_p[4096], pkgs_dir[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", project_root);
    snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", project_root);
    snprintf(pkgs_dir, sizeof(pkgs_dir), "%s/.aksum/pkgs", project_root);
    hash_dir_recursive(&ctx, src_dir);
    hash_file_into(&ctx, toml_p);
    hash_dir_recursive(&ctx, pkgs_dir);
    uint8_t digest[32];
    aksum_sha256_final(&ctx, digest);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2] = hex[(digest[i] >> 4) & 0xf];
        out_hex[i * 2 + 1] = hex[digest[i] & 0xf];
    }
    out_hex[64] = '\0';
}

bool project_cache_is_fresh(const char *project_root,
                            const char *entry_path,
                            const char *output_path,
                            int opt_level,
                            bool opt_size) {
    struct stat out_st;
    if (stat(output_path, &out_st) != 0 || !S_ISREG(out_st.st_mode)) return false;

    char cache_path[4096];
    snprintf(cache_path, sizeof(cache_path), "%s/.aksum/cache/build.cache", project_root);
    FILE *f = fopen(cache_path, "rb");
    if (!f) return false;
    char cached_entry[4096] = "", cached_out[4096] = "", cached_hash[128] = "";
    int cached_opt = -1, cached_sz = -1;
    long long cached_mtime = 0;
    int matched = fscanf(f, "entry=%4095[^\n]\nout=%4095[^\n]\nopt=%d\nsize=%d\nmtime=%lld\nhash=%127[^\n]\n",
                         cached_entry, cached_out, &cached_opt, &cached_sz, &cached_mtime, cached_hash);
    fclose(f);
    if (matched < 5) return false;
    if (strcmp(cached_entry, entry_path) != 0 || strcmp(cached_out, output_path) != 0 ||
        cached_opt != opt_level || cached_sz != (opt_size ? 1 : 0)) {
        return false;
    }

    if (matched >= 6 && cached_hash[0]) {
        char cur_hash[65];
        compute_project_input_sha256(project_root, entry_path, cur_hash);
        if (strcmp(cur_hash, cached_hash) != 0) return false;
    }

    long long src_mtime = max_mtime_recursive(entry_path);
    char src_dir[4096], toml_p[4096], pkgs_dir[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", project_root);
    snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", project_root);
    snprintf(pkgs_dir, sizeof(pkgs_dir), "%s/.aksum/pkgs", project_root);

    long long m1 = max_mtime_recursive(src_dir);
    long long m2 = max_mtime_recursive(toml_p);
    long long m3 = max_mtime_recursive(pkgs_dir);
    if (m1 > src_mtime) src_mtime = m1;
    if (m2 > src_mtime) src_mtime = m2;
    if (m3 > src_mtime) src_mtime = m3;

    return src_mtime <= cached_mtime && (long long)out_st.st_mtime >= cached_mtime;
}

void project_cache_record(const char *project_root,
                          const char *entry_path,
                          const char *output_path,
                          int opt_level,
                          bool opt_size) {
    char cache_dir[4096], cache_path[4160];
    snprintf(cache_dir, sizeof(cache_dir), "%s/.aksum/cache", project_root);
    project_mkdir_p(cache_dir);
    snprintf(cache_path, sizeof(cache_path), "%s/build.cache", cache_dir);

    long long src_mtime = max_mtime_recursive(entry_path);
    char src_dir[4096], toml_p[4096], pkgs_dir[4096];
    snprintf(src_dir, sizeof(src_dir), "%s/src", project_root);
    snprintf(toml_p, sizeof(toml_p), "%s/aksum.toml", project_root);
    snprintf(pkgs_dir, sizeof(pkgs_dir), "%s/.aksum/pkgs", project_root);

    long long m1 = max_mtime_recursive(src_dir);
    long long m2 = max_mtime_recursive(toml_p);
    long long m3 = max_mtime_recursive(pkgs_dir);
    if (m1 > src_mtime) src_mtime = m1;
    if (m2 > src_mtime) src_mtime = m2;
    if (m3 > src_mtime) src_mtime = m3;

    char cur_hash[65];
    compute_project_input_sha256(project_root, entry_path, cur_hash);

    FILE *f = fopen(cache_path, "wb");
    if (!f) return;
    fprintf(f, "entry=%s\nout=%s\nopt=%d\nsize=%d\nmtime=%lld\nhash=%s\n",
            entry_path, output_path, opt_level, opt_size ? 1 : 0, src_mtime, cur_hash);
    fclose(f);
}

static bool has_ak_ext(const char *name) {
    size_t n = strlen(name);
    if (n > 3 && strcmp(name + n - 3, ".ak") == 0) return true;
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

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = proj_root;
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
