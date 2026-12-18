// WP12/WP13 — AKSUM OS Native Service Controller CLI (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        var num: [u8; 32] = [0; 32];
        rt_print("=== AKSUM SVCCTL ===\n");
        let active = rt_svcctl(0, 0);
        let len = rt_fmt_u64(active as u64, &raw mut num[0], 32);
        rt_print("Running system services: ");
        rt_write(1, &raw num[0], len);
        rt_print("\n");
        let health = rt_svcctl(1, 0);
        if health >= 0 {
            rt_print("Service supervisor status: HEALTHY\n");
        }
    }
    return 0;
}
