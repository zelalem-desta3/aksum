#define _XOPEN_SOURCE 700
#include "pkg.h"
#include "mem.h"
#include "project.h"
#include "sha256.h"
#include "toolchain.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PKG_MAX_ARCHIVE_FILES        4096u
#define PKG_MAX_SINGLE_FILE_BYTES    (64ULL * 1024ULL * 1024ULL)
#define PKG_MAX_TOTAL_EXTRACT_BYTES  (256ULL * 1024ULL * 1024ULL)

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
    for (const char *c = p; *c; c++) {
        unsigned char uc = (unsigned char)*c;
        if (uc < 0x20 || uc == 0x7f || *c == '\\') return false;
    }
    const char *cur = p;
    while (*cur) {
        const char *sl = strchr(cur, '/');
        size_t seg_len = sl ? (size_t)(sl - cur) : strlen(cur);
        if (seg_len == 0) return false;
        if (seg_len == 1 && cur[0] == '.') return false;
        if (seg_len == 2 && cur[0] == '.' && cur[1] == '.') return false;
        if (!sl) break;
        cur = sl + 1;
    }
    return true;
}

static bool pkg_ensure_safe_dest_path(const char *dest_dir, const char *rel_path, bool create_parents) {
    struct stat dst_st;
    if (strcmp(dest_dir, ".") != 0 && lstat(dest_dir, &dst_st) == 0) {
        if (S_ISLNK(dst_st.st_mode) || !S_ISDIR(dst_st.st_mode)) {
            fprintf(stderr, "aksum pkg security error: destination root '%s' is a symlink or non-dir\n", dest_dir);
            return false;
        }
    }
    char cur[4096];
    snprintf(cur, sizeof(cur), "%s", dest_dir);
    const char *p = rel_path;
    while (*p) {
        const char *sl = strchr(p, '/');
        size_t seg_len = sl ? (size_t)(sl - p) : strlen(p);
        if (strlen(cur) + 1 + seg_len + 1 >= sizeof(cur)) return false;
        strcat(cur, "/");
        strncat(cur, p, seg_len);

        struct stat st;
        if (lstat(cur, &st) == 0) {
            if (S_ISLNK(st.st_mode)) {
                fprintf(stderr, "aksum pkg security error: symlink component '%s' rejected\n", cur);
                return false;
            }
            if (sl && !S_ISDIR(st.st_mode)) {
                fprintf(stderr, "aksum pkg security error: non-directory parent '%s' rejected\n", cur);
                return false;
            }
        } else if (create_parents && sl) {
            if (mkdir(cur, 0755) != 0 && errno != EEXIST) return false;
        }
        if (!sl) break;
        p = sl + 1;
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
    while (i < n && p[i] == ' ') i++;
    size_t digits = 0;
    while (i < n && p[i] != '\0' && p[i] != ' ') {
        if (p[i] < '0' || p[i] > '7') return false;
        if (v > (ULLONG_MAX >> 3)) return false;
        v = (v << 3) | (unsigned long long)(p[i] - '0');
        digits++;
        i++;
    }
    *out = v;
    return digits > 0;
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
    size_t entry_count = 0;
    unsigned long long total_extracted = 0;

    while (off + 512 <= len) {
        const uint8_t *hdr = buf + off;
        bool all_zero = true;
        for (size_t i = 0; i < 512; i++) {
            if (hdr[i] != 0) { all_zero = false; break; }
        }
        if (all_zero) break;

        entry_count++;
        if (entry_count > PKG_MAX_ARCHIVE_FILES) {
            fprintf(stderr, "aksum pkg security error: archive exceeds max file count (%u)\n", PKG_MAX_ARCHIVE_FILES);
            free(buf);
            return false;
        }

        unsigned long long hdr_sum = 0;
        if (!ustar_parse_octal(hdr + 148, 8, &hdr_sum)) {
            fprintf(stderr, "aksum pkg error: invalid ustar header checksum in '%s'\n", archive_path);
            free(buf);
            return false;
        }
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
        if (!ustar_parse_octal(hdr + 124, 12, &fsize)) {
            fprintf(stderr, "aksum pkg error: invalid size field for '%s'\n", rel);
            free(buf);
            return false;
        }
        uint8_t typeflag = hdr[156];

        if (!pkg_is_safe_rel_path(rel)) {
            fprintf(stderr, "aksum pkg security error: unsafe archive path '%s' rejected\n", rel);
            free(buf);
            return false;
        }
        if (typeflag != '0' && typeflag != '\0' && typeflag != '5') {
            fprintf(stderr, "aksum pkg security error: unsupported/unsafe entry type '%c' for '%s' rejected\n",
                    typeflag ? (char)typeflag : '?', rel);
            free(buf);
            return false;
        }
        if (fsize > PKG_MAX_SINGLE_FILE_BYTES) {
            fprintf(stderr, "aksum pkg security error: entry '%s' exceeds single-file cap (%llu bytes)\n",
                    rel, (unsigned long long)PKG_MAX_SINGLE_FILE_BYTES);
            free(buf);
            return false;
        }
        if (fsize > PKG_MAX_TOTAL_EXTRACT_BYTES - total_extracted) {
            fprintf(stderr, "aksum pkg security error: total uncompressed size exceeds archive cap\n");
            free(buf);
            return false;
        }
        total_extracted += fsize;

        off += 512;
        if (fsize > len - off) {
            fprintf(stderr, "aksum pkg error: truncated archive payload for '%s'\n", rel);
            free(buf);
            return false;
        }

        if (!pkg_ensure_safe_dest_path(dest_dir, rel, true)) {
            free(buf);
            return false;
        }

        char full[4096];
        snprintf(full, sizeof(full), "%s/%s", dest_dir, rel);
        if (typeflag == '5') {
            if (!project_mkdir_p(full)) { free(buf); return false; }
        } else {
            FILE *wf = fopen(full, "wb");
            if (!wf) { free(buf); return false; }
            if (fsize > 0 && fwrite(buf + off, 1, (size_t)fsize, wf) != (size_t)fsize) {
                fclose(wf);
                free(buf);
                return false;
            }
            fclose(wf);
        }

        if (fsize > (unsigned long long)(SIZE_MAX - 511u)) {
            free(buf);
            return false;
        }
        size_t padded = ((size_t)fsize + 511u) & ~511u;
        if (padded > len - off) {
            fprintf(stderr, "aksum pkg error: truncated archive padding for '%s'\n", rel);
            free(buf);
            return false;
        }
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
    if (dst_dir[0] != '/' && !pkg_ensure_safe_dest_path(".", dst_dir, true)) {
        pkg_file_list_free(&fl);
        return false;
    }
    if (!project_mkdir_p(dst_dir)) {
        pkg_file_list_free(&fl);
        return false;
    }
    for (size_t i = 0; i < fl.count; i++) {
        if (!pkg_is_safe_rel_path(fl.items[i].rel_path) ||
            !pkg_ensure_safe_dest_path(dst_dir, fl.items[i].rel_path, true)) {
            pkg_file_list_free(&fl);
            return false;
        }
        char full[8192];
        snprintf(full, sizeof(full), "%s/%s", dst_dir, fl.items[i].rel_path);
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

    if (!pkg_is_safe_rel_path(*out_name) || strchr(*out_name, '/') != NULL) {
        fprintf(stderr, "aksum pkg security error: unsafe package name '%s' rejected\n", *out_name);
        if (is_archive) project_rm_rf(tmp_dir);
        return false;
    }
    char dst_dir[4096];
    snprintf(dst_dir, sizeof(dst_dir), ".aksum/pkgs/%s", *out_name);
    if (!pkg_ensure_safe_dest_path(".", dst_dir, false)) {
        if (is_archive) project_rm_rf(tmp_dir);
        return false;
    }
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

static void pkg_hmac_sha256(const uint8_t *key, size_t key_len,
                            const uint8_t *msg, size_t msg_len,
                            uint8_t out_mac[32]) {
    uint8_t kblock[64];
    memset(kblock, 0, sizeof(kblock));
    if (key_len > 64) {
        AksumSha256 hk;
        aksum_sha256_init(&hk);
        aksum_sha256_update(&hk, key, key_len);
        aksum_sha256_final(&hk, kblock);
    } else if (key_len > 0) {
        memcpy(kblock, key, key_len);
    }

    uint8_t ipad[64], opad[64];
    for (size_t i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(kblock[i] ^ 0x36u);
        opad[i] = (uint8_t)(kblock[i] ^ 0x5cu);
    }

    uint8_t inner[32];
    AksumSha256 ictx;
    aksum_sha256_init(&ictx);
    aksum_sha256_update(&ictx, ipad, 64);
    aksum_sha256_update(&ictx, msg, msg_len);
    aksum_sha256_final(&ictx, inner);

    AksumSha256 octx;
    aksum_sha256_init(&octx);
    aksum_sha256_update(&octx, opad, 64);
    aksum_sha256_update(&octx, inner, 32);
    aksum_sha256_final(&octx, out_mac);
}

static void bytes_to_hex(const uint8_t *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2] = hex[(in[i] >> 4) & 0xf];
        out[i * 2 + 1] = hex[in[i] & 0xf];
    }
    out[len * 2] = '\0';
}

static bool hex_to_bytes(const char *hex, uint8_t *out, size_t out_len) {
    if (!hex || strlen(hex) != out_len * 2) return false;
    for (size_t i = 0; i < out_len; i++) {
        char hi = hex[i * 2], lo = hex[i * 2 + 1];
        if (!isxdigit((unsigned char)hi) || !isxdigit((unsigned char)lo)) return false;
        unsigned int v1 = (unsigned int)(isdigit((unsigned char)hi) ? hi - '0' : (tolower((unsigned char)hi) - 'a' + 10));
        unsigned int v2 = (unsigned int)(isdigit((unsigned char)lo) ? lo - '0' : (tolower((unsigned char)lo) - 'a' + 10));
        out[i] = (uint8_t)((v1 << 4) | v2);
    }
    return true;
}

static bool const_time_hex_eq(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < la; i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

static const char *default_keys_dir(const char *override_dir) {
    if (override_dir && override_dir[0]) return override_dir;
    const char *env = getenv("AKSUM_PKG_KEYS_DIR");
    return (env && env[0]) ? env : ".aksum/keys";
}

static bool load_pkg_key_file(const char *key_path, char out_id[128], char out_fp[65], uint8_t out_secret[32]) {
    FILE *f = fopen(key_path, "rb");
    if (!f) return false;
    out_id[0] = '\0';
    out_fp[0] = '\0';
    char sec_hex[128] = "";
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        if (strcmp(line, "key_id") == 0) snprintf(out_id, 128, "%s", eq + 1);
        else if (strcmp(line, "fingerprint") == 0) snprintf(out_fp, 65, "%s", eq + 1);
        else if (strcmp(line, "secret_hex") == 0) snprintf(sec_hex, sizeof(sec_hex), "%s", eq + 1);
    }
    fclose(f);
    if (!out_id[0] || strlen(out_fp) != 64) return false;
    return hex_to_bytes(sec_hex, out_secret, 32);
}

static int lookup_key_trust_status(const char *keys_dir, const char *fp, const char *key_id) {
    /* returns: 1 = trusted, -1 = revoked, 0 = unknown */
    char db_path[4096];
    snprintf(db_path, sizeof(db_path), "%s/trusted.db", keys_dir);
    FILE *f = fopen(db_path, "rb");
    if (!f) return 0;
    int status = 0;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char rfp[128] = "", rid[128] = "", rst[64] = "";
        if (sscanf(line, "%127s %127s %63s", rfp, rid, rst) == 3) {
            if ((fp && fp[0] && strcmp(rfp, fp) == 0) || (key_id && key_id[0] && strcmp(rid, key_id) == 0)) {
                if (strcmp(rst, "revoked") == 0) status = -1;
                else if (strcmp(rst, "trusted") == 0) status = 1;
            }
        }
    }
    fclose(f);
    return status;
}

static bool update_key_trust_db(const char *keys_dir, const char *fp, const char *key_id, const char *new_status) {
    if (!project_mkdir_p(keys_dir)) return false;
    char db_path[4096];
    snprintf(db_path, sizeof(db_path), "%s/trusted.db", keys_dir);
    typedef struct { char fp[65]; char id[128]; char st[32]; } TrustRow;
    TrustRow *rows = NULL;
    size_t cnt = 0, cap = 0;
    FILE *rf = fopen(db_path, "rb");
    if (rf) {
        char line[512];
        while (fgets(line, sizeof(line), rf)) {
            TrustRow r = {{0}, {0}, {0}};
            if (sscanf(line, "%64s %127s %31s", r.fp, r.id, r.st) == 3) {
                if (cnt == cap) {
                    cap = cap == 0 ? 8 : cap * 2;
                    rows = (TrustRow *)ak_realloc(rows, cap * sizeof(TrustRow));
                }
                rows[cnt++] = r;
            }
        }
        fclose(rf);
    }

    bool updated = false;
    for (size_t i = 0; i < cnt; i++) {
        if ((fp && fp[0] && strcmp(rows[i].fp, fp) == 0) ||
            (key_id && key_id[0] && strcmp(rows[i].id, key_id) == 0)) {
            snprintf(rows[i].st, sizeof(rows[i].st), "%s", new_status);
            updated = true;
        }
    }
    if (!updated && fp && fp[0] && key_id && key_id[0]) {
        if (cnt == cap) {
            cap = cap == 0 ? 8 : cap * 2;
            rows = (TrustRow *)ak_realloc(rows, cap * sizeof(TrustRow));
        }
        TrustRow r = {{0}, {0}, {0}};
        snprintf(r.fp, sizeof(r.fp), "%s", fp);
        snprintf(r.id, sizeof(r.id), "%s", key_id);
        snprintf(r.st, sizeof(r.st), "%s", new_status);
        rows[cnt++] = r;
        updated = true;
    }

    FILE *wf = fopen(db_path, "wb");
    if (!wf) { free(rows); return false; }
    for (size_t i = 0; i < cnt; i++) {
        fprintf(wf, "%s %s %s\n", rows[i].fp, rows[i].id, rows[i].st);
    }
    fclose(wf);
    free(rows);
    return updated;
}

static int cmd_pkg_keygen(int argc, char **argv) {
    const char *key_id = "default";
    const char *keys_dir_arg = NULL;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) key_id = argv[++i];
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
    }
    if (!pkg_is_safe_rel_path(key_id) || strchr(key_id, '/')) {
        fprintf(stderr, "aksum pkg keygen: invalid key id '%s'\n", key_id);
        return 1;
    }
    const char *kdir = default_keys_dir(keys_dir_arg);
    if (!project_mkdir_p(kdir)) return 1;

    uint8_t secret[32];
    FILE *ur = fopen("/dev/urandom", "rb");
    if (!ur || fread(secret, 1, 32, ur) != 32) {
        if (ur) fclose(ur);
        fprintf(stderr, "aksum pkg keygen: failed to read /dev/urandom\n");
        return 1;
    }
    fclose(ur);

    char fp[65] = "", sec_hex[65] = "";
    aksum_sha256_hex(secret, 32, fp);
    bytes_to_hex(secret, 32, sec_hex);

    char key_path[4096];
    snprintf(key_path, sizeof(key_path), "%s/%s.key", kdir, key_id);
    FILE *kf = fopen(key_path, "wb");
    if (!kf) { fprintf(stderr, "aksum pkg keygen: cannot write '%s'\n", key_path); return 1; }
    fprintf(kf, "key_id=%s\nfingerprint=%s\nsecret_hex=%s\n", key_id, fp, sec_hex);
    fclose(kf);
    chmod(key_path, 0600);

    if (!update_key_trust_db(kdir, fp, key_id, "trusted")) return 1;
    printf("Generated signing key '%s'\n  key_file   : %s\n  fingerprint: %s\n", key_id, key_path, fp);
    return 0;
}

