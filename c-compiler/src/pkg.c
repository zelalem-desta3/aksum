#define _XOPEN_SOURCE 700
#include "pkg.h"
#include "mem.h"
#include "project.h"
#include "sha256.h"
#include "toolchain.h"
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include "ak_platform.h"
#include <ctype.h>
#if !defined(_WIN32)
#include <dirent.h>
#include <dlfcn.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define AK_EVP_PKEY_ED25519 1087

typedef struct evp_pkey_st AkEvpPkey;
typedef struct evp_pkey_ctx_st AkEvpPkeyCtx;
typedef struct evp_md_ctx_st AkEvpMdCtx;

typedef struct {
    bool initialized;
    bool available;
    void *handle;
    AkEvpPkeyCtx *(*EVP_PKEY_CTX_new_from_name)(void *, const char *, const char *);
    int (*EVP_PKEY_keygen_init)(AkEvpPkeyCtx *);
    int (*EVP_PKEY_keygen)(AkEvpPkeyCtx *, AkEvpPkey **);
    void (*EVP_PKEY_CTX_free)(AkEvpPkeyCtx *);
    AkEvpPkey *(*EVP_PKEY_new_raw_private_key)(int, void *, const uint8_t *, size_t);
    AkEvpPkey *(*EVP_PKEY_new_raw_public_key)(int, void *, const uint8_t *, size_t);
    int (*EVP_PKEY_get_raw_private_key)(const AkEvpPkey *, uint8_t *, size_t *);
    int (*EVP_PKEY_get_raw_public_key)(const AkEvpPkey *, uint8_t *, size_t *);
    void (*EVP_PKEY_free)(AkEvpPkey *);
    AkEvpMdCtx *(*EVP_MD_CTX_new)(void);
    void (*EVP_MD_CTX_free)(AkEvpMdCtx *);
    int (*EVP_DigestSignInit)(AkEvpMdCtx *, AkEvpPkeyCtx **, const void *, void *, AkEvpPkey *);
    int (*EVP_DigestSign)(AkEvpMdCtx *, uint8_t *, size_t *, const uint8_t *, size_t);
    int (*EVP_DigestVerifyInit)(AkEvpMdCtx *, AkEvpPkeyCtx **, const void *, void *, AkEvpPkey *);
    int (*EVP_DigestVerify)(AkEvpMdCtx *, const uint8_t *, size_t, const uint8_t *, size_t);
} PkgCryptoApi;

static PkgCryptoApi g_pkg_crypto = {0};

static bool load_crypto_sym(void *h, const char *name, void *fn_out) {
    void *sym = dlsym(h, name);
    if (!sym) return false;
    memcpy(fn_out, &sym, sizeof(sym));
    return true;
}

static bool pkg_crypto_init(void) {
    if (g_pkg_crypto.initialized) return g_pkg_crypto.available;
    g_pkg_crypto.initialized = true;
    void *h = dlopen("libcrypto.so.3", RTLD_LAZY);
    if (!h) h = dlopen("libcrypto.so", RTLD_LAZY);
#if defined(__APPLE__)
    if (!h) h = dlopen("libcrypto.3.dylib", RTLD_LAZY);
    if (!h) h = dlopen("libcrypto.dylib", RTLD_LAZY);
    if (!h) h = dlopen("/opt/homebrew/opt/openssl@3/lib/libcrypto.3.dylib", RTLD_LAZY);
#elif defined(_WIN32)
    if (!h) h = dlopen("libcrypto-3-x64.dll", RTLD_LAZY);
    if (!h) h = dlopen("libcrypto-3.dll", RTLD_LAZY);
#elif defined(__CYGWIN__) || defined(__MSYS__)
    if (!h) h = dlopen("msys-crypto-3.dll", RTLD_LAZY);
    if (!h) h = dlopen("cygcrypto-3.dll", RTLD_LAZY);
#endif
    if (!h) return false;
    bool ok =
        load_crypto_sym(h, "EVP_PKEY_CTX_new_from_name", &g_pkg_crypto.EVP_PKEY_CTX_new_from_name) &&
        load_crypto_sym(h, "EVP_PKEY_keygen_init", &g_pkg_crypto.EVP_PKEY_keygen_init) &&
        load_crypto_sym(h, "EVP_PKEY_keygen", &g_pkg_crypto.EVP_PKEY_keygen) &&
        load_crypto_sym(h, "EVP_PKEY_CTX_free", &g_pkg_crypto.EVP_PKEY_CTX_free) &&
        load_crypto_sym(h, "EVP_PKEY_new_raw_private_key", &g_pkg_crypto.EVP_PKEY_new_raw_private_key) &&
        load_crypto_sym(h, "EVP_PKEY_new_raw_public_key", &g_pkg_crypto.EVP_PKEY_new_raw_public_key) &&
        load_crypto_sym(h, "EVP_PKEY_get_raw_private_key", &g_pkg_crypto.EVP_PKEY_get_raw_private_key) &&
        load_crypto_sym(h, "EVP_PKEY_get_raw_public_key", &g_pkg_crypto.EVP_PKEY_get_raw_public_key) &&
        load_crypto_sym(h, "EVP_PKEY_free", &g_pkg_crypto.EVP_PKEY_free) &&
        load_crypto_sym(h, "EVP_MD_CTX_new", &g_pkg_crypto.EVP_MD_CTX_new) &&
        load_crypto_sym(h, "EVP_MD_CTX_free", &g_pkg_crypto.EVP_MD_CTX_free) &&
        load_crypto_sym(h, "EVP_DigestSignInit", &g_pkg_crypto.EVP_DigestSignInit) &&
        load_crypto_sym(h, "EVP_DigestSign", &g_pkg_crypto.EVP_DigestSign) &&
        load_crypto_sym(h, "EVP_DigestVerifyInit", &g_pkg_crypto.EVP_DigestVerifyInit) &&
        load_crypto_sym(h, "EVP_DigestVerify", &g_pkg_crypto.EVP_DigestVerify);
    if (!ok) {
        dlclose(h);
        return false;
    }
    g_pkg_crypto.handle = h;
    g_pkg_crypto.available = true;
    return true;
}

typedef struct {
    char key_id[128];
    char fp[65];
    char alg[32];
    char tree_sha256[65];
    bool sig_verified;
} PkgSigInfo;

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
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uint64_t)st.st_size > (128ULL * 1024ULL * 1024ULL)) {
        fclose(f);
        return false;
    }
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = sz > 0 ? (uint8_t *)ak_malloc(sz) : NULL;
    size_t got = sz > 0 ? fread(buf, 1, sz, f) : 0;
    fclose(f);
    if (got != sz) { free(buf); return false; }
    *out_buf = buf;
    *out_sz = sz;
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

typedef struct {
    char name[128];
    char version[64];
    char source[512];
    char sha256[65];
    char tree_sha256[65];
    char sig_alg[32];
    char signer_key[128];
    char signer_fp[65];
    bool sig_verified;
    bool transitive;
} PkgLockEntry;

static bool read_lockfile(const char *path, PkgLockEntry **out_entries, size_t *out_cnt) {
    *out_entries = NULL;
    *out_cnt = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    PkgLockEntry *arr = NULL;
    size_t cnt = 0, cap = 0;
    PkgLockEntry cur;
    memset(&cur, 0, sizeof(cur));
    bool in_pkg = false;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!p[0] || p[0] == '#') continue;
        if (strcmp(p, "[[package]]") == 0) {
            if (in_pkg && cur.name[0]) {
                if (cnt == cap) {
                    cap = cap == 0 ? 8 : cap * 2;
                    arr = (PkgLockEntry *)ak_realloc(arr, cap * sizeof(PkgLockEntry));
                }
                arr[cnt++] = cur;
            }
            memset(&cur, 0, sizeof(cur));
            in_pkg = true;
            continue;
        }
        if (!in_pkg) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p;
        char *v = eq + 1;
        while (k[0] && (k[strlen(k) - 1] == ' ' || k[strlen(k) - 1] == '\t')) k[strlen(k) - 1] = '\0';
        while (*v == ' ' || *v == '\t') v++;
        if (v[0] == '"' && strlen(v) >= 2 && v[strlen(v) - 1] == '"') {
            v[strlen(v) - 1] = '\0';
            v++;
        }
        if (strcmp(k, "name") == 0) snprintf(cur.name, sizeof(cur.name), "%s", v);
        else if (strcmp(k, "version") == 0) snprintf(cur.version, sizeof(cur.version), "%s", v);
        else if (strcmp(k, "source") == 0) snprintf(cur.source, sizeof(cur.source), "%s", v);
        else if (strcmp(k, "sha256") == 0) snprintf(cur.sha256, sizeof(cur.sha256), "%s", v);
        else if (strcmp(k, "tree_sha256") == 0) snprintf(cur.tree_sha256, sizeof(cur.tree_sha256), "%s", v);
        else if (strcmp(k, "sig_alg") == 0) snprintf(cur.sig_alg, sizeof(cur.sig_alg), "%s", v);
        else if (strcmp(k, "signer_key") == 0) snprintf(cur.signer_key, sizeof(cur.signer_key), "%s", v);
        else if (strcmp(k, "signer_fp") == 0) snprintf(cur.signer_fp, sizeof(cur.signer_fp), "%s", v);
        else if (strcmp(k, "sig_verified") == 0) cur.sig_verified = (strcmp(v, "true") == 0);
        else if (strcmp(k, "transitive") == 0) cur.transitive = (strcmp(v, "true") == 0);
    }
    if (in_pkg && cur.name[0]) {
        if (cnt == cap) {
            cap = cap == 0 ? 8 : cap * 2;
            arr = (PkgLockEntry *)ak_realloc(arr, cap * sizeof(PkgLockEntry));
        }
        arr[cnt++] = cur;
    }
    fclose(f);
    *out_entries = arr;
    *out_cnt = cnt;
    return true;
}

static void preserve_lock_sigs(const AksumManifest *m,
                               const PkgLockEntry *locks,
                               size_t lock_cnt,
                               const char *skip_name,
                               PkgSigInfo *sigs) {
    if (!m || !locks || !sigs) return;
    for (size_t i = 0; i < m->dep_count; i++) {
        const AksumDep *d = &m->deps[i];
        if (skip_name && strcmp(d->name, skip_name) == 0) continue;
        for (size_t li = 0; li < lock_cnt; li++) {
            if (strcmp(locks[li].name, d->name) != 0) continue;
            if (d->sha256 && d->sha256[0] && locks[li].sha256[0] &&
                strcmp(d->sha256, locks[li].sha256) != 0) {
                continue;
            }
            if (locks[li].tree_sha256[0]) {
                snprintf(sigs[i].tree_sha256, sizeof(sigs[i].tree_sha256), "%s", locks[li].tree_sha256);
            }
            if (locks[li].sig_verified) {
                sigs[i].sig_verified = true;
                snprintf(sigs[i].alg, sizeof(sigs[i].alg), "%s",
                         locks[li].sig_alg[0] ? locks[li].sig_alg : "ed25519");
                snprintf(sigs[i].key_id, sizeof(sigs[i].key_id), "%s", locks[li].signer_key);
                snprintf(sigs[i].fp, sizeof(sigs[i].fp), "%s", locks[li].signer_fp);
            }
            break;
        }
    }
}

