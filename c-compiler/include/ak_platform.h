#ifndef AKSUM_PLATFORM_H
#define AKSUM_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define AK_PATH_LIST_SEP ";"
static inline bool ak_is_path_sep(char c) {
    return c == '/' || c == '\\';
}
#else
#define AK_PATH_LIST_SEP ":"
static inline bool ak_is_path_sep(char c) {
    return c == '/';
}
#endif

static inline const char *ak_last_path_sep(const char *path) {
    if (!path) return NULL;
    const char *last = NULL;
    for (const char *p = path; *p; p++) {
        if (ak_is_path_sep(*p)) last = p;
    }
    return last;
}

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Avoid duplicate declarations with MinGW headers */
#ifndef R_OK
#define R_OK 4
#endif
#ifndef W_OK
#define W_OK 2
#endif
#ifndef X_OK
#define X_OK 0
#endif
#ifndef F_OK
#define F_OK 0
#endif

#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif
#ifndef S_ISLNK
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#endif

#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif
#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#endif
#ifndef STDERR_FILENO
#define STDERR_FILENO 2
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifndef DT_UNKNOWN
#define DT_UNKNOWN 0
#define DT_DIR     4
#define DT_REG     8
#define DT_LNK     10
#endif

struct ak_dirent {
    unsigned char d_type;
    char d_name[1024];
};
typedef struct ak_dir AK_DIR;

struct ak_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
};

/* Core Win32 initialization (UTF-8 console + UTF-8 argv + Winsock init) */
void ak_win32_init_console_utf8(void);
void ak_win32_get_argv_utf8(int *argc_io, char ***argv_io);
bool ak_win32_get_self_exe(char *out_buf, size_t out_sz);
bool ak_win32_spawn_wait(const char *exe_path, char *const argv[], int *out_exit_code,
                         char *err_buf, size_t err_sz);
bool ak_win32_ensure_winsock(void);
const char *ak_win32_get_temp_base(char *buf, size_t buf_sz);

/* UTF-8 filesystem & POSIX-compatibility wrappers */
FILE *ak_win32_fopen(const char *path, const char *mode);
int ak_win32_stat(const char *path, struct stat *st);
int ak_win32_lstat(const char *path, struct stat *st);
int ak_win32_access(const char *path, int mode);
int ak_win32_mkdir(const char *path, unsigned int mode);
int ak_win32_rmdir(const char *path);
int ak_win32_unlink(const char *path);
int ak_win32_chdir(const char *path);
char *ak_win32_getcwd(char *buf, size_t sz);
int ak_win32_chmod(const char *path, unsigned int mode);
int ak_win32_symlink(const char *target, const char *linkpath);
long ak_win32_readlink(const char *path, char *buf, size_t bufsiz);
char *ak_win32_realpath(const char *path, char *resolved);
char *ak_win32_mkdtemp(char *tmpl);
char *ak_win32_dirname(char *path);
char *ak_win32_basename(char *path);
int ak_win32_isatty(int fd);
int ak_win32_uname(struct ak_utsname *u);
int ak_win32_system(const char *cmd);
void *ak_win32_dlopen(const char *filename, int flags);
void *ak_win32_dlsym(void *handle, const char *symbol);
int ak_win32_dlclose(void *handle);

AK_DIR *ak_win32_opendir(const char *path);
struct ak_dirent *ak_win32_readdir(AK_DIR *dir);
int ak_win32_closedir(AK_DIR *dir);

#ifndef AK_PLATFORM_IMPL
#ifdef fopen
#undef fopen
#endif
#ifdef stat
#undef stat
#endif
#ifdef lstat
#undef lstat
#endif
#ifdef access
#undef access
#endif
#ifdef mkdir
#undef mkdir
#endif
#ifdef rmdir
#undef rmdir
#endif
#ifdef unlink
#undef unlink
#endif
#ifdef chdir
#undef chdir
#endif
#ifdef getcwd
#undef getcwd
#endif
#ifdef chmod
#undef chmod
#endif
#ifdef isatty
#undef isatty
#endif
#define fopen(p, m)        ak_win32_fopen((p), (m))
#define stat(p, s)         ak_win32_stat((p), (s))
#define lstat(p, s)        ak_win32_lstat((p), (s))
#define access(p, m)       ak_win32_access((p), (m))
#define mkdir(p, m)        ak_win32_mkdir((p), (unsigned int)(m))
#define rmdir(p)           ak_win32_rmdir((p))
#define unlink(p)          ak_win32_unlink((p))
#define chdir(p)           ak_win32_chdir((p))
#define getcwd(b, s)       ak_win32_getcwd((b), (s))
#define chmod(p, m)        ak_win32_chmod((p), (unsigned int)(m))
#define symlink(t, l)      ak_win32_symlink((t), (l))
#define readlink(p, b, s)  ak_win32_readlink((p), (b), (s))
#define realpath(p, r)     ak_win32_realpath((p), (r))
#define mkdtemp(t)         ak_win32_mkdtemp((t))
#define dirname(p)         ak_win32_dirname((p))
#define basename(p)        ak_win32_basename((p))
#define isatty(fd)         ak_win32_isatty((fd))
#define utsname            ak_utsname
#define uname(u)           ak_win32_uname((u))
#define system(c)          ak_win32_system((c))
#define DIR                AK_DIR
#define dirent             ak_dirent
#define opendir(p)         ak_win32_opendir((p))
#define readdir(d)         ak_win32_readdir((d))
#define closedir(d)        ak_win32_closedir((d))
#define RTLD_LAZY          1
#define RTLD_NOW           2
#define dlopen(f, fl)      ak_win32_dlopen((f), (fl))
#define dlsym(h, s)        ak_win32_dlsym((h), (s))
#define dlclose(h)         ak_win32_dlclose((h))
#define strtok_r(s, d, sp) strtok_s((s), (d), (sp))
#define strcasecmp(a, b)   _stricmp((a), (b))
#define strncasecmp(a,b,n) _strnicmp((a), (b), (n))
#endif

#else
/* POSIX / Linux / macOS: use native libc directly */
static inline void ak_win32_init_console_utf8(void) {}
static inline void ak_win32_get_argv_utf8(int *argc_io, char ***argv_io) {
    (void)argc_io;
    (void)argv_io;
}
#endif

#endif /* AKSUM_PLATFORM_H */