static int cmd_pkg_sign(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg sign <file.akpkg> [--key <key_file>] [--sig <sig_file>] [--keys-dir <dir>]\n");
        return 1;
    }
    const char *pkg_path = argv[3];
    const char *key_file = NULL;
    const char *sig_file = NULL;
    const char *keys_dir_arg = NULL;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--key") == 0 && i + 1 < argc) key_file = argv[++i];
        else if (strcmp(argv[i], "--sig") == 0 && i + 1 < argc) sig_file = argv[++i];
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
    }
    const char *kdir = default_keys_dir(keys_dir_arg);
    char default_key[4096];
    if (!key_file) {
        snprintf(default_key, sizeof(default_key), "%s/default.key", kdir);
        key_file = default_key;
    }
    char default_sig[4096];
    if (!sig_file) {
        snprintf(default_sig, sizeof(default_sig), "%s.sig", pkg_path);
        sig_file = default_sig;
    }

    char key_id[128] = "", fp[65] = "";
    uint8_t secret[32];
    if (!load_pkg_key_file(key_file, key_id, fp, secret)) {
        fprintf(stderr, "aksum pkg sign: cannot load key '%s'\n", key_file);
        return 1;
    }
    if (lookup_key_trust_status(kdir, fp, key_id) < 0) {
        fprintf(stderr, "aksum pkg sign: key '%s' is revoked\n", key_id);
        return 1;
    }

    char pkg_sha[65] = "";
    if (!aksum_sha256_file_hex(pkg_path, pkg_sha)) {
        fprintf(stderr, "aksum pkg sign: cannot read package '%s'\n", pkg_path);
        return 1;
    }

    uint8_t mac[32];
    pkg_hmac_sha256(secret, 32, (const uint8_t *)pkg_sha, 64, mac);
    char mac_hex[65] = "";
    bytes_to_hex(mac, 32, mac_hex);

    FILE *sf = fopen(sig_file, "wb");
    if (!sf) {
        fprintf(stderr, "aksum pkg sign: cannot write signature '%s'\n", sig_file);
        return 1;
    }
    fprintf(sf, "sig_v=1\nalg=hmac-sha256\nkey_id=%s\nfingerprint=%s\nsha256=%s\nhmac_sha256=%s\n",
            key_id, fp, pkg_sha, mac_hex);
    fclose(sf);
    printf("Signed %s -> %s (key=%s, fp=%.12s...)\n", pkg_path, sig_file, key_id, fp);
    return 0;
}