typedef struct {
    char *name;
    char *version;
    char *source;
    char sha256[65];
    PkgSigInfo sig;
    bool transitive;
} ResolvedDep;

typedef struct {
    ResolvedDep *items;
    size_t count;
    size_t cap;
} ResolvedDepList;

static void resolved_dep_list_free(ResolvedDepList *rl) {
    for (size_t i = 0; i < rl->count; i++) {
        free(rl->items[i].name);
        free(rl->items[i].version);
        free(rl->items[i].source);
    }
    free(rl->items);
    memset(rl, 0, sizeof(*rl));
}

static ResolvedDep *resolved_dep_find(ResolvedDepList *rl, const char *name) {
    if (!rl || !name) return NULL;
    for (size_t i = 0; i < rl->count; i++) {
        if (strcmp(rl->items[i].name, name) == 0) return &rl->items[i];
    }
    return NULL;
}

static ResolvedDep *resolved_dep_add(ResolvedDepList *rl,
                                     const char *name,
                                     const char *version,
                                     const char *source,
                                     const char *sha256,
                                     const PkgSigInfo *sig,
                                     bool transitive) {
    if (rl->count == rl->cap) {
        rl->cap = rl->cap == 0 ? 8 : rl->cap * 2;
        rl->items = (ResolvedDep *)ak_realloc(rl->items, rl->cap * sizeof(ResolvedDep));
    }
    ResolvedDep *d = &rl->items[rl->count++];
    memset(d, 0, sizeof(*d));
    d->name = ak_strdup(name);
    d->version = ak_strdup(version ? version : "0.1.0");
    d->source = source ? ak_strdup(source) : NULL;
    if (sha256 && sha256[0]) snprintf(d->sha256, sizeof(d->sha256), "%s", sha256);
    if (sig) d->sig = *sig;
    d->transitive = transitive;
    return d;
}

static bool write_lockfile_resolved(const ResolvedDepList *rl) {
    FILE *f = fopen("aksum.lock", "wb");
    if (!f) return false;
    fprintf(f, "# AKSUM native lockfile v2 (auto-generated)\n");
    fprintf(f, "lock_version = 2\n\n");
    for (size_t i = 0; i < rl->count; i++) {
        const ResolvedDep *r = &rl->items[i];
        fprintf(f, "[[package]]\n");
        fprintf(f, "name = \"%s\"\n", r->name);
        fprintf(f, "version = \"%s\"\n", r->version ? r->version : "0.1.0");
        if (r->source && r->source[0]) fprintf(f, "source = \"%s\"\n", r->source);
        fprintf(f, "sha256 = \"%s\"\n", r->sha256);
        fprintf(f, "transitive = %s\n", r->transitive ? "true" : "false");
        if (r->sig.tree_sha256[0]) {
            fprintf(f, "tree_sha256 = \"%s\"\n", r->sig.tree_sha256);
        }
        if (r->sig.sig_verified) {
            fprintf(f, "sig_verified = true\n");
            fprintf(f, "sig_alg = \"%s\"\n", r->sig.alg);
            fprintf(f, "signer_key = \"%s\"\n", r->sig.key_id);
            fprintf(f, "signer_fp = \"%s\"\n", r->sig.fp);
        } else {
            fprintf(f, "sig_verified = false\n");
        }
        fputc('\n', f);
    }
    fclose(f);
    return true;
}

static bool write_lockfile_ex(const AksumManifest *m, const PkgSigInfo *sigs) {
    FILE *f = fopen("aksum.lock", "wb");
    if (!f) return false;
    fprintf(f, "# AKSUM native lockfile v2 (auto-generated)\n");
    fprintf(f, "lock_version = 2\n\n");
    for (size_t i = 0; i < m->dep_count; i++) {
        const AksumDep *d = &m->deps[i];
        fprintf(f, "[[package]]\n");
        fprintf(f, "name = \"%s\"\n", d->name);
        fprintf(f, "version = \"%s\"\n", d->version ? d->version : "0.1.0");
        if (d->path && d->path[0]) fprintf(f, "source = \"%s\"\n", d->path);
        fprintf(f, "sha256 = \"%s\"\n", d->sha256 ? d->sha256 : "");
        fprintf(f, "transitive = false\n");
        if (sigs && sigs[i].tree_sha256[0]) {
            fprintf(f, "tree_sha256 = \"%s\"\n", sigs[i].tree_sha256);
        }
        if (sigs && sigs[i].sig_verified) {
            fprintf(f, "sig_verified = true\n");
            fprintf(f, "sig_alg = \"%s\"\n", sigs[i].alg);
            fprintf(f, "signer_key = \"%s\"\n", sigs[i].key_id);
            fprintf(f, "signer_fp = \"%s\"\n", sigs[i].fp);
        } else {
            fprintf(f, "sig_verified = false\n");
        }
        fputc('\n', f);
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
        m.entry = ak_strdup("src/lib.ኣክ");
        m.lib_entry = ak_strdup("src/lib.ኣክ");
        m.description = ak_strdup("AKSUM reusable library package");
        m.license = ak_strdup("MIT");
        m.opt_level = 2;
        m.target = ak_strdup("x86_64-linux");
        m.test_dir = ak_strdup("tests");
        manifest_save("aksum.toml", &m, NULL);
        manifest_free(&m);
    }
    if (stat("src/lib.ኣክ", &st) != 0 && stat("src/lib.ak", &st) != 0) {
        FILE *f = fopen("src/lib.ኣክ", "wb");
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

static bool verify_pkg_archive_sig(const char *pkg_path, const char *sig_file,
                                   const char *key_file, const char *kdir,
                                   bool print_ok, PkgSigInfo *out_info);
static const char *default_keys_dir(const char *override_dir);
static int lookup_key_trust_status(const char *keys_dir, const char *fp, const char *key_id);
static int cmd_pkg_sign(int argc, char **argv);

static char *pkg_base64_encode(const uint8_t *in, size_t len) {
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t out_len = ((len + 2) / 3) * 4;
    char *out = (char *)ak_malloc(out_len + 1);
    size_t p = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)in[i]) << 16;
        if (i + 1 < len) v |= ((uint32_t)in[i + 1]) << 8;
        if (i + 2 < len) v |= (uint32_t)in[i + 2];
        out[p++] = b64[(v >> 18) & 63];
        out[p++] = b64[(v >> 12) & 63];
        out[p++] = (i + 1 < len) ? b64[(v >> 6) & 63] : '=';
        out[p++] = (i + 2 < len) ? b64[v & 63] : '=';
    }
    out[p] = '\0';
    return out;
}

static char *pkg_json_escape_dup(const char *s) {
    size_t n = s ? strlen(s) : 0;
    char *out = (char *)ak_malloc(n * 2 + 4);
    size_t p = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '"' || c == '\\') { out[p++] = '\\'; out[p++] = c; }
        else if (c == '\n') { out[p++] = '\\'; out[p++] = 'n'; }
        else if (c == '\r') { out[p++] = '\\'; out[p++] = 'r'; }
        else if (c == '\t') { out[p++] = '\\'; out[p++] = 't'; }
        else out[p++] = c;
    }
    out[p] = '\0';
    return out;
}

static bool pkg_json_find_str(const char *json, const char *key, char *out, size_t cap) {
    if (!json || !key || !out || cap == 0) return false;
    out[0] = '\0';
    char pat[160];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return false;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return false;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[o++] = '\n';
            else if (*p == 'r') out[o++] = '\r';
            else if (*p == 't') out[o++] = '\t';
            else out[o++] = *p;
        } else {
            out[o++] = *p;
        }
        p++;
    }
    out[o] = '\0';
    return true;
}

static bool pkg_str_has_ctrl(const char *s) {
    if (!s) return false;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x20u || *p == 0x7fu) return true;
    }
    return false;
}

static bool pkg_parse_http_url(const char *url, char *host_out, size_t hcap,
                               char *port_out, size_t pcap, char *prefix_out, size_t xcap) {
    if (!url || strncmp(url, "http://", 7) != 0 || pkg_str_has_ctrl(url) || strpbrk(url, " \t?#") != NULL) return false;
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    size_t hostport_len = slash ? (size_t)(slash - p) : strlen(p);
    if (hostport_len == 0 || hostport_len >= hcap) return false;
    char hp[512];
    if (hostport_len >= sizeof(hp)) return false;
    memcpy(hp, p, hostport_len);
    hp[hostport_len] = '\0';
    char *colon = strchr(hp, ':');
    if (colon) {
        *colon = '\0';
        snprintf(host_out, hcap, "%s", hp);
        snprintf(port_out, pcap, "%s", colon + 1);
    } else {
        snprintf(host_out, hcap, "%s", hp);
        snprintf(port_out, pcap, "80");
    }
    for (const char *pc = port_out; *pc; pc++) {
        if (!isdigit((unsigned char)*pc)) return false;
    }
    if (slash) snprintf(prefix_out, xcap, "%s", slash);
    else if (xcap > 0) prefix_out[0] = '\0';
    size_t plen = strlen(prefix_out);
    while (plen > 0 && prefix_out[plen - 1] == '/') prefix_out[--plen] = '\0';
    return host_out[0] != '\0' && port_out[0] != '\0';
}

