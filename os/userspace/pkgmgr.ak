// WP11/WP13 — AKSUM OS Native Package Manager CLI (Ring-3 ELF64)
import "./user_rt.ak";

@no_mangle
pub func main() -> i32 {
    unsafe {
        var num: [u8; 32] = [0; 32];
        rt_print("=== AKSUM PKGMGR (.akpkg) ===\n");
        let installed = rt_pkgctl(0, 0);
        let len = rt_fmt_u64(installed as u64, &raw mut num[0], 32);
        rt_print("Installed packages: ");
        rt_write(1, &raw num[0], len);
        rt_print("\n");
        let verified = rt_pkgctl(1, 0);
        let vlen = rt_fmt_u64(verified as u64, &raw mut num[0], 32);
        rt_print("Ed25519+SHA256 verified: ");
        rt_write(1, &raw num[0], vlen);
        rt_print("\n");
    }
    return 0;
}