static int cmd_pkg_verify(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg verify <file.akpkg> [--sig <sig_file>] [--key <key_file>] [--keys-dir <dir>]\n");
        return 1;
    }
    const char *pkg_path = argv[3];
    const char *key_file = NULL;
    const char *sig_file = NULL;
    const char *keys_dir_arg = NULL;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--key") == 0 && i + 1 < argc) key_file = argv[++i];
        else if (strcmp(argv[i], "--sig") == 0 && i + 1 < argc) sig_file = argv[++i];
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
    }
    const char *kdir = default_keys_dir(keys_dir_arg);
    char default_sig[4096];
    if (!sig_file) {
        snprintf(default_sig, sizeof(default_sig), "%s.sig", pkg_path);
        sig_file = default_sig;
    }

    FILE *sf = fopen(sig_file, "rb");
    if (!sf) {
        fprintf(stderr, "aksum pkg verify: missing signature '%s'\n", sig_file);
        return 1;
    }
    char alg[64] = "", key_id[128] = "", fp[65] = "", sig_sha[65] = "", sig_mac[65] = "";
    char line[512];
    while (fgets(line, sizeof(line), sf)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        if (strcmp(line, "alg") == 0) snprintf(alg, sizeof(alg), "%s", eq + 1);
        else if (strcmp(line, "key_id") == 0) snprintf(key_id, sizeof(key_id), "%s", eq + 1);
        else if (strcmp(line, "fingerprint") == 0) snprintf(fp, sizeof(fp), "%s", eq + 1);
        else if (strcmp(line, "sha256") == 0) snprintf(sig_sha, sizeof(sig_sha), "%s", eq + 1);
        else if (strcmp(line, "hmac_sha256") == 0) snprintf(sig_mac, sizeof(sig_mac), "%s", eq + 1);
    }
    fclose(sf);

    if (strcmp(alg, "hmac-sha256") != 0 || !key_id[0] || strlen(fp) != 64 ||
        strlen(sig_sha) != 64 || strlen(sig_mac) != 64) {
        fprintf(stderr, "aksum pkg verify: malformed signature '%s'\n", sig_file);
        return 1;
    }

    int trust = lookup_key_trust_status(kdir, fp, key_id);
    if (trust < 0) {
        fprintf(stderr, "aksum pkg verify FAIL: key '%s' (%.12s...) has been REVOKED\n", key_id, fp);
        return 1;
    }
    if (trust == 0) {
        fprintf(stderr, "aksum pkg verify FAIL: key '%s' (%.12s...) is not in trusted store\n", key_id, fp);
        return 1;
    }

    char resolved_key[4096];
    if (!key_file) {
        if (!pkg_is_safe_rel_path(key_id) || strchr(key_id, '/')) return 1;
        snprintf(resolved_key, sizeof(resolved_key), "%s/%s.key", kdir, key_id);
        key_file = resolved_key;
    }

    char loaded_id[128] = "", loaded_fp[65] = "";
    uint8_t secret[32];
    if (!load_pkg_key_file(key_file, loaded_id, loaded_fp, secret)) {
        fprintf(stderr, "aksum pkg verify FAIL: cannot load key '%s'\n", key_file);
        return 1;
    }
    if (!const_time_hex_eq(loaded_fp, fp)) {
        fprintf(stderr, "aksum pkg verify FAIL: key fingerprint mismatch\n");
        return 1;
    }

    char actual_sha[65] = "";
    if (!aksum_sha256_file_hex(pkg_path, actual_sha) || !const_time_hex_eq(actual_sha, sig_sha)) {
        fprintf(stderr, "aksum pkg verify FAIL: package digest mismatch\n");
        return 1;
    }

    uint8_t mac[32];
    pkg_hmac_sha256(secret, 32, (const uint8_t *)actual_sha, 64, mac);
    char actual_mac[65] = "";
    bytes_to_hex(mac, 32, actual_mac);
    if (!const_time_hex_eq(actual_mac, sig_mac)) {
        fprintf(stderr, "aksum pkg verify FAIL: invalid HMAC signature\n");
        return 1;
    }

    printf("Verified signature OK: %s (key=%s, fp=%.12s...)\n", pkg_path, key_id, fp);
    return 0;
}

