#define _XOPEN_SOURCE 700
#include "dist_pkg.h"
#include "backend.h"
#include "mem.h"
#include "module.h"
#include "pkg.h"
#include "project.h"
#include "sha256.h"
#include "toolchain.h"
#include "ak_platform.h"

#include <ctype.h>
#if !defined(_WIN32)
#include <dirent.h>
#include <libgen.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ---- Internal path & file helpers ---- */

static bool dp_is_reg(const char *p) {
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static bool dp_is_dir(const char *p) {
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool dp_is_symlink(const char *p) {
    struct stat st;
    return p && lstat(p, &st) == 0 && S_ISLNK(st.st_mode);
}

static bool dp_safe_rel_path(const char *p) {
    if (!p || !p[0] || p[0] == '/') return false;
    for (const unsigned char *c = (const unsigned char *)p; *c; c++) {
        if (*c < 0x20u || *c == 0x7fu || *c == '\\') return false;
    }
    const char *cur = p;
    while (*cur) {
        const char *sl = strchr(cur, '/');
        size_t n = sl ? (size_t)(sl - cur) : strlen(cur);
        if (n == 0) return false;
        if (n == 1 && cur[0] == '.') return false;
        if (n == 2 && cur[0] == '.' && cur[1] == '.') return false;
        if (!sl) break;
        cur = sl + 1;
    }
    return true;
}

static bool dp_copy_file(const char *src, const char *dst, mode_t mode) {
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    uint8_t buf[8192];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    fclose(in);
    fclose(out);
    if (ok && mode != 0) chmod(dst, mode);
    return ok;
}

static bool dp_read_text(const char *path, char **out_buf, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uint64_t)st.st_size > (16ULL * 1024ULL * 1024ULL)) {
        fclose(f);
        return false;
    }
    size_t sz = (size_t)st.st_size;
    char *buf = (char *)ak_malloc(sz + 1);
    size_t got = sz > 0 ? fread(buf, 1, sz, f) : 0;
    fclose(f);
    if (got != sz) {
        free(buf);
        return false;
    }
    buf[sz] = '\0';
    *out_buf = buf;
    if (out_len) *out_len = sz;
    return true;
}

static bool dp_dir_on_path(const char *dir) {
    if (!dir || !dir[0]) return false;
    const char *path_env = getenv("PATH");
    if (!path_env || !path_env[0]) return false;
    char dir_canon[4096];
    char *drp = realpath(dir, NULL);
    snprintf(dir_canon, sizeof(dir_canon), "%s", drp ? drp : dir);
    free(drp);

    char *copy = ak_strdup(path_env);
    char *saveptr = NULL;
    bool found = false;
    for (char *tok = strtok_r(copy, AK_PATH_LIST_SEP, &saveptr); tok != NULL; tok = strtok_r(NULL, AK_PATH_LIST_SEP, &saveptr)) {
        if (!tok[0]) continue;
        char tok_canon[4096];
        char *trp = realpath(tok, NULL);
        snprintf(tok_canon, sizeof(tok_canon), "%s", trp ? trp : tok);
        free(trp);
        if (strcmp(tok_canon, dir_canon) == 0) {
            found = true;
            break;
        }
    }
    free(copy);
    return found;
}

static int dp_count_ak_files(const char *dir) {
    if (!dp_is_dir(dir)) return 0;
    DIR *dp = opendir(dir);
    if (!dp) return 0;
    int cnt = 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        size_t len = strlen(de->d_name);
        if ((len > 3 && strcmp(de->d_name + len - 3, ".ak") == 0) ||
            (len > 7 && strcmp(de->d_name + len - 7, ".ኣክ") == 0)) {
            cnt++;
        }
    }
    closedir(dp);
    return cnt;
}

static void dp_resolve_self_dir_and_prefix(const char *argv0,
                                           char *exe_out, size_t exe_sz,
                                           char *bin_dir_out, size_t bsz,
                                           char *prefix_out, size_t psz) {
    exe_out[0] = '\0';
    bin_dir_out[0] = '\0';
    prefix_out[0] = '\0';

    if (!toolchain_get_self_exe(argv0, exe_out, exe_sz)) {
        if (argv0 && argv0[0]) snprintf(exe_out, exe_sz, "%s", argv0);
    }

    if (exe_out[0]) {
        char *copy = ak_strdup(exe_out);
        char *d = dirname(copy);
        snprintf(bin_dir_out, bsz, "%s", d);
        free(copy);

        char *pcopy = ak_strdup(bin_dir_out);
        char *bname = basename(pcopy);
        if (strcmp(bname, "bin") == 0) {
            char *p2 = ak_strdup(bin_dir_out);
            char *parent = dirname(p2);
            snprintf(prefix_out, psz, "%s", parent);
            free(p2);
        } else {
            snprintf(prefix_out, psz, "%s", bin_dir_out);
        }
        free(pcopy);
    }

    const char *env_home = getenv("AKSUM_HOME");
    if (env_home && env_home[0] && dp_is_dir(env_home)) {
        snprintf(prefix_out, psz, "%s", env_home);
    }
}

static bool dp_find_config_file(const char *prefix, char *out, size_t out_sz) {
    const char *home = getenv("HOME");
    char cand[4096];
    if (home && home[0]) {
        snprintf(cand, sizeof(cand), "%.3900s/.aksum/config.toml", home);
        if (dp_is_reg(cand)) { snprintf(out, out_sz, "%s", cand); return true; }
    }
    if (prefix && prefix[0]) {
        snprintf(cand, sizeof(cand), "%.3900s/config/aksum.conf", prefix);
        if (dp_is_reg(cand)) { snprintf(out, out_sz, "%s", cand); return true; }
        snprintf(cand, sizeof(cand), "%.3900s/lib/aksum/config/aksum.conf", prefix);
        if (dp_is_reg(cand)) { snprintf(out, out_sz, "%s", cand); return true; }
    }
    if (dp_is_reg("config/aksum.conf")) {
        snprintf(out, out_sz, "config/aksum.conf");
        return true;
    }
    return false;
}

static bool dp_find_geez_font(const char *prefix, char *out, size_t out_sz) {
    if (prefix && prefix[0]) {
        char cand[4096];
        snprintf(cand, sizeof(cand), "%.3900s/fonts/NotoSansEthiopic-Regular.ttf", prefix);
        if (dp_is_reg(cand)) { snprintf(out, out_sz, "%s", cand); return true; }
        snprintf(cand, sizeof(cand), "%.3900s/lib/aksum/fonts/NotoSansEthiopic-Regular.ttf", prefix);
        if (dp_is_reg(cand)) { snprintf(out, out_sz, "%s", cand); return true; }
    }
    const char *sys_fonts[] = {
        "/usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf",
        "/usr/share/fonts/truetype/abyssinica/AbyssinicaSIL-Regular.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansEthiopic-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansEthiopic-Regular.ttf",
        "/usr/local/share/fonts/NotoSansEthiopic-Regular.ttf",
        "fonts/NotoSansEthiopic-Regular.ttf",
        NULL
    };
    for (int i = 0; sys_fonts[i]; i++) {
        if (dp_is_reg(sys_fonts[i])) {
            snprintf(out, out_sz, "%s", sys_fonts[i]);
            return true;
        }
    }
    return false;
}

static void dp_json_escape(FILE *out, const char *s) {
    fputc('"', out);
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') { fputc('\\', out); fputc((int)*p, out); }
        else if (*p == '\n') fputs("\\n", out);
        else if (*p == '\r') fputs("\\r", out);
        else if (*p == '\t') fputs("\\t", out);
        else if (*p < 0x20u) fprintf(out, "\\u%04x", (unsigned)*p);
        else fputc((int)*p, out);
    }
    fputc('"', out);
}

/* ---- Minimal ELF64 dynamic dependency inspector (for honest standalone vs dynamic manifests) ---- */

