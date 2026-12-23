#if defined(_WIN32)

#define AK_PLATFORM_IMPL 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <wchar.h>

#include "ak_platform.h"

static wchar_t *utf8_to_wide_alloc(const char *s) {
    if (!s) return NULL;
    int need = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (need <= 0) return NULL;
    wchar_t *ws = (wchar_t *)malloc((size_t)need * sizeof(wchar_t));
    if (!ws) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, ws, need) <= 0) {
        free(ws);
        return NULL;
    }
    return ws;
}

static char *wide_to_utf8_alloc(const wchar_t *ws) {
    if (!ws) return NULL;
    int need = WideCharToMultiByte(CP_UTF8, 0, ws, -1, NULL, 0, NULL, NULL);
    if (need <= 0) return NULL;
    char *s = (char *)malloc((size_t)need);
    if (!s) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, ws, -1, s, need, NULL, NULL) <= 0) {
        free(s);
        return NULL;
    }
    return s;
}

static bool wide_to_utf8_buf(const wchar_t *ws, char *out, size_t out_sz) {
    if (!ws || !out || out_sz == 0) return false;
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, out, (int)out_sz, NULL, NULL);
    if (n <= 0) {
        out[0] = '\0';
        return false;
    }
    return true;
}

static void win32_set_errno_from_gle(DWORD err) {
    switch (err) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_DRIVE:
            errno = ENOENT; break;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
            errno = EACCES; break;
        case ERROR_ALREADY_EXISTS:
        case ERROR_FILE_EXISTS:
            errno = EEXIST; break;
        case ERROR_DIR_NOT_EMPTY:
            errno = ENOTEMPTY; break;
        case ERROR_INVALID_PARAMETER:
        case ERROR_INVALID_NAME:
            errno = EINVAL; break;
        default:
            errno = EIO; break;
    }
}

void ak_win32_init_console_utf8(void) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
    DWORD handles[2] = { STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    for (int i = 0; i < 2; i++) {
        HANDLE h = GetStdHandle(handles[i]);
        if (h != INVALID_HANDLE_VALUE && h != NULL) {
            DWORD mode = 0;
            if (GetConsoleMode(h, &mode)) {
                SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
            }
        }
    }
    /* Keep stdio unbuffered for pipes/terminals only as needed; ensure binary-clean UTF-8 */
}

void ak_win32_get_argv_utf8(int *argc_io, char ***argv_io) {
    if (!argc_io || !argv_io) return;
    int wargc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv || wargc <= 0) return;
    char **uargv = (char **)malloc((size_t)(wargc + 1) * sizeof(char *));
    if (!uargv) {
        LocalFree(wargv);
        return;
    }
    for (int i = 0; i < wargc; i++) {
        char *u = wide_to_utf8_alloc(wargv[i]);
        if (!u) {
            u = (char *)malloc(1);
            if (u) u[0] = '\0';
        }
        uargv[i] = u;
    }
    uargv[wargc] = NULL;
    LocalFree(wargv);
    *argc_io = wargc;
    *argv_io = uargv;
}

bool ak_win32_get_self_exe(char *out_buf, size_t out_sz) {
    if (!out_buf || out_sz == 0) return false;
    wchar_t wbuf[32768];
    DWORD n = GetModuleFileNameW(NULL, wbuf, (DWORD)(sizeof(wbuf) / sizeof(wbuf[0])));
    if (n == 0 || n >= sizeof(wbuf) / sizeof(wbuf[0])) return false;
    return wide_to_utf8_buf(wbuf, out_buf, out_sz);
}

