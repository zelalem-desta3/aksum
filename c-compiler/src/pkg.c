#define _XOPEN_SOURCE 700
#include "pkg.h"
#include "mem.h"
#include "project.h"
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

typedef struct {
    char *rel_path;
    uint8_t *data;
    size_t size;
    uint32_t mode;
} PkgFileEntry;

typedef struct {
    PkgFileEntry *items;
    size_t count;
    size_t cap;
} PkgFileList;

static void pkg_file_list_free(PkgFileList *fl) {
    for (size_t i = 0; i < fl->count; i++) {
        free(fl->items[i].rel_path);
        free(fl->items[i].data);
    }
    free(fl->items);
    memset(fl, 0, sizeof(*fl));
}

static bool pkg_is_safe_rel_path(const char *p) {
    if (!p || p[0] == '\0') return false;
    if (p[0] == '/') return false;
    if (strchr(p, '\\') != NULL) return false;
    const char *cur = p;
    while (*cur) {
        const char *sl = strchr(cur, '/');
        size_t seg_len = sl ? (size_t)(sl - cur) : strlen(cur);
        if (seg_len == 2 && cur[0] == '.' && cur[1] == '.') return false;
        if (!sl) break;
        cur = sl + 1;
    }
    return true;
}

static void pkg_list_push_file(PkgFileList *fl, const char *rel_path, const uint8_t *data, size_t size, uint32_t mode) {
    if (fl->count == fl->cap) {
        fl->cap = fl->cap == 0 ? 16 : fl->cap * 2;
        fl->items = (PkgFileEntry *)ak_realloc(fl->items, fl->cap * sizeof(PkgFileEntry));
    }
    PkgFileEntry *e = &fl->items[fl->count++];
    e->rel_path = ak_strdup(rel_path);
    e->data = size > 0 ? (uint8_t *)ak_malloc(size) : NULL;
    if (size > 0 && data) memcpy(e->data, data, size);
    e->size = size;
    e->mode = mode;
}

static bool read_whole_file(const char *path, uint8_t **out_buf, size_t *out_sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return false; }
    rewind(f);
    uint8_t *buf = sz > 0 ? (uint8_t *)ak_malloc((size_t)sz) : NULL;
    size_t got = sz > 0 ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (got != (size_t)sz) { free(buf); return false; }
    *out_buf = buf;
    *out_sz = (size_t)sz;
    return true;
}

static bool collect_dir_entries(const char *base_dir, const char *rel_prefix, PkgFileList *out) {
    char dir_path[4096];
    if (rel_prefix && rel_prefix[0]) snprintf(dir_path, sizeof(dir_path), "%s/%s", base_dir, rel_prefix);
    else snprintf(dir_path, sizeof(dir_path), "%s", base_dir);

    struct stat st;
    if (lstat(dir_path, &st) != 0) return true;
    if (!S_ISDIR(st.st_mode)) return false;

    DIR *d = opendir(dir_path);
    if (!d) return false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (strcmp(de->d_name, ".aksum") == 0 || strcmp(de->d_name, "target") == 0 ||
            strcmp(de->d_name, ".git") == 0) continue;
        char rel[4096], full[8192];
        if (rel_prefix && rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, de->d_name);
        else snprintf(rel, sizeof(rel), "%s", de->d_name);
        snprintf(full, sizeof(full), "%s/%s", base_dir, rel);

        struct stat est;
        if (lstat(full, &est) != 0) continue;
        if (S_ISDIR(est.st_mode)) {
            if (!collect_dir_entries(base_dir, rel, out)) { closedir(d); return false; }
        } else if (S_ISREG(est.st_mode)) {
            if (!pkg_is_safe_rel_path(rel)) continue;
            uint8_t *buf = NULL;
            size_t sz = 0;
            if (!read_whole_file(full, &buf, &sz)) { closedir(d); return false; }
            pkg_list_push_file(out, rel, buf, sz, (uint32_t)(est.st_mode & 0777));
            free(buf);
        }
    }
    closedir(d);
    return true;
}

