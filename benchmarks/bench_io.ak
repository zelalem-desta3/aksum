import "std/fs";
import "std/str";
import "std/io";

func main(): int {
    var path = "/tmp/aksum_bench_io.txt";
    var sb = sb_new();
    var i = 0;
    while i < 4000 {
        sb_append(sb, "aksum-2.0-benchmark-line-0123456789\n");
        i += 1;
    }
    var payload = sb_finish(sb);
    fs_write_text(path, payload);
    var back = fs_read_text(path);
    fs_remove(path);
    println(str_byte_len(back));
    return 0;
}