const char *ak_win32_get_temp_base(char *buf, size_t buf_sz) {
    wchar_t wtmp[MAX_PATH + 4];
    DWORD n = GetTempPathW((DWORD)(sizeof(wtmp) / sizeof(wtmp[0])), wtmp);
    if (n > 0 && n < sizeof(wtmp) / sizeof(wtmp[0])) {
        if (wide_to_utf8_buf(wtmp, buf, buf_sz)) {
            size_t l = strlen(buf);
            while (l > 3 && (buf[l - 1] == '\\' || buf[l - 1] == '/')) {
                buf[--l] = '\0';
            }
            return buf;
        }
    }
    const char *env = getenv("TEMP");
    if (!env || !env[0]) env = getenv("TMP");
    if (!env || !env[0]) env = ".";
    snprintf(buf, buf_sz, "%s", env);
    return buf;
}

static bool append_quoted_arg(wchar_t **buf, size_t *len, size_t *cap, const wchar_t *arg) {
    size_t alen = wcslen(arg);
    bool need_quote = (alen == 0);
    for (size_t i = 0; i < alen; i++) {
        if (arg[i] == L' ' || arg[i] == L'\t' || arg[i] == L'"') {
            need_quote = true;
            break;
        }
    }
    size_t worst = alen * 2 + 8;
    if (*len + worst >= *cap) {
        size_t ncap = (*cap == 0 ? 256 : *cap * 2) + worst;
        wchar_t *nb = (wchar_t *)realloc(*buf, ncap * sizeof(wchar_t));
        if (!nb) return false;
        *buf = nb;
        *cap = ncap;
    }
    if (*len > 0) (*buf)[(*len)++] = L' ';
    if (!need_quote) {
        wmemcpy(*buf + *len, arg, alen);
        *len += alen;
        (*buf)[*len] = L'\0';
        return true;
    }
    (*buf)[(*len)++] = L'"';
    size_t bs = 0;
    for (size_t i = 0; i < alen; i++) {
        if (arg[i] == L'\\') {
            bs++;
        } else if (arg[i] == L'"') {
            for (size_t k = 0; k < bs * 2 + 1; k++) (*buf)[(*len)++] = L'\\';
            (*buf)[(*len)++] = L'"';
            bs = 0;
        } else {
            for (size_t k = 0; k < bs; k++) (*buf)[(*len)++] = L'\\';
            (*buf)[(*len)++] = arg[i];
            bs = 0;
        }
    }
    for (size_t k = 0; k < bs * 2; k++) (*buf)[(*len)++] = L'\\';
    (*buf)[(*len)++] = L'"';
    (*buf)[*len] = L'\0';
    return true;
}

