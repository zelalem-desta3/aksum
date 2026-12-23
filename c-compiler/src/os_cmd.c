#define _XOPEN_SOURCE 700
#include "os_cmd.h"
#include "ast.h"
#include "mem.h"
#include "module.h"
#include "project.h"
#include "semantic.h"
#include "sha256.h"
#include "toolchain.h"
#include "ak_platform.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

static void print_os_usage(void) {
    printf("AKSUM OS Bare-Metal Tooling\n\n");
    printf("Usage:\n");
    printf("  aksum os init <name>                   Scaffold a bare-metal x86_64 AKSUM OS workspace\n");
    printf("  aksum os check [--dir <path>]          Type-check OS kernel for x86_64-none-elf\n");
    printf("  aksum os build [--dir <path>] [-O0|-O2] [-o <out.elf>]  Build higher-half ELF64 kernel\n");
    printf("  aksum os image [--dir <path>] [-o <out.iso>]            Create ISO-9660 OS image\n");
    printf("  aksum os run [--dir <path>] [--machine=qemu] [--dry-run] Launch or inspect QEMU run\n");
    printf("  aksum os debug [--dir <path>] [--dry-run]               Launch QEMU + GDB stub session\n");
    printf("  aksum os test [--dir <path>]                            Validate kernel ELF, ISO, and OS tests\n");
    printf("  aksum os validate-boot [--dir <path>] [--iso <path>]    Validate Limine config, paths, BIOS/UEFI files\n");
    printf("  aksum os clean [--dir <path>]                           Clean OS build artifacts\n");
    printf("  aksum os info [--dir <path>]                            Show OS manifest and host tool status\n");
}

static bool os_file_exists(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd_le64(const uint8_t *p) {
    uint64_t lo = rd_le32(p);
    uint64_t hi = rd_le32(p + 4);
    return lo | (hi << 32);
}

static void wr_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wr_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void wr_both16(uint8_t *p, uint16_t v) {
    wr_le16(p, v);
    wr_be16(p + 2, v);
}

static void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static void wr_both32(uint8_t *p, uint32_t v) {
    wr_le32(p, v);
    wr_be32(p + 4, v);
}

static bool write_text(const char *path, const char *txt) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    size_t n = strlen(txt);
    bool ok = (fwrite(txt, 1, n, f) == n);
    fclose(f);
    return ok;
}

static bool find_ovmf_firmware(char *out_buf, size_t out_sz) {
    const char *candidates[] = {
        "/usr/share/OVMF/OVMF_CODE.fd",
        "/usr/share/OVMF/OVMF_CODE_4M.fd",
        "/usr/share/OVMF/OVMF.fd",
        "/usr/share/ovmf/OVMF.fd",
        "/usr/share/qemu/OVMF.fd",
        "/usr/share/edk2/ovmf/OVMF_CODE.fd",
        NULL
    };
    for (int i = 0; candidates[i]; i++) {
        if (os_file_exists(candidates[i])) {
            snprintf(out_buf, out_sz, "%s", candidates[i]);
            return true;
        }
    }
    return false;
}

static bool find_limine_cd_files(char *bios_cd, size_t bsz, char *uefi_cd, size_t usz,
                                 char *bootx64, size_t xsz) {
    const char *env_dir = getenv("LIMINE_DIR");
    const char *dirs[] = {
        env_dir,
        "/usr/share/limine",
        "/usr/local/share/limine",
        "/opt/limine",
        "/tmp/limine",
        "limine",
        "boot/limine",
        NULL
    };
    bios_cd[0] = '\0';
    uefi_cd[0] = '\0';
    bootx64[0] = '\0';
    for (int i = 0; i < 7; i++) {
        if (!dirs[i] || !dirs[i][0]) continue;
        char p1[1024], p2[1024], p3[1024];
        snprintf(p1, sizeof(p1), "%s/limine-bios-cd.bin", dirs[i]);
        snprintf(p2, sizeof(p2), "%s/limine-uefi-cd.bin", dirs[i]);
        snprintf(p3, sizeof(p3), "%s/BOOTX64.EFI", dirs[i]);
        if (os_file_exists(p1) && os_file_exists(p2)) {
            snprintf(bios_cd, bsz, "%s", p1);
            snprintf(uefi_cd, usz, "%s", p2);
            if (os_file_exists(p3)) snprintf(bootx64, xsz, "%s", p3);
            return true;
        }
    }
    return false;
}

static bool find_limine_bios_sys(char *out_buf, size_t osz) {
    const char *env_dir = getenv("LIMINE_DIR");
    const char *dirs[] = {
        env_dir,
        "/usr/share/limine",
        "/usr/local/share/limine",
        "/opt/limine",
        "/tmp/limine",
        "limine",
        "boot/limine",
        NULL
    };
    out_buf[0] = '\0';
    for (int i = 0; i < 7; i++) {
        if (!dirs[i] || !dirs[i][0]) continue;
        char p[1024];
        snprintf(p, sizeof(p), "%s/limine-bios.sys", dirs[i]);
        if (os_file_exists(p)) {
            snprintf(out_buf, osz, "%s", p);
            return true;
        }
    }
    return false;
}

static bool iso_entry_name_match(const uint8_t *rec, size_t rec_len, const char *want) {
    uint8_t nlen = rec[32];
    size_t wlen = strlen(want);
    /* Check Rock Ridge NM entry first */
    size_t su = 33u + nlen + ((nlen & 1u) ? 0u : 1u);
    char rr[128];
    size_t rpos = 0;
    while (su + 4 <= rec_len) {
        uint8_t slen = rec[su + 2];
        if (slen < 4 || su + slen > rec_len) break;
        if (rec[su] == 'N' && rec[su + 1] == 'M' && slen > 5) {
            size_t nb = (size_t)(slen - 5);
            for (size_t k = 0; k < nb && rpos + 1 < sizeof(rr); k++) {
                rr[rpos++] = (char)rec[su + 5 + k];
            }
        }
        su += slen;
    }
    if (rpos > 0) {
        rr[rpos] = '\0';
        if (rpos == wlen) {
            bool eq = true;
            for (size_t i = 0; i < wlen; i++) {
                if (tolower((unsigned char)rr[i]) != tolower((unsigned char)want[i])) {
                    eq = false;
                    break;
                }
            }
            if (eq) return true;
        }
    }
    /* Standard ECMA-119 fallback (strip ';1' and normalize '_' vs '-') */
    char base[128];
    size_t blen = 0;
    for (size_t i = 0; i < nlen && blen + 1 < sizeof(base); i++) {
        char c = (char)rec[33 + i];
        if (c == ';') break;
        base[blen++] = c;
    }
    base[blen] = '\0';
    if (blen != wlen) return false;
    for (size_t i = 0; i < wlen; i++) {
        char a = (char)tolower((unsigned char)base[i]);
        char b = (char)tolower((unsigned char)want[i]);
        if (a == '_') a = '-';
        if (b == '_') b = '-';
        if (a != b) return false;
    }
    return true;
}

static bool iso_find_child(FILE *f, uint32_t dir_lba, uint32_t dir_len, const char *name,
                           uint32_t *out_lba, uint32_t *out_len, bool *out_is_dir) {
    uint32_t secs = (dir_len + 2047u) / 2048u;
    if (secs == 0) secs = 1u;
    if (secs > 16u) secs = 16u;
    uint8_t sec[2048];
    for (uint32_t s = 0; s < secs; s++) {
        if (fseek(f, (long)(dir_lba + s) * 2048L, SEEK_SET) != 0) return false;
        if (fread(sec, 1, 2048, f) != 2048) return false;
        size_t off = 0;
        while (off + 33 < 2048 && sec[off] > 0) {
            uint8_t rlen = sec[off];
            if (off + rlen > 2048) break;
            if (iso_entry_name_match(sec + off, rlen, name)) {
                if (out_lba) *out_lba = rd_le32(sec + off + 2);
                if (out_len) *out_len = rd_le32(sec + off + 10);
                if (out_is_dir) *out_is_dir = (sec[off + 25] & 0x02) != 0;
                return true;
            }
            off += rlen;
        }
    }
    return false;
}