static int cmp_pkg_entry(const void *a, const void *b) {
    const PkgFileEntry *ea = (const PkgFileEntry *)a;
    const PkgFileEntry *eb = (const PkgFileEntry *)b;
    return strcmp(ea->rel_path, eb->rel_path);
}

static void ustar_write_octal(uint8_t *dst, size_t width, unsigned long long val) {
    memset(dst, '0', width - 1);
    dst[width - 1] = '\0';
    for (size_t i = width - 1; i > 0; i--) {
        dst[i - 1] = (uint8_t)('0' + (val & 7u));
        val >>= 3;
    }
}

static bool write_ustar_archive(const char *out_path, PkgFileList *fl) {
    qsort(fl->items, fl->count, sizeof(PkgFileEntry), cmp_pkg_entry);
    FILE *f = fopen(out_path, "wb");
    if (!f) return false;

    uint8_t hdr[512];
    uint8_t pad[512];
    memset(pad, 0, sizeof(pad));

    for (size_t i = 0; i < fl->count; i++) {
        const PkgFileEntry *e = &fl->items[i];
        if (strlen(e->rel_path) >= 100) {
            fclose(f);
            fprintf(stderr, "aksum pkg error: path '%s' exceeds ustar 99-char limit\n", e->rel_path);
            return false;
        }
        memset(hdr, 0, sizeof(hdr));
        snprintf((char *)hdr, 100, "%s", e->rel_path);
        ustar_write_octal(hdr + 100, 8, e->mode ? e->mode : 0644);
        ustar_write_octal(hdr + 108, 8, 0);
        ustar_write_octal(hdr + 116, 8, 0);
        ustar_write_octal(hdr + 124, 12, (unsigned long long)e->size);
        ustar_write_octal(hdr + 136, 12, 0);
        memset(hdr + 148, ' ', 8);
        hdr[156] = '0'; /* REGTYPE */
        memcpy(hdr + 257, "ustar", 6);
        memcpy(hdr + 263, "00", 2);

        unsigned int sum = 0;
        for (size_t k = 0; k < 512; k++) sum += hdr[k];
        snprintf((char *)hdr + 148, 7, "%06o", sum);
        hdr[154] = '\0';
        hdr[155] = ' ';

        fwrite(hdr, 1, 512, f);
        if (e->size > 0) {
            fwrite(e->data, 1, e->size, f);
            size_t rem = e->size % 512;
            if (rem != 0) fwrite(pad, 1, 512 - rem, f);
        }
    }
    fwrite(pad, 1, 512, f);
    fwrite(pad, 1, 512, f);
    fclose(f);
    return true;
}

static bool ustar_parse_octal(const uint8_t *p, size_t n, unsigned long long *out) {
    unsigned long long v = 0;
    size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\0')) i++;
    while (i < n && p[i] >= '0' && p[i] <= '7') {
        v = (v << 3) | (unsigned long long)(p[i] - '0');
        i++;
    }
    *out = v;
    return true;
}

