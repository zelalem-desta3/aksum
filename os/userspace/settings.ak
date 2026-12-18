// WP13 — AKSUM OS Native Settings & Locale Utility (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        rt_print("=== AKSUM NEXUS SETTINGS ===\n");
        rt_print("Locale: am_ET.UTF-8 (Ge'ez Fidel Enabled)\n");
        rt_print("Theme:  Nexus Midnight Cyan\n");
        let fd = rt_open("/etc/nexus.conf", 1 | 64);
        if fd >= 0 {
            let cfg = "locale=am_ET.UTF-8\ntheme=nexus_dark\nkeymap=us+geez\n";
            rt_write(fd, cfg as *u8, rt_strlen(cfg as *u8));
            rt_close(fd);
            rt_print("Saved /etc/nexus.conf\n");
        }
    }
    return 0;
}