static int cmd_pkg_trust_or_revoke(bool is_revoke, int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg %s <key_file_or_id_or_fingerprint> [--keys-dir <dir>]\n",
                is_revoke ? "revoke" : "trust");
        return 1;
    }
    const char *spec = argv[3];
    const char *keys_dir_arg = NULL;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
    }
    const char *kdir = default_keys_dir(keys_dir_arg);

    char key_id[128] = "", fp[65] = "";
    uint8_t secret[32];
    if (load_pkg_key_file(spec, key_id, fp, secret)) {
        if (!update_key_trust_db(kdir, fp, key_id, is_revoke ? "revoked" : "trusted")) return 1;
        printf("%s key '%s' (fp=%.12s...)\n", is_revoke ? "Revoked" : "Trusted", key_id, fp);
        return 0;
    }

    char candidate_key[4096];
    if (pkg_is_safe_rel_path(spec) && !strchr(spec, '/')) {
        snprintf(candidate_key, sizeof(candidate_key), "%s/%s.key", kdir, spec);
        if (load_pkg_key_file(candidate_key, key_id, fp, secret)) {
            if (!update_key_trust_db(kdir, fp, key_id, is_revoke ? "revoked" : "trusted")) return 1;
            printf("%s key '%s' (fp=%.12s...)\n", is_revoke ? "Revoked" : "Trusted", key_id, fp);
            return 0;
        }
    }

    if (!update_key_trust_db(kdir, strlen(spec) == 64 ? spec : "", strlen(spec) == 64 ? "" : spec,
                             is_revoke ? "revoked" : "trusted")) {
        fprintf(stderr, "aksum pkg %s: key '%s' not found\n", is_revoke ? "revoke" : "trust", spec);
        return 1;
    }
    printf("%s key '%s'\n", is_revoke ? "Revoked" : "Trusted", spec);
    return 0;
}

