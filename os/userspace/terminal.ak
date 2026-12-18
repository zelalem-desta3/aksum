// WP13 — AKSUM OS Native Terminal Shell (Ring-3 ELF64)
import "./user_rt.ak";

func term_eval_line(line: *u8) -> i32 {
    unsafe {
        if rt_streq(line, "help" as *u8) {
            rt_print("Commands: help, uname, pid, svc, exit\n");
            return 0;
        }
        if rt_streq(line, "uname" as *u8) {
            var u: [u8; 96] = [0; 96];
            let n = rt_uname(&raw mut u[0], 95);
            if n > 0 { rt_write(1, &raw u[0], n as u64); rt_print("\n"); }
            return 0;
        }
        if rt_streq(line, "pid" as *u8) {
            var num: [u8; 32] = [0; 32];
            let l = rt_fmt_u64(rt_getpid() as u64, &raw mut num[0], 32);
            rt_write(1, &raw num[0], l);
            rt_print("\n");
            return 0;
        }
        if rt_streq(line, "svc" as *u8) {
            var num: [u8; 32] = [0; 32];
            let l = rt_fmt_u64(rt_svcctl(0, 0) as u64, &raw mut num[0], 32);
            rt_print("Services: ");
            rt_write(1, &raw num[0], l);
            rt_print("\n");
            return 0;
        }
        if rt_streq(line, "exit" as *u8) { return 1; }
    }
    return 0;
}

@no_mangle
pub func main() -> i32 {
    unsafe {
        rt_print("AKSUM NEXUS Terminal (ሰላም) > ");
        var line: [u8; 128] = [0; 128];
        let n = rt_read(0, &raw mut line[0], 127);
        if n > 0 {
            var i: u64 = 0;
            while i < (n as u64) {
                if line[i] == 10 || line[i] == 13 { line[i] = 0; break; }
                i += 1;
            }
            term_eval_line(&raw line[0]);
        } else {
            term_eval_line("uname" as *u8);
        }
    }
    return 0;
}