static bool pkg_header_has_ci(const char *headers, size_t hlen, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0 || hlen < nlen) return false;
    for (size_t i = 0; i + nlen <= hlen; i++) {
        bool match = true;
        for (size_t j = 0; j < nlen; j++) {
            if (tolower((unsigned char)headers[i + j]) != tolower((unsigned char)needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

static bool pkg_parse_content_length(const char *headers, size_t hlen, size_t *out_len) {
    const char *cur = headers;
    const char *end = headers + hlen;
    while (cur < end) {
        const char *eol = cur;
        while (eol < end && *eol != '\n') eol++;
        size_t llen = (size_t)(eol - cur);
        if (llen > 15 && pkg_header_has_ci(cur, 15, "content-length:")) {
            const char *vp = cur + 15;
            while (vp < eol && (*vp == ' ' || *vp == '\t')) vp++;
            char num[32];
            size_t ni = 0;
            while (vp < eol && isdigit((unsigned char)*vp) && ni + 1 < sizeof(num)) {
                num[ni++] = *vp++;
            }
            num[ni] = '\0';
            if (ni > 0) {
                unsigned long long v = strtoull(num, NULL, 10);
                if (v <= (64ULL * 1024ULL * 1024ULL)) {
                    *out_len = (size_t)v;
                    return true;
                }
            }
        }
        cur = (eol < end) ? eol + 1 : end;
    }
    return false;
}

bool pkg_http_decode_chunked(const uint8_t *in, size_t in_len, uint8_t **out_buf, size_t *out_len) {
    if (!in || !out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0;
    size_t cap = in_len + 16;
    uint8_t *out = (uint8_t *)ak_malloc(cap);
    size_t len = 0;
    size_t pos = 0;
    while (pos < in_len) {
        size_t line_start = pos;
        while (pos + 1 < in_len && !(in[pos] == '\r' && in[pos + 1] == '\n')) pos++;
        if (pos + 1 >= in_len) { free(out); return false; }
        size_t line_len = pos - line_start;
        pos += 2;
        if (line_len == 0) { free(out); return false; }

        size_t hex_len = 0;
        while (hex_len < line_len && in[line_start + hex_len] != ';') hex_len++;
        while (hex_len > 0 && (in[line_start + hex_len - 1] == ' ' || in[line_start + hex_len - 1] == '\t')) hex_len--;
        if (hex_len == 0) { free(out); return false; }

        size_t chunk_sz = 0;
        for (size_t i = 0; i < hex_len; i++) {
            char c = (char)in[line_start + i];
            if (!isxdigit((unsigned char)c)) { free(out); return false; }
            size_t digit = (size_t)(isdigit((unsigned char)c) ? (c - '0') : (tolower((unsigned char)c) - 'a' + 10));
            if (chunk_sz > (SIZE_MAX - digit) / 16u) { free(out); return false; }
            chunk_sz = chunk_sz * 16u + digit;
        }
        if (chunk_sz == 0) {
            out[len] = '\0';
            *out_buf = out;
            *out_len = len;
            return true;
        }
        if (pos + chunk_sz + 2 > in_len) { free(out); return false; }
        if (len + chunk_sz + 1 > cap) {
            while (len + chunk_sz + 1 > cap) cap *= 2;
            out = (uint8_t *)ak_realloc(out, cap);
        }
        memcpy(out + len, in + pos, chunk_sz);
        len += chunk_sz;
        pos += chunk_sz;
        if (in[pos] != '\r' || in[pos + 1] != '\n') { free(out); return false; }
        pos += 2;
    }
    free(out);
    return false;
}

static bool pkg_http_request(const char *method, const char *base_url, const char *path_qs,
                             const char *content_type, const char *bearer_token,
                             const uint8_t *req_body, size_t req_len,
                             int *out_status, uint8_t **out_body, size_t *out_len) {
    *out_status = 0;
    *out_body = NULL;
    *out_len = 0;

    if (!method || !method[0] || pkg_str_has_ctrl(method) || strchr(method, ' ') != NULL ||
        pkg_str_has_ctrl(path_qs) || pkg_str_has_ctrl(content_type) || pkg_str_has_ctrl(bearer_token)) {
        fprintf(stderr, "aksum pkg security error: rejected HTTP control characters in request parameters\n");
        return false;
    }

    char host[512], port[64], prefix[512];
    if (!pkg_parse_http_url(base_url, host, sizeof(host), port, sizeof(port), prefix, sizeof(prefix))) {
        fprintf(stderr, "aksum pkg error: unsupported registry URL '%s' (expected http://host[:port])\n", base_url ? base_url : "");
        return false;
    }

    char full_path[1024];
    int fp_len = snprintf(full_path, sizeof(full_path), "%s%s", prefix, path_qs ? path_qs : "/");
    if (fp_len < 0 || (size_t)fp_len >= sizeof(full_path) || pkg_str_has_ctrl(full_path) || strpbrk(full_path, " \t") != NULL) {
        fprintf(stderr, "aksum pkg error: invalid or overlong registry request path\n");
        return false;
    }

    char hdr[2048];
    int hlen = snprintf(hdr, sizeof(hdr),
                        "%s %s HTTP/1.1\r\n"
                        "Host: %s:%s\r\n"
                        "Connection: close\r\n"
                        "User-Agent: aksum-pkg/3.0.1\r\n",
                        method, full_path, host, port);
    if (hlen < 0 || (size_t)hlen >= sizeof(hdr)) return false;
    if (bearer_token && bearer_token[0]) {
        int add = snprintf(hdr + hlen, sizeof(hdr) - (size_t)hlen, "Authorization: Bearer %s\r\n", bearer_token);
        if (add < 0 || (size_t)(hlen + add) >= sizeof(hdr)) return false;
        hlen += add;
    }
    if (req_body && req_len > 0) {
        int add = snprintf(hdr + hlen, sizeof(hdr) - (size_t)hlen,
                           "Content-Type: %s\r\nContent-Length: %zu\r\n",
                           content_type ? content_type : "application/octet-stream", req_len);
        if (add < 0 || (size_t)(hlen + add) >= sizeof(hdr)) return false;
        hlen += add;
    }
    int end_add = snprintf(hdr + hlen, sizeof(hdr) - (size_t)hlen, "\r\n");
    if (end_add < 0 || (size_t)(hlen + end_add) >= sizeof(hdr)) return false;
    hlen += end_add;

#if defined(_WIN32)
    if (!ak_win32_ensure_winsock()) {
        fprintf(stderr, "aksum pkg error: WSAStartup failed\n");
        return false;
    }
    typedef SOCKET ak_sock_t;
#define AK_BAD_SOCK INVALID_SOCKET
#define AK_SOCK_CLOSE(s) closesocket(s)
#define AK_SOCK_SEND(s, b, n) send((s), (const char *)(b), (int)(n), 0)
#define AK_SOCK_RECV(s, b, n) recv((s), (char *)(b), (int)(n), 0)
#else
    typedef int ak_sock_t;
#define AK_BAD_SOCK (-1)
#define AK_SOCK_CLOSE(s) close(s)
#define AK_SOCK_SEND(s, b, n) write((s), (b), (n))
#define AK_SOCK_RECV(s, b, n) read((s), (b), (n))
#endif

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        fprintf(stderr, "aksum pkg error: cannot resolve registry host '%s:%s'\n", host, port);
        return false;
    }
    ak_sock_t fd = AK_BAD_SOCK;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd == AK_BAD_SOCK) continue;
#if defined(_WIN32)
        DWORD timeout_ms = 15000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
#else
        struct timeval tv;
        tv.tv_sec = 15;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
        if (connect(fd, ai->ai_addr, (int)ai->ai_addrlen) == 0) break;
        AK_SOCK_CLOSE(fd);
        fd = AK_BAD_SOCK;
    }
    freeaddrinfo(res);
    if (fd == AK_BAD_SOCK) {
        fprintf(stderr, "aksum pkg error: cannot connect to registry '%s:%s'\n", host, port);
        return false;
    }

    size_t sent = 0;
    while (sent < (size_t)hlen) {
        long w = (long)AK_SOCK_SEND(fd, hdr + sent, (size_t)hlen - sent);
        if (w <= 0) { AK_SOCK_CLOSE(fd); return false; }
        sent += (size_t)w;
    }
    sent = 0;
    while (sent < req_len) {
        long w = (long)AK_SOCK_SEND(fd, req_body + sent, req_len - sent);
        if (w <= 0) { AK_SOCK_CLOSE(fd); return false; }
        sent += (size_t)w;
    }

    size_t cap = 65536, total = 0;
    uint8_t *raw = (uint8_t *)ak_malloc(cap);
    for (;;) {
        if (total + 16384 >= cap) {
            if (cap > (64u * 1024u * 1024u)) { free(raw); AK_SOCK_CLOSE(fd); return false; }
            cap *= 2;
            raw = (uint8_t *)ak_realloc(raw, cap);
        }
        long r = (long)AK_SOCK_RECV(fd, raw + total, cap - total - 1);
        if (r < 0) {
#if !defined(_WIN32)
            if (errno == EINTR) continue;
#endif
            free(raw);
            AK_SOCK_CLOSE(fd);
            return false;
        }
        if (r == 0) break;
        total += (size_t)r;
    }
    AK_SOCK_CLOSE(fd);
    raw[total] = '\0';
#undef AK_BAD_SOCK
#undef AK_SOCK_CLOSE
#undef AK_SOCK_SEND
#undef AK_SOCK_RECV

    const char *sep = strstr((const char *)raw, "\r\n\r\n");
    if (!sep) {
        free(raw);
        return false;
    }
    int status = 0;
    if (sscanf((const char *)raw, "HTTP/%*d.%*d %d", &status) != 1) {
        free(raw);
        return false;
    }
    size_t hdr_len = (size_t)(sep - (const char *)raw);
    size_t body_off = hdr_len + 4;
    size_t raw_blen = total - body_off;
    uint8_t *body = NULL;
    size_t blen = 0;

    if (pkg_header_has_ci((const char *)raw, hdr_len, "transfer-encoding:") &&
        pkg_header_has_ci((const char *)raw, hdr_len, "chunked")) {
        if (!pkg_http_decode_chunked(raw + body_off, raw_blen, &body, &blen)) {
            free(raw);
            return false;
        }
    } else {
        size_t expected_cl = 0;
        if (pkg_parse_content_length((const char *)raw, hdr_len, &expected_cl)) {
            if (raw_blen < expected_cl) {
                free(raw);
                return false;
            }
            blen = expected_cl;
        } else {
            blen = raw_blen;
        }
        body = (uint8_t *)ak_malloc(blen + 1);
        if (blen > 0) memcpy(body, raw + body_off, blen);
        body[blen] = '\0';
    }
    free(raw);

    *out_status = status;
    *out_body = body;
    *out_len = blen;
    return true;
}

static void url_encode_query(const char *src, char *dst, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t p = 0;
    for (size_t i = 0; src && src[i] && p + 4 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[p++] = (char)c;
        } else {
            dst[p++] = '%';
            dst[p++] = hex[(c >> 4) & 0xf];
            dst[p++] = hex[c & 0xf];
        }
    }
    dst[p] = '\0';
}

static bool parse_semver(const char *s, int *maj, int *min, int *pat);
static int cmp_semver(int a1, int a2, int a3, int b1, int b2, int b3);
static bool semver_satisfies(const char *ver, const char *req);

static bool pkg_json_find_bool(const char *obj, const char *end, const char *key, bool *out_val) {
    char pat[160];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(obj, pat);
    if (!p || (end && p >= end)) return false;
    p += strlen(pat);
    while (p < (end ? end : p + 64) && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (*p != ':') return false;
    p++;
    while (p < (end ? end : p + 64) && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (strncmp(p, "true", 4) == 0) { *out_val = true; return true; }
    if (strncmp(p, "false", 5) == 0) { *out_val = false; return true; }
    return false;
}

bool pkg_select_registry_version(const char *meta_json, const char *preferred_ver,
                                 char *out_ver, size_t cap, bool *out_any_yanked) {
    if (out_ver && cap > 0) out_ver[0] = '\0';
    if (out_any_yanked) *out_any_yanked = false;
    if (!meta_json || !out_ver || cap == 0) return false;
    const char *arr = strstr(meta_json, "\"versions\"");
    if (!arr) return false;
    const char *lb = strchr(arr, '[');
    if (!lb) return false;
    const char *p = lb + 1;
    int best_maj = -1, best_min = -1, best_pat = -1;
    while (*p && *p != ']') {
        if (*p != '{') { p++; continue; }
        const char *obj_start = p;
        int depth = 0;
        bool in_str = false;
        while (*p) {
            if (*p == '"' && (p == obj_start || p[-1] != '\\')) in_str = !in_str;
            else if (!in_str) {
                if (*p == '{') depth++;
                else if (*p == '}') {
                    depth--;
                    if (depth == 0) { p++; break; }
                }
            }
            p++;
        }
        const char *obj_end = p;
        size_t o_len = (size_t)(obj_end - obj_start);
        char *slice = (char *)ak_malloc(o_len + 1);
        memcpy(slice, obj_start, o_len);
        slice[o_len] = '\0';

        char ver[64] = "";
        bool yanked = false;
        pkg_json_find_str(slice, "version", ver, sizeof(ver));
        pkg_json_find_bool(slice, slice + o_len, "yanked", &yanked);
        free(slice);

        if (!ver[0] || !pkg_is_safe_rel_path(ver) || strchr(ver, '/') != NULL) continue;
        if (preferred_ver && preferred_ver[0] && !semver_satisfies(ver, preferred_ver)) continue;
        if (yanked) {
            if (out_any_yanked) *out_any_yanked = true;
            continue;
        }
        int ma = 0, mi = 0, pa = 0;
        if (parse_semver(ver, &ma, &mi, &pa)) {
            if (best_maj < 0 || cmp_semver(ma, mi, pa, best_maj, best_min, best_pat) > 0) {
                best_maj = ma; best_min = mi; best_pat = pa;
                snprintf(out_ver, cap, "%s", ver);
            }
        } else if (!out_ver[0]) {
            snprintf(out_ver, cap, "%s", ver);
        }
    }
    return out_ver[0] != '\0';
}

static bool install_from_source(const char *spec,
                                const char *explicit_path,
                                const char *repo_dir,
                                const char *registry_url,
                                const char *preferred_ver,
                                const char *expected_sha,
                                bool allow_unsigned,
                                const char *keys_dir_opt,
                                const char *sig_override,
                                char **out_name,
                                char **out_ver,
                                char **out_src,
                                char out_sha[65],
                                PkgSigInfo *out_sig) {
    const char *src_path = explicit_path ? explicit_path : spec;
    struct stat st;
    char found_buf[4096] = "";
    char dl_tmp_dir[256] = "";
    char dl_pkg_path[512] = "";
    char dl_sig_path[528] = "";

    if (out_sig) memset(out_sig, 0, sizeof(*out_sig));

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

    const char *reg = (registry_url && registry_url[0]) ? registry_url : getenv("AKSUM_REGISTRY");
    if (stat(src_path, &st) != 0 && reg && reg[0] && pkg_is_safe_rel_path(spec) && !strchr(spec, '/')) {
        char req_path[512];
        snprintf(req_path, sizeof(req_path), "/api/v1/packages/%s", spec);
        int status = 0;
        uint8_t *meta_body = NULL;
        size_t meta_len = 0;
        if (pkg_http_request("GET", reg, req_path, NULL, NULL, NULL, 0, &status, &meta_body, &meta_len) &&
            status == 200 && meta_body) {
            char chosen_ver[64] = "";
            bool saw_yanked = false;
            pkg_select_registry_version((const char *)meta_body, preferred_ver,
                                        chosen_ver, sizeof(chosen_ver), &saw_yanked);
            free(meta_body);
            if (!chosen_ver[0] && saw_yanked) {
                fprintf(stderr, "aksum pkg error: requested package '%s' version has been yanked\n", spec);
                return false;
            }
            if (chosen_ver[0]) {
                DiagList diags;
                diag_list_init(&diags);
                bool t_ok = toolchain_make_temp_dir(dl_tmp_dir, sizeof(dl_tmp_dir), &diags);
                diag_list_free(&diags);
                if (t_ok) {
                    char dl_qs[640], sig_qs[640];
                    snprintf(dl_qs, sizeof(dl_qs), "/api/v1/packages/%s/%s/download", spec, chosen_ver);
                    snprintf(sig_qs, sizeof(sig_qs), "/api/v1/packages/%s/%s/sig", spec, chosen_ver);
                    uint8_t *pkg_bytes = NULL, *sig_bytes = NULL;
                    size_t pkg_sz = 0, sig_sz = 0;
                    int st_dl = 0, st_sig = 0;
                    bool dl_ok = pkg_http_request("GET", reg, dl_qs, NULL, NULL, NULL, 0, &st_dl, &pkg_bytes, &pkg_sz) && st_dl == 200;
                    bool sig_ok = pkg_http_request("GET", reg, sig_qs, NULL, NULL, NULL, 0, &st_sig, &sig_bytes, &sig_sz) && st_sig == 200;
                    if (st_dl == 410) {
                        fprintf(stderr, "aksum pkg error: package '%s@%s' is yanked on registry\n", spec, chosen_ver);
                    }
                    if (dl_ok && pkg_bytes && pkg_sz > 0) {
                        snprintf(dl_pkg_path, sizeof(dl_pkg_path), "%s/%s-%s.akpkg", dl_tmp_dir, spec, chosen_ver);
                        snprintf(dl_sig_path, sizeof(dl_sig_path), "%s.sig", dl_pkg_path);
                        FILE *pf = fopen(dl_pkg_path, "wb");
                        if (pf) { fwrite(pkg_bytes, 1, pkg_sz, pf); fclose(pf); }
                        if (sig_ok && sig_bytes && sig_sz > 0) {
                            FILE *sf = fopen(dl_sig_path, "wb");
                            if (sf) { fwrite(sig_bytes, 1, sig_sz, sf); fclose(sf); }
                        }
                        src_path = dl_pkg_path;
                        if (!sig_override && sig_ok) sig_override = dl_sig_path;
                    }
                    free(pkg_bytes);
                    free(sig_bytes);
                }
            }
        } else {
            free(meta_body);
        }
    }

    if (stat(src_path, &st) != 0) {
        if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
        fprintf(stderr, "aksum pkg error: cannot find package '%s'\n", spec);
        return false;
    }

    char tmp_dir[256] = "";
    const char *inspect_dir = src_path;
    bool is_archive = S_ISREG(st.st_mode);
    if (is_archive) {
        if (!aksum_sha256_file_hex(src_path, out_sha)) {
            if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
            return false;
        }
        if (expected_sha && expected_sha[0] && strcmp(expected_sha, out_sha) != 0) {
            fprintf(stderr, "aksum pkg error: SHA-256 mismatch for '%s' (expected %s, got %s)\n",
                    src_path, expected_sha, out_sha);
            if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
            return false;
        }
        if (!allow_unsigned) {
            const char *kdir_env = getenv("AKSUM_PKG_KEYS_DIR");
            const char *kdir = (keys_dir_opt && keys_dir_opt[0]) ? keys_dir_opt
                               : ((kdir_env && kdir_env[0]) ? kdir_env : ".aksum/keys");
            PkgSigInfo sinfo;
            if (!verify_pkg_archive_sig(src_path, sig_override, NULL, kdir, false, &sinfo)) {
                fprintf(stderr, "aksum pkg security error: refusing untrusted/unsigned archive '%s'\n"
                                "  (sign archive, trust publisher key in '%s', or pass --allow-unsigned)\n",
                        src_path, kdir);
                if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
                return false;
            }
            if (out_sig) *out_sig = sinfo;
        }
        DiagList diags;
        diag_list_init(&diags);
        if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags)) {
            diag_list_free(&diags);
            if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
            return false;
        }
        diag_list_free(&diags);
        if (!extract_ustar_safe(src_path, tmp_dir)) {
            project_rm_rf(tmp_dir);
            if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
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
        if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
        return false;
    }
    char dst_dir[4096];
    snprintf(dst_dir, sizeof(dst_dir), ".aksum/pkgs/%s", *out_name);
    if (!pkg_ensure_safe_dest_path(".", dst_dir, false)) {
        if (is_archive) project_rm_rf(tmp_dir);
        if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
        return false;
    }
    project_rm_rf(dst_dir);
    bool ok = copy_dir_filtered(inspect_dir, dst_dir);
    if (is_archive) project_rm_rf(tmp_dir);
    if (dl_tmp_dir[0]) project_rm_rf(dl_tmp_dir);
    if (!ok) return false;

    if (out_sig) {
        dir_sha256_deterministic(dst_dir, out_sig->tree_sha256);
    }
    *out_src = ak_strdup((reg && dl_pkg_path[0]) ? reg : src_path);
    return true;
}

static int cmd_pkg_add(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg add <name_or_path> [--path <dir_or_akpkg>] [--repo <dir>] [--registry <url>] [--version <ver>] [--keys-dir <dir>] [--sig <sig_file>] [--allow-unsigned]\n");
        return 1;
    }
    const char *spec = argv[3];
    const char *explicit_path = NULL;
    const char *repo_dir = NULL;
    const char *registry_url = NULL;
    const char *pref_ver = NULL;
    const char *keys_dir = NULL;
    const char *sig_file = NULL;
    bool allow_unsigned = false;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) explicit_path = argv[++i];
        else if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo_dir = argv[++i];
        else if (strcmp(argv[i], "--registry") == 0 && i + 1 < argc) registry_url = argv[++i];
        else if (strcmp(argv[i], "--version") == 0 && i + 1 < argc) pref_ver = argv[++i];
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir = argv[++i];
        else if (strcmp(argv[i], "--sig") == 0 && i + 1 < argc) sig_file = argv[++i];
        else if (strcmp(argv[i], "--allow-unsigned") == 0) allow_unsigned = true;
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
    PkgSigInfo sinfo;
    if (!install_from_source(spec, explicit_path, repo_dir, registry_url, pref_ver,
                             NULL, allow_unsigned, keys_dir, sig_file,
                             &pname, &pver, &psrc, sha, &sinfo)) {
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    PkgLockEntry *prev_locks = NULL;
    size_t prev_lock_cnt = 0;
    read_lockfile("aksum.lock", &prev_locks, &prev_lock_cnt);

    manifest_set_dep(&m, pname, pver, psrc, sha);
    manifest_save("aksum.toml", &m, &diags);
    PkgSigInfo *sigs = (PkgSigInfo *)ak_calloc(m.dep_count > 0 ? m.dep_count : 1, sizeof(PkgSigInfo));
    preserve_lock_sigs(&m, prev_locks, prev_lock_cnt, pname, sigs);
    for (size_t i = 0; i < m.dep_count; i++) {
        if (strcmp(m.deps[i].name, pname) == 0) sigs[i] = sinfo;
    }
    write_lockfile_ex(&m, sigs);
    free(sigs);
    free(prev_locks);

    printf("Added package %s@%s (sha256: %.12s..., %s)\n",
           pname, pver, sha, sinfo.sig_verified ? "signed+trusted" : "unsigned-local");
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
    if (!pkg_is_safe_rel_path(name) || strchr(name, '/') != NULL) {
        fprintf(stderr, "aksum pkg security error: unsafe package name '%s' rejected\n", name);
        return 1;
    }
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

    PkgLockEntry *prev_locks = NULL;
    size_t prev_lock_cnt = 0;
    read_lockfile("aksum.lock", &prev_locks, &prev_lock_cnt);
    PkgSigInfo *sigs = (PkgSigInfo *)ak_calloc(m.dep_count > 0 ? m.dep_count : 1, sizeof(PkgSigInfo));
    preserve_lock_sigs(&m, prev_locks, prev_lock_cnt, NULL, sigs);

    manifest_save("aksum.toml", &m, &diags);
    write_lockfile_ex(&m, sigs);
    free(sigs);
    free(prev_locks);

    char pkg_dir[4096];
    snprintf(pkg_dir, sizeof(pkg_dir), ".aksum/pkgs/%s", name);
    if (pkg_ensure_safe_dest_path(".", pkg_dir, false)) {
        project_rm_rf(pkg_dir);
    }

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

static bool resolve_install_dep_rec(const AksumDep *d,
                                    bool is_direct,
                                    bool is_update,
                                    bool offline,
                                    bool allow_unsigned,
                                    const char *repo_dir,
                                    const char *registry_url,
                                    const char *keys_dir,
                                    const PkgLockEntry *lock_entries,
                                    size_t lock_cnt,
                                    AksumManifest *root_manifest,
                                    ResolvedDepList *resolved,
                                    const char **ancestors,
                                    size_t depth) {
    if (!d || !d->name || !d->name[0]) return false;
    if (!pkg_is_safe_rel_path(d->name) || strchr(d->name, '/') != NULL) {
        fprintf(stderr, "aksum pkg security error: unsafe dependency name '%s'\n", d->name);
        return false;
    }
    for (size_t a = 0; a < depth; a++) {
        if (strcmp(ancestors[a], d->name) == 0) {
            fprintf(stderr, "aksum pkg error: dependency cycle detected involving '%s'\n", d->name);
            return false;
        }
    }
    if (depth >= 32) {
        fprintf(stderr, "aksum pkg error: dependency depth limit exceeded at '%s'\n", d->name);
        return false;
    }

    ResolvedDep *existing = resolved_dep_find(resolved, d->name);
    if (existing) {
        if (is_direct) existing->transitive = false;
        if (d->version && !semver_satisfies(existing->version, d->version)) {
            fprintf(stderr, "aksum pkg error: version conflict for '%s': %s does not satisfy '%s'\n",
                    d->name, existing->version, d->version);
            return false;
        }
        if (d->sha256 && d->sha256[0] && existing->sha256[0] && strcmp(d->sha256, existing->sha256) != 0) {
            fprintf(stderr, "aksum pkg error: sha256 conflict for '%s'\n", d->name);
            return false;
        }
        if (is_direct && root_manifest) {
            manifest_set_dep(root_manifest, existing->name, existing->version,
                             existing->source ? existing->source : d->path, existing->sha256);
        }
        return true;
    }

    const char *locked_sha = NULL;
    const PkgLockEntry *lck = NULL;
    if (!is_update && lock_entries) {
        for (size_t li = 0; li < lock_cnt; li++) {
            if (strcmp(lock_entries[li].name, d->name) == 0) {
                lck = &lock_entries[li];
                if (lock_entries[li].sha256[0]) locked_sha = lock_entries[li].sha256;
                if (d->sha256 && d->sha256[0] && locked_sha && strcmp(d->sha256, locked_sha) != 0) {
                    fprintf(stderr, "aksum pkg lockfile error: '%s' manifest sha256 disagrees with aksum.lock\n", d->name);
                    return false;
                }
                break;
            }
        }
    }

    PkgSigInfo sig;
    memset(&sig, 0, sizeof(sig));
    char *pname = NULL, *pver = NULL, *psrc = NULL;
    char sha[65] = "";
    bool used_offline = false;

    if (offline && !repo_dir) {
        char local_pkg[4096], local_toml[4160];
        snprintf(local_pkg, sizeof(local_pkg), ".aksum/pkgs/%s", d->name);
        snprintf(local_toml, sizeof(local_toml), "%s/aksum.toml", local_pkg);
        struct stat st;
        if (lstat(local_pkg, &st) == 0) {
            if (!S_ISDIR(st.st_mode)) {
                fprintf(stderr, "aksum pkg security error: offline cached package '%s' is a symlink or non-directory\n", d->name);
                return false;
            }
            char cur_tree[65] = "";
            if (!dir_sha256_deterministic(local_pkg, cur_tree)) {
                fprintf(stderr, "aksum pkg security error: failed to hash offline cached package '%s'\n", d->name);
                return false;
            }
            if (lck) {
                if (lck->tree_sha256[0]) {
                    if (strcmp(cur_tree, lck->tree_sha256) != 0) {
                        fprintf(stderr, "aksum pkg security error: offline cached package '%s' tampered (tree sha256 mismatch)\n", d->name);
                        return false;
                    }
                    snprintf(sig.tree_sha256, sizeof(sig.tree_sha256), "%s", lck->tree_sha256);
                } else {
                    snprintf(sig.tree_sha256, sizeof(sig.tree_sha256), "%s", cur_tree);
                }
                if (lck->sig_verified) {
                    const char *kdir = default_keys_dir(keys_dir);
                    if (lookup_key_trust_status(kdir, lck->signer_fp, lck->signer_key) < 0) {
                        fprintf(stderr, "aksum pkg security error: signer key '%s' for cached '%s' has been revoked\n",
                                lck->signer_key, d->name);
                        return false;
                    }
                    sig.sig_verified = true;
                    snprintf(sig.alg, sizeof(sig.alg), "%s", lck->sig_alg[0] ? lck->sig_alg : "ed25519");
                    snprintf(sig.key_id, sizeof(sig.key_id), "%s", lck->signer_key);
                    snprintf(sig.fp, sizeof(sig.fp), "%s", lck->signer_fp);
                }
                if (lck->sha256[0]) snprintf(sha, sizeof(sha), "%s", lck->sha256);
            } else {
                snprintf(sig.tree_sha256, sizeof(sig.tree_sha256), "%s", cur_tree);
            }
            AksumManifest pm;
            if (lstat(local_toml, &st) == 0 && S_ISREG(st.st_mode) && manifest_load(local_toml, &pm, NULL)) {
                pname = ak_strdup(pm.name ? pm.name : d->name);
                pver = ak_strdup(pm.version ? pm.version : (d->version ? d->version : "0.1.0"));
                manifest_free(&pm);
            } else {
                pname = ak_strdup(d->name);
                pver = ak_strdup(d->version ? d->version : "0.1.0");
            }
            psrc = lck && lck->source[0] ? ak_strdup(lck->source) : (d->path ? ak_strdup(d->path) : NULL);
            if (!sha[0]) snprintf(sha, sizeof(sha), "%s", cur_tree);
            printf("  Verified cached offline package %s@%s\n", pname, pver);
            used_offline = true;
        } else if (!d->path || !d->path[0] || strncmp(d->path, "http://", 7) == 0) {
            fprintf(stderr, "aksum pkg error: offline install requested but cached package '%s' is missing\n", d->name);
            return false;
        }
    }

    if (!used_offline) {
        const char *eff_path = d->path;
        const char *eff_reg = offline ? NULL : registry_url;
        if (eff_path && strncmp(eff_path, "http://", 7) == 0) {
            if (!offline && !eff_reg) eff_reg = eff_path;
            eff_path = NULL;
        }
        const char *expected = is_update ? NULL : (locked_sha ? locked_sha : d->sha256);
        if (!install_from_source(d->name, eff_path, repo_dir, eff_reg, d->version, expected,
                                 allow_unsigned, keys_dir, NULL, &pname, &pver, &psrc, sha, &sig)) {
            return false;
        }
        if (d->version && !semver_satisfies(pver, d->version)) {
            fprintf(stderr, "aksum pkg error: '%s' version %s does not satisfy constraint '%s'\n",
                    pname, pver, d->version);
            free(pname); free(pver); free(psrc);
            return false;
        }
        if (is_direct && root_manifest) {
            manifest_set_dep(root_manifest, pname, pver, psrc, sha);
        }
        printf("  %s %s@%s%s (verified %.12s...)\n",
               is_update ? "Updated" : "Installed", pname, pver,
               is_direct ? "" : " [transitive]", sha);
    }

    resolved_dep_add(resolved, pname, pver, psrc, sha, &sig, !is_direct);

    char sub_toml[4160];
    snprintf(sub_toml, sizeof(sub_toml), ".aksum/pkgs/%s/aksum.toml", pname);
    struct stat st;
    bool sub_ok = true;
    if (stat(sub_toml, &st) == 0) {
        AksumManifest sub_m;
        if (manifest_load(sub_toml, &sub_m, NULL)) {
            ancestors[depth] = pname;
            for (size_t si = 0; si < sub_m.dep_count; si++) {
                if (!resolve_install_dep_rec(&sub_m.deps[si], false, is_update, offline, allow_unsigned,
                                             repo_dir, registry_url, keys_dir, lock_entries, lock_cnt,
                                             root_manifest, resolved, ancestors, depth + 1)) {
                    sub_ok = false;
                    break;
                }
            }
            manifest_free(&sub_m);
        }
    }

    free(pname);
    free(pver);
    free(psrc);
    return sub_ok;
}

static int cmd_pkg_install_or_update(bool is_update, int argc, char **argv) {
    const char *repo_dir = NULL;
    const char *registry_url = NULL;
    const char *keys_dir = NULL;
    bool offline = false;
    bool allow_unsigned = false;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo_dir = argv[++i];
        else if (strcmp(argv[i], "--registry") == 0 && i + 1 < argc) registry_url = argv[++i];
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir = argv[++i];
        else if (strcmp(argv[i], "--offline") == 0) offline = true;
        else if (strcmp(argv[i], "--allow-unsigned") == 0) allow_unsigned = true;
    }
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    PkgLockEntry *lock_entries = NULL;
    size_t lock_cnt = 0;
    if (!is_update) {
        read_lockfile("aksum.lock", &lock_entries, &lock_cnt);
    }

    ResolvedDepList resolved = {0};
    const char *ancestors[32];
    ancestors[0] = m.name ? m.name : "";
    bool ok = true;
    for (size_t i = 0; i < m.dep_count; i++) {
        AksumDep dep_copy = m.deps[i];
        dep_copy.name = m.deps[i].name ? ak_strdup(m.deps[i].name) : NULL;
        dep_copy.version = m.deps[i].version ? ak_strdup(m.deps[i].version) : NULL;
        dep_copy.path = m.deps[i].path ? ak_strdup(m.deps[i].path) : NULL;
        dep_copy.sha256 = m.deps[i].sha256 ? ak_strdup(m.deps[i].sha256) : NULL;
        bool rok = resolve_install_dep_rec(&dep_copy, true, is_update, offline, allow_unsigned,
                                           repo_dir, registry_url, keys_dir, lock_entries, lock_cnt,
                                           &m, &resolved, ancestors, 1);
        free(dep_copy.name);
        free(dep_copy.version);
        free(dep_copy.path);
        free(dep_copy.sha256);
        if (!rok) {
            ok = false;
            break;
        }
    }

    if (ok) {
        manifest_save("aksum.toml", &m, &diags);
        write_lockfile_resolved(&resolved);
    }
    resolved_dep_list_free(&resolved);
    free(lock_entries);
    manifest_free(&m);
    diag_list_free(&diags);
    return ok ? 0 : 1;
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
        bool inst = (lstat(dst, &st) == 0 && S_ISDIR(st.st_mode));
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
    if (!pkg_is_safe_rel_path(name) || strchr(name, '/') != NULL) {
        fprintf(stderr, "aksum pkg info: unsafe package name '%s'\n", name ? name : "");
        return 1;
    }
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
    printf("Library    : %s\n", pm.lib_entry ? pm.lib_entry : "src/lib.ኣክ");
    printf("License    : %s\n", pm.license ? pm.license : "MIT");
    printf("Description: %s\n", pm.description ? pm.description : "");
    printf("SHA-256    : %s\n", sha);
    manifest_free(&pm);
    return 0;
}

static int cmd_pkg_publish(int argc, char **argv) {
    const char *repo_dir = getenv("AKSUM_PKG_REPO");
    if (!repo_dir || !repo_dir[0]) repo_dir = ".aksum/repo";
    const char *registry_url = getenv("AKSUM_REGISTRY");
    const char *key_file = NULL;
    const char *keys_dir_arg = NULL;
    const char *token = getenv("AKSUM_REGISTRY_TOKEN");
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo_dir = argv[++i];
        else if (strcmp(argv[i], "--registry") == 0 && i + 1 < argc) registry_url = argv[++i];
        else if (strcmp(argv[i], "--key") == 0 && i + 1 < argc) key_file = argv[++i];
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
        else if (strcmp(argv[i], "--token") == 0 && i + 1 < argc) token = argv[++i];
    }
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    if (registry_url && registry_url[0]) {
        const char *kdir = default_keys_dir(keys_dir_arg);
        char default_key[4096];
        if (!key_file) {
            snprintf(default_key, sizeof(default_key), "%s/default.key", kdir);
            key_file = default_key;
        }
        char tmp_dir[256] = "";
        if (!toolchain_make_temp_dir(tmp_dir, sizeof(tmp_dir), &diags)) {
            manifest_free(&m);
            diag_list_free(&diags);
            return 1;
        }
        PkgFileList fl = {0};
        collect_dir_entries(".", "", &fl);
        char arch_path[512], sig_path[528];
        snprintf(arch_path, sizeof(arch_path), "%s/%s-%s.akpkg", tmp_dir, m.name, m.version);
        snprintf(sig_path, sizeof(sig_path), "%s.sig", arch_path);
        bool ok = write_ustar_archive(arch_path, &fl);
        pkg_file_list_free(&fl);
        if (ok) {
            char *sign_argv[] = {"aksum", "pkg", "sign", arch_path, "--key", (char *)key_file, "--sig", sig_path, "--keys-dir", (char *)kdir, NULL};
            ok = (cmd_pkg_sign(10, sign_argv) == 0);
        }
        uint8_t *arch_buf = NULL, *sig_buf = NULL, *pub_buf = NULL;
        size_t arch_sz = 0, sig_sz = 0, pub_sz = 0;
        char sha[65] = "";
        char pub_path[4096];
        snprintf(pub_path, sizeof(pub_path), "%s", key_file);
        size_t kplen = strlen(pub_path);
        if (kplen > 4 && strcmp(pub_path + kplen - 4, ".key") == 0) {
            snprintf(pub_path + kplen - 4, 5, ".pub");
        }
        if (ok && aksum_sha256_file_hex(arch_path, sha) &&
            read_whole_file(arch_path, &arch_buf, &arch_sz) &&
            read_whole_file(sig_path, &sig_buf, &sig_sz) &&
            read_whole_file(pub_path, &pub_buf, &pub_sz)) {
            char *b64 = pkg_base64_encode(arch_buf, arch_sz);
            char *sig_s = (char *)ak_malloc(sig_sz + 1);
            memcpy(sig_s, sig_buf, sig_sz); sig_s[sig_sz] = '\0';
            char *pub_s = (char *)ak_malloc(pub_sz + 1);
            memcpy(pub_s, pub_buf, pub_sz); pub_s[pub_sz] = '\0';

            char *en = pkg_json_escape_dup(m.name);
            char *ev = pkg_json_escape_dup(m.version);
            char *ed = pkg_json_escape_dup(m.description ? m.description : "");
            char *el = pkg_json_escape_dup(m.license ? m.license : "MIT");
            char *es = pkg_json_escape_dup(sig_s);
            char *ep = pkg_json_escape_dup(pub_s);

            size_t jcap = strlen(b64) + strlen(es) + strlen(ep) + 1024;
            char *jbody = (char *)ak_malloc(jcap);
            int jlen = snprintf(jbody, jcap,
                                "{\"name\":\"%s\",\"version\":\"%s\",\"description\":\"%s\","
                                "\"license\":\"%s\",\"sha256\":\"%s\","
                                "\"archiveBase64\":\"%s\",\"sigText\":\"%s\",\"pubText\":\"%s\"}",
                                en, ev, ed, el, sha, b64, es, ep);
            int status = 0;
            uint8_t *resp = NULL;
            size_t rlen = 0;
            bool hok = pkg_http_request("POST", registry_url, "/api/v1/packages/publish",
                                        "application/json", token,
                                        (const uint8_t *)jbody, (size_t)jlen,
                                        &status, &resp, &rlen);
            if (hok && (status == 200 || status == 201)) {
                printf("Published %s@%s to %s (sha256: %.16s...)\n", m.name, m.version, registry_url, sha);
            } else {
                fprintf(stderr, "aksum pkg publish failed (HTTP %d): %s\n", status, resp ? (const char *)resp : "network error");
                ok = false;
            }
            free(resp);
            free(jbody);
            free(en); free(ev); free(ed); free(el); free(es); free(ep);
            free(b64); free(sig_s); free(pub_s);
        } else {
            ok = false;
        }
        free(arch_buf); free(sig_buf); free(pub_buf);
        project_rm_rf(tmp_dir);
        manifest_free(&m);
        diag_list_free(&diags);
        return ok ? 0 : 1;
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

static int cmd_pkg_search(int argc, char **argv) {
    const char *query = "";
    const char *registry_url = getenv("AKSUM_REGISTRY");
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--registry") == 0 && i + 1 < argc) registry_url = argv[++i];
        else if (argv[i][0] != '-') query = argv[i];
    }
    if (!registry_url || !registry_url[0]) {
        fprintf(stderr, "Usage: aksum pkg search [query] --registry <url>\n");
        return 1;
    }
    char qenc[256] = "";
    url_encode_query(query, qenc, sizeof(qenc));
    char qs[384];
    snprintf(qs, sizeof(qs), "/api/v1/packages?q=%s", qenc);
    int status = 0;
    uint8_t *body = NULL;
    size_t blen = 0;
    if (!pkg_http_request("GET", registry_url, qs, NULL, NULL, NULL, 0, &status, &body, &blen) || status != 200 || !body) {
        free(body);
        fprintf(stderr, "aksum pkg search failed (HTTP %d)\n", status);
        return 1;
    }
    const char *p = (const char *)body;
    int shown = 0;
    while ((p = strstr(p, "{\"name\"")) != NULL) {
        char name[128] = "", ver[64] = "", sha[65] = "";
        pkg_json_find_str(p, "name", name, sizeof(name));
        pkg_json_find_str(p, "version", ver, sizeof(ver));
        pkg_json_find_str(p, "sha256", sha, sizeof(sha));
        printf("%s@%s (sha256: %.12s...)\n", name, ver, sha);
        shown++;
        p += 7;
    }
    if (shown == 0) printf("No packages matching '%s'\n", query);
    free(body);
    return 0;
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

typedef struct {
    char alg[32];
    char key_id[128];
    char fp[65];
    uint8_t priv[32];
    uint8_t pub[32];
    bool has_priv;
    bool has_pub;
} PkgKeyData;

static bool load_pkg_key_data(const char *key_path, PkgKeyData *out) {
    FILE *f = fopen(key_path, "rb");
    if (!f) return false;
    memset(out, 0, sizeof(*out));
    char priv_hex[128] = "", pub_hex[128] = "", sec_hex[128] = "";
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        if (strcmp(line, "alg") == 0) snprintf(out->alg, sizeof(out->alg), "%s", eq + 1);
        else if (strcmp(line, "key_id") == 0) snprintf(out->key_id, sizeof(out->key_id), "%s", eq + 1);
        else if (strcmp(line, "fingerprint") == 0) snprintf(out->fp, sizeof(out->fp), "%s", eq + 1);
        else if (strcmp(line, "priv_hex") == 0) snprintf(priv_hex, sizeof(priv_hex), "%s", eq + 1);
        else if (strcmp(line, "pub_hex") == 0) snprintf(pub_hex, sizeof(pub_hex), "%s", eq + 1);
        else if (strcmp(line, "secret_hex") == 0) snprintf(sec_hex, sizeof(sec_hex), "%s", eq + 1);
    }
    fclose(f);
    if (!out->key_id[0] || strlen(out->fp) != 64) return false;
    if (!out->alg[0]) {
        if (pub_hex[0] || priv_hex[0]) snprintf(out->alg, sizeof(out->alg), "ed25519");
        else snprintf(out->alg, sizeof(out->alg), "hmac-sha256");
    }
    if (priv_hex[0]) {
        if (!hex_to_bytes(priv_hex, out->priv, 32)) return false;
        out->has_priv = true;
    } else if (sec_hex[0]) {
        if (!hex_to_bytes(sec_hex, out->priv, 32)) return false;
        out->has_priv = true;
    }
    if (pub_hex[0]) {
        if (!hex_to_bytes(pub_hex, out->pub, 32)) return false;
        out->has_pub = true;
        char calc_fp[65] = "";
        aksum_sha256_hex(out->pub, 32, calc_fp);
        if (!const_time_hex_eq(calc_fp, out->fp)) return false;
    }
    return out->has_priv || out->has_pub;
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

    if (!pkg_crypto_init()) {
        fprintf(stderr, "aksum pkg keygen: OpenSSL libcrypto.so.3 unavailable for Ed25519\n");
        return 1;
    }

    AkEvpPkeyCtx *kctx = g_pkg_crypto.EVP_PKEY_CTX_new_from_name(NULL, "ED25519", NULL);
    AkEvpPkey *pkey = NULL;
    if (!kctx || g_pkg_crypto.EVP_PKEY_keygen_init(kctx) <= 0 ||
        g_pkg_crypto.EVP_PKEY_keygen(kctx, &pkey) <= 0 || !pkey) {
        if (kctx) g_pkg_crypto.EVP_PKEY_CTX_free(kctx);
        fprintf(stderr, "aksum pkg keygen: Ed25519 key generation failed\n");
        return 1;
    }
    g_pkg_crypto.EVP_PKEY_CTX_free(kctx);

    uint8_t priv[32], pub[32];
    size_t priv_len = 32, pub_len = 32;
    if (g_pkg_crypto.EVP_PKEY_get_raw_private_key(pkey, priv, &priv_len) <= 0 || priv_len != 32 ||
        g_pkg_crypto.EVP_PKEY_get_raw_public_key(pkey, pub, &pub_len) <= 0 || pub_len != 32) {
        g_pkg_crypto.EVP_PKEY_free(pkey);
        fprintf(stderr, "aksum pkg keygen: failed to extract raw Ed25519 key bytes\n");
        return 1;
    }
    g_pkg_crypto.EVP_PKEY_free(pkey);

    char fp[65] = "", priv_hex[65] = "", pub_hex[65] = "";
    aksum_sha256_hex(pub, 32, fp);
    bytes_to_hex(priv, 32, priv_hex);
    bytes_to_hex(pub, 32, pub_hex);

    char key_path[4096], pub_path[4096];
    snprintf(key_path, sizeof(key_path), "%s/%s.key", kdir, key_id);
    snprintf(pub_path, sizeof(pub_path), "%s/%s.pub", kdir, key_id);

    FILE *kf = fopen(key_path, "wb");
    if (!kf) { fprintf(stderr, "aksum pkg keygen: cannot write '%s'\n", key_path); return 1; }
    fprintf(kf, "alg=ed25519\nkey_id=%s\nfingerprint=%s\npriv_hex=%s\npub_hex=%s\n",
            key_id, fp, priv_hex, pub_hex);
    fclose(kf);
    chmod(key_path, 0600);

    FILE *pf = fopen(pub_path, "wb");
    if (!pf) { fprintf(stderr, "aksum pkg keygen: cannot write '%s'\n", pub_path); return 1; }
    fprintf(pf, "alg=ed25519\nkey_id=%s\nfingerprint=%s\npub_hex=%s\n",
            key_id, fp, pub_hex);
    fclose(pf);
    chmod(pub_path, 0644);

    if (!update_key_trust_db(kdir, fp, key_id, "trusted")) return 1;
    printf("Generated signing key '%s' (Ed25519)\n  key_file   : %s\n  pub_file   : %s\n  fingerprint: %s\n",
           key_id, key_path, pub_path, fp);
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

    PkgKeyData kd;
    if (!load_pkg_key_data(key_file, &kd) || !kd.has_priv) {
        fprintf(stderr, "aksum pkg sign: cannot load private signing key '%s'\n", key_file);
        return 1;
    }
    if (lookup_key_trust_status(kdir, kd.fp, kd.key_id) < 0) {
        fprintf(stderr, "aksum pkg sign: key '%s' is revoked\n", kd.key_id);
        return 1;
    }

    char pkg_sha[65] = "";
    if (!aksum_sha256_file_hex(pkg_path, pkg_sha)) {
        fprintf(stderr, "aksum pkg sign: cannot read package '%s'\n", pkg_path);
        return 1;
    }

    FILE *sf = fopen(sig_file, "wb");
    if (!sf) {
        fprintf(stderr, "aksum pkg sign: cannot write signature '%s'\n", sig_file);
        return 1;
    }

    if (strcmp(kd.alg, "ed25519") == 0) {
        if (!pkg_crypto_init()) {
            fclose(sf);
            fprintf(stderr, "aksum pkg sign: OpenSSL libcrypto.so.3 unavailable\n");
            return 1;
        }
        AkEvpPkey *pkey = g_pkg_crypto.EVP_PKEY_new_raw_private_key(AK_EVP_PKEY_ED25519, NULL, kd.priv, 32);
        AkEvpMdCtx *mctx = g_pkg_crypto.EVP_MD_CTX_new();
        uint8_t sig[64];
        size_t sig_len = sizeof(sig);
        bool ok = pkey && mctx &&
                  g_pkg_crypto.EVP_DigestSignInit(mctx, NULL, NULL, NULL, pkey) == 1 &&
                  g_pkg_crypto.EVP_DigestSign(mctx, sig, &sig_len, (const uint8_t *)pkg_sha, 64) == 1 &&
                  sig_len == 64;
        if (mctx) g_pkg_crypto.EVP_MD_CTX_free(mctx);
        if (pkey) g_pkg_crypto.EVP_PKEY_free(pkey);
        if (!ok) {
            fclose(sf);
            fprintf(stderr, "aksum pkg sign: Ed25519 signature failure\n");
            return 1;
        }
        char pub_hex[65] = "", sig_hex[129] = "";
        bytes_to_hex(kd.pub, 32, pub_hex);
        bytes_to_hex(sig, 64, sig_hex);
        fprintf(sf, "sig_v=2\nalg=ed25519\nkey_id=%s\nfingerprint=%s\npub_hex=%s\nsha256=%s\nsig_hex=%s\n",
                kd.key_id, kd.fp, pub_hex, pkg_sha, sig_hex);
    } else {
        uint8_t mac[32];
        pkg_hmac_sha256(kd.priv, 32, (const uint8_t *)pkg_sha, 64, mac);
        char mac_hex[65] = "";
        bytes_to_hex(mac, 32, mac_hex);
        fprintf(sf, "sig_v=1\nalg=hmac-sha256\nkey_id=%s\nfingerprint=%s\nsha256=%s\nhmac_sha256=%s\n",
                kd.key_id, kd.fp, pkg_sha, mac_hex);
    }
    fclose(sf);
    printf("Signed %s -> %s (alg=%s, key=%s, fp=%.12s...)\n", pkg_path, sig_file, kd.alg, kd.key_id, kd.fp);
    return 0;
}

static bool verify_pkg_archive_sig(const char *pkg_path, const char *sig_file,
                                   const char *key_file, const char *kdir,
                                   bool print_ok, PkgSigInfo *out_info) {
    char default_sig[4096];
    if (!sig_file) {
        snprintf(default_sig, sizeof(default_sig), "%s.sig", pkg_path);
        sig_file = default_sig;
    }

    FILE *sf = fopen(sig_file, "rb");
    if (!sf) {
        fprintf(stderr, "aksum pkg verify: missing signature '%s'\n", sig_file);
        return false;
    }
    char alg[64] = "", key_id[128] = "", fp[65] = "", sig_sha[65] = "", sig_mac[65] = "";
    char sig_hex[160] = "", sig_pub_hex[80] = "";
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
        else if (strcmp(line, "sig_hex") == 0) snprintf(sig_hex, sizeof(sig_hex), "%s", eq + 1);
        else if (strcmp(line, "pub_hex") == 0) snprintf(sig_pub_hex, sizeof(sig_pub_hex), "%s", eq + 1);
    }
    fclose(sf);

    bool is_ed = (strcmp(alg, "ed25519") == 0);
    bool is_hmac = (strcmp(alg, "hmac-sha256") == 0);
    if ((!is_ed && !is_hmac) || !key_id[0] || strlen(fp) != 64 || strlen(sig_sha) != 64 ||
        (is_ed && strlen(sig_hex) != 128) || (is_hmac && strlen(sig_mac) != 64)) {
        fprintf(stderr, "aksum pkg verify: malformed signature '%s'\n", sig_file);
        return false;
    }

    int trust = lookup_key_trust_status(kdir, fp, key_id);
    if (trust < 0) {
        fprintf(stderr, "aksum pkg verify FAIL: key '%s' (%.12s...) has been REVOKED\n", key_id, fp);
        return false;
    }
    if (trust == 0) {
        fprintf(stderr, "aksum pkg verify FAIL: key '%s' (%.12s...) is not in trusted store\n", key_id, fp);
        return false;
    }

    char resolved_key[4096];
    if (!key_file) {
        if (!pkg_is_safe_rel_path(key_id) || strchr(key_id, '/')) return false;
        if (is_ed) {
            snprintf(resolved_key, sizeof(resolved_key), "%s/%s.pub", kdir, key_id);
            struct stat kst;
            if (stat(resolved_key, &kst) != 0) {
                snprintf(resolved_key, sizeof(resolved_key), "%s/%s.key", kdir, key_id);
            }
        } else {
            snprintf(resolved_key, sizeof(resolved_key), "%s/%s.key", kdir, key_id);
        }
        key_file = resolved_key;
    }

    PkgKeyData kd;
    if (!load_pkg_key_data(key_file, &kd)) {
        fprintf(stderr, "aksum pkg verify FAIL: cannot load key '%s'\n", key_file);
        return false;
    }
    if (!const_time_hex_eq(kd.fp, fp)) {
        fprintf(stderr, "aksum pkg verify FAIL: key fingerprint mismatch\n");
        return false;
    }

    char actual_sha[65] = "";
    if (!aksum_sha256_file_hex(pkg_path, actual_sha) || !const_time_hex_eq(actual_sha, sig_sha)) {
        fprintf(stderr, "aksum pkg verify FAIL: package digest mismatch\n");
        return false;
    }

    if (is_ed) {
        if (!kd.has_pub) {
            fprintf(stderr, "aksum pkg verify FAIL: key '%s' lacks Ed25519 public key\n", key_file);
            return false;
        }
        if (sig_pub_hex[0]) {
            char loaded_pub_hex[65] = "";
            bytes_to_hex(kd.pub, 32, loaded_pub_hex);
            if (!const_time_hex_eq(loaded_pub_hex, sig_pub_hex)) {
                fprintf(stderr, "aksum pkg verify FAIL: public key mismatch vs signature\n");
                return false;
            }
        }
        uint8_t sig_bytes[64];
        if (!hex_to_bytes(sig_hex, sig_bytes, 64)) return false;
        if (!pkg_crypto_init()) {
            fprintf(stderr, "aksum pkg verify FAIL: OpenSSL libcrypto.so.3 unavailable\n");
            return false;
        }
        AkEvpPkey *pub_pkey = g_pkg_crypto.EVP_PKEY_new_raw_public_key(AK_EVP_PKEY_ED25519, NULL, kd.pub, 32);
        AkEvpMdCtx *mctx = g_pkg_crypto.EVP_MD_CTX_new();
        int vr = 0;
        if (pub_pkey && mctx && g_pkg_crypto.EVP_DigestVerifyInit(mctx, NULL, NULL, NULL, pub_pkey) == 1) {
            vr = g_pkg_crypto.EVP_DigestVerify(mctx, sig_bytes, 64, (const uint8_t *)actual_sha, 64);
        }
        if (mctx) g_pkg_crypto.EVP_MD_CTX_free(mctx);
        if (pub_pkey) g_pkg_crypto.EVP_PKEY_free(pub_pkey);
        if (vr != 1) {
            fprintf(stderr, "aksum pkg verify FAIL: invalid Ed25519 signature\n");
            return false;
        }
    } else {
        if (!kd.has_priv) return false;
        uint8_t mac[32];
        pkg_hmac_sha256(kd.priv, 32, (const uint8_t *)actual_sha, 64, mac);
        char actual_mac[65] = "";
        bytes_to_hex(mac, 32, actual_mac);
        if (!const_time_hex_eq(actual_mac, sig_mac)) {
            fprintf(stderr, "aksum pkg verify FAIL: invalid HMAC signature\n");
            return false;
        }
    }

    if (out_info) {
        memset(out_info, 0, sizeof(*out_info));
        snprintf(out_info->alg, sizeof(out_info->alg), "%.31s", alg);
        snprintf(out_info->key_id, sizeof(out_info->key_id), "%s", key_id);
        snprintf(out_info->fp, sizeof(out_info->fp), "%s", fp);
        out_info->sig_verified = true;
    }
    if (print_ok) {
        printf("Verified signature OK: %s (alg=%s, key=%s, fp=%.12s...)\n", pkg_path, alg, key_id, fp);
    }
    return true;
}