typedef struct {
    bool is_elf64;
    bool is_static;
    char interp[256];
    char libs[32][128];
    size_t lib_count;
} ElfRuntimeAudit;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static void audit_elf_binary(const char *path, ElfRuntimeAudit *out) {
    memset(out, 0, sizeof(*out));
    out->is_static = true;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < 64 || (uint64_t)st.st_size > (64ULL * 1024ULL * 1024ULL)) {
        fclose(f);
        return;
    }
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = (uint8_t *)ak_malloc(sz);
    if (fread(buf, 1, sz, f) != sz) {
        fclose(f);
        free(buf);
        return;
    }
    fclose(f);

    if (buf[0] != 0x7f || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F' || buf[4] != 2) {
        free(buf);
        return;
    }
    out->is_elf64 = true;

    uint64_t phoff = rd64(buf + 32);
    uint16_t phentsize = rd16(buf + 54);
    uint16_t phnum = rd16(buf + 56);
    uint64_t shoff = rd64(buf + 40);
    uint16_t shentsize = rd16(buf + 58);
    uint16_t shnum = rd16(buf + 60);

    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t off = phoff + (uint64_t)i * phentsize;
        if (off + 56 > sz || phentsize < 56) break;
        uint32_t p_type = rd32(buf + off);
        uint64_t p_offset = rd64(buf + off + 8);
        uint64_t p_filesz = rd64(buf + off + 32);
        if (p_type == 3 /* PT_INTERP */ && p_offset < sz && p_filesz > 0 && p_offset + p_filesz <= sz) {
            out->is_static = false;
            size_t cp = p_filesz < sizeof(out->interp) - 1 ? (size_t)p_filesz : sizeof(out->interp) - 1;
            memcpy(out->interp, buf + p_offset, cp);
            out->interp[cp] = '\0';
        } else if (p_type == 2 /* PT_DYNAMIC */) {
            out->is_static = false;
        }
    }

    /* Extract DT_NEEDED via .dynamic and its linked strtab section if present */
    if (!out->is_static && shoff > 0 && shentsize >= 64) {
        for (uint16_t i = 0; i < shnum; i++) {
            uint64_t off = shoff + (uint64_t)i * shentsize;
            if (off + 64 > sz) break;
            uint32_t sh_type = rd32(buf + off + 4);
            if (sh_type == 6 /* SHT_DYNAMIC */) {
                uint64_t dyn_off = rd64(buf + off + 24);
                uint64_t dyn_sz = rd64(buf + off + 32);
                uint32_t link = rd32(buf + off + 40);
                if (link < shnum && dyn_off + dyn_sz <= sz) {
                    uint64_t loff = shoff + (uint64_t)link * shentsize;
                    if (loff + 64 <= sz) {
                        uint64_t str_off = rd64(buf + loff + 24);
                        uint64_t str_sz = rd64(buf + loff + 32);
                        if (str_off + str_sz <= sz) {
                            for (uint64_t d = 0; d + 16 <= dyn_sz; d += 16) {
                                int64_t tag = (int64_t)rd64(buf + dyn_off + d);
                                uint64_t val = rd64(buf + dyn_off + d + 8);
                                if (tag == 0) break;
                                if (tag == 1 /* DT_NEEDED */ && val < str_sz && out->lib_count < 32) {
                                    const char *nm = (const char *)(buf + str_off + val);
                                    size_t maxn = (size_t)(str_sz - val);
                                    if (strnlen(nm, maxn) < maxn) {
                                        snprintf(out->libs[out->lib_count++], 128, "%s", nm);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    free(buf);
}

/* ---- 1. Enhanced `aksum doctor` ---- */

int dist_cmd_doctor(const char *argv0, int argc, char **argv) {
    bool json_mode = false;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) json_mode = true;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: aksum doctor [--json]\n");
            return 0;
        }
    }

    char exe_path[4096], bin_dir[4096], prefix[4096];
    dp_resolve_self_dir_and_prefix(argv0, exe_path, sizeof(exe_path),
                                   bin_dir, sizeof(bin_dir),
                                   prefix, sizeof(prefix));

    struct utsname uts;
    memset(&uts, 0, sizeof(uts));
    uname(&uts);

    char rt_lib[4096] = "";
    bool has_rt_lib = toolchain_find_runtime_lib(argv0, rt_lib, sizeof(rt_lib));

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = ".";
    char std_dir[4096] = "";
    bool has_std = module_find_std_dir(&mcfg, std_dir, sizeof(std_dir));
    int std_count = has_std ? dp_count_ak_files(std_dir) : 0;
    bool std_readable = false;
    if (has_std) {
        char probe[4200];
        snprintf(probe, sizeof(probe), "%s/io.ak", std_dir);
        std_readable = dp_is_reg(probe) && access(probe, R_OK) == 0;
    }

    char cfg_path[4096] = "";
    bool has_cfg = dp_find_config_file(prefix, cfg_path, sizeof(cfg_path));
    bool has_cwd_toml = dp_is_reg("aksum.toml");

    bool on_path = dp_dir_on_path(bin_dir);
    bool bin_exec = exe_path[0] && access(exe_path, X_OK) == 0;
    const char *home = getenv("HOME");
    bool home_writable = (home && home[0] && access(home, W_OK) == 0);

    char as_exe[4096] = "", gcc_exe[4096] = "", ld_exe[4096] = "";
    char node_exe[4096] = "", wasmtime_exe[4096] = "", wasmer_exe[4096] = "";
    char clang_exe[4096] = "", qemu_arm64[4096] = "", dpkg_deb[4096] = "";
    bool has_as = toolchain_find_exe("as", as_exe, sizeof(as_exe));
    bool has_gcc = toolchain_find_exe("gcc", gcc_exe, sizeof(gcc_exe));
    bool has_ld = toolchain_find_exe("ld", ld_exe, sizeof(ld_exe));
    bool has_node = toolchain_find_exe("node", node_exe, sizeof(node_exe));
    bool has_wasmtime = toolchain_find_exe("wasmtime", wasmtime_exe, sizeof(wasmtime_exe));
    bool has_wasmer = toolchain_find_exe("wasmer", wasmer_exe, sizeof(wasmer_exe));
    bool has_clang = toolchain_find_exe("clang", clang_exe, sizeof(clang_exe));
    bool has_qemu_arm64 = toolchain_find_exe("qemu-aarch64", qemu_arm64, sizeof(qemu_arm64));
    bool has_dpkg_deb = toolchain_find_exe("dpkg-deb", dpkg_deb, sizeof(dpkg_deb));

    char font_path[4096] = "";
    bool has_font = dp_find_geez_font(prefix, font_path, sizeof(font_path));

    bool is_x86_64_linux = (strcmp(uts.sysname, "Linux") == 0 && strcmp(uts.machine, "x86_64") == 0);
    bool ready = is_x86_64_linux && has_std && std_readable && bin_exec;

    if (json_mode) {
        printf("{\n");
        printf("  \"version\": "); dp_json_escape(stdout, AKSUM_DIST_VERSION); printf(",\n");
        printf("  \"status\": \"%s\",\n", ready ? "READY" : "NEEDS_ATTENTION");
        printf("  \"compiler\": { \"executable\": "); dp_json_escape(stdout, exe_path);
        printf(", \"prefix\": "); dp_json_escape(stdout, prefix);
        printf(", \"executablePermission\": %s },\n", bin_exec ? "true" : "false");
        printf("  \"host\": { \"os\": "); dp_json_escape(stdout, uts.sysname);
        printf(", \"arch\": "); dp_json_escape(stdout, uts.machine);
        printf(", \"supportedPrimary\": %s },\n", is_x86_64_linux ? "true" : "false");
        printf("  \"runtime\": { \"builtinLinuxSyscall\": true, \"staticRuntimeArchive\": ");
        dp_json_escape(stdout, has_rt_lib ? rt_lib : "");
        printf(", \"wasiRunner\": ");
        dp_json_escape(stdout, has_wasmtime ? wasmtime_exe : (has_wasmer ? wasmer_exe : (has_node ? node_exe : "")));
        printf(" },\n");
        printf("  \"stdlib\": { \"found\": %s, \"readable\": %s, \"path\": ",
               has_std ? "true" : "false", std_readable ? "true" : "false");
        dp_json_escape(stdout, std_dir);
        printf(", \"moduleCount\": %d },\n", std_count);
        printf("  \"configuration\": { \"configFile\": "); dp_json_escape(stdout, cfg_path);
        printf(", \"projectManifestPresent\": %s },\n", has_cwd_toml ? "true" : "false");
        printf("  \"environment\": { \"onPath\": %s, \"binDir\": ", on_path ? "true" : "false");
        dp_json_escape(stdout, bin_dir);
        printf(", \"homeWritable\": %s },\n", home_writable ? "true" : "false");
        printf("  \"dependencies\": {\n");
        printf("    \"gcc\": %s, \"as\": %s, \"ld\": %s, \"clang\": %s,\n",
               has_gcc ? "true" : "false", has_as ? "true" : "false",
               has_ld ? "true" : "false", has_clang ? "true" : "false");
        printf("    \"node\": %s, \"wasmtime\": %s, \"wasmer\": %s,\n",
               has_node ? "true" : "false", has_wasmtime ? "true" : "false", has_wasmer ? "true" : "false");
        printf("    \"qemuAarch64\": %s, \"dpkgDeb\": %s, \"geezFontFound\": %s\n",
               has_qemu_arm64 ? "true" : "false", has_dpkg_deb ? "true" : "false", has_font ? "true" : "false");
        printf("  },\n");
        printf("  \"targets\": [\n");
        printf("    {\"triple\":\"x86_64-linux-gnu\",\"tier\":\"verified\"},\n");
        printf("    {\"triple\":\"x86_64-none-elf\",\"tier\":\"verified\"},\n");
        printf("    {\"triple\":\"wasm32-wasi\",\"tier\":\"verified\"},\n");
        printf("    {\"triple\":\"wasm32\",\"tier\":\"verified\"},\n");
        printf("    {\"triple\":\"aarch64-linux-gnu\",\"tier\":\"cross-emit-only\"},\n");
        printf("    {\"triple\":\"x86_64-pc-windows-gnu\",\"tier\":\"ci-installer-only\"},\n");
        printf("    {\"triple\":\"aarch64-apple-darwin\",\"tier\":\"unsupported-on-host\"}\n");
        printf("  ]\n");
        printf("}\n");
        return ready ? 0 : 1;
    }

    printf("AKSUM Native Toolchain & Distribution Doctor (v%s)\n", AKSUM_DIST_VERSION);
    printf("============================================================\n");
    printf("  [Compiler]\n");
    printf("    Binary path       : %s (%s)\n", exe_path[0] ? exe_path : "unknown", bin_exec ? "executable OK" : "NOT executable");
    printf("    Install prefix    : %s\n", prefix[0] ? prefix : "unknown");
    printf("  [Host & Architecture]\n");
    printf("    Host OS / Arch    : %s / %s (%s)\n", uts.sysname, uts.machine,
           is_x86_64_linux ? "Tier-1 supported" : "non-Linux-x86_64 host");
    printf("    Verified targets  : x86_64-linux-gnu (self-contained), x86_64-none-elf, wasm32-wasi, wasm32\n");
    printf("    Cross-emit only   : aarch64-linux-gnu (ELF64 emit; execution needs ARM64 or qemu-aarch64)\n");
    printf("    Other OS targets  : Windows/macOS installers & CI scripts (host cross-compile unsupported)\n");
    printf("  [Runtime Availability]\n");
    printf("    Linux syscall RT  : BUILT-IN (static ELF64 executables need zero external runtime)\n");
    printf("    Static archive    : %s\n", has_rt_lib ? rt_lib : "not found (optional for external C/asm linking)");
    printf("    WASI runtime      : %s\n",
           has_wasmtime ? wasmtime_exe : (has_wasmer ? wasmer_exe : (has_node ? node_exe : "not installed (required only for running .wasm)")));
    printf("  [Standard Library]\n");
    if (has_std && std_readable) {
        printf("    Location          : %s (%d modules, readable OK)\n", std_dir, std_count);
    } else {
        printf("    Location          : MISSING or unreadable (set AKSUM_STD_DIR or run install.sh / aksum setup)\n");
    }
    printf("  [Configuration & PATH]\n");
    printf("    Config file       : %s\n", has_cfg ? cfg_path : "default built-in (run 'aksum setup' to create ~/.aksum/config.toml)");
    printf("    Project manifest  : %s\n", has_cwd_toml ? "aksum.toml found in cwd" : "none in current directory");
    printf("    PATH status       : %s (%s)\n", on_path ? "OK" : "NOT ON PATH", bin_dir);
    if (!on_path && bin_dir[0]) {
        printf("      Repair hint     : export PATH=\"%s:$PATH\"  (or run 'aksum setup --add-path')\n", bin_dir);
    }
    printf("    Permissions       : binary=%s, home_dir=%s\n",
           bin_exec ? "rwx OK" : "FAIL", home_writable ? "writable OK" : "read-only");
    printf("  [Optional System Dependencies & Fonts]\n");
    printf("    gcc / as / ld     : %s / %s / %s (not needed for standalone AKSUM)\n",
           has_gcc ? "yes" : "no", has_as ? "yes" : "no", has_ld ? "yes" : "no");
    printf("    clang (LLVM)      : %s\n", has_clang ? clang_exe : "not installed (needed only for --backend llvm)");
    printf("    qemu-aarch64      : %s\n", has_qemu_arm64 ? qemu_arm64 : "not installed");
    printf("    Ge'ez Ethiopic font: %s\n", has_font ? font_path : "not found (install fonts-noto-core for Ge'ez terminal/GUI)");
    printf("  [Note on Dynamic / FFI Programs]\n");
    printf("    Pure CLI/stdlib programs link statically; programs using -lc, TLS (std/net), or GUI (std/gui) require host shared libraries.\n");
    printf("Status: %s\n", ready ? "READY (100% standalone)" : "REPAIR RECOMMENDED (see warnings above)");
    return ready ? 0 : 1;
}

/* ---- 2. First-run `aksum setup` ---- */

static bool append_path_to_rc(const char *rc_path, const char *bin_dir) {
    char *existing = NULL;
    size_t elen = 0;
    if (dp_read_text(rc_path, &existing, &elen)) {
        bool already = (strstr(existing, bin_dir) != NULL && strstr(existing, "# >>> AKSUM >>>") != NULL);
        free(existing);
        if (already) return true;
    }
    FILE *f = fopen(rc_path, "ab");
    if (!f) return false;
    fprintf(f, "\n# >>> AKSUM >>>\nexport PATH=\"%s:$PATH\"\n# <<< AKSUM <<<\n", bin_dir);
    fclose(f);
    return true;
}

int dist_cmd_setup(const char *argv0, int argc, char **argv) {
    bool add_path = false;
    bool quiet = false;
    const char *prefix_override = NULL;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--add-path") == 0) add_path = true;
        else if (strcmp(argv[i], "--quiet") == 0 || strcmp(argv[i], "-q") == 0) quiet = true;
        else if (strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) prefix_override = argv[++i];
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: aksum setup [--add-path] [--prefix <dir>] [--quiet]\n");
            return 0;
        }
    }

    char exe_path[4096], bin_dir[4096], prefix[4096];
    dp_resolve_self_dir_and_prefix(argv0, exe_path, sizeof(exe_path),
                                   bin_dir, sizeof(bin_dir),
                                   prefix, sizeof(prefix));
    if (prefix_override && prefix_override[0]) {
        snprintf(prefix, sizeof(prefix), "%s", prefix_override);
        snprintf(bin_dir, sizeof(bin_dir), "%s/bin", prefix_override);
    }

    const char *home = getenv("HOME");
    if (!home || !home[0]) {
        fprintf(stderr, "aksum setup error: HOME environment variable is not set\n");
        return 1;
    }

    char aksum_home[4200], keys_dir[4250], cache_dir[4250], cfg_file[4250], env_file[4250];
    snprintf(aksum_home, sizeof(aksum_home), "%s/.aksum", home);
    snprintf(keys_dir, sizeof(keys_dir), "%s/keys", aksum_home);
    snprintf(cache_dir, sizeof(cache_dir), "%s/cache", aksum_home);
    snprintf(cfg_file, sizeof(cfg_file), "%s/config.toml", aksum_home);
    snprintf(env_file, sizeof(env_file), "%s/env.sh", aksum_home);

    if (!project_mkdir_p(aksum_home) || !project_mkdir_p(keys_dir) || !project_mkdir_p(cache_dir)) {
        fprintf(stderr, "aksum setup error: cannot initialize '%s'\n", aksum_home);
        return 1;
    }

    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = ".";
    char std_dir[4096] = "";
    bool has_std = module_find_std_dir(&mcfg, std_dir, sizeof(std_dir));

    FILE *cf = fopen(cfg_file, "wb");
    if (!cf) {
        fprintf(stderr, "aksum setup error: cannot write '%s'\n", cfg_file);
        return 1;
    }
    fprintf(cf, "# AKSUM User Configuration\n");
    fprintf(cf, "version = \"%s\"\n", AKSUM_DIST_VERSION);
    fprintf(cf, "default_target = \"x86_64-linux-gnu\"\n");
    fprintf(cf, "prefix = \"%s\"\n", prefix);
    if (has_std) fprintf(cf, "std_dir = \"%s\"\n", std_dir);
    fprintf(cf, "default_entry = \"src/main.ኣክ\"\n");
    fclose(cf);

    FILE *ef = fopen(env_file, "wb");
    if (!ef) {
        fprintf(stderr, "aksum setup error: cannot write '%s'\n", env_file);
        return 1;
    }
    fprintf(ef, "# Source this file to configure AKSUM in POSIX shells\n");
    fprintf(ef, "export AKSUM_HOME=\"%s\"\n", prefix);
    if (has_std) fprintf(ef, "export AKSUM_STD_DIR=\"%s\"\n", std_dir);
    fprintf(ef, "case \":$PATH:\" in *\":%s:\"*) ;; *) export PATH=\"%s:$PATH\" ;; esac\n", bin_dir, bin_dir);
    fclose(ef);
    chmod(env_file, 0644);

    if (add_path && bin_dir[0]) {
        char prof[4200], brc[4200];
        snprintf(prof, sizeof(prof), "%s/.profile", home);
        snprintf(brc, sizeof(brc), "%s/.bashrc", home);
        append_path_to_rc(prof, bin_dir);
        if (dp_is_reg(brc)) append_path_to_rc(brc, bin_dir);
    }

    if (!quiet) {
        char font_path[4096] = "";
        bool has_font = dp_find_geez_font(prefix, font_path, sizeof(font_path));
        printf("AKSUM Setup Complete (v%s)\n", AKSUM_DIST_VERSION);
        printf("  Config   : %s\n", cfg_file);
        printf("  Shell env: %s\n", env_file);
        printf("  Stdlib   : %s\n", has_std ? std_dir : "WARNING: stdlib not found (set AKSUM_STD_DIR)");
        printf("  Ge'ez font: %s\n", has_font ? font_path : "not detected (install fonts-noto-core)");
        if (!dp_dir_on_path(bin_dir)) {
            printf("  PATH     : Run 'source %s' or add %s to PATH\n", env_file, bin_dir);
        }
        printf("\nQuick Start:\n  aksum new hello\n  cd hello\n  aksum run\n");
    }
    return 0;
}

/* ---- 3. Safe `aksum update` ---- */

static bool json_extract_str_simple(const char *json, const char *key, char *out, size_t cap) {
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
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < cap) {
        if (*p == '\\' && p[1]) p++;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return out[0] != '\0';
}

int dist_cmd_update(const char *argv0, int argc, char **argv) {
    bool self_mode = false;
    bool check_only = false;
    const char *manifest_arg = NULL;
    bool has_pkg_flags = false;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--self") == 0) self_mode = true;
        else if (strcmp(argv[i], "--check") == 0) { self_mode = true; check_only = true; }
        else if (strcmp(argv[i], "--manifest") == 0 && i + 1 < argc) { self_mode = true; manifest_arg = argv[++i]; }
        else if (strcmp(argv[i], "--repo") == 0 || strcmp(argv[i], "--registry") == 0 ||
                 strcmp(argv[i], "--allow-unsigned") == 0 || strcmp(argv[i], "--keys-dir") == 0) {
            has_pkg_flags = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage:\n");
            printf("  aksum update                       Update project dependencies (inside project with aksum.toml)\n");
            printf("  aksum update --self [--check]      Verify installed AKSUM version and print secure HTTPS upgrade steps\n");
            printf("  aksum update --manifest <file|url> Inspect a release manifest (HTTPS enforced; no auto-execution)\n");
            return 0;
        }
    }

    if (!self_mode && (has_pkg_flags || dp_is_reg("aksum.toml"))) {
        char **pargv = (char **)ak_malloc((size_t)(argc + 2) * sizeof(char *));
        pargv[0] = argv[0];
        pargv[1] = "pkg";
        pargv[2] = "update";
        for (int i = 2; i < argc; i++) pargv[i + 1] = argv[i];
        pargv[argc + 1] = NULL;
        int rc = pkg_cmd_dispatch(argc + 1, pargv);
        free(pargv);
        return rc;
    }

    char exe_path[4096], bin_dir[4096], prefix[4096];
    dp_resolve_self_dir_and_prefix(argv0, exe_path, sizeof(exe_path),
                                   bin_dir, sizeof(bin_dir),
                                   prefix, sizeof(prefix));
    char self_sha[65] = "unavailable";
    if (exe_path[0] && dp_is_reg(exe_path)) {
        aksum_sha256_file_hex(exe_path, self_sha);
    }

    printf("AKSUM Installation Integrity & Update Check\n");
    printf("  Installed version : %s\n", AKSUM_DIST_VERSION);
    printf("  Executable        : %s\n", exe_path[0] ? exe_path : "unknown");
    printf("  Binary SHA-256    : %s\n", self_sha);

    if (manifest_arg && manifest_arg[0]) {
        if (strncmp(manifest_arg, "http://", 7) == 0) {
            fprintf(stderr, "aksum update security error: insecure HTTP URL rejected; use HTTPS.\n");
            return 1;
        }
        if (strncmp(manifest_arg, "https://", 8) == 0) {
            printf("  Manifest URL      : %s (HTTPS verified scheme)\n", manifest_arg);
            printf("  Note: Automatic remote execution is disabled by policy.\n");
            printf("  Verify and download manually:\n");
            printf("    curl -fsSLO %s\n", manifest_arg);
            printf("    sha256sum -c SHA256SUMS\n");
            return 0;
        }
        char *mtxt = NULL;
        if (!dp_read_text(manifest_arg, &mtxt, NULL)) {
            fprintf(stderr, "aksum update error: cannot read release manifest '%s'\n", manifest_arg);
            return 1;
        }
        char rver[64] = "", rsha[128] = "";
        json_extract_str_simple(mtxt, "version", rver, sizeof(rver));
        json_extract_str_simple(mtxt, "compilerBinarySha256", rsha, sizeof(rsha));
        if (!rsha[0]) json_extract_str_simple(mtxt, "sha256", rsha, sizeof(rsha));
        free(mtxt);
        printf("  Manifest version  : %s\n", rver[0] ? rver : "unknown");
        if (rsha[0]) printf("  Manifest SHA-256  : %s\n", rsha);
        if (rver[0] && strcmp(rver, AKSUM_DIST_VERSION) == 0) {
            printf("  Status            : Up-to-date (version %s)\n", AKSUM_DIST_VERSION);
        } else if (rver[0]) {
            printf("  Status            : New release %s available (manual verified install required)\n", rver);
        }
        return 0;
    }

    (void)check_only;
    printf("  Official releases : https://github.com/zelalem-desta3/aksum/releases\n");
    printf("  Security policy   : AKSUM never auto-executes downloaded installers or source code.\n");
    printf("  Upgrade steps     :\n");
    printf("    1. Download release archive + SHA256SUMS via HTTPS from GitHub Releases.\n");
    printf("    2. Verify checksums: sha256sum -c aksum-<ver>-linux-x86_64.tar.gz.sha256\n");
    printf("    3. Upgrade via './install.sh --prefix \"%s\"' or 'sudo dpkg -i aksum_<ver>_amd64.deb'.\n",
           prefix[0] ? prefix : "/usr/local");
    return 0;
}

/* ---- 4. Clean `aksum uninstall` ---- */

static bool dp_is_dangerous_prefix(const char *p) {
    if (!p || !p[0]) return true;
    if (strcmp(p, "/") == 0 || strcmp(p, "/usr") == 0 || strcmp(p, "/bin") == 0 ||
        strcmp(p, "/lib") == 0 || strcmp(p, "/lib64") == 0 || strcmp(p, "/etc") == 0 ||
        strcmp(p, "/var") == 0 || strcmp(p, "/home") == 0) {
        return true;
    }
    const char *home = getenv("HOME");
    if (home && home[0] && strcmp(p, home) == 0) return true;
    return false;
}

int dist_cmd_uninstall(const char *argv0, int argc, char **argv) {
    const char *prefix_arg = NULL;
    const char *app_arg = NULL;
    bool yes = false;
    bool dry_run = false;
    bool purge_config = false;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) prefix_arg = argv[++i];
        else if (strncmp(argv[i], "--prefix=", 9) == 0) prefix_arg = argv[i] + 9;
        else if (strcmp(argv[i], "--app") == 0 && i + 1 < argc) app_arg = argv[++i];
        else if (strncmp(argv[i], "--app=", 6) == 0) app_arg = argv[i] + 6;
        else if (strcmp(argv[i], "--yes") == 0 || strcmp(argv[i], "-y") == 0) yes = true;
        else if (strcmp(argv[i], "--dry-run") == 0) dry_run = true;
        else if (strcmp(argv[i], "--purge") == 0) purge_config = true;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: aksum uninstall [--prefix <dir>] [--app <name>] [--yes] [--dry-run] [--purge]\n");
            return 0;
        }
    }

    char exe_path[4096], bin_dir[4096], prefix[4096];
    dp_resolve_self_dir_and_prefix(argv0, exe_path, sizeof(exe_path),
                                   bin_dir, sizeof(bin_dir),
                                   prefix, sizeof(prefix));
    if (prefix_arg && prefix_arg[0]) {
        snprintf(prefix, sizeof(prefix), "%s", prefix_arg);
    }

    if (app_arg && app_arg[0]) {
        if (!dp_safe_rel_path(app_arg) || strchr(app_arg, '/') != NULL) {
            fprintf(stderr, "aksum uninstall error: invalid application name '%s'\n", app_arg);
            return 1;
        }
        char app_pfx[2048] = "/usr/local";
        if (prefix_arg && prefix_arg[0]) {
            snprintf(app_pfx, sizeof(app_pfx), "%.2000s", prefix_arg);
        } else if (getenv("HOME") && getenv("HOME")[0]) {
            snprintf(app_pfx, sizeof(app_pfx), "%.2000s/.local", getenv("HOME"));
        }
        if (dp_is_dangerous_prefix(app_pfx)) {
            fprintf(stderr, "aksum uninstall error: refusing unsafe prefix '%s'\n", app_pfx);
            return 1;
        }
        char app_meta[4096], app_bin[4096];
        snprintf(app_meta, sizeof(app_meta), "%.2000s/share/aksum/apps/%.128s", app_pfx, app_arg);
        snprintf(app_bin, sizeof(app_bin), "%.2000s/bin/%.128s", app_pfx, app_arg);
        if (dry_run) {
            printf("Dry-run app uninstall plan:\n  rm -f %s\n  rm -rf %s\n", app_bin, app_meta);
            return 0;
        }
        if (!yes && !isatty(STDIN_FILENO)) {
            fprintf(stderr, "aksum uninstall: pass '--yes' to uninstall app '%s'\n", app_arg);
            return 1;
        }
        unlink(app_bin);
        project_rm_rf(app_meta);
        printf("Uninstalled AKSUM application '%s' from '%s'.\n", app_arg, app_pfx);
        return 0;
    }

    if (!prefix_arg && strcmp(prefix, "/usr") == 0 && dp_is_dir("/usr/lib/aksum")) {
        printf("AKSUM appears to be installed as a system Debian/RPM package under /usr.\n");
        printf("Run your OS package manager for clean removal:\n");
        printf("  Debian/Ubuntu : sudo dpkg -r aksum   (or sudo apt remove aksum)\n");
        printf("  Fedora/RHEL   : sudo rpm -e aksum\n");
        return 0;
    }

    if (dp_is_dangerous_prefix(prefix)) {
        fprintf(stderr, "aksum uninstall error: refusing unsafe prefix '%s' (pass --prefix <install_dir>)\n", prefix);
        return 1;
    }

    char targets[10][4200];
    snprintf(targets[0], sizeof(targets[0]), "%s/bin/aksum", prefix);
    snprintf(targets[1], sizeof(targets[1]), "%s/lib/libaksum_rt.a", prefix);
    snprintf(targets[2], sizeof(targets[2]), "%s/lib/std", prefix);
    snprintf(targets[3], sizeof(targets[3]), "%s/std", prefix);
    snprintf(targets[4], sizeof(targets[4]), "%s/lib/aksum", prefix);
    snprintf(targets[5], sizeof(targets[5]), "%s/runtime", prefix);
    snprintf(targets[6], sizeof(targets[6]), "%s/templates", prefix);
    snprintf(targets[7], sizeof(targets[7]), "%s/fonts", prefix);
    snprintf(targets[8], sizeof(targets[8]), "%s/config", prefix);
    snprintf(targets[9], sizeof(targets[9]), "%s/share/aksum", prefix);
    char doc_dir[4200], mime_file[4200];
    snprintf(doc_dir, sizeof(doc_dir), "%s/share/doc/aksum", prefix);
    snprintf(mime_file, sizeof(mime_file), "%s/share/mime/packages/aksum.xml", prefix);

    if (dry_run) {
        printf("Dry-run uninstall plan for prefix '%s':\n", prefix);
        for (int i = 0; i < 10; i++) printf("  rm -rf %s\n", targets[i]);
        printf("  rm -rf %s\n", doc_dir);
        printf("  rm -f  %s\n", mime_file);
        if (purge_config && getenv("HOME")) {
            printf("  rm -rf %s/.aksum\n", getenv("HOME"));
        }
        return 0;
    }

    if (!yes) {
        if (!isatty(STDIN_FILENO)) {
            fprintf(stderr, "aksum uninstall: non-interactive stdin; pass '--yes' to confirm removal from '%s'\n", prefix);
            return 1;
        }
        printf("Uninstall AKSUM from '%s'? [y/N]: ", prefix);
        fflush(stdout);
        char ans[32] = "";
        if (!fgets(ans, sizeof(ans), stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
            printf("Uninstall cancelled.\n");
            return 1;
        }
    }

    for (int i = 0; i < 10; i++) project_rm_rf(targets[i]);
    project_rm_rf(doc_dir);
    unlink(mime_file);

    if (purge_config) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char udir[4200];
            snprintf(udir, sizeof(udir), "%s/.aksum", home);
            project_rm_rf(udir);
        }
    }

    printf("Uninstalled AKSUM from '%s'.\n", prefix);
    return 0;
}