static bool iso_resolve_path(FILE *f, uint32_t root_lba, uint32_t root_len, const char *path,
                             uint32_t *out_lba, uint32_t *out_len, bool *out_is_dir) {
    uint32_t cur_lba = root_lba, cur_len = root_len;
    bool cur_dir = true;
    const char *p = path;
    while (*p == '/') p++;
    if (!*p) {
        if (out_lba) *out_lba = cur_lba;
        if (out_len) *out_len = cur_len;
        if (out_is_dir) *out_is_dir = true;
        return true;
    }
    while (*p) {
        char comp[128];
        size_t cl = 0;
        while (*p && *p != '/' && cl + 1 < sizeof(comp)) comp[cl++] = *p++;
        comp[cl] = '\0';
        while (*p == '/') p++;
        if (strcmp(comp, "..") == 0) return false;
        if (!cur_dir) return false;
        if (!iso_find_child(f, cur_lba, cur_len, comp, &cur_lba, &cur_len, &cur_dir)) return false;
    }
    if (out_lba) *out_lba = cur_lba;
    if (out_len) *out_len = cur_len;
    if (out_is_dir) *out_is_dir = cur_dir;
    return true;
}

static bool validate_limine_config_text(const char *txt, char *out_kpath, size_t kpsz, DiagList *diags) {
    out_kpath[0] = '\0';
    bool has_protocol_limine = false;
    bool has_path = false;
    const char *p = txt;
    while (*p) {
        char line[512];
        size_t n = 0;
        while (*p && *p != '\n' && *p != '\r' && n + 1 < sizeof(line)) line[n++] = *p++;
        line[n] = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || *s == '#') continue;

        if (strncmp(s, "protocol:", 9) == 0) {
            char *v = s + 9;
            while (*v == ' ' || *v == '\t') v++;
            if (strcmp(v, "limine") == 0) {
                has_protocol_limine = true;
            } else {
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "Unsupported Limine boot protocol '%s' (expected 'limine')", v);
                return false;
            }
        } else if (strncmp(s, "path:", 5) == 0 || strncmp(s, "kernel_path:", 12) == 0) {
            char *v = strchr(s, ':') + 1;
            while (*v == ' ' || *v == '\t') v++;
            if (strncmp(v, "boot():/", 8) == 0) {
                v += 7; /* keep leading '/' */
            } else if (v[0] == '/') {
                /* OK */
            } else {
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "Invalid Limine kernel path '%s' (must start with 'boot():/' or '/')", v);
                return false;
            }
            if (strstr(v, "..") != NULL) {
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "Invalid Limine kernel path '%s': parent traversal '..' forbidden", v);
                return false;
            }
            if (strlen(v) < 2) {
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "Empty Limine kernel path");
                return false;
            }
            snprintf(out_kpath, kpsz, "%s", v);
            has_path = true;
        }
    }
    if (!has_protocol_limine) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "limine.conf missing 'protocol: limine' directive");
        return false;
    }
    if (!has_path) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "limine.conf missing 'path:' / 'kernel_path:' directive");
        return false;
    }
    return true;
}

static bool os_validate_limine_boot(const char *dir, const char *iso_path, DiagList *diags) {
    char conf_path[1024], elf_path[1024];
    if (dir && dir[0]) {
        snprintf(conf_path, sizeof(conf_path), "%s/limine.conf", dir);
        snprintf(elf_path, sizeof(elf_path), "%s/target/aksum-kernel.elf", dir);
    } else {
        snprintf(conf_path, sizeof(conf_path), "limine.conf");
        snprintf(elf_path, sizeof(elf_path), "target/aksum-kernel.elf");
    }

    bool ok = true;
    char kpath_in_cfg[256] = "";
    /* 1. Validate limine.conf */
    if (!os_file_exists(conf_path)) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Missing Limine boot configuration: %s", conf_path);
        ok = false;
    } else {
        FILE *fc = fopen(conf_path, "rb");
        if (!fc) {
            if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                "Cannot open Limine config: %s", conf_path);
            ok = false;
        } else {
            fseek(fc, 0, SEEK_END);
            long sz = ftell(fc);
            fseek(fc, 0, SEEK_SET);
            if (sz <= 0 || sz > 65536) {
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "Limine config '%s' is empty or oversized (%ld B)", conf_path, sz);
                ok = false;
            } else {
                char *txt = (char *)ak_malloc((size_t)sz + 1);
                if (fread(txt, 1, (size_t)sz, fc) != (size_t)sz) {
                    ok = false;
                } else {
                    txt[sz] = '\0';
                    if (!validate_limine_config_text(txt, kpath_in_cfg, sizeof(kpath_in_cfg), diags)) {
                        ok = false;
                    }
                }
                free(txt);
            }
            fclose(fc);
        }
    }

    /* 2. Validate kernel ELF */
    if (!os_file_exists(elf_path)) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Missing kernel image: %s", elf_path);
        ok = false;
    } else {
        OsKernelElfInfo kinfo;
        if (!os_verify_kernel_elf(elf_path, &kinfo, diags)) {
            ok = false;
        } else if (!kinfo.higher_half_entry || !kinfo.has_limine_section) {
            if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                "Kernel ELF '%s' missing higher-half entry or .limine_requests section", elf_path);
            ok = false;
        }
    }

    /* 3. Validate BIOS & UEFI Limine boot files */
    char bios_cd[1024], uefi_cd[1024], bootx64[1024], bios_sys[1024];
    bool has_cd = find_limine_cd_files(bios_cd, sizeof(bios_cd), uefi_cd, sizeof(uefi_cd), bootx64, sizeof(bootx64));
    bool has_sys = find_limine_bios_sys(bios_sys, sizeof(bios_sys));
    if (!has_cd) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Missing Limine BIOS/UEFI CD images (limine-bios-cd.bin / limine-uefi-cd.bin); set LIMINE_DIR");
        ok = false;
    }
    if (!has_sys) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Missing Limine BIOS stage file (limine-bios.sys)");
        ok = false;
    }
    if (has_cd && !bootx64[0]) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Missing Limine UEFI bootloader binary (BOOTX64.EFI)");
        ok = false;
    }

    /* 4. Validate ISO image contents (BIOS + UEFI + config path resolution) if provided */
    if (iso_path && iso_path[0]) {
        FILE *fi = fopen(iso_path, "rb");
        if (!fi) {
            if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                "Missing ISO image: %s", iso_path);
            ok = false;
        } else {
            fseek(fi, 0, SEEK_END);
            long isz = ftell(fi);
            fseek(fi, 0, SEEK_SET);
            if (isz < 20L * 2048L) {
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "ISO image '%s' is truncated (%ld B)", iso_path, isz);
                ok = false;
            } else {
                uint8_t pvd[2048];
                fseek(fi, 16L * 2048L, SEEK_SET);
                if (fread(pvd, 1, 2048, fi) != 2048 || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) {
                    if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                        "ISO image '%s' has invalid ECMA-119 PVD", iso_path);
                    ok = false;
                } else {
                    uint32_t root_lba = rd_le32(pvd + 156 + 2);
                    uint32_t root_len = rd_le32(pvd + 156 + 10);
                    uint32_t flba = 0, flen = 0;
                    bool fdir = false;
                    const char *kcheck = kpath_in_cfg[0] ? kpath_in_cfg : "/boot/aksum-kernel.elf";
                    if (!iso_resolve_path(fi, root_lba, root_len, kcheck, &flba, &flen, &fdir) || fdir || flen < 64) {
                        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                            "ISO missing configured kernel path '%s'", kcheck);
                        ok = false;
                    }
                    if (!iso_resolve_path(fi, root_lba, root_len, "/boot/limine/limine.conf", &flba, &flen, &fdir) || fdir) {
                        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                            "ISO missing /boot/limine/limine.conf");
                        ok = false;
                    }
                    if (!iso_resolve_path(fi, root_lba, root_len, "/boot/limine/limine-bios.sys", &flba, &flen, &fdir) || fdir) {
                        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                            "ISO missing BIOS file /boot/limine/limine-bios.sys");
                        ok = false;
                    }
                    if (!iso_resolve_path(fi, root_lba, root_len, "/EFI/BOOT/BOOTX64.EFI", &flba, &flen, &fdir) || fdir) {
                        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                            "ISO missing UEFI bootloader /EFI/BOOT/BOOTX64.EFI");
                        ok = false;
                    }
                    /* Check El-Torito Boot Record Volume Descriptor (sector 17) */
                    uint8_t br[2048];
                    fseek(fi, 17L * 2048L, SEEK_SET);
                    if (fread(br, 1, 2048, fi) != 2048 || br[0] != 0 || memcmp(br + 1, "CD001", 5) != 0 ||
                        memcmp(br + 7, "EL TORITO SPECIFICATION", 23) != 0) {
                        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                            "ISO missing El-Torito BIOS/UEFI boot record (sector 17)");
                        ok = false;
                    }
                }
            }
            fclose(fi);
        }
    }
    return ok;
}

