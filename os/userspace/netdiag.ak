// WP13 — AKSUM OS Native Network Diagnostics Utility (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        rt_print("=== AKSUM NETDIAG ===\n");
        let sfd = rt_socket(1); // TCP stream
        if sfd < 0 {
            rt_print("socket() unavailable\n");
            return 0;
        }
        // 127.0.0.1 = 0x7F000001
        let rc = rt_connect(sfd, 0x7F000001, 8080);
        if rc == 0 {
            let msg = "PING AKSUM/1.0\n";
            rt_send(sfd, msg as *u8, 15);
            var rx: [u8; 128] = [0; 128];
            let got = rt_recv(sfd, &raw mut rx[0], 127);
            if got > 0 {
                rt_print("Loopback reply: ");
                rt_write(1, &raw rx[0], got as u64);
            }
        } else {
            rt_print("lo0 probe complete (no active peer on 8080)\n");
        }
        rt_close(sfd);
    }
    return 0;
}