/* ---- 5. Application Bundle Packaging / Install / Publish ---- */

typedef struct {
    char *rel_path;
    uint8_t *data;
    size_t size;
    uint32_t mode;
} BundleFile;

typedef struct {
    BundleFile *items;
    size_t count;
    size_t cap;
} BundleList;

static void bundle_list_free(BundleList *bl) {
    for (size_t i = 0; i < bl->count; i++) {
        free(bl->items[i].rel_path);
        free(bl->items[i].data);
    }
    free(bl->items);
    memset(bl, 0, sizeof(*bl));
}

static void bundle_list_push(BundleList *bl, const char *rel, const uint8_t *data, size_t sz, uint32_t mode) {
    if (bl->count == bl->cap) {
        bl->cap = bl->cap == 0 ? 16 : bl->cap * 2;
        bl->items = (BundleFile *)ak_realloc(bl->items, bl->cap * sizeof(BundleFile));
    }
    BundleFile *f = &bl->items[bl->count++];
    f->rel_path = ak_strdup(rel);
    f->data = sz > 0 ? (uint8_t *)ak_malloc(sz) : NULL;
    if (sz > 0 && data) memcpy(f->data, data, sz);
    f->size = sz;
    f->mode = mode;
}

static int cmp_bundle_file(const void *a, const void *b) {
    const BundleFile *fa = (const BundleFile *)a;
    const BundleFile *fb = (const BundleFile *)b;
    return strcmp(fa->rel_path, fb->rel_path);
}