static int os_cmd_validate_boot(const char *dir, const char *iso_path) {
    DiagList diags;
    diag_list_init(&diags);
    bool ok = os_validate_limine_boot(dir, iso_path, &diags);
    if (!ok) {
        diag_print_all(&diags, dir ? dir : "limine.conf");
        diag_list_free(&diags);
        fprintf(stderr, "Limine boot validation: FAIL\n");
        return 1;
    }
    char bios_cd[1024], uefi_cd[1024], bootx64[1024], bios_sys[1024];
    find_limine_cd_files(bios_cd, sizeof(bios_cd), uefi_cd, sizeof(uefi_cd), bootx64, sizeof(bootx64));
    find_limine_bios_sys(bios_sys, sizeof(bios_sys));
    printf("Limine boot validation: PASS\n");
    printf("  BIOS cd  : %s\n", bios_cd);
    printf("  BIOS sys : %s\n", bios_sys);
    printf("  UEFI cd  : %s\n", uefi_cd);
    printf("  BOOTX64  : %s\n", bootx64);
    if (iso_path && iso_path[0]) printf("  ISO      : %s (PVD + El-Torito + BIOS/UEFI + kernel verified)\n", iso_path);
    diag_list_free(&diags);
    return 0;
}

bool os_verify_kernel_elf(const char *elf_path, OsKernelElfInfo *out_info, DiagList *diags) {
    if (out_info) memset(out_info, 0, sizeof(*out_info));
    FILE *f = fopen(elf_path, "rb");
    if (!f) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Cannot open kernel ELF '%s': %s", elf_path, strerror(errno));
        return false;
    }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz < 64) {
        fclose(f);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Kernel ELF '%s' is truncated (%ld bytes)", elf_path, fsz);
        return false;
    }
    uint8_t *buf = (uint8_t *)ak_malloc((size_t)fsz);
    if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz) {
        fclose(f);
        free(buf);
        return false;
    }
    fclose(f);

    if (buf[0] != 0x7F || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F' ||
        buf[4] != 2 || buf[5] != 1) {
        free(buf);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "'%s' is not a valid 64-bit little-endian ELF image", elf_path);
        return false;
    }

    uint16_t e_type = rd_le16(buf + 16);
    uint16_t e_machine = rd_le16(buf + 18);
    uint64_t e_entry = rd_le64(buf + 24);
    uint64_t e_phoff = rd_le64(buf + 32);
    uint64_t e_shoff = rd_le64(buf + 40);
    uint16_t e_phentsize = rd_le16(buf + 54);
    uint16_t e_phnum = rd_le16(buf + 56);
    uint16_t e_shentsize = rd_le16(buf + 58);
    uint16_t e_shnum = rd_le16(buf + 60);
    uint16_t e_shstrndx = rd_le16(buf + 62);

    if (e_type != 2 || e_machine != 62) {
        free(buf);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "'%s' must be ET_EXEC (2) EM_X86_64 (62), got type=%u machine=%u",
                            elf_path, e_type, e_machine);
        return false;
    }
    if (e_phnum == 0 || e_phentsize < 56 ||
        e_phoff + (uint64_t)e_phnum * (uint64_t)e_phentsize > (uint64_t)fsz) {
        free(buf);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "'%s' has invalid ELF program headers", elf_path);
        return false;
    }

    uint16_t pt_load_cnt = 0;
    for (uint16_t i = 0; i < e_phnum; i++) {
        const uint8_t *ph = buf + e_phoff + (size_t)i * (size_t)e_phentsize;
        uint32_t p_type = rd_le32(ph + 0);
        uint64_t p_offset = rd_le64(ph + 8);
        uint64_t p_filesz = rd_le64(ph + 32);
        uint64_t p_memsz = rd_le64(ph + 40);
        if (p_type == 1) {
            pt_load_cnt++;
            if (p_filesz > p_memsz || p_offset + p_filesz > (uint64_t)fsz) {
                free(buf);
                if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                                    "'%s' PT_LOAD[%u] exceeds file bounds", elf_path, i);
                return false;
            }
        }
    }
    if (pt_load_cnt == 0) {
        free(buf);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "'%s' contains zero PT_LOAD segments", elf_path);
        return false;
    }

    bool has_limine = false;
    if (e_shnum > 0 && e_shentsize >= 64 &&
        e_shoff + (uint64_t)e_shnum * (uint64_t)e_shentsize <= (uint64_t)fsz &&
        e_shstrndx < e_shnum) {
        const uint8_t *shstr = buf + e_shoff + (size_t)e_shstrndx * (size_t)e_shentsize;
        uint64_t str_off = rd_le64(shstr + 24);
        uint64_t str_sz = rd_le64(shstr + 32);
        if (str_off + str_sz <= (uint64_t)fsz) {
            for (uint16_t s = 0; s < e_shnum; s++) {
                const uint8_t *sh = buf + e_shoff + (size_t)s * (size_t)e_shentsize;
                uint32_t sh_name = rd_le32(sh + 0);
                uint64_t sh_size = rd_le64(sh + 32);
                if ((uint64_t)sh_name < str_sz) {
                    const char *nm = (const char *)(buf + str_off + sh_name);
                    size_t maxn = (size_t)(str_sz - sh_name);
                    if (maxn > 16 && strncmp(nm, ".limine_requests", 16) == 0 && sh_size > 0) {
                        has_limine = true;
                    }
                }
            }
        }
    }

    if (out_info) {
        out_info->entry_vaddr = e_entry;
        out_info->machine = e_machine;
        out_info->elf_type = e_type;
        out_info->phnum = e_phnum;
        out_info->shnum = e_shnum;
        out_info->has_limine_section = has_limine;
        out_info->higher_half_entry = (e_entry >= 0xffffffff80000000ULL);
        out_info->file_size = (uint64_t)fsz;
    }
    free(buf);
    return true;
}

static size_t iso_append_dir_record(uint8_t *dir_buf, size_t pos, uint32_t lba,
                                    uint32_t data_len, uint8_t flags, const char *ident,
                                    size_t ident_len) {
    uint8_t rec_len = (uint8_t)(33u + ident_len + ((ident_len % 2u == 0) ? 1u : 0u));
    uint8_t *r = dir_buf + pos;
    memset(r, 0, rec_len);
    r[0] = rec_len;
    r[1] = 0;
    wr_both32(r + 2, lba);
    wr_both32(r + 10, data_len);
    /* Fixed reproducible timestamp: 2026-01-01 00:00:00 UTC */
    r[18] = 126; r[19] = 1; r[20] = 1; r[21] = 0; r[22] = 0; r[23] = 0; r[24] = 0;
    r[25] = flags;
    r[26] = 0;
    r[27] = 0;
    wr_both16(r + 28, 1);
    r[32] = (uint8_t)ident_len;
    memcpy(r + 33, ident, ident_len);
    return pos + rec_len;
}

static size_t iso_append_pt_entry(uint8_t *buf, size_t pos, bool big_endian,
                                  uint32_t lba, uint16_t parent_idx, const char *name) {
    size_t nlen = strlen(name);
    uint8_t *p = buf + pos;
    p[0] = (uint8_t)nlen;
    p[1] = 0;
    if (big_endian) {
        wr_be32(p + 2, lba);
        wr_be16(p + 6, parent_idx);
    } else {
        wr_le32(p + 2, lba);
        wr_le16(p + 6, parent_idx);
    }
    memcpy(p + 8, name, nlen);
    if (nlen & 1u) p[8 + nlen] = 0;
    return pos + 8u + nlen + (nlen & 1u);
}