bool ak_win32_spawn_wait(const char *exe_path, char *const argv[], int *out_exit_code,
                         char *err_buf, size_t err_sz) {
    if (!exe_path || !exe_path[0]) {
        if (err_buf && err_sz) snprintf(err_buf, err_sz, "empty executable path");
        return false;
    }
    wchar_t *wexe = utf8_to_wide_alloc(exe_path);
    if (!wexe) {
        if (err_buf && err_sz) snprintf(err_buf, err_sz, "UTF-8 conversion failed for '%s'", exe_path);
        return false;
    }
    wchar_t *cmdline = NULL;
    size_t clen = 0, ccap = 0;
    if (!append_quoted_arg(&cmdline, &clen, &ccap, wexe)) {
        free(wexe);
        free(cmdline);
        return false;
    }
    if (argv && argv[0]) {
        for (int i = 1; argv[i] != NULL; i++) {
            wchar_t *wa = utf8_to_wide_alloc(argv[i]);
            if (!wa) { free(wexe); free(cmdline); return false; }
            bool ok = append_quoted_arg(&cmdline, &clen, &ccap, wa);
            free(wa);
            if (!ok) { free(wexe); free(cmdline); return false; }
        }
    }

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);

    /* Let SearchPathW handle unqualified names if exe_path has no slash */
    const wchar_t *app_name = NULL;
    if (wcschr(wexe, L'\\') != NULL || wcschr(wexe, L'/') != NULL) {
        app_name = wexe;
    }

    BOOL ok = CreateProcessW(app_name, cmdline, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    free(wexe);
    free(cmdline);
    if (!ok) {
        DWORD err = GetLastError();
        win32_set_errno_from_gle(err);
        if (err_buf && err_sz) {
            snprintf(err_buf, err_sz, "CreateProcessW failed for '%s' (Win32 error %lu)",
                     exe_path, (unsigned long)err);
        }
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (out_exit_code) *out_exit_code = (int)exit_code;
    return true;
}

static bool g_wsa_started = false;
bool ak_win32_ensure_winsock(void) {
    if (g_wsa_started) return true;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    g_wsa_started = true;
    return true;
}

FILE *ak_win32_fopen(const char *path, const char *mode) {
    if (!path || !mode) { errno = EINVAL; return NULL; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    wchar_t *wm = utf8_to_wide_alloc(mode);
    if (!wp || !wm) {
        free(wp);
        free(wm);
        errno = EINVAL;
        return NULL;
    }
    FILE *f = _wfopen(wp, wm);
    free(wp);
    free(wm);
    return f;
}

static int win32_stat_impl(const char *path, struct stat *st, bool follow_link) {
    if (!path || !st) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    DWORD attrs = GetFileAttributesW(wp);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        win32_set_errno_from_gle(GetLastError());
        free(wp);
        return -1;
    }
    struct _stat64 wst;
    memset(&wst, 0, sizeof(wst));
    int rc = _wstat64(wp, &wst);
    free(wp);
    if (rc != 0) return -1;
    memset(st, 0, sizeof(*st));
    st->st_dev = wst.st_dev;
    st->st_ino = wst.st_ino;
    st->st_mode = wst.st_mode;
    if (!follow_link && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        st->st_mode = (st->st_mode & ~S_IFMT) | S_IFLNK;
    }
    st->st_nlink = wst.st_nlink;
    st->st_uid = wst.st_uid;
    st->st_gid = wst.st_gid;
    st->st_rdev = wst.st_rdev;
    st->st_size = (_off_t)wst.st_size;
    st->st_atime = (time_t)wst.st_atime;
    st->st_mtime = (time_t)wst.st_mtime;
    st->st_ctime = (time_t)wst.st_ctime;
    return 0;
}

int ak_win32_stat(const char *path, struct stat *st) {
    return win32_stat_impl(path, st, true);
}

int ak_win32_lstat(const char *path, struct stat *st) {
    return win32_stat_impl(path, st, false);
}

int ak_win32_access(const char *path, int mode) {
    if (!path) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    int rc = _waccess(wp, mode & (R_OK | W_OK));
    free(wp);
    return rc;
}

int ak_win32_mkdir(const char *path, unsigned int mode) {
    (void)mode;
    if (!path) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    int rc = _wmkdir(wp);
    free(wp);
    return rc;
}

int ak_win32_rmdir(const char *path) {
    if (!path) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    int rc = _wrmdir(wp);
    free(wp);
    return rc;
}

int ak_win32_unlink(const char *path) {
    if (!path) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    int rc = _wunlink(wp);
    free(wp);
    return rc;
}

int ak_win32_chdir(const char *path) {
    if (!path) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    int rc = _wchdir(wp);
    free(wp);
    return rc;
}

char *ak_win32_getcwd(char *buf, size_t sz) {
    if (!buf || sz == 0) { errno = EINVAL; return NULL; }
    wchar_t wbuf[32768];
    if (!_wgetcwd(wbuf, (int)(sizeof(wbuf) / sizeof(wbuf[0])))) return NULL;
    if (!wide_to_utf8_buf(wbuf, buf, sz)) return NULL;
    return buf;
}

int ak_win32_chmod(const char *path, unsigned int mode) {
    if (!path) { errno = EINVAL; return -1; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return -1; }
    int rc = _wchmod(wp, (int)(mode & (_S_IREAD | _S_IWRITE)));
    free(wp);
    return rc;
}

int ak_win32_symlink(const char *target, const char *linkpath) {
    (void)target;
    (void)linkpath;
    errno = ENOSYS;
    return -1;
}

long ak_win32_readlink(const char *path, char *buf, size_t bufsiz) {
    (void)path;
    (void)buf;
    (void)bufsiz;
    errno = EINVAL;
    return -1;
}

char *ak_win32_realpath(const char *path, char *resolved) {
    if (!path || !path[0]) { errno = EINVAL; return NULL; }
    wchar_t *wp = utf8_to_wide_alloc(path);
    if (!wp) { errno = EINVAL; return NULL; }
    DWORD attrs = GetFileAttributesW(wp);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        win32_set_errno_from_gle(GetLastError());
        free(wp);
        return NULL;
    }
    wchar_t wfull[32768];
    DWORD n = GetFullPathNameW(wp, (DWORD)(sizeof(wfull) / sizeof(wfull[0])), wfull, NULL);
    free(wp);
    if (n == 0 || n >= sizeof(wfull) / sizeof(wfull[0])) {
        win32_set_errno_from_gle(GetLastError());
        return NULL;
    }
    if (resolved) {
        if (!wide_to_utf8_buf(wfull, resolved, PATH_MAX)) return NULL;
        return resolved;
    }
    return wide_to_utf8_alloc(wfull);
}