static bool bundle_read_file(const char *path, uint8_t **out_data, size_t *out_sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uint64_t)st.st_size > (64ULL * 1024ULL * 1024ULL)) {
        fclose(f);
        return false;
    }
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = sz > 0 ? (uint8_t *)ak_malloc(sz) : NULL;
    size_t got = sz > 0 ? fread(buf, 1, sz, f) : 0;
    fclose(f);
    if (got != sz) { free(buf); return false; }
    *out_data = buf;
    *out_sz = sz;
    return true;
}

static bool bundle_collect_dir(const char *root, const char *prefix, BundleList *bl) {
    char dpath[4200];
    if (prefix && prefix[0]) snprintf(dpath, sizeof(dpath), "%s/%s", root, prefix);
    else snprintf(dpath, sizeof(dpath), "%s", root);
    DIR *dp = opendir(dpath);
    if (!dp) return false;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char rel[4200], full[4400];
        if (prefix && prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", prefix, de->d_name);
        else snprintf(rel, sizeof(rel), "%s", de->d_name);
        snprintf(full, sizeof(full), "%s/%s", root, rel);
        struct stat st;
        if (lstat(full, &st) != 0 || S_ISLNK(st.st_mode)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!bundle_collect_dir(root, rel, bl)) { closedir(dp); return false; }
        } else if (S_ISREG(st.st_mode) && dp_safe_rel_path(rel)) {
            uint8_t *data = NULL;
            size_t sz = 0;
            if (!bundle_read_file(full, &data, &sz)) { closedir(dp); return false; }
            bundle_list_push(bl, rel, data, sz, (uint32_t)(st.st_mode & 0777));
            free(data);
        }
    }
    closedir(dp);
    return true;
}