bool os_build_iso9660_image(const char *kernel_elf_path,
                            const char *limine_conf_path,
                            const char *out_iso_path,
                            DiagList *diags) {
    FILE *fk = fopen(kernel_elf_path, "rb");
    if (!fk) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Cannot open kernel ELF '%s': %s", kernel_elf_path, strerror(errno));
        return false;
    }
    fseek(fk, 0, SEEK_END);
    long ksz_l = ftell(fk);
    fseek(fk, 0, SEEK_SET);
    if (ksz_l <= 0 || ksz_l > 64L * 1024L * 1024L) {
        fclose(fk);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Invalid kernel ELF size for ISO: %ld", ksz_l);
        return false;
    }
    size_t ksz = (size_t)ksz_l;
    uint8_t *kbuf = (uint8_t *)ak_malloc(ksz);
    if (fread(kbuf, 1, ksz, fk) != ksz) {
        fclose(fk);
        free(kbuf);
        return false;
    }
    fclose(fk);

    const char *default_cfg =
        "timeout: 3\n"
        "/AKSUM OS\n"
        "    protocol: limine\n"
        "    path: boot():/boot/aksum-kernel.elf\n";
    uint8_t *cbuf = NULL;
    size_t csz = 0;
    if (limine_conf_path && os_file_exists(limine_conf_path)) {
        FILE *fc = fopen(limine_conf_path, "rb");
        if (fc) {
            fseek(fc, 0, SEEK_END);
            long l = ftell(fc);
            fseek(fc, 0, SEEK_SET);
            if (l > 0 && l < 1024L * 1024L) {
                csz = (size_t)l;
                cbuf = (uint8_t *)ak_malloc(csz);
                if (fread(cbuf, 1, csz, fc) != csz) { free(cbuf); cbuf = NULL; csz = 0; }
            }
            fclose(fc);
        }
    }
    if (!cbuf) {
        csz = strlen(default_cfg);
        cbuf = (uint8_t *)ak_malloc(csz);
        memcpy(cbuf, default_cfg, csz);
    }

    const uint32_t SEC = 2048u;
    const uint32_t LBA_PVD = 16u;
    const uint32_t LBA_TERM = 17u;
    const uint32_t LBA_PT_L = 18u;
    const uint32_t LBA_PT_M = 19u;
    const uint32_t LBA_DIR_ROOT = 20u;
    const uint32_t LBA_DIR_BOOT = 21u;
    const uint32_t LBA_DIR_LIMINE = 22u;
    const uint32_t LBA_DIR_EFI = 23u;
    const uint32_t LBA_DIR_EFIBOOT = 24u;
    const uint32_t LBA_LIMINE_CONF = 25u;
    uint32_t conf_secs = (uint32_t)((csz + SEC - 1u) / SEC);
    if (conf_secs == 0) conf_secs = 1u;
    const uint32_t LBA_KERNEL = LBA_LIMINE_CONF + conf_secs;
    uint32_t kern_secs = (uint32_t)((ksz + SEC - 1u) / SEC);
    if (kern_secs == 0) kern_secs = 1u;
    uint32_t total_secs = LBA_KERNEL + kern_secs;

    size_t total_bytes = (size_t)total_secs * SEC;
    uint8_t *iso = (uint8_t *)ak_calloc(1, total_bytes);

    /* Path Tables (L & M) */
    size_t pt_sz = 0;
    pt_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_L * SEC, pt_sz, false, LBA_DIR_ROOT, 1, "\x00");
    /* Root entry name length is 1 byte (0x00), fix manual root PT entry: */
    memset(iso + (size_t)LBA_PT_L * SEC, 0, 10);
    iso[(size_t)LBA_PT_L * SEC + 0] = 1;
    wr_le32(iso + (size_t)LBA_PT_L * SEC + 2, LBA_DIR_ROOT);
    wr_le16(iso + (size_t)LBA_PT_L * SEC + 6, 1);
    pt_sz = 10;
    pt_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_L * SEC, pt_sz, false, LBA_DIR_BOOT, 1, "BOOT");
    pt_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_L * SEC, pt_sz, false, LBA_DIR_EFI, 1, "EFI");
    pt_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_L * SEC, pt_sz, false, LBA_DIR_LIMINE, 2, "LIMINE");
    pt_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_L * SEC, pt_sz, false, LBA_DIR_EFIBOOT, 3, "BOOT");

    size_t ptm_sz = 0;
    iso[(size_t)LBA_PT_M * SEC + 0] = 1;
    wr_be32(iso + (size_t)LBA_PT_M * SEC + 2, LBA_DIR_ROOT);
    wr_be16(iso + (size_t)LBA_PT_M * SEC + 6, 1);
    ptm_sz = 10;
    ptm_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_M * SEC, ptm_sz, true, LBA_DIR_BOOT, 1, "BOOT");
    ptm_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_M * SEC, ptm_sz, true, LBA_DIR_EFI, 1, "EFI");
    ptm_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_M * SEC, ptm_sz, true, LBA_DIR_LIMINE, 2, "LIMINE");
    ptm_sz = iso_append_pt_entry(iso + (size_t)LBA_PT_M * SEC, ptm_sz, true, LBA_DIR_EFIBOOT, 3, "BOOT");

    /* Directories */
    uint8_t *d_root = iso + (size_t)LBA_DIR_ROOT * SEC;
    size_t rp = 0;
    rp = iso_append_dir_record(d_root, rp, LBA_DIR_ROOT, SEC, 0x02, "\x00", 1);
    rp = iso_append_dir_record(d_root, rp, LBA_DIR_ROOT, SEC, 0x02, "\x01", 1);
    rp = iso_append_dir_record(d_root, rp, LBA_DIR_BOOT, SEC, 0x02, "BOOT", 4);
    rp = iso_append_dir_record(d_root, rp, LBA_DIR_EFI, SEC, 0x02, "EFI", 3);
    (void)rp;

    uint8_t *d_boot = iso + (size_t)LBA_DIR_BOOT * SEC;
    size_t bp = 0;
    bp = iso_append_dir_record(d_boot, bp, LBA_DIR_BOOT, SEC, 0x02, "\x00", 1);
    bp = iso_append_dir_record(d_boot, bp, LBA_DIR_ROOT, SEC, 0x02, "\x01", 1);
    bp = iso_append_dir_record(d_boot, bp, LBA_KERNEL, (uint32_t)ksz, 0x00, "AKSUM_KERNEL.ELF;1", 18);
    bp = iso_append_dir_record(d_boot, bp, LBA_DIR_LIMINE, SEC, 0x02, "LIMINE", 6);
    (void)bp;

    uint8_t *d_lim = iso + (size_t)LBA_DIR_LIMINE * SEC;
    size_t lp = 0;
    lp = iso_append_dir_record(d_lim, lp, LBA_DIR_LIMINE, SEC, 0x02, "\x00", 1);
    lp = iso_append_dir_record(d_lim, lp, LBA_DIR_BOOT, SEC, 0x02, "\x01", 1);
    lp = iso_append_dir_record(d_lim, lp, LBA_LIMINE_CONF, (uint32_t)csz, 0x00, "LIMINE.CONF;1", 13);
    (void)lp;

    uint8_t *d_efi = iso + (size_t)LBA_DIR_EFI * SEC;
    size_t ep = 0;
    ep = iso_append_dir_record(d_efi, ep, LBA_DIR_EFI, SEC, 0x02, "\x00", 1);
    ep = iso_append_dir_record(d_efi, ep, LBA_DIR_ROOT, SEC, 0x02, "\x01", 1);
    ep = iso_append_dir_record(d_efi, ep, LBA_DIR_EFIBOOT, SEC, 0x02, "BOOT", 4);
    (void)ep;

    uint8_t *d_eb = iso + (size_t)LBA_DIR_EFIBOOT * SEC;
    size_t ebp = 0;
    ebp = iso_append_dir_record(d_eb, ebp, LBA_DIR_EFIBOOT, SEC, 0x02, "\x00", 1);
    ebp = iso_append_dir_record(d_eb, ebp, LBA_DIR_EFI, SEC, 0x02, "\x01", 1);
    (void)ebp;

    /* Primary Volume Descriptor (sector 16) */
    uint8_t *pvd = iso + (size_t)LBA_PVD * SEC;
    pvd[0] = 1;
    memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    memset(pvd + 8, ' ', 64);
    memcpy(pvd + 8, "AKSUM OS", 8);
    memcpy(pvd + 40, "AKSUM_OS", 8);
    wr_both32(pvd + 80, total_secs);
    wr_both16(pvd + 120, 1);
    wr_both16(pvd + 124, 1);
    wr_both16(pvd + 128, (uint16_t)SEC);
    wr_both32(pvd + 132, (uint32_t)pt_sz);
    wr_le32(pvd + 140, LBA_PT_L);
    wr_be32(pvd + 148, LBA_PT_M);
    iso_append_dir_record(pvd, 156, LBA_DIR_ROOT, SEC, 0x02, "\x00", 1);
    memset(pvd + 190, ' ', 623);
    memcpy(pvd + 813, "2026010100000000", 16);
    memcpy(pvd + 830, "2026010100000000", 16);
    memcpy(pvd + 847, "0000000000000000", 16);
    memcpy(pvd + 864, "2026010100000000", 16);
    pvd[881] = 1;

    /* Volume Descriptor Set Terminator (sector 17) */
    uint8_t *term = iso + (size_t)LBA_TERM * SEC;
    term[0] = 0xFF;
    memcpy(term + 1, "CD001", 5);
    term[6] = 1;

    /* Payloads */
    memcpy(iso + (size_t)LBA_LIMINE_CONF * SEC, cbuf, csz);
    memcpy(iso + (size_t)LBA_KERNEL * SEC, kbuf, ksz);

    FILE *fo = fopen(out_iso_path, "wb");
    bool ok = false;
    if (fo) {
        ok = (fwrite(iso, 1, total_bytes, fo) == total_bytes);
        fclose(fo);
    } else if (diags) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Cannot write ISO image '%s': %s", out_iso_path, strerror(errno));
    }

    free(iso);
    free(cbuf);
    free(kbuf);
    return ok;
}