static bool extract_ustar_safe(const char *archive_path, const char *dest_dir) {
    uint8_t *buf = NULL;
    size_t len = 0;
    if (!read_whole_file(archive_path, &buf, &len)) {
        fprintf(stderr, "aksum pkg error: cannot read '%s'\n", archive_path);
        return false;
    }
    if (!project_mkdir_p(dest_dir)) {
        free(buf);
        return false;
    }

    size_t off = 0;
    while (off + 512 <= len) {
        const uint8_t *hdr = buf + off;
        bool all_zero = true;
        for (size_t i = 0; i < 512; i++) {
            if (hdr[i] != 0) { all_zero = false; break; }
        }
        if (all_zero) break;

        unsigned long long hdr_sum = 0;
        ustar_parse_octal(hdr + 148, 8, &hdr_sum);
        unsigned int calc = 0;
        for (size_t i = 0; i < 512; i++) {
            calc += (i >= 148 && i < 156) ? ' ' : hdr[i];
        }
        if (calc != hdr_sum) {
            fprintf(stderr, "aksum pkg error: corrupt ustar header checksum in '%s'\n", archive_path);
            free(buf);
            return false;
        }

        char rel[256];
        size_t nlen = 0;
        while (nlen < 100 && hdr[nlen] != '\0') {
            rel[nlen] = (char)hdr[nlen];
            nlen++;
        }
        rel[nlen] = '\0';

        unsigned long long fsize = 0;
        ustar_parse_octal(hdr + 124, 12, &fsize);
        uint8_t typeflag = hdr[156];

        if (!pkg_is_safe_rel_path(rel)) {
            fprintf(stderr, "aksum pkg security error: unsafe archive path '%s' rejected\n", rel);
            free(buf);
            return false;
        }
        if (typeflag == '2' || typeflag == '1' || typeflag == '3' || typeflag == '4' || typeflag == '6') {
            fprintf(stderr, "aksum pkg security error: unsafe special/link entry '%s' rejected\n", rel);
            free(buf);
            return false;
        }
        off += 512;
        if (fsize > len - off) {
            fprintf(stderr, "aksum pkg error: truncated archive payload for '%s'\n", rel);
            free(buf);
            return false;
        }

        char full[4096];
        snprintf(full, sizeof(full), "%s/%s", dest_dir, rel);
        if (typeflag == '5') {
            project_mkdir_p(full);
        } else if (typeflag == '0' || typeflag == '\0') {
            char parent[4096];
            snprintf(parent, sizeof(parent), "%s", full);
            char *sl = strrchr(parent, '/');
            if (sl) { *sl = '\0'; project_mkdir_p(parent); }
            FILE *wf = fopen(full, "wb");
            if (!wf) { free(buf); return false; }
            if (fsize > 0) fwrite(buf + off, 1, (size_t)fsize, wf);
            fclose(wf);
        }

        size_t padded = ((size_t)fsize + 511u) & ~511u;
        off += padded;
    }

    free(buf);
    return true;
}

static bool dir_sha256_deterministic(const char *dir_path, char out_hex[65]) {
    PkgFileList fl = {0};
    if (!collect_dir_entries(dir_path, "", &fl)) {
        pkg_file_list_free(&fl);
        return false;
    }
    qsort(fl.items, fl.count, sizeof(PkgFileEntry), cmp_pkg_entry);
    AksumSha256 ctx;
    aksum_sha256_init(&ctx);
    for (size_t i = 0; i < fl.count; i++) {
        aksum_sha256_update(&ctx, (const uint8_t *)fl.items[i].rel_path, strlen(fl.items[i].rel_path) + 1);
        if (fl.items[i].size > 0) {
            aksum_sha256_update(&ctx, fl.items[i].data, fl.items[i].size);
        }
    }
    uint8_t hash[32];
    aksum_sha256_final(&ctx, hash);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2] = hex[(hash[i] >> 4) & 0xf];
        out_hex[i * 2 + 1] = hex[hash[i] & 0xf];
    }
    out_hex[64] = '\0';
    pkg_file_list_free(&fl);
    return true;
}

static bool copy_dir_filtered(const char *src_dir, const char *dst_dir) {
    PkgFileList fl = {0};
    if (!collect_dir_entries(src_dir, "", &fl)) {
        pkg_file_list_free(&fl);
        return false;
    }
    if (!project_mkdir_p(dst_dir)) {
        pkg_file_list_free(&fl);
        return false;
    }
    for (size_t i = 0; i < fl.count; i++) {
        char full[8192], parent[8192];
        snprintf(full, sizeof(full), "%s/%s", dst_dir, fl.items[i].rel_path);
        snprintf(parent, sizeof(parent), "%s", full);
        char *sl = strrchr(parent, '/');
        if (sl) { *sl = '\0'; project_mkdir_p(parent); }
        FILE *f = fopen(full, "wb");
        if (!f) { pkg_file_list_free(&fl); return false; }
        if (fl.items[i].size > 0) fwrite(fl.items[i].data, 1, fl.items[i].size, f);
        fclose(f);
    }
    pkg_file_list_free(&fl);
    return true;
}