static void ustar_octal(uint8_t *dst, size_t w, unsigned long long val) {
    memset(dst, '0', w - 1);
    dst[w - 1] = '\0';
    for (size_t i = w - 1; i > 0; i--) {
        dst[i - 1] = (uint8_t)('0' + (val & 7u));
        val >>= 3;
    }
}

static bool write_bundle_ustar(const char *out_path, BundleList *bl) {
    qsort(bl->items, bl->count, sizeof(BundleFile), cmp_bundle_file);
    FILE *f = fopen(out_path, "wb");
    if (!f) return false;
    uint8_t hdr[512], pad[512];
    memset(pad, 0, sizeof(pad));
    for (size_t i = 0; i < bl->count; i++) {
        const BundleFile *e = &bl->items[i];
        if (strlen(e->rel_path) >= 100) { fclose(f); return false; }
        memset(hdr, 0, sizeof(hdr));
        snprintf((char *)hdr, 100, "%s", e->rel_path);
        ustar_octal(hdr + 100, 8, e->mode ? e->mode : 0644);
        ustar_octal(hdr + 108, 8, 0);
        ustar_octal(hdr + 116, 8, 0);
        ustar_octal(hdr + 124, 12, (unsigned long long)e->size);
        ustar_octal(hdr + 136, 12, 0);
        memset(hdr + 148, ' ', 8);
        hdr[156] = '0';
        memcpy(hdr + 257, "ustar", 6);
        memcpy(hdr + 263, "00", 2);
        unsigned sum = 0;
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

static bool ustar_octal_read(const uint8_t *p, size_t n, unsigned long long *out) {
    unsigned long long v = 0;
    size_t i = 0;
    while (i < n && p[i] == ' ') i++;
    size_t d = 0;
    while (i < n && p[i] != '\0' && p[i] != ' ') {
        if (p[i] < '0' || p[i] > '7') return false;
        v = (v << 3) | (unsigned long long)(p[i] - '0');
        d++;
        i++;
    }
    *out = v;
    return d > 0;
}

static bool extract_bundle_ustar(const char *archive_path, const char *dest_dir) {
    uint8_t *buf = NULL;
    size_t len = 0;
    if (!bundle_read_file(archive_path, &buf, &len)) return false;
    if (!project_mkdir_p(dest_dir)) { free(buf); return false; }

    size_t off = 0;
    size_t files = 0;
    unsigned long long total = 0;
    while (off + 512 <= len) {
        const uint8_t *hdr = buf + off;
        bool zero = true;
        for (size_t i = 0; i < 512; i++) {
            if (hdr[i] != 0) { zero = false; break; }
        }
        if (zero) break;
        if (++files > 4096) { free(buf); return false; }

        unsigned long long hdr_sum = 0;
        if (!ustar_octal_read(hdr + 148, 8, &hdr_sum)) { free(buf); return false; }
        unsigned calc = 0;
        for (size_t i = 0; i < 512; i++) calc += (i >= 148 && i < 156) ? ' ' : hdr[i];
        if (calc != hdr_sum) { free(buf); return false; }

        char rel[256];
        size_t nl = 0;
        while (nl < 100 && hdr[nl] != '\0') { rel[nl] = (char)hdr[nl]; nl++; }
        rel[nl] = '\0';
        if (!dp_safe_rel_path(rel)) {
            fprintf(stderr, "aksum install security error: unsafe path '%s'\n", rel);
            free(buf);
            return false;
        }
        uint8_t tf = hdr[156];
        if (tf != '0' && tf != '\0' && tf != '5') {
            fprintf(stderr, "aksum install security error: unsupported archive entry type\n");
            free(buf);
            return false;
        }
        unsigned long long fsize = 0, fmode = 0644;
        if (!ustar_octal_read(hdr + 124, 12, &fsize)) { free(buf); return false; }
        ustar_octal_read(hdr + 100, 8, &fmode);
        if (fsize > (64ULL * 1024ULL * 1024ULL) || total + fsize > (256ULL * 1024ULL * 1024ULL)) {
            free(buf);
            return false;
        }
        total += fsize;
        off += 512;
        if (fsize > len - off) { free(buf); return false; }

        char full[4200];
        snprintf(full, sizeof(full), "%s/%s", dest_dir, rel);
        char parent[4200];
        snprintf(parent, sizeof(parent), "%s", full);
        char *sl = strrchr(parent, '/');
        if (sl) { *sl = '\0'; project_mkdir_p(parent); }

        if (dp_is_symlink(full)) { free(buf); return false; }
        if (tf == '5') {
            project_mkdir_p(full);
        } else {
            FILE *wf = fopen(full, "wb");
            if (!wf) { free(buf); return false; }
            if (fsize > 0 && fwrite(buf + off, 1, (size_t)fsize, wf) != (size_t)fsize) {
                fclose(wf);
                free(buf);
                return false;
            }
            fclose(wf);
            chmod(full, (mode_t)(fmode & 0777u));
        }
        size_t padded = ((size_t)fsize + 511u) & ~511u;
        if (padded > len - off) { free(buf); return false; }
        off += padded;
    }
    free(buf);
    return true;
}

int dist_cmd_package_app(const char *argv0, int argc, char **argv) {
    const char *target_override = NULL;
    const char *out_override = NULL;
    const char *std_dir_arg = NULL;
    bool release_mode = true;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--target") == 0 && i + 1 < argc) target_override = argv[++i];
        else if (strncmp(argv[i], "--target=", 9) == 0) target_override = argv[i] + 9;
        else if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--out") == 0) && i + 1 < argc) out_override = argv[++i];
        else if (strcmp(argv[i], "--std-dir") == 0 && i + 1 < argc) std_dir_arg = argv[++i];
        else if (strcmp(argv[i], "--debug") == 0) release_mode = false;
        else if (strcmp(argv[i], "--release") == 0) release_mode = true;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: aksum package --app [--target <triple>] [--std-dir <dir>] [-o <bundle.akbundle>] [--debug|--release]\n");
            return 0;
        }
    }

    AksumManifest m;
    DiagList diags;
    diag_list_init(&diags);
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        return 1;
    }

    const char *raw_target = (target_override && target_override[0]) ? target_override : (m.target ? m.target : "x86_64-linux-gnu");
    AksumTargetInfo tinfo = {0};
    if (!aksum_resolve_target(raw_target, &tinfo) || !tinfo.native_supported) {
        fprintf(stderr, "aksum package --app error: unsupported target '%s'\n", raw_target);
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    const char *arch_str = (tinfo.arch == AK_TARGET_AARCH64_LINUX) ? "aarch64" :
                           (tinfo.arch == AK_TARGET_WASM32 || tinfo.arch == AK_TARGET_WASM32_WASI) ? "wasm32" : "x86_64";
    const char *os_str = (tinfo.arch == AK_TARGET_WASM32_WASI) ? "wasi" :
                         (tinfo.arch == AK_TARGET_WASM32) ? "wasm" :
                         (tinfo.arch == AK_TARGET_X86_64_NONE_ELF) ? "none" : "linux";

    const char *app_name = (m.name && m.name[0]) ? m.name : "app";
    const char *app_ver = (m.version && m.version[0]) ? m.version : "0.1.0";
    bool is_wasm = (tinfo.arch == AK_TARGET_WASM32 || tinfo.arch == AK_TARGET_WASM32_WASI);

    char stage_dir[4096], bin_dir[4200], entry_bin[4620], entry_rel[512];
    snprintf(stage_dir, sizeof(stage_dir), "target/bundle/%.128s-%.64s-%.128s", app_name, app_ver, tinfo.canonical_triple);
    snprintf(bin_dir, sizeof(bin_dir), "%s/bin", stage_dir);
    snprintf(entry_rel, sizeof(entry_rel), "bin/%.128s%s", app_name, is_wasm ? ".wasm" : "");
    snprintf(entry_bin, sizeof(entry_bin), "%s/%s", stage_dir, entry_rel);
    project_rm_rf(stage_dir);
    if (!project_mkdir_p(bin_dir)) {
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    char self_exe[4096] = "";
    if (!toolchain_get_self_exe(argv0, self_exe, sizeof(self_exe))) {
        snprintf(self_exe, sizeof(self_exe), "%s", (argv0 && argv0[0]) ? argv0 : "aksum");
    }

    const char *build_argv[16];
    int bi = 0;
    build_argv[bi++] = self_exe;
    build_argv[bi++] = "build";
    build_argv[bi++] = release_mode ? "--release" : "--debug";
    build_argv[bi++] = "--target";
    build_argv[bi++] = tinfo.canonical_triple;
    if (std_dir_arg && std_dir_arg[0]) {
        build_argv[bi++] = "--std-dir";
        build_argv[bi++] = std_dir_arg;
    }
    build_argv[bi++] = "-o";
    build_argv[bi++] = entry_bin;
    build_argv[bi] = NULL;

    int brc = -1;
    if (!toolchain_run_binary_args(self_exe, bi - 1, (char *const *)(build_argv + 1), &brc, &diags) || brc != 0) {
        diag_print_all(&diags, "aksum package --app");
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }
    if (!is_wasm) chmod(entry_bin, 0755);

    if (dp_is_reg("README.md")) {
        char dst[4200];
        snprintf(dst, sizeof(dst), "%s/README.md", stage_dir);
        dp_copy_file("README.md", dst, 0644);
    }
    if (dp_is_reg("LICENSE")) {
        char dst[4200];
        snprintf(dst, sizeof(dst), "%s/LICENSE", stage_dir);
        dp_copy_file("LICENSE", dst, 0644);
    }

    ElfRuntimeAudit audit;
    audit_elf_binary(entry_bin, &audit);

    /* Collect staged payload files deterministically to compute payload SHA-256 */
    BundleList files = {0};
    bundle_collect_dir(stage_dir, "", &files);
    qsort(files.items, files.count, sizeof(BundleFile), cmp_bundle_file);

    AksumSha256 pctx;
    aksum_sha256_init(&pctx);
    for (size_t i = 0; i < files.count; i++) {
        aksum_sha256_update(&pctx, (const uint8_t *)files.items[i].rel_path, strlen(files.items[i].rel_path) + 1);
        if (files.items[i].size > 0) {
            aksum_sha256_update(&pctx, files.items[i].data, files.items[i].size);
        }
    }
    uint8_t phash[32];
    aksum_sha256_final(&pctx, phash);
    char payload_sha[65] = "";
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        payload_sha[i * 2] = hex[(phash[i] >> 4) & 0xf];
        payload_sha[i * 2 + 1] = hex[phash[i] & 0xf];
    }
    payload_sha[64] = '\0';

    char manifest_path[4200];
    snprintf(manifest_path, sizeof(manifest_path), "%s/bundle-manifest.json", stage_dir);
    FILE *mf = fopen(manifest_path, "wb");
    if (!mf) {
        bundle_list_free(&files);
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    const char *rt_kind = is_wasm ? "wasi-host-runtime" :
                          audit.is_static ? "static-builtin-syscall" : "dynamic-system-libc";
    bool self_contained = (!is_wasm && audit.is_static);

    fprintf(mf, "{\n");
    fprintf(mf, "  \"format\": \"aksum-app-bundle-1.0\",\n");
    fprintf(mf, "  \"applicationName\": "); dp_json_escape(mf, app_name); fprintf(mf, ",\n");
    fprintf(mf, "  \"version\": "); dp_json_escape(mf, app_ver); fprintf(mf, ",\n");
    fprintf(mf, "  \"targetArchitecture\": "); dp_json_escape(mf, arch_str); fprintf(mf, ",\n");
    fprintf(mf, "  \"targetTriple\": "); dp_json_escape(mf, tinfo.canonical_triple); fprintf(mf, ",\n");
    fprintf(mf, "  \"operatingSystem\": "); dp_json_escape(mf, os_str); fprintf(mf, ",\n");
    fprintf(mf, "  \"runtimeRequirements\": {\n");
    fprintf(mf, "    \"kind\": "); dp_json_escape(mf, rt_kind); fprintf(mf, ",\n");
    fprintf(mf, "    \"selfContained\": %s,\n", self_contained ? "true" : "false");
    fprintf(mf, "    \"dynamicLinker\": "); dp_json_escape(mf, audit.interp); fprintf(mf, ",\n");
    fprintf(mf, "    \"externalSystemLibraries\": [");
    if (is_wasm) {
        fprintf(mf, "\"wasi-preview1-runtime\"");
    } else {
        for (size_t li = 0; li < audit.lib_count; li++) {
            if (li > 0) fprintf(mf, ", ");
            dp_json_escape(mf, audit.libs[li]);
        }
    }
    fprintf(mf, "]\n  },\n");
    fprintf(mf, "  \"includedLibraries\": [],\n");
    fprintf(mf, "  \"entryPoint\": "); dp_json_escape(mf, entry_rel); fprintf(mf, ",\n");
    fprintf(mf, "  \"filePermissions\": {\n");
    for (size_t i = 0; i < files.count; i++) {
        fprintf(mf, "    "); dp_json_escape(mf, files.items[i].rel_path);
        fprintf(mf, ": \"%04o\"%s\n", files.items[i].mode ? files.items[i].mode : 0644u,
                (i + 1 < files.count) ? "," : "");
    }
    fprintf(mf, "  },\n");
    fprintf(mf, "  \"packageChecksum\": \"%s\"\n", payload_sha);
    fprintf(mf, "}\n");
    fclose(mf);

    uint8_t *mdata = NULL;
    size_t msz = 0;
    if (bundle_read_file(manifest_path, &mdata, &msz)) {
        bundle_list_push(&files, "bundle-manifest.json", mdata, msz, 0644);
        free(mdata);
    }

    char out_bundle[4096], sha_path[4200];
    if (out_override && out_override[0]) {
        snprintf(out_bundle, sizeof(out_bundle), "%s", out_override);
    } else {
        snprintf(out_bundle, sizeof(out_bundle), "target/%s-%s-%s.akbundle", app_name, app_ver, tinfo.canonical_triple);
    }
    if (!write_bundle_ustar(out_bundle, &files)) {
        fprintf(stderr, "aksum package --app error: failed to write '%s'\n", out_bundle);
        bundle_list_free(&files);
        manifest_free(&m);
        diag_list_free(&diags);
        return 1;
    }

    char arch_sha[65] = "";
    aksum_sha256_file_hex(out_bundle, arch_sha);
    snprintf(sha_path, sizeof(sha_path), "%s.sha256", out_bundle);
    FILE *sf = fopen(sha_path, "wb");
    if (sf) {
        const char *bbase = strrchr(out_bundle, '/');
        fprintf(sf, "%s  %s\n", arch_sha, bbase ? (bbase + 1) : out_bundle);
        fclose(sf);
    }

    printf("Packaged application bundle: %s\n", out_bundle);
    printf("  App       : %s@%s (%s / %s)\n", app_name, app_ver, os_str, arch_str);
    printf("  Entry     : %s\n", entry_rel);
    printf("  Runtime   : %s (%s)\n", rt_kind, self_contained ? "standalone executable" : "external runtime required");
    printf("  Manifest  : %s\n", manifest_path);
    printf("  SHA-256   : %s\n", arch_sha);

    bundle_list_free(&files);
    manifest_free(&m);
    diag_list_free(&diags);
    return 0;
}

int dist_cmd_install_app(const char *argv0, int argc, char **argv) {
    (void)argv0;
    const char *bundle_path = NULL;
    const char *prefix = NULL;
    const char *expected_sha = NULL;
    for (int i = 2; i < argc; i++) {
        if ((strcmp(argv[i], "--bundle") == 0 || strcmp(argv[i], "--app") == 0) && i + 1 < argc && argv[i + 1][0] != '-') {
            bundle_path = argv[++i];
        } else if (strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) {
            prefix = argv[++i];
        } else if (strncmp(argv[i], "--prefix=", 9) == 0) {
            prefix = argv[i] + 9;
        } else if (strcmp(argv[i], "--sha256") == 0 && i + 1 < argc) {
            expected_sha = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: aksum install --bundle <file.akbundle> [--prefix <dir>] [--sha256 <hex>]\n");
            return 0;
        } else if (argv[i][0] != '-' && !bundle_path) {
            bundle_path = argv[i];
        }
    }

    if (!bundle_path || !dp_is_reg(bundle_path)) {
        fprintf(stderr, "aksum install --bundle error: bundle file '%s' not found\n", bundle_path ? bundle_path : "");
        return 1;
    }

    char default_prefix[2048] = "/usr/local";
    if (!prefix || !prefix[0]) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(default_prefix, sizeof(default_prefix), "%.2000s/.local", home);
        }
        prefix = default_prefix;
    }
    if (dp_is_dangerous_prefix(prefix)) {
        fprintf(stderr, "aksum install error: unsafe prefix '%s'\n", prefix);
        return 1;
    }

    char actual_sha[65] = "";
    if (!aksum_sha256_file_hex(bundle_path, actual_sha)) return 1;

    char sha_sidecar[4200];
    snprintf(sha_sidecar, sizeof(sha_sidecar), "%.4096s.sha256", bundle_path);
    if (expected_sha && expected_sha[0]) {
        if (strcmp(actual_sha, expected_sha) != 0) {
            fprintf(stderr, "aksum install security error: SHA-256 mismatch (expected %s, got %s)\n",
                    expected_sha, actual_sha);
            return 1;
        }
    } else if (dp_is_reg(sha_sidecar)) {
        char *stxt = NULL;
        if (dp_read_text(sha_sidecar, &stxt, NULL)) {
            char file_sha[128] = "";
            if (sscanf(stxt, "%127s", file_sha) == 1 && strlen(file_sha) == 64 &&
                strcmp(file_sha, actual_sha) != 0) {
                fprintf(stderr, "aksum install security error: sidecar SHA-256 mismatch\n");
                free(stxt);
                return 1;
            }
            free(stxt);
        }
    }

    DiagList diags;
    diag_list_init(&diags);
    char stage[256] = "";
    if (!toolchain_make_temp_dir(stage, sizeof(stage), &diags)) {
        diag_list_free(&diags);
        return 1;
    }
    if (!extract_bundle_ustar(bundle_path, stage)) {
        project_rm_rf(stage);
        diag_list_free(&diags);
        fprintf(stderr, "aksum install error: failed to extract bundle safely\n");
        return 1;
    }

    char mpath[512];
    snprintf(mpath, sizeof(mpath), "%s/bundle-manifest.json", stage);
    char *mtxt = NULL;
    char app_name[128] = "app", entry_rel[256] = "";
    if (!dp_read_text(mpath, &mtxt, NULL) ||
        !json_extract_str_simple(mtxt, "applicationName", app_name, sizeof(app_name)) ||
        !json_extract_str_simple(mtxt, "entryPoint", entry_rel, sizeof(entry_rel)) ||
        !dp_safe_rel_path(app_name) || strchr(app_name, '/') != NULL ||
        !dp_safe_rel_path(entry_rel)) {
        free(mtxt);
        project_rm_rf(stage);
        diag_list_free(&diags);
        fprintf(stderr, "aksum install error: invalid or missing bundle-manifest.json\n");
        return 1;
    }
    free(mtxt);

    char src_bin[1024];
    snprintf(src_bin, sizeof(src_bin), "%s/%s", stage, entry_rel);
    if (!dp_is_reg(src_bin)) {
        project_rm_rf(stage);
        diag_list_free(&diags);
        fprintf(stderr, "aksum install error: entryPoint '%s' missing from bundle\n", entry_rel);
        return 1;
    }

    char dst_bin_dir[4096], dst_bin[4400], dst_meta_dir[4096], dst_manifest[4400];
    snprintf(dst_bin_dir, sizeof(dst_bin_dir), "%.3800s/bin", prefix);
    snprintf(dst_meta_dir, sizeof(dst_meta_dir), "%.3800s/share/aksum/apps/%.128s", prefix, app_name);
    const char *ebase = strrchr(entry_rel, '/');
    snprintf(dst_bin, sizeof(dst_bin), "%.4000s/%.256s", dst_bin_dir, ebase ? (ebase + 1) : entry_rel);
    snprintf(dst_manifest, sizeof(dst_manifest), "%.4096s/bundle-manifest.json", dst_meta_dir);

    if (!project_mkdir_p(dst_bin_dir) || !project_mkdir_p(dst_meta_dir) ||
        !dp_copy_file(src_bin, dst_bin, 0755) || !dp_copy_file(mpath, dst_manifest, 0644)) {
        project_rm_rf(stage);
        diag_list_free(&diags);
        fprintf(stderr, "aksum install error: failed to copy files into '%s'\n", prefix);
        return 1;
    }

    project_rm_rf(stage);
    diag_list_free(&diags);
    printf("Installed AKSUM application '%s' (verified sha256=%.16s...)\n", app_name, actual_sha);
    printf("  Executable : %s\n", dst_bin);
    printf("  Manifest   : %s\n", dst_manifest);
    return 0;
}

