// WP10/WP13 — AKSUM Studio IDE Userspace App (Ge'ez + Latin Syntax Classifier)
import "./user_rt.ak";

const ST_TOK_WS: u8    = 0;
const ST_TOK_KW: u8    = 1;
const ST_TOK_IDENT: u8 = 2;
const ST_TOK_NUM: u8   = 3;
const ST_TOK_STR: u8   = 4;
const ST_TOK_SYM: u8   = 5;

func st_match_kw(s: *u8, len: u64, kw: *u8) -> bool {
    var i: u64 = 0;
    unsafe {
        while i < len {
            let ca = volatile_read8((s as u64 + i) as *u8);
            let cb = volatile_read8((kw as u64 + i) as *u8);
            if ca != cb || cb == 0 { return false; }
            i += 1;
        }
        return volatile_read8((kw as u64 + len) as *u8) == 0;
    }
}

func st_count_keywords(src: *u8) -> u64 {
    var pos: u64 = 0;
    var kws: u64 = 0;
    unsafe {
        while true {
            let c = volatile_read8((src as u64 + pos) as *u8);
            if c == 0 { break; }
            if (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || c == 95 || c >= 0x80 {
                let s = pos;
                while true {
                    let ch = volatile_read8((src as u64 + pos) as *u8);
                    if (ch >= 65 && ch <= 90) || (ch >= 97 && ch <= 122) || (ch >= 48 && ch <= 57) || ch == 95 || ch >= 0x80 {
                        pos += 1;
                    } else {
                        break;
                    }
                }
                let l = pos - s;
                let ptr = (src as u64 + s) as *u8;
                if st_match_kw(ptr, l, "func" as *u8) ||
                   st_match_kw(ptr, l, "let" as *u8) ||
                   st_match_kw(ptr, l, "return" as *u8) ||
                   st_match_kw(ptr, l, "ተግባር" as *u8) ||
                   st_match_kw(ptr, l, "ይሁን" as *u8) ||
                   st_match_kw(ptr, l, "መልስ" as *u8) {
                    kws += 1;
                }
            } else {
                pos += 1;
            }
        }
    }
    return kws;
}

@no_mangle
pub func main() -> i32 {
    unsafe {
        rt_print("=== AKSUM STUDIO IDE (Native) ===\n");
        let sample = "ተግባር main() -> i32 { ይሁን x = 1; መልስ x; }";
        let kw_cnt = st_count_keywords(sample as *u8);
        var num: [u8; 32] = [0; 32];
        let nlen = rt_fmt_u64(kw_cnt, &raw mut num[0], 32);
        rt_print("Ge'ez+Latin highlighted keywords: ");
        rt_write(1, &raw num[0], nlen);
        rt_print("\n");
        if kw_cnt != 3 { return 1; }
    }
    return 0;
}
