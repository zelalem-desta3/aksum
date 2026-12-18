// WP13 — AKSUM OS Native System Monitor (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        var uname_buf: [u8; 96] = [0; 96];
        var num_buf: [u8; 32] = [0; 32];
        rt_print("=== AKSUM NEXUS 0.3.0 SYSMON ===\n");
        let ulen = rt_uname(&raw mut uname_buf[0], 95);
        if ulen > 0 {
            rt_print("Kernel: ");
            rt_write(1, &raw uname_buf[0], ulen as u64);
            rt_print("\n");
        }
        let pid = rt_getpid();
        let plen = rt_fmt_u64(pid as u64, &raw mut num_buf[0], 32);
        rt_print("PID: ");
        rt_write(1, &raw num_buf[0], plen);
        rt_print("\n");

        let ticks = aksum_syscall1(USYS_CLOCK_GETTIME, 0);
        let tlen = rt_fmt_u64(ticks as u64, &raw mut num_buf[0], 32);
        rt_print("Clock(ns): ");
        rt_write(1, &raw num_buf[0], tlen);
        rt_print("\n");

        let devs = aksum_syscall1(USYS_DEVINFO, 0);
        let dlen = rt_fmt_u64(devs as u64, &raw mut num_buf[0], 32);
        rt_print("Devices Bound: ");
        rt_write(1, &raw num_buf[0], dlen);
        rt_print("\n");

        let svcs = rt_svcctl(0, 0);
        let slen = rt_fmt_u64(svcs as u64, &raw mut num_buf[0], 32);
        rt_print("Active Services: ");
        rt_write(1, &raw num_buf[0], slen);
        rt_print("\n");
    }
    return 0;
}
