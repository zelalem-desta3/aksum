/// AKSUM Standard Library: process
/// Native Linux process creation, pipes, wait status, and stdout capture.

import "std/str";
import "std/collections";

func proc_pid(): int {
    return __ak_syscall6(39, 0, 0, 0, 0, 0, 0);
}

func proc_ppid(): int {
    return __ak_syscall6(110, 0, 0, 0, 0, 0, 0);
}

func proc_decode_status(wstatus: int): int {
    var sig = wstatus & 127;
    if (sig == 0) {
        return (wstatus >> 8) & 255;
    }
    return 128 + sig;
}

/// Run an executable with string argument vector (`svec`), returning its exit code.
func proc_run(exe_path: str, args_vec: int): int {
    var nargs = 0;
    if (args_vec != 0) { nargs = vec_len(args_vec); }
    var argv_buf = __ak_alloc((nargs + 2) * 8);
    __ak_mem_write64(argv_buf, 0, __ak_str_ptr(exe_path));
    var i = 0;
    while (i < nargs) {
        __ak_mem_write64(argv_buf, (i + 1) * 8, vec_get(args_vec, i));
        i += 1;
    }
    __ak_mem_write64(argv_buf, (nargs + 1) * 8, 0);

    var envp_buf = __ak_alloc(16);
    __ak_mem_write64(envp_buf, 0, __ak_str_ptr("PATH=/usr/local/bin:/usr/bin:/bin"));
    __ak_mem_write64(envp_buf, 8, 0);

    var pid = __ak_syscall6(57, 0, 0, 0, 0, 0, 0);
    if (pid == 0) {
        __ak_syscall6(59, __ak_str_ptr(exe_path), argv_buf, envp_buf, 0, 0, 0);
        __ak_syscall6(60, 127, 0, 0, 0, 0, 0);
    }
    var st_buf = __ak_alloc(8);
    __ak_mem_write64(st_buf, 0, 0);
    if (pid > 0) {
        __ak_syscall6(61, pid, st_buf, 0, 0, 0, 0);
    }
    var raw_st = __ak_mem_read64(st_buf, 0) & 0xFFFFFFFF;
    __ak_free(st_buf);
    __ak_free(argv_buf);
    __ak_free(envp_buf);
    if (pid < 0) { return -1; }
    return proc_decode_status(raw_st);
}

/// Run `/bin/sh -c <cmd>` and return the exit code.
func proc_shell(cmd: str): int {
    var v = vec_new();
    svec_push(v, "-c");
    svec_push(v, cmd);
    var rc = proc_run("/bin/sh", v);
    vec_free(v);
    return rc;
}

/// Run `/bin/sh -c <cmd>` and capture its stdout output as a string.
func proc_shell_capture(cmd: str): str {
    var pipe_fds = __ak_alloc(8);
    if (__ak_syscall6(293, pipe_fds, 0, 0, 0, 0, 0) != 0) {
        __ak_free(pipe_fds);
        return "";
    }
    var packed = __ak_mem_read64(pipe_fds, 0);
    var rfd = packed & 0xFFFFFFFF;
    var wfd = (packed >> 32) & 0xFFFFFFFF;
    __ak_free(pipe_fds);

    var argv_buf = __ak_alloc(32);
    __ak_mem_write64(argv_buf, 0, __ak_str_ptr("/bin/sh"));
    __ak_mem_write64(argv_buf, 8, __ak_str_ptr("-c"));
    __ak_mem_write64(argv_buf, 16, __ak_str_ptr(cmd));
    __ak_mem_write64(argv_buf, 24, 0);

    var envp_buf = __ak_alloc(16);
    __ak_mem_write64(envp_buf, 0, __ak_str_ptr("PATH=/usr/local/bin:/usr/bin:/bin"));
    __ak_mem_write64(envp_buf, 8, 0);

    var pid = __ak_syscall6(57, 0, 0, 0, 0, 0, 0);
    if (pid == 0) {
        __ak_syscall6(3, rfd, 0, 0, 0, 0, 0);
        __ak_syscall6(33, wfd, 1, 0, 0, 0, 0);
        __ak_syscall6(3, wfd, 0, 0, 0, 0, 0);
        __ak_syscall6(59, __ak_str_ptr("/bin/sh"), argv_buf, envp_buf, 0, 0, 0);
        __ak_syscall6(60, 127, 0, 0, 0, 0, 0);
    }
    __ak_syscall6(3, wfd, 0, 0, 0, 0, 0);

    var sb = sb_new();
    var buf = __ak_alloc(4096);
    while (true) {
        var nr = __ak_syscall6(0, rfd, buf, 4096, 0, 0, 0);
        if (nr <= 0) { break; }
        sb_append_bytes(sb, buf, nr);
    }
    __ak_free(buf);
    __ak_syscall6(3, rfd, 0, 0, 0, 0, 0);

    var st_buf = __ak_alloc(8);
    if (pid > 0) {
        __ak_syscall6(61, pid, st_buf, 0, 0, 0, 0);
    }
    __ak_free(st_buf);
    __ak_free(argv_buf);
    __ak_free(envp_buf);
    return sb_finish(sb);
}