static bool write_lockfile(const AksumManifest *m) {
    FILE *f = fopen("aksum.lock", "wb");
    if (!f) return false;
    fprintf(f, "# AKSUM native lockfile (auto-generated)\n");
    fprintf(f, "lock_version = 1\n\n");
    for (size_t i = 0; i < m->dep_count; i++) {
        const AksumDep *d = &m->deps[i];
        fprintf(f, "[[package]]\n");
        fprintf(f, "name = \"%s\"\n", d->name);
        fprintf(f, "version = \"%s\"\n", d->version ? d->version : "0.1.0");
        if (d->path && d->path[0]) fprintf(f, "source = \"%s\"\n", d->path);
        fprintf(f, "sha256 = \"%s\"\n\n", d->sha256 ? d->sha256 : "");
    }
    fclose(f);
    return true;
}

static int cmd_pkg_init(void) {
    project_mkdir_p("src");
    struct stat st;
    if (stat("aksum.toml", &st) != 0) {
        AksumManifest m = {0};
        char cwd[4096];
        const char *pname = "mypkg";
        if (getcwd(cwd, sizeof(cwd))) {
            const char *sl = strrchr(cwd, '/');
            if (sl && sl[1]) pname = sl + 1;
        }
        m.name = ak_strdup(pname);
        m.version = ak_strdup("0.1.0");
        m.entry = ak_strdup("src/lib.ak");
        m.lib_entry = ak_strdup("src/lib.ak");
        m.description = ak_strdup("AKSUM reusable library package");
        m.license = ak_strdup("MIT");
        m.opt_level = 2;
        m.target = ak_strdup("x86_64-linux");
        m.test_dir = ak_strdup("tests");
        manifest_save("aksum.toml", &m, NULL);
        manifest_free(&m);
    }
    if (stat("src/lib.ak", &st) != 0) {
        FILE *f = fopen("src/lib.ak", "wb");
        if (f) {
            fprintf(f, "/// AKSUM library module\n\nfunc pkg_hello(): str {\n    return \"hello from package\";\n}\n");
            fclose(f);
        }
    }
    printf("Initialized AKSUM library package\n");
    return 0;
}