static void json_print_escaped(FILE *out, const char *s) {
    fputc('"', out);
    for (const char *p = s ? s : ""; *p; p++) {
        if (*p == '"' || *p == '\\') { fputc('\\', out); fputc(*p, out); }
        else if (*p == '\n') fputs("\\n", out);
        else fputc(*p, out);
    }
    fputc('"', out);
}

static int cmd_pkg_audit(int argc, char **argv) {
    bool json_mode = false;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) json_mode = true;
    }
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }
    size_t ok_cnt = 0, fail_cnt = 0;
    if (json_mode) {
        printf("{\n  \"sbom_format\": \"aksum-audit-1.0\",\n  \"package\": ");
        json_print_escaped(stdout, m.name ? m.name : "app");
        printf(",\n  \"version\": ");
        json_print_escaped(stdout, m.version ? m.version : "0.1.0");
        printf(",\n  \"dependencies\": [\n");
    }
    for (size_t i = 0; i < m.dep_count; i++) {
        const AksumDep *d = &m.deps[i];
        char pkg_dir[4096], pkg_toml[4160];
        snprintf(pkg_dir, sizeof(pkg_dir), ".aksum/pkgs/%s", d->name);
        snprintf(pkg_toml, sizeof(pkg_toml), "%s/aksum.toml", pkg_dir);
        struct stat st;
        const char *status = "ok";
        char inst_ver[128] = "";
        char cur_sha[65] = "";

        if (stat(pkg_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
            status = "missing";
            fail_cnt++;
            if (!json_mode) fprintf(stderr, "AUDIT FAIL: package '%s' is not installed in .aksum/pkgs/\n", d->name);
        } else {
            AksumManifest pm;
            if (stat(pkg_toml, &st) == 0 && manifest_load(pkg_toml, &pm, NULL)) {
                snprintf(inst_ver, sizeof(inst_ver), "%s", pm.version ? pm.version : "0.1.0");
                if (d->version && !semver_satisfies(pm.version, d->version)) {
                    status = "version_mismatch";
                    fail_cnt++;
                    if (!json_mode) {
                        fprintf(stderr, "AUDIT FAIL: package '%s' version %s fails constraint %s\n",
                                d->name, pm.version, d->version);
                    }
                }
                manifest_free(&pm);
            }
            dir_sha256_deterministic(pkg_dir, cur_sha);
            if (strcmp(status, "ok") == 0 && d->path && d->path[0]) {
                struct stat pst;
                if (stat(d->path, &pst) == 0 && S_ISDIR(pst.st_mode) && d->sha256 && d->sha256[0]) {
                    if (strcmp(cur_sha, d->sha256) != 0) {
                        status = "checksum_mismatch";
                        fail_cnt++;
                        if (!json_mode) {
                            fprintf(stderr, "AUDIT FAIL: checksum mismatch for '%s' (manifest %.12s..., installed %.12s...)\n",
                                    d->name, d->sha256, cur_sha);
                        }
                    }
                }
            }
            if (strcmp(status, "ok") == 0) {
                ok_cnt++;
                if (!json_mode) {
                    printf("AUDIT OK: %s@%s (sha256=%.12s...)\n", d->name, d->version ? d->version : "*", cur_sha);
                }
            }
        }
        if (json_mode) {
            printf("    { \"name\": ");
            json_print_escaped(stdout, d->name);
            printf(", \"version_req\": ");
            json_print_escaped(stdout, d->version ? d->version : "*");
            printf(", \"installed_version\": ");
            json_print_escaped(stdout, inst_ver);
            printf(", \"sha256\": ");
            json_print_escaped(stdout, cur_sha);
            printf(", \"status\": ");
            json_print_escaped(stdout, status);
            printf(" }%s\n", (i + 1 < m.dep_count) ? "," : "");
        }
    }
    if (json_mode) {
        printf("  ],\n  \"passed\": %zu,\n  \"failed\": %zu\n}\n", ok_cnt, fail_cnt);
    } else {
        printf("Audit summary: %zu passed, %zu failed\n", ok_cnt, fail_cnt);
    }
    manifest_free(&m);
    diag_list_free(&diags);
    return fail_cnt == 0 ? 0 : 1;
}

