// WP13 — AKSUM OS Native System Info Banner (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        var u: [u8; 96] = [0; 96];
        var num: [u8; 32] = [0; 32];
        rt_print("ሰላም — AKSUM NEXUS 0.3.0 (x86-64)\n");
        let n = rt_uname(&raw mut u[0], 95);
        if n > 0 {
            rt_print("OS:   ");
            rt_write(1, &raw u[0], n as u64);
            rt_print("\n");
        }
        let ticks = aksum_syscall1(USYS_CLOCK_GETTIME, 0);
        let tl = rt_fmt_u64(ticks as u64, &raw mut num[0], 32);
        rt_print("Time: ");
        rt_write(1, &raw num[0], tl);
        rt_print(" ns\n");
    }
    return 0;
}