bool os_verify_iso9660(const char *iso_path, DiagList *diags) {
    FILE *f = fopen(iso_path, "rb");
    if (!f) {
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "Cannot open ISO '%s': %s", iso_path, strerror(errno));
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 26L * 2048L) {
        fclose(f);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "ISO '%s' too small (%ld bytes)", iso_path, sz);
        return false;
    }
    uint8_t pvd[2048] = {0};
    bool has_pvd = false;
    bool has_term = false;
    fseek(f, 16L * 2048L, SEEK_SET);
    for (int s = 16; s < 32; s++) {
        uint8_t vd[2048];
        if (fread(vd, 1, 2048, f) != 2048) { fclose(f); return false; }
        if (memcmp(vd + 1, "CD001", 5) != 0) break;
        if (vd[0] == 1 && !has_pvd) {
            memcpy(pvd, vd, 2048);
            has_pvd = true;
        } else if (vd[0] == 0xFF) {
            has_term = true;
            break;
        }
    }
    if (!has_pvd || !has_term) {
        fclose(f);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "ISO '%s' missing valid ECMA-119 PVD/Terminator", iso_path);
        return false;
    }
    uint16_t blk_sz = rd_le16(pvd + 128);
    uint32_t vol_secs = rd_le32(pvd + 80);
    if (blk_sz != 2048u || (uint64_t)vol_secs * 2048ULL > (uint64_t)sz) {
        fclose(f);
        if (diags) diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                            "ISO '%s' has inconsistent volume geometry", iso_path);
        return false;
    }
    uint32_t root_lba = rd_le32(pvd + 156 + 2);
    uint32_t root_len = rd_le32(pvd + 156 + 10);
    uint32_t klba = 0, klen = 0;
    bool kdir = false;
    bool found_path = iso_resolve_path(f, root_lba, root_len, "/boot/aksum-kernel.elf", &klba, &klen, &kdir);
    if (!found_path) {
        found_path = iso_resolve_path(f, root_lba, root_len, "/BOOT/AKSUM_KERNEL.ELF", &klba, &klen, &kdir);
    }
    bool found_kernel = false;
    if (found_path && !kdir && klba > 0 && klen >= 64 &&
        (uint64_t)klba * 2048ULL + klen <= (uint64_t)sz) {
        uint8_t eh[4] = {0};
        fseek(f, (long)klba * 2048L, SEEK_SET);
        if (fread(eh, 1, 4, f) == 4 &&
            eh[0] == 0x7F && eh[1] == 'E' && eh[2] == 'L' && eh[3] == 'F') {
            found_kernel = true;
        }
    }
    fclose(f);
    if (!found_kernel && diags) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "ISO '%s' missing valid /boot/aksum-kernel.elf", iso_path);
    }
    return found_kernel;
}

static bool resolve_aksum_exe(const char *argv0, char *out_buf, size_t out_sz) {
    ssize_t rl = readlink("/proc/self/exe", out_buf, out_sz - 1);
    if (rl > 0) {
        out_buf[rl] = '\0';
        return true;
    }
    if (argv0 && argv0[0]) {
        char *rp = realpath(argv0, NULL);
        if (rp) {
            snprintf(out_buf, out_sz, "%s", rp);
            free(rp);
            return true;
        }
        snprintf(out_buf, out_sz, "%s", argv0);
        return true;
    }
    return toolchain_find_exe("aksum", out_buf, out_sz);
}