static int cmd_pkg_verify(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg verify <file.akpkg> [--sig <sig_file>] [--key <key_or_pub_file>] [--keys-dir <dir>]\n");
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
    return verify_pkg_archive_sig(pkg_path, sig_file, key_file, kdir, true, NULL) ? 0 : 1;
}

static int cmd_pkg_trust_or_revoke(bool is_revoke, int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: aksum pkg %s <key_or_pub_or_id_or_fingerprint> [--keys-dir <dir>]\n",
                is_revoke ? "revoke" : "trust");
        return 1;
    }
    const char *spec = argv[3];
    const char *keys_dir_arg = NULL;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
    }
    const char *kdir = default_keys_dir(keys_dir_arg);

    PkgKeyData kd;
    if (load_pkg_key_data(spec, &kd)) {
        if (!update_key_trust_db(kdir, kd.fp, kd.key_id, is_revoke ? "revoked" : "trusted")) return 1;
        if (!is_revoke && kd.has_pub) {
            char dst_pub[4096];
            snprintf(dst_pub, sizeof(dst_pub), "%s/%s.pub", kdir, kd.key_id);
            struct stat pst;
            if (stat(dst_pub, &pst) != 0) {
                FILE *pf = fopen(dst_pub, "wb");
                if (pf) {
                    char pub_hex[65] = "";
                    bytes_to_hex(kd.pub, 32, pub_hex);
                    fprintf(pf, "alg=ed25519\nkey_id=%s\nfingerprint=%s\npub_hex=%s\n",
                            kd.key_id, kd.fp, pub_hex);
                    fclose(pf);
                }
            }
        }
        printf("%s key '%s' (fp=%.12s...)\n", is_revoke ? "Revoked" : "Trusted", kd.key_id, kd.fp);
        return 0;
    }

    char candidate_key[4096];
    if (pkg_is_safe_rel_path(spec) && !strchr(spec, '/')) {
        snprintf(candidate_key, sizeof(candidate_key), "%s/%s.pub", kdir, spec);
        if (!load_pkg_key_data(candidate_key, &kd)) {
            snprintf(candidate_key, sizeof(candidate_key), "%s/%s.key", kdir, spec);
            if (!load_pkg_key_data(candidate_key, &kd)) kd.key_id[0] = '\0';
        }
        if (kd.key_id[0]) {
            if (!update_key_trust_db(kdir, kd.fp, kd.key_id, is_revoke ? "revoked" : "trusted")) return 1;
            printf("%s key '%s' (fp=%.12s...)\n", is_revoke ? "Revoked" : "Trusted", kd.key_id, kd.fp);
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
    const char *keys_dir_arg = NULL;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) json_mode = true;
        else if (strcmp(argv[i], "--keys-dir") == 0 && i + 1 < argc) keys_dir_arg = argv[++i];
    }
    const char *kdir = default_keys_dir(keys_dir_arg);
    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }
    PkgLockEntry *lock_entries = NULL;
    size_t lock_cnt = 0;
    read_lockfile("aksum.lock", &lock_entries, &lock_cnt);

    typedef struct {
        const char *name;
        const char *ver_req;
        const char *path;
        const char *sha256;
        const PkgLockEntry *lck;
        bool transitive;
    } AuditItem;

    size_t audit_cap = m.dep_count + lock_cnt + 1;
    AuditItem *items = (AuditItem *)ak_calloc(audit_cap, sizeof(AuditItem));
    size_t audit_cnt = 0;

    for (size_t i = 0; i < m.dep_count; i++) {
        const AksumDep *d = &m.deps[i];
        const PkgLockEntry *lck = NULL;
        for (size_t li = 0; li < lock_cnt; li++) {
            if (strcmp(lock_entries[li].name, d->name) == 0) {
                lck = &lock_entries[li];
                break;
            }
        }
        items[audit_cnt++] = (AuditItem){
            .name = d->name,
            .ver_req = d->version,
            .path = d->path,
            .sha256 = d->sha256,
            .lck = lck,
            .transitive = false
        };
    }
    for (size_t li = 0; li < lock_cnt; li++) {
        bool in_direct = false;
        for (size_t i = 0; i < m.dep_count; i++) {
            if (strcmp(m.deps[i].name, lock_entries[li].name) == 0) {
                in_direct = true;
                break;
            }
        }
        if (!in_direct) {
            items[audit_cnt++] = (AuditItem){
                .name = lock_entries[li].name,
                .ver_req = lock_entries[li].version,
                .path = NULL,
                .sha256 = lock_entries[li].sha256,
                .lck = &lock_entries[li],
                .transitive = true
            };
        }
    }

    size_t ok_cnt = 0, fail_cnt = 0;
    if (json_mode) {
        printf("{\n  \"sbom_format\": \"aksum-audit-1.0\",\n  \"package\": ");
        json_print_escaped(stdout, m.name ? m.name : "app");
        printf(",\n  \"version\": ");
        json_print_escaped(stdout, m.version ? m.version : "0.1.0");
        printf(",\n  \"dependencies\": [\n");
    }
    for (size_t i = 0; i < audit_cnt; i++) {
        const AuditItem *d = &items[i];
        char pkg_dir[4096], pkg_toml[4160];
        struct stat st;
        const char *status = "ok";
        char inst_ver[128] = "";
        char cur_sha[65] = "";

        if (!pkg_is_safe_rel_path(d->name) || strchr(d->name, '/') != NULL) {
            status = "unsafe_name";
            fail_cnt++;
            if (!json_mode) fprintf(stderr, "AUDIT FAIL: unsafe dependency name '%s'\n", d->name);
        } else {
            snprintf(pkg_dir, sizeof(pkg_dir), ".aksum/pkgs/%s", d->name);
            snprintf(pkg_toml, sizeof(pkg_toml), "%s/aksum.toml", pkg_dir);
            const PkgLockEntry *lck = d->lck;

            int lrc = lstat(pkg_dir, &st);
            if (lrc != 0 || !S_ISDIR(st.st_mode)) {
                status = (lrc == 0 && S_ISLNK(st.st_mode)) ? "unsafe_symlink" : "missing";
                fail_cnt++;
                if (!json_mode) {
                    fprintf(stderr, "AUDIT FAIL: package '%s' %s in .aksum/pkgs/\n",
                            d->name, (lrc == 0 && S_ISLNK(st.st_mode)) ? "is a symlink" : "is not installed");
                }
            } else {
                AksumManifest pm;
                if (lstat(pkg_toml, &st) == 0 && S_ISREG(st.st_mode) && manifest_load(pkg_toml, &pm, NULL)) {
                    snprintf(inst_ver, sizeof(inst_ver), "%s", pm.version ? pm.version : "0.1.0");
                    if (d->ver_req && !semver_satisfies(pm.version, d->ver_req)) {
                        status = "version_mismatch";
                        fail_cnt++;
                        if (!json_mode) {
                            fprintf(stderr, "AUDIT FAIL: package '%s' version %s fails constraint %s\n",
                                    d->name, pm.version, d->ver_req);
                        }
                    }
                    manifest_free(&pm);
                }
                dir_sha256_deterministic(pkg_dir, cur_sha);

                if (strcmp(status, "ok") == 0 && lck && lck->sha256[0] && d->sha256 && d->sha256[0] &&
                    strcmp(lck->sha256, d->sha256) != 0) {
                    status = "lockfile_mismatch";
                    fail_cnt++;
                    if (!json_mode) {
                        fprintf(stderr, "AUDIT FAIL: lockfile sha256 mismatch for '%s'\n", d->name);
                    }
                }
                if (strcmp(status, "ok") == 0 && lck && lck->tree_sha256[0] &&
                    strcmp(cur_sha, lck->tree_sha256) != 0) {
                    status = "checksum_mismatch";
                    fail_cnt++;
                    if (!json_mode) {
                        fprintf(stderr, "AUDIT FAIL: installed files modified for '%s' (expected %.12s..., got %.12s...)\n",
                                d->name, lck->tree_sha256, cur_sha);
                    }
                }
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
                if (strcmp(status, "ok") == 0 && lck && lck->sig_verified) {
                    int trust = lookup_key_trust_status(kdir, lck->signer_fp, lck->signer_key);
                    if (trust < 0) {
                        status = "revoked_signer_key";
                        fail_cnt++;
                        if (!json_mode) {
                            fprintf(stderr, "AUDIT FAIL: signer key '%s' for '%s' has been revoked\n",
                                    lck->signer_key, d->name);
                        }
                    }
                }
                if (strcmp(status, "ok") == 0) {
                    ok_cnt++;
                    if (!json_mode) {
                        printf("AUDIT OK: %s@%s (sha256=%.12s...)\n", d->name, d->ver_req ? d->ver_req : "*", cur_sha);
                    }
                }
            }
        }
        if (json_mode) {
            printf("    { \"name\": ");
            json_print_escaped(stdout, d->name);
            printf(", \"version_req\": ");
            json_print_escaped(stdout, d->ver_req ? d->ver_req : "*");
            printf(", \"installed_version\": ");
            json_print_escaped(stdout, inst_ver);
            printf(", \"sha256\": ");
            json_print_escaped(stdout, cur_sha);
            printf(", \"transitive\": %s", d->transitive ? "true" : "false");
            printf(", \"status\": ");
            json_print_escaped(stdout, status);
            printf(" }%s\n", (i + 1 < audit_cnt) ? "," : "");
        }
    }
    if (json_mode) {
        printf("  ],\n  \"passed\": %zu,\n  \"failed\": %zu\n}\n", ok_cnt, fail_cnt);
    } else {
        printf("Audit summary: %zu passed, %zu failed\n", ok_cnt, fail_cnt);
    }
    free(items);
    free(lock_entries);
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

