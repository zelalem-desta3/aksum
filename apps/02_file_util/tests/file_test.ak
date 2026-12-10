import "std/test";
import "std/fs";
import "std/crypto";
import "std/str";

func main(): int {
    test_suite_begin("fileutil_unit");
    var p1 = "/tmp/aksum_fu_a.txt";
    var p2 = "/tmp/aksum_fu_b.txt";
    test_check("write", fs_write_text(p1, "alpha\nbeta aksum\ngamma\n"));
    test_check("copy", fs_copy(p1, p2));
    test_eq_s("read copy", fs_read_text(p2), "alpha\nbeta aksum\ngamma\n");
    test_eq_i("size", fs_file_size(p2), 23);
    test_eq_s("sha", sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    fs_remove(p1);
    fs_remove(p2);
    return 0;
}