int dist_cmd_publish_app(const char *argv0, int argc, char **argv) {
    (void)argv0;
    const char *bundle_path = NULL;
    const char *repo_dir = getenv("AKSUM_APP_REPO");
    if (!repo_dir || !repo_dir[0]) repo_dir = ".aksum/releases";
    const char *registry_url = NULL;

    for (int i = 2; i < argc; i++) {
        if ((strcmp(argv[i], "--bundle") == 0 || strcmp(argv[i], "--app") == 0) && i + 1 < argc && argv[i + 1][0] != '-') {
            bundle_path = argv[++i];
        } else if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) {
            repo_dir = argv[++i];
        } else if (strcmp(argv[i], "--registry") == 0 && i + 1 < argc) {
            registry_url = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: aksum publish --bundle <file.akbundle> [--repo <dir> | --registry https://...]\n");
            return 0;
        } else if (argv[i][0] != '-' && !bundle_path) {
            bundle_path = argv[i];
        }
    }

    if (registry_url && strncmp(registry_url, "https://", 8) != 0) {
        fprintf(stderr, "aksum publish security error: remote registry URL must use HTTPS\n");
        return 1;
    }

    if (!bundle_path || !dp_is_reg(bundle_path)) {
        fprintf(stderr, "aksum publish --bundle error: bundle '%s' not found\n", bundle_path ? bundle_path : "");
        return 1;
    }

    char sha[65] = "";
    if (!aksum_sha256_file_hex(bundle_path, sha)) return 1;

    if (!project_mkdir_p(repo_dir)) {
        fprintf(stderr, "aksum publish error: cannot create release directory '%s'\n", repo_dir);
        return 1;
    }
    const char *bname = strrchr(bundle_path, '/');
    bname = bname ? (bname + 1) : bundle_path;

    char dst_bundle[4200], dst_sha[4250];
    snprintf(dst_bundle, sizeof(dst_bundle), "%s/%s", repo_dir, bname);
    snprintf(dst_sha, sizeof(dst_sha), "%s/%s.sha256", repo_dir, bname);
    if (!dp_copy_file(bundle_path, dst_bundle, 0644)) {
        fprintf(stderr, "aksum publish error: cannot copy bundle to '%s'\n", dst_bundle);
        return 1;
    }
    FILE *sf = fopen(dst_sha, "wb");
    if (sf) {
        fprintf(sf, "%s  %s\n", sha, bname);
        fclose(sf);
    }

    printf("Published application bundle: %s\n", dst_bundle);
    printf("  Checksum file : %s\n", dst_sha);
    printf("  SHA-256       : %s\n", sha);
    return 0;
}
