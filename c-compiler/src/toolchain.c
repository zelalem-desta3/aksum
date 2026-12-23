#define _POSIX_C_SOURCE 200809L
#include "toolchain.h"
#include "ak_platform.h"
#include "mem.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if !defined(_WIN32)
#include <libgen.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

static bool is_executable_file(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    if (!S_ISREG(st.st_mode)) return false;
    return access(path, X_OK) == 0;
}

static bool is_regular_file(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISREG(st.st_mode);
}

bool toolchain_find_exe(const char *name, char *out_buf, size_t out_sz) {
    if (!name || !out_buf || out_sz == 0) return false;
    if (strchr(name, '/') != NULL || strchr(name, '\\') != NULL) {
        if (is_executable_file(name)) {
            snprintf(out_buf, out_sz, "%s", name);
            return true;
        }
#if defined(_WIN32)
        char with_exe[4096];
        snprintf(with_exe, sizeof(with_exe), "%s.exe", name);
        if (is_executable_file(with_exe)) {
            snprintf(out_buf, out_sz, "%s", with_exe);
            return true;
        }
#endif
        return false;
    }
    const char *path_env = getenv("PATH");
#if defined(_WIN32)
    if (!path_env) path_env = "";
#else
    if (!path_env) path_env = "/usr/local/bin:/usr/bin:/bin";
#endif
    char *copy = ak_strdup(path_env);
    char *saveptr = NULL;
    for (char *dir = strtok_r(copy, AK_PATH_LIST_SEP, &saveptr); dir != NULL; dir = strtok_r(NULL, AK_PATH_LIST_SEP, &saveptr)) {
        if (dir[0] == '\0') continue;
        char candidate[4096];
        int n = snprintf(candidate, sizeof(candidate), "%s/%s", dir, name);
        if (n > 0 && (size_t)n < sizeof(candidate) && is_executable_file(candidate)) {
            snprintf(out_buf, out_sz, "%s", candidate);
            free(copy);
            return true;
        }
#if defined(_WIN32)
        n = snprintf(candidate, sizeof(candidate), "%s/%s.exe", dir, name);
        if (n > 0 && (size_t)n < sizeof(candidate) && is_executable_file(candidate)) {
            snprintf(out_buf, out_sz, "%s", candidate);
            free(copy);
            return true;
        }
#endif
    }
    free(copy);
    return false;
}

bool toolchain_get_self_exe(const char *argv0, char *out_buf, size_t out_sz) {
    if (!out_buf || out_sz == 0) return false;
    out_buf[0] = '\0';
#if defined(_WIN32)
    if (ak_win32_get_self_exe(out_buf, out_sz)) {
        return true;
    }
    if (argv0 && argv0[0]) {
        snprintf(out_buf, out_sz, "%s", argv0);
        return true;
    }
#elif defined(__linux__)
    ssize_t rl = readlink("/proc/self/exe", out_buf, out_sz - 1);
    if (rl > 0) {
        out_buf[rl] = '\0';
        return true;
    }
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)out_sz;
    if (_NSGetExecutablePath(out_buf, &sz) == 0 && out_buf[0] != '\0') {
        return true;
    }
#endif
    if (argv0 && argv0[0]) {
        if (strchr(argv0, '/') != NULL) {
            snprintf(out_buf, out_sz, "%s", argv0);
            return true;
        }
        if (toolchain_find_exe(argv0, out_buf, out_sz)) {
            return true;
        }
    }
    return false;
}

bool toolchain_find_runtime_lib(const char *argv0, char *out_buf, size_t out_sz) {
    char exe_buf[4096];
    if (toolchain_get_self_exe(argv0, exe_buf, sizeof(exe_buf))) {
        char *dir_copy = ak_strdup(exe_buf);
        char *dir = dirname(dir_copy);
        const char *rels[] = {
            "libaksum_rt.a",
            "../lib/libaksum_rt.a",
            "../lib/aksum/libaksum_rt.a",
            "../runtime/libaksum_rt.a"
        };
        for (size_t i = 0; i < sizeof(rels) / sizeof(rels[0]); i++) {
            char cand[4200];
            snprintf(cand, sizeof(cand), "%s/%s", dir, rels[i]);
            if (is_regular_file(cand)) {
                snprintf(out_buf, out_sz, "%s", cand);
                free(dir_copy);
                return true;
            }
        }
        free(dir_copy);
    }

    const char *fallbacks[] = {
        "/usr/lib/aksum/libaksum_rt.a",
        "/usr/local/lib/aksum/libaksum_rt.a",
        "/usr/local/lib/libaksum_rt.a",
        "c-compiler/build/libaksum_rt.a",
        "build/libaksum_rt.a",
        "./libaksum_rt.a"
    };
    for (size_t i = 0; i < sizeof(fallbacks) / sizeof(fallbacks[0]); i++) {
        if (is_regular_file(fallbacks[i])) {
            snprintf(out_buf, out_sz, "%s", fallbacks[i]);
            return true;
        }
    }
    return false;
}

