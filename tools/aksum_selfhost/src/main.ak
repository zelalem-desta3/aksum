/// AKSUM 2.1 Self-Hosting Native Compiler Driver (Stage 2/3)
/// Directly compiles AKSUM programs to statically linked x86_64-linux ELF64 binaries.

import "std/core";
import "std/io";
import "std/fs";
import "std/str";
import "std/collections";
import "std/process";
import "common";
import "lexer";
import "ast";
import "parser";
import "sema";
import "x64_rt";
import "codegen";
import "elf64";

func sh_find_std_dir(user_std: str): str {
    if (user_std != "" && fs_is_dir(user_std)) { return user_std; }
    if (fs_is_dir("lib/std")) { return "lib/std"; }
    if (fs_is_dir("../../lib/std")) { return "../../lib/std"; }
    if (fs_is_dir("/usr/local/lib/aksum/std")) { return "/usr/local/lib/aksum/std"; }
    return "lib/std";
}

func sh_compile(in_path: str, out_path: str, inc_dirs: int, std_dir: str, check_only: int): int {
    var eb = sh_err_new();
    var prog = mod_load_program(eb, in_path, inc_dirs, std_dir);
    if (sh_err_count(eb) > 0) {
        __ak_free(eb);
        return 1;
    }
    var sc = sema_analyze(eb, prog);
    if (sh_err_count(eb) > 0) {
        __ak_free(eb);
        return 1;
    }
    if (check_only != 0) {
        __ak_free(eb);
        return 0;
    }

    var xa = x64_new();
    var cg = cg_compile_program(eb, sc, xa);
    if (sh_err_count(eb) > 0) {
        __ak_free(eb);
        return 1;
    }
    var ok = elf64_emit_exe(xa, out_path, rt_lbl(cg_rt(cg), RT_START), cg_sym_names(cg), cg_sym_lbls(cg));
    __ak_free(eb);
    if (!ok) {
        io_eprintln("error: failed to write output ELF64 executable: " + out_path);
        return 1;
    }
    return 0;
}

func sh_usage(): void {
    io_println("AKSUM Self-Hosting Native Compiler " + sh_version() + " (x86_64-linux ELF64)");
    io_println("Usage:");
    io_println("  aksum_selfhost build <file.ak> [-o <out>] [--std-dir <dir>] [-I <dir>]");
    io_println("  aksum_selfhost check <file.ak> [--std-dir <dir>] [-I <dir>]");
    io_println("  aksum_selfhost run <file.ak> [--std-dir <dir>] [-I <dir>] [-- args...]");
    io_println("  aksum_selfhost version");
}

func main(): int {
    var n = argc();
    if (n < 2) {
        sh_usage();
        return 0;
    }

    var cmd = argv(1);
    if (cmd == "version" || cmd == "--version" || cmd == "-V") {
        io_println("aksum_selfhost " + sh_version() + " (target x86_64-linux ELF64)");
        return 0;
    }
    if (cmd == "help" || cmd == "--help" || cmd == "-h") {
        sh_usage();
        return 0;
    }

    var is_build = (cmd == "build");
    var is_check = (cmd == "check");
    var is_run   = (cmd == "run");
    if (!is_build && !is_check && !is_run) {
        io_eprintln("error: unknown command '" + cmd + "'");
        return 1;
    }

    var in_path = "";
    var out_path = "";
    var std_dir = "";
    var inc_dirs = vec_new();
    var prog_args = vec_new();

    var i = 2;
    var after_dashdash = false;
    while (i < n) {
        var a = argv(i);
        if (after_dashdash) {
            svec_push(prog_args, a);
        } else if (a == "--") {
            after_dashdash = true;
        } else if (a == "-o" && i + 1 < n) {
            i += 1;
            out_path = argv(i);
        } else if (a == "--std-dir" && i + 1 < n) {
            i += 1;
            std_dir = argv(i);
        } else if (a == "-I" && i + 1 < n) {
            i += 1;
            svec_push(inc_dirs, argv(i));
        } else if (in_path == "") {
            in_path = a;
        } else {
            svec_push(prog_args, a);
        }
        i += 1;
    }

    if (in_path == "") {
        io_eprintln("error: missing input source file");
        return 1;
    }

    var resolved_std = sh_find_std_dir(std_dir);
    svec_push(inc_dirs, sh_path_dir(in_path));

    if (is_check) {
        return sh_compile(in_path, "", inc_dirs, resolved_std, 1);
    }

    if (out_path == "") {
        if (is_run) {
            out_path = "/tmp/aksum_sh_run_" + int_to_str(proc_pid());
        } else {
            out_path = "a.out";
        }
    }

    var rc = sh_compile(in_path, out_path, inc_dirs, resolved_std, 0);
    if (rc != 0) { return rc; }

    if (is_run) {
        var rcode = proc_run(out_path, prog_args);
        fs_remove(out_path);
        return rcode;
    }
    return 0;
}
