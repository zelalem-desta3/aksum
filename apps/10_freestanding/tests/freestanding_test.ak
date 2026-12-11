import "std/test";
import "std/process";
import "std/str";
import "std/fs";

func main(): int {
    test_suite_begin("freestanding_unit");
    var bin_p = "/tmp/aksum_10_fs_test_bin";
    var rc_build = proc_shell("./c-compiler/build/aksum build --freestanding apps/10_freestanding/src/main.ak -o " + bin_p);
    test_eq_i("build_freestanding_ok", rc_build, 0);
    test_check("freestanding_small_elf", fs_file_size(bin_p) > 0 && fs_file_size(bin_p) < 16384);
    var out = proc_shell_capture(bin_p);
    test_eq_s("freestanding_stdout", out, "AKSUM 2.0 freestanding ELF64 OK\n");
    fs_remove(bin_p);
    return 0;
}
