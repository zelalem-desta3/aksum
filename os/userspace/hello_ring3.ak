// Freestanding Ring-3 Userland Example Binary for AKSUM OS (clean syscall ABI via user_rt.ak)

import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    let pid = rt_getpid();
    rt_print("Hello from AKSUM Ring-3 userland! pid=");
    var pbuf: [u8; 24] = [0; 24];
    unsafe {
        let n = rt_fmt_u64(pid as u64, (&raw mut pbuf[0] as u64) as *mut u8, 24);
        rt_write(1, (&raw pbuf[0] as u64) as *u8, n);
    }
    rt_print("\n");
    rt_exit(0);
}