static int os_cmd_init(const char *name) {
    if (!name || !name[0] || strstr(name, "..") != NULL) {
        fprintf(stderr, "Error: invalid OS workspace name '%s'\n", name ? name : "");
        return 1;
    }
    for (const char *p = name; *p; p++) {
        if (*p == '"' || *p == '\'' || *p == '\\' || isspace((unsigned char)*p)) {
            fprintf(stderr, "Error: invalid OS workspace name '%s'\n", name);
            return 1;
        }
    }

    char src_dir[1024], arch_dir[1024], drv_dir[1024], test_dir[1024];
    snprintf(src_dir, sizeof(src_dir), "%s/src", name);
    snprintf(arch_dir, sizeof(arch_dir), "%s/src/arch/x86_64", name);
    snprintf(drv_dir, sizeof(drv_dir), "%s/src/drivers", name);
    snprintf(test_dir, sizeof(test_dir), "%s/tests", name);
    if (!project_mkdir_p(arch_dir) || !project_mkdir_p(drv_dir) || !project_mkdir_p(test_dir)) {
        fprintf(stderr, "Error: failed to create OS directory structure under '%s'\n", name);
        return 1;
    }

    char p_toml[1280], p_ld[1280], p_lim[1280], p_boot[1280], p_main[1280], p_test[1280];
    snprintf(p_toml, sizeof(p_toml), "%s/aksum.toml", name);
    snprintf(p_ld, sizeof(p_ld), "%s/linker.ld", name);
    snprintf(p_lim, sizeof(p_lim), "%s/limine.conf", name);
    snprintf(p_boot, sizeof(p_boot), "%s/boot.s", arch_dir);
    snprintf(p_main, sizeof(p_main), "%s/main.ak", src_dir);
    snprintf(p_test, sizeof(p_test), "%s/os_unit_test.ak", test_dir);

    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;

    char toml_txt[1024];
    snprintf(toml_txt, sizeof(toml_txt),
        "[package]\n"
        "name = \"%s\"\n"
        "version = \"0.1.0\"\n"
        "entry = \"src/main.ak\"\n"
        "description = \"Bare-metal x86_64 operating system written in AKSUM\"\n\n"
        "[build]\n"
        "opt_level = 2\n"
        "target = \"x86_64-none-elf\"\n"
        "freestanding = true\n"
        "no_stdlib = true\n"
        "linker_script = \"linker.ld\"\n"
        "entry_symbol = \"_start\"\n"
        "stack_size = \"128K\"\n"
        "asm_sources = [\"src/arch/x86_64/boot.s\"]\n\n"
        "[test]\n"
        "dir = \"tests\"\n", base);

    const char *ld_txt =
        "ENTRY(_start)\n"
        "PHDRS {\n"
        "    text PT_LOAD FLAGS(5);\n"
        "    rodata PT_LOAD FLAGS(4);\n"
        "    data PT_LOAD FLAGS(6);\n"
        "}\n"
        "SECTIONS {\n"
        "    . = 0xffffffff80000000;\n"
        "    .text : {\n"
        "        KEEP(*(.text.boot))\n"
        "        *(.text .text.*)\n"
        "    } :text\n"
        "    . = ALIGN(0x1000);\n"
        "    .rodata : {\n"
        "        *(.rodata .rodata.*)\n"
        "    } :rodata\n"
        "    . = ALIGN(0x1000);\n"
        "    .limine_requests : {\n"
        "        KEEP(*(.limine_requests))\n"
        "    } :data\n"
        "    .data : {\n"
        "        *(.data .data.*)\n"
        "    } :data\n"
        "    .bss : {\n"
        "        *(COMMON)\n"
        "        *(.bss .bss.*)\n"
        "    } :data\n"
        "    /DISCARD/ : {\n"
        "        *(.eh_frame*)\n"
        "        *(.note*)\n"
        "    }\n"
        "}\n";

    const char *lim_txt =
        "timeout: 3\n\n"
        "/AKSUM OS\n"
        "    protocol: limine\n"
        "    path: boot():/boot/aksum-kernel.elf\n";

    const char *boot_txt =
        ".section .text.boot, \"ax\"\n"
        ".global _start\n"
        "_start:\n"
        "    cli\n"
        "    lea kernel_stack_top(%rip), %rsp\n"
        "    xor %rbp, %rbp\n"
        "    call kernel_main\n"
        "1:\n"
        "    cli\n"
        "    hlt\n"
        "    jmp 1b\n\n"
        ".section .bss\n"
        ".align 4096\n"
        "kernel_stack_bottom:\n"
        "    .skip 65536\n"
        "kernel_stack_top:\n";

    const char *main_txt =
        "@repr(C)\n"
        "struct LimineBaseRevision {\n"
        "    id0: u64,\n"
        "    id1: u64,\n"
        "    revision: u64,\n"
        "}\n\n"
        "@section(\".limine_requests\")\n"
        "@no_mangle\n"
        "var limine_base_revision: LimineBaseRevision = LimineBaseRevision {\n"
        "    id0: 0xf9562b2d5c95a6c8,\n"
        "    id1: 0x6a7b384944536bdc,\n"
        "    revision: 2,\n"
        "};\n\n"
        "unsafe func serial_putc(c: u8) -> void {\n"
        "    while (inb(0x3FD) & 0x20) == 0 {\n"
        "        asm(\"pause\");\n"
        "    }\n"
        "    outb(0x3F8, c);\n"
        "}\n\n"
        "@no_mangle\n"
        "func kernel_main() -> never {\n"
        "    unsafe {\n"
        "        outb(0x3F9, 0x00);\n"
        "        outb(0x3FB, 0x80);\n"
        "        outb(0x3F8, 0x03);\n"
        "        outb(0x3F9, 0x00);\n"
        "        outb(0x3FB, 0x03);\n"
        "        serial_putc(0x41);\n"
        "        serial_putc(0x4B);\n"
        "        serial_putc(0x0A);\n"
        "        while true {\n"
        "            asm(\"cli; hlt\");\n"
        "        }\n"
        "    }\n"
        "}\n";

    const char *test_txt =
        "func main() -> i32 {\n"
        "    let page_sz: u64 = 4096;\n"
        "    if page_sz != 4096 { return 1; }\n"
        "    return 0;\n"
        "}\n";

    if (!write_text(p_toml, toml_txt) || !write_text(p_ld, ld_txt) ||
        !write_text(p_lim, lim_txt) || !write_text(p_boot, boot_txt) ||
        !write_text(p_main, main_txt) || !write_text(p_test, test_txt)) {
        fprintf(stderr, "Error: failed writing OS template files under '%s'\n", name);
        return 1;
    }

    printf("Initialized bare-metal AKSUM OS workspace '%s'\n", name);
    return 0;
}