char *ak_win32_mkdtemp(char *tmpl) {
    if (!tmpl) { errno = EINVAL; return NULL; }
    size_t len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX") != 0) {
        errno = EINVAL;
        return NULL;
    }
    static uint64_t ctr = 0;
    uint64_t seed = ((uint64_t)GetCurrentProcessId() << 32) ^
                    ((uint64_t)GetTickCount64() * 0x9E3779B97F4A7C15ULL) ^
                    (++ctr * 0xBF58476D1CE4E5B9ULL);
    static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    for (int attempt = 0; attempt < 128; attempt++) {
        uint64_t v = seed + (uint64_t)attempt * 2654435761ULL;
        for (int i = 0; i < 6; i++) {
            tmpl[len - 6 + i] = alphabet[v % 62];
            v /= 62;
        }
        wchar_t *wp = utf8_to_wide_alloc(tmpl);
        if (!wp) { errno = EINVAL; return NULL; }
        BOOL ok = CreateDirectoryW(wp, NULL);
        DWORD err = GetLastError();
        free(wp);
        if (ok) return tmpl;
        if (err != ERROR_ALREADY_EXISTS) {
            win32_set_errno_from_gle(err);
            return NULL;
        }
    }
    errno = EEXIST;
    return NULL;
}

char *ak_win32_dirname(char *path) {
    static char dot[] = ".";
    if (!path || !path[0]) return dot;
    size_t len = strlen(path);
    while (len > 1 && ak_is_path_sep(path[len - 1])) {
        if (len == 3 && path[1] == ':') break;
        path[--len] = '\0';
    }
    char *sep = NULL;
    for (size_t i = 0; i < len; i++) {
        if (ak_is_path_sep(path[i])) sep = path + i;
    }
    if (!sep) return dot;
    if (sep == path) {
        sep[1] = '\0';
        return path;
    }
    if (sep == path + 2 && path[1] == ':') {
        sep[1] = '\0';
        return path;
    }
    *sep = '\0';
    return path;
}

char *ak_win32_basename(char *path) {
    static char dot[] = ".";
    if (!path || !path[0]) return dot;
    size_t len = strlen(path);
    while (len > 1 && ak_is_path_sep(path[len - 1])) {
        if (len == 3 && path[1] == ':') break;
        path[--len] = '\0';
    }
    char *sep = NULL;
    for (size_t i = 0; i < len; i++) {
        if (ak_is_path_sep(path[i])) sep = path + i;
    }
    return sep ? sep + 1 : path;
}