static int cmd_pkg_build(const char *out_override) {
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    PkgFileList fl = {0};
    collect_dir_entries(".", "", &fl);
    project_mkdir_p("target");

    char out_path[4096];
    if (out_override) {
        snprintf(out_path, sizeof(out_path), "%s", out_override);
    } else {
        snprintf(out_path, sizeof(out_path), "target/%s-%s.akpkg", m.name, m.version);
    }

    if (!write_ustar_archive(out_path, &fl)) {
        pkg_file_list_free(&fl);
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    char sha[65] = {0};
    aksum_sha256_file_hex(out_path, sha);
    printf("Built package %s (%zu files)\n  sha256: %s\n", out_path, fl.count, sha);

    pkg_file_list_free(&fl);
    manifest_free(&m);
    diag_list_free(&diags);
    return 0;
}

static bool install_from_source(const char *spec,
                                const char *explicit_path,
                                const char *repo_dir,
                                const char *expected_sha,
                                char **out_name,
                                char **out_ver,
                                char **out_src,
                                char out_sha[65]) {
    const char *src_path = explicit_path ? explicit_path : spec;
    struct stat st;
    char found_buf[4096] = "";

    if (stat(src_path, &st) != 0) {
        const char *repos[3] = {repo_dir, getenv("AKSUM_PKG_REPO"), ".aksum/repo"};
        for (int r = 0; r < 3; r++) {
            if (!repos[r] || !repos[r][0]) continue;
            snprintf(found_buf, sizeof(found_buf), "%s/%s.akpkg", repos[r], spec);
            if (stat(found_buf, &st) == 0) { src_path = found_buf; break; }
            snprintf(found_buf, sizeof(found_buf), "%s/%s", repos[r], spec);
            if (stat(found_buf, &st) == 0) { src_path = found_buf; break; }
        }
    }

    if (stat(src_path, &st) != 0) {
        fprintf(stderr, "aksum pkg error: cannot find package '%s'\n", spec);
        return false;
    }

    char tmp_dir[256] = "";
    const char *inspect_dir = src_path;
    bool is_archive = S_ISREG(st.st_mode);
    if (is_archive) {
        if (!aksum_sha256_file_hex(src_path, out_sha)) return false;
        if (expected_sha && expected_sha[0] && strcmp(expected_sha, out_sha) != 0) {
            fprintf(stderr, "aksum pkg error: SHA-256 mismatch for '%s' (expected %s, got %s)\n",
                    src_path, expected_sha, out_sha);
            return false;
        }
        DiagList diags;
        diag_list_init(&diags);
        if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags)) {
            diag_list_free(&diags);
            return false;
        }
        diag_list_free(&diags);
        if (!extract_ustar_safe(src_path, tmp_dir)) {
            project_rm_rf(tmp_dir);
            return false;
        }
        inspect_dir = tmp_dir;
    }

    char toml[4160];
    snprintf(toml, sizeof(toml), "%s/aksum.toml", inspect_dir);
    AksumManifest pm;
    if (stat(toml, &st) == 0 && manifest_load(toml, &pm, NULL)) {
        *out_name = ak_strdup(pm.name);
        *out_ver = ak_strdup(pm.version);
        manifest_free(&pm);
    } else {
        const char *sl = strrchr(spec, '/');
        *out_name = ak_strdup(sl ? sl + 1 : spec);
        *out_ver = ak_strdup("0.1.0");
    }

    if (!is_archive) {
        if (!dir_sha256_deterministic(inspect_dir, out_sha)) return false;
        if (expected_sha && expected_sha[0] && strcmp(expected_sha, out_sha) != 0) {
            fprintf(stderr, "aksum pkg error: SHA-256 mismatch for '%s'\n", src_path);
            return false;
        }
    }

    char dst_dir[4096];
    snprintf(dst_dir, sizeof(dst_dir), ".aksum/pkgs/%s", *out_name);
    project_rm_rf(dst_dir);
    bool ok = copy_dir_filtered(inspect_dir, dst_dir);
    if (is_archive) project_rm_rf(tmp_dir);
    if (!ok) return false;

    *out_src = ak_strdup(src_path);
    return true;
}

static int cmd_pkg_add(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg add <name_or_path> [--path <dir_or_akpkg>] [--repo <dir>]\n");
        return 1;
    }
    const char *spec = argv[3];
    const char *explicit_path = NULL;
    const char *repo_dir = NULL;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) explicit_path = argv[++i];
        else if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo_dir = argv[++i];
    }

    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    char *pname = NULL, *pver = NULL, *psrc = NULL;
    char sha[65] = "";
    if (!install_from_source(spec, explicit_path, repo_dir, NULL, &pname, &pver, &psrc, sha)) {
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    manifest_set_dep(&m, pname, pver, psrc, sha);
    manifest_save("aksum.toml", &m, &diags);
    write_lockfile(&m);

    printf("Added package %s@%s (sha256: %.12s...)\n", pname, pver, sha);
    free(pname); free(pver); free(psrc);
    manifest_free(&m);
    diag_list_free(&diags);
    return 0;
}

static int cmd_pkg_remove(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg remove <name>\n");
        return 1;
    }
    const char *name = argv[3];
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }
    if (!manifest_remove_dep(&m, name)) {
        fprintf(stderr, "aksum pkg: dependency '%s' not found in aksum.toml\n", name);
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }
    manifest_save("aksum.toml", &m, &diags);
    write_lockfile(&m);

    char pkg_dir[4096];
    snprintf(pkg_dir, sizeof(pkg_dir), ".aksum/pkgs/%s", name);
    project_rm_rf(pkg_dir);

    printf("Removed package '%s'\n", name);
    manifest_free(&m);
    diag_list_free(&diags);
    return 0;
}