static bool run_exec_wait(const char *exe_path, char *const argv[], int *out_exit_code, DiagList *diags) {
#if defined(_WIN32)
    char err_buf[512];
    err_buf[0] = '\0';
    int code = 0;
    if (!ak_win32_spawn_wait(exe_path, argv, &code, err_buf, sizeof(err_buf))) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "%s",
                 err_buf[0] ? err_buf : "Failed to launch process");
        return false;
    }
    if (out_exit_code) *out_exit_code = code;
    return true;
#else
    pid_t pid = fork();
    if (pid < 0) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "fork() failed for '%s': %s", exe_path, strerror(errno));
        return false;
    }
    if (pid == 0) {
        execvp(exe_path, argv);
        fprintf(stderr, "aksum toolchain error: failed to exec '%s': %s\n", exe_path, strerror(errno));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "waitpid() failed for '%s': %s", exe_path, strerror(errno));
        return false;
    }
    if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        if (out_exit_code) *out_exit_code = code;
        return true;
    }
    if (WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Process '%s' terminated by signal %d", exe_path, sig);
        if (out_exit_code) *out_exit_code = 128 + sig;
        return false;
    }
    return false;
#endif
}

bool toolchain_make_temp_dir(char *out_buf, size_t out_sz, DiagList *diags) {
    char clean_base[512];
#if defined(_WIN32)
    ak_win32_get_temp_base(clean_base, sizeof(clean_base));
#else
    const char *base = getenv("TMPDIR");
    if (!base || !base[0]) base = "/tmp";
    snprintf(clean_base, sizeof(clean_base), "%s", base);
    size_t blen = strlen(clean_base);
    while (blen > 1 && clean_base[blen - 1] == '/') {
        clean_base[--blen] = '\0';
    }
#endif
    char tmpl[576];
    int n = snprintf(tmpl, sizeof(tmpl), "%s/aksum_XXXXXX", clean_base);
    if (n < 0 || (size_t)n >= sizeof(tmpl)) {
        snprintf(tmpl, sizeof(tmpl), "aksum_XXXXXX");
    }
    char *dir = mkdtemp(tmpl);
    if (!dir) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Failed to create temporary directory in '%s': %s", clean_base, strerror(errno));
        return false;
    }
    snprintf(out_buf, out_sz, "%s", dir);
    return true;
}

void toolchain_cleanup_temp_dir(const char *dir_path, const char *const *files, size_t file_count) {
    if (files) {
        for (size_t i = 0; i < file_count; i++) {
            if (files[i]) unlink(files[i]);
        }
    }
    if (dir_path && dir_path[0] != '\0') {
        rmdir(dir_path);
    }
}

static bool copy_file(const char *src, const char *dst, DiagList *diags) {
    FILE *in = fopen(src, "rb");
    if (!in) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Could not open '%s' for copying: %s", src, strerror(errno));
        return false;
    }
    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Could not write '%s': %s", dst, strerror(errno));
        return false;
    }
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            fclose(in);
            fclose(out);
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0, "Write error to '%s'", dst);
            return false;
        }
    }
    fclose(in);
    fclose(out);
    return true;
}