static void pkg_print_usage(void) {
    printf("Usage:\n"
           "  aksum pkg init\n"
           "  aksum pkg build [-o <file.akpkg>]\n"
           "  aksum pkg pack [-o <file.akpkg>]\n"
           "  aksum pkg publish [--repo <dir> | --registry <url>] [--key <key_file>] [--keys-dir <dir>]\n"
           "  aksum pkg search [query] --registry <url>\n"
           "  aksum pkg keygen [--name <id>] [--keys-dir <dir>]\n"
           "  aksum pkg sign <file.akpkg> [--key <key_file>] [--sig <sig_file>] [--keys-dir <dir>]\n"
           "  aksum pkg verify <file.akpkg> [--sig <sig_file>] [--key <key_or_pub>] [--keys-dir <dir>]\n"
           "  aksum pkg trust <key_or_pub_or_id> [--keys-dir <dir>]\n"
           "  aksum pkg revoke <key_id_or_fp> [--keys-dir <dir>]\n"
           "  aksum pkg add <name_or_path> [--path <dir_or_akpkg>] [--repo <dir>] [--registry <url>] [--keys-dir <dir>] [--allow-unsigned]\n"
           "  aksum pkg remove <name>\n"
           "  aksum pkg install [--offline] [--repo <dir>] [--registry <url>] [--keys-dir <dir>] [--allow-unsigned]\n"
           "  aksum pkg update [--repo <dir>] [--registry <url>] [--keys-dir <dir>] [--allow-unsigned]\n"
           "  aksum pkg audit [--json]\n"
           "  aksum pkg graph\n"
           "  aksum pkg list\n"
           "  aksum pkg info <name>\n");
}

int pkg_cmd_dispatch(int argc, char **argv) {
    if (argc < 3) {
        pkg_print_usage();
        return 1;
    }
    const char *sub = argv[2];
    if (strcmp(sub, "--help") == 0 || strcmp(sub, "-h") == 0 || strcmp(sub, "help") == 0) {
        pkg_print_usage();
        return 0;
    }
    if (strcmp(sub, "init") == 0) return cmd_pkg_init();
    if (strcmp(sub, "build") == 0 || strcmp(sub, "pack") == 0) {
        const char *out = NULL;
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out = argv[++i];
        }
        return cmd_pkg_build(out);
    }
    if (strcmp(sub, "publish") == 0) return cmd_pkg_publish(argc, argv);
    if (strcmp(sub, "search") == 0) return cmd_pkg_search(argc, argv);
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