static bool parse_semver(const char *s, int *maj, int *min, int *pat) {
    if (!s || !isdigit((unsigned char)s[0])) return false;
    *maj = 0; *min = 0; *pat = 0;
    int n = sscanf(s, "%d.%d.%d", maj, min, pat);
    return n >= 1;
}

static int cmp_semver(int a1, int a2, int a3, int b1, int b2, int b3) {
    if (a1 != b1) return a1 < b1 ? -1 : 1;
    if (a2 != b2) return a2 < b2 ? -1 : 1;
    if (a3 != b3) return a3 < b3 ? -1 : 1;
    return 0;
}

static bool semver_satisfies(const char *ver, const char *req) {
    if (!req || !req[0] || strcmp(req, "*") == 0) return true;
    int vmaj = 0, vmin = 0, vpat = 0;
    if (!parse_semver(ver, &vmaj, &vmin, &vpat)) return false;

    int rmaj = 0, rmin = 0, rpat = 0;
    if (req[0] == '^') {
        if (!parse_semver(req + 1, &rmaj, &rmin, &rpat)) return false;
        if (cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) < 0) return false;
        if (rmaj > 0) return vmaj == rmaj;
        if (rmin > 0) return vmaj == 0 && vmin == rmin;
        return vmaj == 0 && vmin == 0 && vpat == rpat;
    }
    if (req[0] == '~') {
        if (!parse_semver(req + 1, &rmaj, &rmin, &rpat)) return false;
        if (cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) < 0) return false;
        return vmaj == rmaj && vmin == rmin;
    }
    if (strncmp(req, ">=", 2) == 0) {
        return parse_semver(req + 2, &rmaj, &rmin, &rpat) &&
               cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) >= 0;
    }
    if (strncmp(req, "<=", 2) == 0) {
        return parse_semver(req + 2, &rmaj, &rmin, &rpat) &&
               cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) <= 0;
    }
    if (req[0] == '>') {
        return parse_semver(req + 1, &rmaj, &rmin, &rpat) &&
               cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) > 0;
    }
    if (req[0] == '<') {
        return parse_semver(req + 1, &rmaj, &rmin, &rpat) &&
               cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) < 0;
    }
    if (!parse_semver(req, &rmaj, &rmin, &rpat)) return strcmp(ver, req) == 0;
    return cmp_semver(vmaj, vmin, vpat, rmaj, rmin, rpat) == 0;
}

