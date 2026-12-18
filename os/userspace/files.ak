// WP13 — AKSUM OS Native File Utility (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        var buf: [u8; 256] = [0; 256];
        var stat_buf: [u64; 4] = [0; 4];
        var num_buf: [u8; 32] = [0; 32];

        rt_print("=== AKSUM FILES ===\n");
        let fd = rt_open("/motd", 2);
        if fd >= 0 {
            let n = rt_read(fd, &raw mut buf[0], 255);
            if n > 0 {
                rt_print("/motd: ");
                rt_write(1, &raw buf[0], n as u64);
                rt_print("\n");
            }
            let pos = aksum_syscall3(USYS_LSEEK, fd as u64, 0, 0);
            let plen = rt_fmt_u64(pos as u64, &raw mut num_buf[0], 32);
            rt_print("Seek offset: ");
            rt_write(1, &raw num_buf[0], plen);
            rt_print("\n");
            rt_close(fd);
        }

        let sr = aksum_syscall3(USYS_STAT, ("/motd" as *u8) as u64, (&raw mut stat_buf[0]) as u64, 0);
        if sr == 0 {
            let slen = rt_fmt_u64(stat_buf[0], &raw mut num_buf[0], 32);
            rt_print("Stat size: ");
            rt_write(1, &raw num_buf[0], slen);
            rt_print(" bytes\n");
        }
    }
    return 0;
}