static int os_cmd_check(const char *dir) {
    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) {
        fprintf(stderr, "Error: cannot enter OS directory '%s'\n", dir);
        return 1;
    }

    DiagList diags;
    diag_list_init(&diags);
    AksumManifest m;
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    const char *entry = (m.entry && m.entry[0]) ? m.entry : "src/main.ak";
    ModuleSearchConfig mcfg = {0};
    mcfg.project_root = ".";
    mcfg.entry_dir = "src";
    mcfg.no_stdlib = m.no_stdlib;
    mcfg.bare_metal = true;

    ASTNode *prog = module_load_program(entry, &mcfg, &diags);
    if (!prog || diag_has_errors(&diags)) {
        diag_print_all(&diags, entry);
        ast_free(prog);
        manifest_free(&m);
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    SemanticContext sctx = {0};
    SemanticOpts sopts = {0};
    sopts.freestanding = true;
    sopts.no_stdlib = m.no_stdlib;
    sopts.is_bare_metal = true;
    bool ok = semantic_analyze_with_opts(prog, &sctx, &sopts, &diags);
    if (!ok || diag_has_errors(&diags)) {
        diag_print_all(&diags, entry);
        semantic_context_free(&sctx);
        ast_free(prog);
        manifest_free(&m);
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    printf("OS check passed: %s (target=%s, freestanding=true, no_stdlib=%s)\n",
           entry, (m.target && m.target[0]) ? m.target : "x86_64-none-elf",
           m.no_stdlib ? "true" : "false");
    semantic_context_free(&sctx);
    ast_free(prog);
    manifest_free(&m);
    diag_list_free(&diags);
    if (chdir(orig_cwd) != 0) {}
    return 0;
}

static int os_cmd_build(const char *argv0, const char *dir, const char *out_elf,
                        const char *opt_flag, bool force) {
    char aksum_exe[4096];
    if (!resolve_aksum_exe(argv0, aksum_exe, sizeof(aksum_exe))) {
        fprintf(stderr, "Error: cannot locate aksum compiler executable\n");
        return 1;
    }

    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) {
        fprintf(stderr, "Error: cannot enter OS directory '%s'\n", dir);
        return 1;
    }

    DiagList diags;
    diag_list_init(&diags);
    AksumManifest m;
    if (!manifest_load("aksum.toml", &m, &diags)) {
        diag_print_all(&diags, "aksum.toml");
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    const char *eff_out = (out_elf && out_elf[0]) ? out_elf : "target/aksum-kernel.elf";
    project_mkdir_p("target");

    char *bargs[16];
    int n = 0;
    bargs[n++] = "build";
    bargs[n++] = "--target=x86_64-none-elf";
    bargs[n++] = "--freestanding";
    bargs[n++] = "--no-stdlib";
    bargs[n++] = "--emit=elf";
    if (opt_flag && opt_flag[0]) bargs[n++] = (char *)opt_flag;
    if (force) bargs[n++] = "--force";
    bargs[n++] = "-o";
    bargs[n++] = (char *)eff_out;
    if (os_file_exists("target/aksum_mbedtls_bundle.o")) {
        bargs[n++] = "--link-obj";
        bargs[n++] = "target/aksum_mbedtls_bundle.o";
    }
    bargs[n] = NULL;

    int ec = -1;
    bool ran = toolchain_run_binary_args(aksum_exe, n, bargs, &ec, &diags);
    if (!ran || ec != 0) {
        diag_print_all(&diags, eff_out);
        manifest_free(&m);
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    OsKernelElfInfo info;
    if (!os_verify_kernel_elf(eff_out, &info, &diags)) {
        diag_print_all(&diags, eff_out);
        manifest_free(&m);
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    printf("Built kernel ELF: %s (%llu bytes, entry=0x%llx, phdrs=%u, shdrs=%u, limine=%s)\n",
           eff_out,
           (unsigned long long)info.file_size,
           (unsigned long long)info.entry_vaddr,
           info.phnum, info.shnum,
           info.has_limine_section ? "yes" : "no");

    manifest_free(&m);
    diag_list_free(&diags);
    if (chdir(orig_cwd) != 0) {}
    return 0;
}

static bool copy_file_bytes(const char *src, const char *dst) {
    FILE *fi = fopen(src, "rb");
    if (!fi) return false;
    FILE *fo = fopen(dst, "wb");
    if (!fo) { fclose(fi); return false; }
    uint8_t buf[8192];
    size_t nr;
    bool ok = true;
    while ((nr = fread(buf, 1, sizeof(buf), fi)) > 0) {
        if (fwrite(buf, 1, nr, fo) != nr) { ok = false; break; }
    }
    fclose(fi);
    fclose(fo);
    return ok;
}

static int os_cmd_image(const char *argv0, const char *dir, const char *out_iso) {
    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) {
        fprintf(stderr, "Error: cannot enter OS directory '%s'\n", dir);
        return 1;
    }

    const char *kernel_path = "target/aksum-kernel.elf";
    if (!os_file_exists(kernel_path)) {
        if (chdir(orig_cwd) != 0) {}
        if (os_cmd_build(argv0, dir, kernel_path, NULL, false) != 0) return 1;
        if (dir && dir[0] && chdir(dir) != 0) return 1;
    }

    const char *eff_iso = (out_iso && out_iso[0]) ? out_iso : "target/aksum-os.iso";
    project_mkdir_p("target");

    char xorriso_exe[1024] = "";
    char limine_exe[1024] = "";
    char bios_cd[1024] = "", uefi_cd[1024] = "", bootx64[1024] = "";
    bool has_xorriso = toolchain_find_exe("xorriso", xorriso_exe, sizeof(xorriso_exe));
    bool has_limine_bins = find_limine_cd_files(bios_cd, sizeof(bios_cd),
                                                uefi_cd, sizeof(uefi_cd),
                                                bootx64, sizeof(bootx64));
    bool has_limine_cli = toolchain_find_exe("limine", limine_exe, sizeof(limine_exe));

    DiagList diags;
    diag_list_init(&diags);

    if (has_xorriso && has_limine_bins) {
        char iso_root[512] = "target/iso_root";
        project_mkdir_p("target/iso_root/boot/limine");
        project_mkdir_p("target/iso_root/EFI/BOOT");
        copy_file_bytes(kernel_path, "target/iso_root/boot/aksum-kernel.elf");
        if (os_file_exists("limine.conf")) {
            copy_file_bytes("limine.conf", "target/iso_root/boot/limine/limine.conf");
        }
        copy_file_bytes(bios_cd, "target/iso_root/boot/limine/limine-bios-cd.bin");
        copy_file_bytes(uefi_cd, "target/iso_root/boot/limine/limine-uefi-cd.bin");
        char bios_sys[1024];
        if (find_limine_bios_sys(bios_sys, sizeof(bios_sys))) {
            copy_file_bytes(bios_sys, "target/iso_root/boot/limine/limine-bios.sys");
        }
        if (bootx64[0]) {
            copy_file_bytes(bootx64, "target/iso_root/EFI/BOOT/BOOTX64.EFI");
        }

        char *xargs[] = {
            "-as", "mkisofs",
            "-b", "boot/limine/limine-bios-cd.bin",
            "-no-emul-boot", "-boot-load-size", "4", "-boot-info-table",
            "--efi-boot", "boot/limine/limine-uefi-cd.bin",
            "-efi-boot-part", "--efi-boot-image", "--protective-msdos-label",
            iso_root, "-o", (char *)eff_iso, NULL
        };
        int xec = -1;
        bool ok = toolchain_run_binary_args(xorriso_exe, 16, xargs, &xec, &diags) && xec == 0;
        if (ok && has_limine_cli) {
            char *largs[] = {"bios-install", (char *)eff_iso, NULL};
            int lec = -1;
            toolchain_run_binary_args(limine_exe, 2, largs, &lec, &diags);
        }
        if (ok) {
            struct stat st;
            stat(eff_iso, &st);
            printf("Built bootable hybrid ISO via xorriso+limine: %s (%llu bytes)\n",
                   eff_iso, (unsigned long long)st.st_size);
            diag_list_free(&diags);
            if (chdir(orig_cwd) != 0) {}
            return 0;
        }
    }

    if (!os_build_iso9660_image(kernel_path, "limine.conf", eff_iso, &diags) ||
        !os_verify_iso9660(eff_iso, &diags)) {
        diag_print_all(&diags, eff_iso);
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    struct stat ist;
    stat(eff_iso, &ist);
    printf("Built ECMA-119 ISO-9660 image: %s (%llu bytes)\n",
           eff_iso, (unsigned long long)ist.st_size);
    printf("Note: external host tools missing for El-Torito firmware wrapping (xorriso=%s, limine=%s).\n"
           "      The ISO contains valid ECMA-119 PVD, directories, /boot/aksum-kernel.elf, and /boot/limine/limine.conf.\n",
           has_xorriso ? "found" : "missing",
           has_limine_bins ? "found" : "missing");

    diag_list_free(&diags);
    if (chdir(orig_cwd) != 0) {}
    return 0;
}

static int os_cmd_run_or_debug(const char *argv0, const char *dir, const char *iso_path,
                               const char *machine, bool debug_mode, bool dry_run) {
    if (machine && machine[0] && strcmp(machine, "qemu") != 0) {
        fprintf(stderr, "Error: unsupported OS machine '%s' (supported: qemu)\n", machine);
        return 1;
    }
    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) {
        fprintf(stderr, "Error: cannot enter OS directory '%s'\n", dir);
        return 1;
    }

    const char *eff_iso = (iso_path && iso_path[0]) ? iso_path : "target/aksum-os.iso";
    if (!os_file_exists(eff_iso)) {
        if (chdir(orig_cwd) != 0) {}
        if (os_cmd_image(argv0, dir, eff_iso) != 0) return 1;
        if (dir && dir[0] && chdir(dir) != 0) return 1;
    }

    char qemu_exe[1024] = "";
    char ovmf_fd[1024] = "";
    char gdb_exe[1024] = "";
    bool has_qemu = toolchain_find_exe("qemu-system-x86_64", qemu_exe, sizeof(qemu_exe));
    bool has_ovmf = find_ovmf_firmware(ovmf_fd, sizeof(ovmf_fd));
    bool has_gdb = toolchain_find_exe("gdb", gdb_exe, sizeof(gdb_exe));

    printf("Planned QEMU command:\n  qemu-system-x86_64 -machine q35 -cpu qemu64 -m 256M -serial stdio -display none -no-reboot -cdrom %s",
           eff_iso);
    if (has_ovmf) printf(" -drive if=pflash,format=raw,readonly=on,file=%s", ovmf_fd);
    if (debug_mode) printf(" -s -S");
    printf("\n");

    if (dry_run) {
        printf("Host environment check: qemu-system-x86_64=%s, ovmf=%s, gdb=%s\n",
               has_qemu ? qemu_exe : "missing",
               has_ovmf ? ovmf_fd : "missing",
               has_gdb ? gdb_exe : "missing");
        if (chdir(orig_cwd) != 0) {}
        return 0;
    }

    if (!has_qemu || !has_ovmf) {
        fprintf(stderr,
                "Error: cannot boot AKSUM OS in QEMU on this host (missing required external runtime components):\n"
                "  - qemu-system-x86_64: %s\n"
                "  - OVMF UEFI firmware: %s\n"
                "%s"
                "Install qemu-system-x86_64, ovmf, xorriso, and limine to enable live UEFI/QEMU boot.\n",
                has_qemu ? qemu_exe : "MISSING",
                has_ovmf ? ovmf_fd : "MISSING",
                debug_mode && !has_gdb ? "  - gdb: MISSING\n" : "");
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }

    char pflash_arg[1152];
    snprintf(pflash_arg, sizeof(pflash_arg), "if=pflash,format=raw,readonly=on,file=%s", ovmf_fd);
    char *qargs[24];
    int n = 0;
    qargs[n++] = "-machine"; qargs[n++] = "q35";
    qargs[n++] = "-cpu"; qargs[n++] = "qemu64";
    qargs[n++] = "-m"; qargs[n++] = "256M";
    qargs[n++] = "-serial"; qargs[n++] = "stdio";
    qargs[n++] = "-display"; qargs[n++] = "none";
    qargs[n++] = "-no-reboot";
    qargs[n++] = "-drive"; qargs[n++] = pflash_arg;
    qargs[n++] = "-cdrom"; qargs[n++] = (char *)eff_iso;
    if (debug_mode) {
        qargs[n++] = "-s";
        qargs[n++] = "-S";
    }
    qargs[n] = NULL;

    DiagList diags;
    diag_list_init(&diags);
    int qec = -1;
    bool ok = toolchain_run_binary_args(qemu_exe, n, qargs, &qec, &diags);
    if (!ok) diag_print_all(&diags, qemu_exe);
    diag_list_free(&diags);
    if (chdir(orig_cwd) != 0) {}
    return (ok && qec == 0) ? 0 : 1;
}

static int os_cmd_test(const char *argv0, const char *dir) {
    if (os_cmd_check(dir) != 0) return 1;
    if (os_cmd_build(argv0, dir, "target/aksum-kernel.elf", NULL, false) != 0) return 1;
    if (os_cmd_image(argv0, dir, "target/aksum-os.iso") != 0) return 1;

    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) return 1;

    DiagList diags;
    diag_list_init(&diags);
    OsKernelElfInfo info;
    if (!os_verify_kernel_elf("target/aksum-kernel.elf", &info, &diags) ||
        !info.higher_half_entry ||
        !os_verify_iso9660("target/aksum-os.iso", &diags)) {
        if (!info.higher_half_entry) {
            diag_add(&diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Kernel entry 0x%llx is not in higher-half (>= 0xffffffff80000000)",
                     (unsigned long long)info.entry_vaddr);
        }
        diag_print_all(&diags, "target/aksum-kernel.elf");
        diag_list_free(&diags);
        if (chdir(orig_cwd) != 0) {}
        return 1;
    }
    diag_list_free(&diags);

    int trc = 0;
    struct stat st;
    if (stat("tests", &st) == 0 && S_ISDIR(st.st_mode)) {
        char std_path[4096] = "";
        const char *std_arg = NULL;
        if (stat("../lib/std", &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(std_path, sizeof(std_path), "../lib/std");
            std_arg = std_path;
        }
        trc = project_cmd_test(NULL, std_arg, NULL, 0, 2);
    }

    if (chdir(orig_cwd) != 0) {}
    return trc;
}

static int os_cmd_clean(const char *dir) {
    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) return 1;
    int rc = project_cmd_clean(".");
    if (chdir(orig_cwd) != 0) {}
    return rc;
}

static int os_cmd_info(const char *dir) {
    char orig_cwd[4096];
    if (!getcwd(orig_cwd, sizeof(orig_cwd))) return 1;
    if (dir && dir[0] && chdir(dir) != 0) {
        fprintf(stderr, "Error: cannot enter OS directory '%s'\n", dir);
        return 1;
    }

    AksumManifest m;
    if (manifest_load("aksum.toml", &m, NULL)) {
        printf("AKSUM OS Project: %s v%s\n", m.name ? m.name : "aksum-os", m.version ? m.version : "0.1.0");
        printf("  Target        : %s\n", m.target ? m.target : "x86_64-none-elf");
        printf("  Entry Source  : %s\n", m.entry ? m.entry : "src/main.ak");
        printf("  Linker Script : %s\n", m.linker_script ? m.linker_script : "(default)");
        printf("  Entry Symbol  : %s\n", m.entry_symbol ? m.entry_symbol : "_start");
        printf("  Stack Size    : %llu bytes\n", (unsigned long long)(m.stack_size ? m.stack_size : 65536ULL));
        printf("  Asm Sources   : %zu\n", m.asm_source_count);
        manifest_free(&m);
    } else {
        printf("AKSUM OS Info (no aksum.toml in current directory)\n");
    }

    OsKernelElfInfo info;
    if (os_file_exists("target/aksum-kernel.elf") &&
        os_verify_kernel_elf("target/aksum-kernel.elf", &info, NULL)) {
        char sha[65] = "";
        aksum_sha256_file_hex("target/aksum-kernel.elf", sha);
        printf("  Kernel ELF    : target/aksum-kernel.elf (%llu bytes, entry=0x%llx, sha256=%.16s...)\n",
               (unsigned long long)info.file_size, (unsigned long long)info.entry_vaddr, sha);
    }
    if (os_file_exists("target/aksum-os.iso")) {
        struct stat st;
        stat("target/aksum-os.iso", &st);
        printf("  ISO Image     : target/aksum-os.iso (%llu bytes, ECMA-119 valid=%s)\n",
               (unsigned long long)st.st_size,
               os_verify_iso9660("target/aksum-os.iso", NULL) ? "yes" : "no");
    }

    char exe[1024] = "";
    printf("Host OS Toolchain Status:\n");
    printf("  as (binutils) : %s\n", toolchain_find_exe("as", exe, sizeof(exe)) ? exe : "missing");
    printf("  readelf       : %s\n", toolchain_find_exe("readelf", exe, sizeof(exe)) ? exe : "missing");
    printf("  objdump       : %s\n", toolchain_find_exe("objdump", exe, sizeof(exe)) ? exe : "missing");
    printf("  qemu-x86_64   : %s\n", toolchain_find_exe("qemu-system-x86_64", exe, sizeof(exe)) ? exe : "missing");
    printf("  xorriso       : %s\n", toolchain_find_exe("xorriso", exe, sizeof(exe)) ? exe : "missing");
    printf("  ovmf          : %s\n", find_ovmf_firmware(exe, sizeof(exe)) ? exe : "missing");
    printf("  gdb           : %s\n", toolchain_find_exe("gdb", exe, sizeof(exe)) ? exe : "missing");

    if (chdir(orig_cwd) != 0) {}
    return 0;
}

int os_cmd_dispatch(int argc, char **argv) {
    if (argc < 3 || strcmp(argv[2], "--help") == 0 || strcmp(argv[2], "-h") == 0 ||
        strcmp(argv[2], "help") == 0) {
        print_os_usage();
        return 0;
    }

    const char *sub = argv[2];
    const char *dir = NULL;
    const char *out_path = NULL;
    const char *opt_flag = NULL;
    const char *machine = "qemu";
    const char *init_name = NULL;
    bool dry_run = false;
    bool force = false;

    for (int i = 3; i < argc; i++) {
        const char *a = argv[i];
        if ((strcmp(a, "--dir") == 0 || strcmp(a, "-C") == 0) && i + 1 < argc) {
            dir = argv[++i];
        } else if (strncmp(a, "--dir=", 6) == 0 && a[6]) {
            dir = a + 6;
        } else if ((strcmp(a, "-o") == 0 || strcmp(a, "--out") == 0 || strcmp(a, "--iso") == 0) && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(a, "--machine") == 0 && i + 1 < argc) {
            machine = argv[++i];
        } else if (strncmp(a, "--machine=", 10) == 0 && a[10]) {
            machine = a + 10;
        } else if (strcmp(a, "--dry-run") == 0) {
            dry_run = true;
        } else if (strcmp(a, "--force") == 0 || strcmp(a, "-f") == 0) {
            force = true;
        } else if (strcmp(a, "-O0") == 0 || strcmp(a, "-O1") == 0 ||
                   strcmp(a, "-O2") == 0 || strcmp(a, "-Os") == 0) {
            opt_flag = a;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_os_usage();
            return 0;
        } else if (a[0] != '-' && !init_name) {
            init_name = a;
        }
    }

    if (strcmp(sub, "init") == 0) {
        if (!init_name) {
            fprintf(stderr, "Usage: aksum os init <name>\n");
            return 1;
        }
        return os_cmd_init(init_name);
    }
    if (strcmp(sub, "check") == 0) {
        return os_cmd_check(dir ? dir : init_name);
    }
    if (strcmp(sub, "build") == 0) {
        return os_cmd_build(argv[0], dir ? dir : init_name, out_path, opt_flag, force);
    }
    if (strcmp(sub, "image") == 0) {
        return os_cmd_image(argv[0], dir ? dir : init_name, out_path);
    }
    if (strcmp(sub, "run") == 0) {
        return os_cmd_run_or_debug(argv[0], dir ? dir : init_name, out_path, machine, false, dry_run);
    }
    if (strcmp(sub, "debug") == 0) {
        return os_cmd_run_or_debug(argv[0], dir ? dir : init_name, out_path, machine, true, dry_run);
    }
    if (strcmp(sub, "test") == 0) {
        return os_cmd_test(argv[0], dir ? dir : init_name);
    }
    if (strcmp(sub, "validate-boot") == 0) {
        return os_cmd_validate_boot(dir ? dir : init_name, out_path);
    }
    if (strcmp(sub, "clean") == 0) {
        return os_cmd_clean(dir ? dir : init_name);
    }
    if (strcmp(sub, "info") == 0) {
        return os_cmd_info(dir ? dir : init_name);
    }

    fprintf(stderr, "Unknown os subcommand '%s'. Run 'aksum os --help'.\n", sub);
    return 1;
}