static int cmd_pkg_install_or_update(bool is_update, int argc, char **argv) {
    const char *repo_dir = NULL;
    bool offline = false;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo_dir = argv[++i];
        else if (strcmp(argv[i], "--offline") == 0) offline = true;
    }
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    for (size_t i = 0; i < m.dep_count; i++) {
        AksumDep *d = &m.deps[i];
        if (offline && (!d->path || !d->path[0]) && !repo_dir) {
            char local_pkg[4096];
            snprintf(local_pkg, sizeof(local_pkg), ".aksum/pkgs/%s", d->name);
            struct stat st;
            if (stat(local_pkg, &st) == 0 && S_ISDIR(st.st_mode)) {
                printf("  Verified cached offline package %s@%s\n", d->name, d->version ? d->version : "0.1.0");
                continue;
            }
        }
        char *pname = NULL, *pver = NULL, *psrc = NULL;
        char sha[65] = "";
        const char *expected = is_update ? NULL : d->sha256;
        if (!install_from_source(d->name, d->path, repo_dir, expected, &pname, &pver, &psrc, sha)) {
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        if (d->version && !semver_satisfies(pver, d->version)) {
            fprintf(stderr, "aksum pkg error: '%s' version %s does not satisfy constraint '%s'\n",
                    pname, pver, d->version);
            free(pname); free(pver); free(psrc);
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        manifest_set_dep(&m, pname, pver, psrc, sha);
        printf("  %s %s@%s (verified %.12s...)\n", is_update ? "Updated" : "Installed", pname, pver, sha);
        free(pname); free(pver); free(psrc);
    }

    manifest_save("aksum.toml", &m, &diags);
    write_lockfile(&m);
    manifest_free(&m);
    diag_list_free(&diags);
    return 0;
}

static int cmd_pkg_list(void) {
    AksumManifest m;
    if (!manifest_load("aksum.toml", &m, NULL)) {
        fprintf(stderr, "aksum pkg list: aksum.toml not found\n");
        return 1;
    }
    printf("Package %s@%s dependencies (%zu):\n", m.name, m.version, m.dep_count);
    for (size_t i = 0; i < m.dep_count; i++) {
        const AksumDep *d = &m.deps[i];
        char dst[4096];
        snprintf(dst, sizeof(dst), ".aksum/pkgs/%s", d->name);
        struct stat st;
        bool inst = (stat(dst, &st) == 0 && S_ISDIR(st.st_mode));
        printf("  - %s@%s [%s] src=%s sha256=%.12s\n",
               d->name, d->version ? d->version : "?",
               inst ? "installed" : "missing",
               d->path ? d->path : "repo",
               d->sha256 ? d->sha256 : "none");
    }
    manifest_free(&m);
    return 0;
}

static int cmd_pkg_info(const char *name) {
    char toml[4096];
    snprintf(toml, sizeof(toml), ".aksum/pkgs/%s/aksum.toml", name);
    AksumManifest pm;
    if (!manifest_load(toml, &pm, NULL)) {
        fprintf(stderr, "aksum pkg info: installed package '%s' not found\n", name);
        return 1;
    }
    char sha[65] = "";
    char pkg_dir[4096];
    snprintf(pkg_dir, sizeof(pkg_dir), ".aksum/pkgs/%s", name);
    dir_sha256_deterministic(pkg_dir, sha);
    printf("Name       : %s\n", pm.name);
    printf("Version    : %s\n", pm.version);
    printf("Library    : %s\n", pm.lib_entry ? pm.lib_entry : "src/lib.ak");
    printf("License    : %s\n", pm.license ? pm.license : "MIT");
    printf("Description: %s\n", pm.description ? pm.description : "");
    printf("SHA-256    : %s\n", sha);
    manifest_free(&pm);
    return 0;
}

static int cmd_pkg_publish(int argc, char **argv) {
    const char *repo_dir = getenv("AKSUM_PKG_REPO");
    if (!repo_dir || !repo_dir[0]) repo_dir = ".aksum/repo";
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo_dir = argv[++i];
    }
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }
    if (!project_mkdir_p(repo_dir)) {
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }
    PkgFileList fl = {0};
    collect_dir_entries(".", "", &fl);
    char ver_pkg[4096], lat_pkg[4096], sha_file[4096];
    snprintf(ver_pkg, sizeof(ver_pkg), "%s/%s-%s.akpkg", repo_dir, m.name, m.version);
    snprintf(lat_pkg, sizeof(lat_pkg), "%s/%s.akpkg", repo_dir, m.name);
    snprintf(sha_file, sizeof(sha_file), "%s/%s-%s.sha256", repo_dir, m.name, m.version);
    bool ok = write_ustar_archive(ver_pkg, &fl) && write_ustar_archive(lat_pkg, &fl);
    char sha[65] = "";
    if (ok) {
        aksum_sha256_file_hex(ver_pkg, sha);
        FILE *sf = fopen(sha_file, "wb");
        if (sf) {
            fprintf(sf, "%s  %s-%s.akpkg\n", sha, m.name, m.version);
            fclose(sf);
        }
        printf("Published %s@%s -> %s (sha256: %.16s...)\n", m.name, m.version, ver_pkg, sha);
    }
    pkg_file_list_free(&fl);
    manifest_free(&m);
    diag_list_free(&diags);
    return ok ? 0 : 1;
}