int ak_win32_isatty(int fd) {
    return _isatty(fd);
}

int ak_win32_uname(struct ak_utsname *u) {
    if (!u) return -1;
    memset(u, 0, sizeof(*u));
    snprintf(u->sysname, sizeof(u->sysname), "Windows");
    snprintf(u->release, sizeof(u->release), "10+");
    snprintf(u->version, sizeof(u->version), "Win64");
    snprintf(u->machine, sizeof(u->machine), "x86_64");
    DWORD hsz = (DWORD)sizeof(u->nodename);
    if (!GetComputerNameA(u->nodename, &hsz)) {
        snprintf(u->nodename, sizeof(u->nodename), "windows-host");
    }
    return 0;
}

int ak_win32_system(const char *cmd) {
    if (!cmd) return 1;
    wchar_t *wc = utf8_to_wide_alloc(cmd);
    if (!wc) return -1;
    int rc = _wsystem(wc);
    free(wc);
    return rc;
}

void *ak_win32_dlopen(const char *filename, int flags) {
    (void)flags;
    if (!filename || !filename[0]) return NULL;
    wchar_t *wp = utf8_to_wide_alloc(filename);
    if (!wp) return NULL;
    HMODULE mod = LoadLibraryW(wp);
    free(wp);
    return (void *)mod;
}

void *ak_win32_dlsym(void *handle, const char *symbol) {
    if (!handle || !symbol) return NULL;
    return (void *)(uintptr_t)GetProcAddress((HMODULE)handle, symbol);
}

int ak_win32_dlclose(void *handle) {
    if (!handle) return 0;
    return FreeLibrary((HMODULE)handle) ? 0 : -1;
}

struct ak_dir {
    HANDLE handle;
    WIN32_FIND_DATAW ffd;
    bool first_pending;
    struct ak_dirent ent;
};

AK_DIR *ak_win32_opendir(const char *path) {
    if (!path || !path[0]) { errno = EINVAL; return NULL; }
    size_t plen = strlen(path);
    char *pat = (char *)malloc(plen + 4);
    if (!pat) { errno = ENOMEM; return NULL; }
    memcpy(pat, path, plen);
    if (plen > 0 && !ak_is_path_sep(path[plen - 1])) {
        pat[plen++] = '\\';
    }
    pat[plen++] = '*';
    pat[plen] = '\0';
    wchar_t *wpat = utf8_to_wide_alloc(pat);
    free(pat);
    if (!wpat) { errno = EINVAL; return NULL; }

    AK_DIR *d = (AK_DIR *)calloc(1, sizeof(AK_DIR));
    if (!d) { free(wpat); errno = ENOMEM; return NULL; }
    d->handle = FindFirstFileW(wpat, &d->ffd);
    free(wpat);
    if (d->handle == INVALID_HANDLE_VALUE) {
        win32_set_errno_from_gle(GetLastError());
        free(d);
        return NULL;
    }
    d->first_pending = true;
    return d;
}

struct ak_dirent *ak_win32_readdir(AK_DIR *dir) {
    if (!dir) return NULL;
    if (dir->first_pending) {
        dir->first_pending = false;
    } else {
        if (!FindNextFileW(dir->handle, &dir->ffd)) return NULL;
    }
    if (!wide_to_utf8_buf(dir->ffd.cFileName, dir->ent.d_name, sizeof(dir->ent.d_name))) {
        return NULL;
    }
    if (dir->ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        dir->ent.d_type = DT_LNK;
    } else if (dir->ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        dir->ent.d_type = DT_DIR;
    } else {
        dir->ent.d_type = DT_REG;
    }
    return &dir->ent;
}

int ak_win32_closedir(AK_DIR *dir) {
    if (!dir) return -1;
    if (dir->handle != INVALID_HANDLE_VALUE) FindClose(dir->handle);
    free(dir);
    return 0;
}

#endif /* _WIN32 */
