// WP13 — AKSUM OS Native Process Status Command (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        var num: [u8; 32] = [0; 32];
        rt_print("PID  STATE   NAME\n");
        let self_pid = rt_getpid();
        let len = rt_fmt_u64(self_pid as u64, &raw mut num[0], 32);
        rt_write(1, &raw num[0], len);
        rt_print("    RUN     ps_cmd\n");
        rt_yield();
        // Query active kernel service count for daemon visibility
        let svcs = rt_svcctl(0, 0);
        let slen = rt_fmt_u64(svcs as u64, &raw mut num[0], 32);
        rt_print("Kernel services active: ");
        rt_write(1, &raw num[0], slen);
        rt_print("\n");
    }
    return 0;
}