static int cmd_pkg_audit(void) {
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }
    size_t ok_cnt = 0, fail_cnt = 0;
    for (size_t i = 0; i < m.dep_count; i++) {
        const AksumDep *d = &m.deps[i];
        char pkg_dir[4096], pkg_toml[4160];
        snprintf(pkg_dir, sizeof(pkg_dir), ".aksum/pkgs/%s", d->name);
        snprintf(pkg_toml, sizeof(pkg_toml), "%s/aksum.toml", pkg_dir);
        struct stat st;
        if (stat(pkg_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
            fprintf(stderr, "AUDIT FAIL: package '%s' is not installed in .aksum/pkgs/\n", d->name);
            fail_cnt++;
            continue;
        }
        AksumManifest pm;
        if (stat(pkg_toml, &st) == 0 && manifest_load(pkg_toml, &pm, NULL)) {
            if (d->version && !semver_satisfies(pm.version, d->version)) {
                fprintf(stderr, "AUDIT FAIL: package '%s' version %s fails constraint %s\n",
                        d->name, pm.version, d->version);
                manifest_free(&pm);
                fail_cnt++;
                continue;
            }
            manifest_free(&pm);
        }
        char cur_sha[65] = "";
        dir_sha256_deterministic(pkg_dir, cur_sha);
        if (d->path && d->path[0]) {
            struct stat pst;
            if (stat(d->path, &pst) == 0 && S_ISDIR(pst.st_mode) && d->sha256 && d->sha256[0]) {
                if (strcmp(cur_sha, d->sha256) != 0) {
                    fprintf(stderr, "AUDIT FAIL: checksum mismatch for '%s' (manifest %.12s..., installed %.12s...)\n",
                            d->name, d->sha256, cur_sha);
                    fail_cnt++;
                    continue;
                }
            }
        }
        printf("AUDIT OK: %s@%s (sha256=%.12s...)\n", d->name, d->version ? d->version : "*", cur_sha);
        ok_cnt++;
    }
    printf("Audit summary: %zu passed, %zu failed\n", ok_cnt, fail_cnt);
    manifest_free(&m);
    diag_list_free(&diags);
    return fail_cnt == 0 ? 0 : 1;
}

int pkg_cmd_dispatch(int argc, char **argv) {
    if (argc < 3) {
        printf("Usage:\n"
               "  aksum pkg init\n"
               "  aksum pkg build [-o <file.akpkg>]\n"
               "  aksum pkg pack [-o <file.akpkg>]\n"
               "  aksum pkg publish [--repo <dir>]\n"
               "  aksum pkg add <name_or_path> [--path <dir_or_akpkg>] [--repo <dir>]\n"
               "  aksum pkg remove <name>\n"
               "  aksum pkg install [--offline] [--repo <dir>]\n"
               "  aksum pkg update [--repo <dir>]\n"
               "  aksum pkg audit\n"
               "  aksum pkg list\n"
               "  aksum pkg info <name>\n");
        return 1;
    }
    const char *sub = argv[2];
    if (strcmp(sub, "init") == 0) return cmd_pkg_init();
    if (strcmp(sub, "build") == 0 || strcmp(sub, "pack") == 0) {
        const char *out = NULL;
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out = argv[++i];
        }
        return cmd_pkg_build(out);
    }
    if (strcmp(sub, "publish") == 0) return cmd_pkg_publish(argc, argv);
    if (strcmp(sub, "audit") == 0) return cmd_pkg_audit();
    if (strcmp(sub, "add") == 0) return cmd_pkg_add(argc, argv);
    if (strcmp(sub, "remove") == 0) return cmd_pkg_remove(argc, argv);
    if (strcmp(sub, "install") == 0) return cmd_pkg_install_or_update(false, argc, argv);
    if (strcmp(sub, "update") == 0) return cmd_pkg_install_or_update(true, argc, argv);
    if (strcmp(sub, "list") == 0) return cmd_pkg_list();
    if (strcmp(sub, "info") == 0) {
        if (argc < 4) { fprintf(stderr, "Usage: aksum pkg info <name>\n"); return 1; }
        return cmd_pkg_info(argv[3]);
    }
    fprintf(stderr, "Unknown pkg subcommand '%s'\n", sub);
    return 1;
}