static void print_pkg_graph_rec(const char *toml_path, int depth, const char **ancestors, size_t anc_cnt) {
    AksumManifest m;
    if (!manifest_load(toml_path, &m, NULL)) return;
    if (depth == 0) printf("%s@%s\n", m.name ? m.name : "app", m.version ? m.version : "0.1.0");
    for (size_t i = 0; i < m.dep_count; i++) {
        const AksumDep *d = &m.deps[i];
        bool cycle = false;
        for (size_t a = 0; a < anc_cnt; a++) {
            if (strcmp(ancestors[a], d->name) == 0) { cycle = true; break; }
        }
        for (int k = 0; k < depth; k++) printf("  ");
        printf("%s %s@%s%s\n", (i + 1 == m.dep_count) ? "`--" : "|--",
               d->name, d->version ? d->version : "*", cycle ? " [cycle]" : "");
        if (!cycle && anc_cnt < 32) {
            char sub_toml[4096];
            snprintf(sub_toml, sizeof(sub_toml), ".aksum/pkgs/%s/aksum.toml", d->name);
            struct stat st;
            if (stat(sub_toml, &st) == 0) {
                const char *next_anc[32];
                for (size_t a = 0; a < anc_cnt; a++) next_anc[a] = ancestors[a];
                next_anc[anc_cnt] = d->name;
                print_pkg_graph_rec(sub_toml, depth + 1, next_anc, anc_cnt + 1);
            }
        }
    }
    manifest_free(&m);
}