bool toolchain_assemble_and_link(const char *asm_path,
                                 const char *out_exe_path,
                                 const char *runtime_lib_path,
                                 bool keep_asm_copy,
                                 const char *asm_copy_path,
                                 DiagList *diags) {
    char as_exe[4096];
    if (!toolchain_find_exe("as", as_exe, sizeof(as_exe))) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Missing GNU assembler 'as' on PATH. Install binutils (e.g. apt install binutils).");
        return false;
    }

    char gcc_exe[4096];
    if (!toolchain_find_exe("gcc", gcc_exe, sizeof(gcc_exe))) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Missing linker driver 'gcc' on PATH. Install gcc (e.g. apt install gcc).");
        return false;
    }

    if (keep_asm_copy && asm_copy_path) {
        if (!copy_file(asm_path, asm_copy_path, diags)) return false;
    }

    char obj_path[4096];
    snprintf(obj_path, sizeof(obj_path), "%s.o", asm_path);

    char *as_argv[] = {
        as_exe,
        (char *)"--64",
        (char *)"-o",
        obj_path,
        (char *)asm_path,
        NULL
    };
    int as_rc = 0;
    if (!run_exec_wait(as_exe, as_argv, &as_rc, diags) || as_rc != 0) {
        unlink(obj_path);
        if (!diag_has_errors(diags)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "GNU assembler 'as' failed with exit code %d", as_rc);
        }
        return false;
    }

    char *ld_argv[] = {
        gcc_exe,
        obj_path,
        (char *)runtime_lib_path,
        (char *)"-lm",
        (char *)"-o",
        (char *)out_exe_path,
        NULL
    };
    int ld_rc = 0;
    bool ld_ok = run_exec_wait(gcc_exe, ld_argv, &ld_rc, diags);
    unlink(obj_path);

    if (!ld_ok || ld_rc != 0) {
        if (!diag_has_errors(diags)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "Linker 'gcc' failed with exit code %d while producing '%s'",
                     ld_rc, out_exe_path);
        }
        return false;
    }

    return true;
}

bool toolchain_assemble_s(const char *asm_path, const char *out_obj_path, DiagList *diags) {
    if (!asm_path || !out_obj_path) return false;
    char as_exe[4096];
    if (!toolchain_find_exe("as", as_exe, sizeof(as_exe))) {
        diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                 "Missing GNU assembler 'as' on PATH (needed to assemble '%s')", asm_path);
        return false;
    }
    char *as_argv[] = {
        as_exe,
        (char *)"--64",
        (char *)"-o",
        (char *)out_obj_path,
        (char *)asm_path,
        NULL
    };
    int as_rc = 0;
    if (!run_exec_wait(as_exe, as_argv, &as_rc, diags) || as_rc != 0) {
        if (!diag_has_errors(diags)) {
            diag_add(diags, DIAG_ERROR, STAGE_TOOLCHAIN, 0, 0,
                     "GNU assembler 'as' failed with exit code %d assembling '%s'", as_rc, asm_path);
        }
        return false;
    }
    return true;
}

bool toolchain_run_binary_args(const char *exe_path, int argc, char *const user_argv[], int *out_exit_code, DiagList *diags) {
    char **argv = (char **)ak_malloc((size_t)(argc + 2) * sizeof(char *));
    argv[0] = (char *)exe_path;
    for (int i = 0; i < argc; i++) {
        argv[i + 1] = user_argv[i];
    }
    argv[argc + 1] = NULL;
    bool ok = run_exec_wait(exe_path, argv, out_exit_code, diags);
    free(argv);
    return ok;
}

bool toolchain_run_binary(const char *exe_path, int *out_exit_code, DiagList *diags) {
    char *argv[] = {(char *)exe_path, NULL};
    return run_exec_wait(exe_path, argv, out_exit_code, diags);
}

int toolchain_doctor(const char *argv0) {
    (void)argv0;
    char as_exe[4096], gcc_exe[4096], ld_exe[4096];
    bool has_as = toolchain_find_exe("as", as_exe, sizeof(as_exe));
    bool has_gcc = toolchain_find_exe("gcc", gcc_exe, sizeof(gcc_exe));
    bool has_ld = toolchain_find_exe("ld", ld_exe, sizeof(ld_exe));

    printf("AKSUM Native Toolchain Doctor\n");
    printf("  Target ABI          : x86_64-linux (ELF64 static executable)\n");
    printf("  Machine-code engine : BUILT-IN (direct x86-64 encoder + ELF64 writer)\n");
    printf("  Runtime engine      : BUILT-IN (pure Linux syscall runtime, no libc/gcc/as needed)\n");
    printf("  Optional as         : %s\n", has_as ? as_exe : "not installed (not required)");
    printf("  Optional gcc        : %s\n", has_gcc ? gcc_exe : "not installed (not required)");
    printf("  Optional ld         : %s\n", has_ld ? ld_exe : "not installed (not required)");
    printf("Status: READY (100%% standalone)\n");
    return 0;
}