static int cmd_pkg_graph(void) {
    struct stat st;
    if (stat("aksum.toml", &st) != 0) {
        fprintf(stderr, "aksum pkg graph: aksum.toml not found\n");
        return 1;
    }
    const char *root_anc[1] = {""};
    print_pkg_graph_rec("aksum.toml", 0, root_anc, 0);
    return 0;
}

int pkg_cmd_dispatch(int argc, char **argv) {
    if (argc < 3) {
        printf("Usage:\n"
               "  aksum pkg init\n"
               "  aksum pkg build [-o <file.akpkg>]\n"
               "  aksum pkg pack [-o <file.akpkg>]\n"
               "  aksum pkg publish [--repo <dir>]\n"
               "  aksum pkg keygen [--name <id>] [--keys-dir <dir>]\n"
               "  aksum pkg sign <file.akpkg> [--key <key_file>] [--sig <sig_file>]\n"
               "  aksum pkg verify <file.akpkg> [--sig <sig_file>] [--key <key_file>]\n"
               "  aksum pkg trust <key_file_or_id> [--keys-dir <dir>]\n"
               "  aksum pkg revoke <key_id_or_fp> [--keys-dir <dir>]\n"
               "  aksum pkg add <name_or_path> [--path <dir_or_akpkg>] [--repo <dir>]\n"
               "  aksum pkg remove <name>\n"
               "  aksum pkg install [--offline] [--repo <dir>]\n"
               "  aksum pkg update [--repo <dir>]\n"
               "  aksum pkg audit [--json]\n"
               "  aksum pkg graph\n"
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
    if (strcmp(sub, "keygen") == 0) return cmd_pkg_keygen(argc, argv);
    if (strcmp(sub, "sign") == 0) return cmd_pkg_sign(argc, argv);
    if (strcmp(sub, "verify") == 0) return cmd_pkg_verify(argc, argv);
    if (strcmp(sub, "trust") == 0) return cmd_pkg_trust_or_revoke(false, argc, argv);
    if (strcmp(sub, "revoke") == 0) return cmd_pkg_trust_or_revoke(true, argc, argv);
    if (strcmp(sub, "audit") == 0) return cmd_pkg_audit(argc, argv);
    if (strcmp(sub, "graph") == 0) return cmd_pkg_graph();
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
