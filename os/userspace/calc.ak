// WP13 — AKSUM OS Native Expression Calculator (Ring-3 ELF64)
import "./user_rt.ak";

@repr(C)
struct CalcParser {
    src: *u8,
    pos: u64,
    err: i32,
}

func calc_skip_ws(p: *mut CalcParser) -> void {
    unsafe {
        while true {
            let c = volatile_read8(((*p).src as u64 + (*p).pos) as *u8);
            if c == 32 || c == 9 { (*p).pos += 1; } else { break; }
        }
    }
}

func calc_peek(p: *mut CalcParser) -> u8 {
    calc_skip_ws(p);
    unsafe { return volatile_read8(((*p).src as u64 + (*p).pos) as *u8); }
}

func calc_parse_expr(p: *mut CalcParser) -> i64 {
    return calc_parse_add(p);
}

func calc_parse_factor(p: *mut CalcParser) -> i64 {
    unsafe {
        let c = calc_peek(p);
        if c == 45 {
            (*p).pos += 1;
            return 0 - calc_parse_factor(p);
        }
        if c == 40 {
            (*p).pos += 1;
            let v = calc_parse_expr(p);
            if calc_peek(p) == 41 { (*p).pos += 1; } else { (*p).err = 1; }
            return v;
        }
        if c < 48 || c > 57 {
            (*p).err = 1;
            return 0;
        }
        var val: i64 = 0;
        while true {
            let d = volatile_read8(((*p).src as u64 + (*p).pos) as *u8);
            if d >= 48 && d <= 57 {
                val = val * 10 + ((d - 48) as i64);
                (*p).pos += 1;
            } else {
                break;
            }
        }
        return val;
    }
}

func calc_parse_mul(p: *mut CalcParser) -> i64 {
    unsafe {
        var lhs = calc_parse_factor(p);
        while (*p).err == 0 {
            let op = calc_peek(p);
            if op == 42 {
                (*p).pos += 1;
                lhs = lhs * calc_parse_factor(p);
            } else if op == 47 {
                (*p).pos += 1;
                let rhs = calc_parse_factor(p);
                if rhs == 0 { (*p).err = 2; return 0; }
                lhs = lhs / rhs;
            } else if op == 37 {
                (*p).pos += 1;
                let rhs = calc_parse_factor(p);
                if rhs == 0 { (*p).err = 2; return 0; }
                lhs = lhs % rhs;
            } else {
                break;
            }
        }
        return lhs;
    }
}

func calc_parse_add(p: *mut CalcParser) -> i64 {
    unsafe {
        var lhs = calc_parse_mul(p);
        while (*p).err == 0 {
            let op = calc_peek(p);
            if op == 43 {
                (*p).pos += 1;
                lhs = lhs + calc_parse_mul(p);
            } else if op == 45 {
                (*p).pos += 1;
                lhs = lhs - calc_parse_mul(p);
            } else {
                break;
            }
        }
        return lhs;
    }
}

@no_mangle
pub func main() -> i32 {
    unsafe {
        var parser: CalcParser = CalcParser { src: "(12 + 30) * 3 - 6 / 2" as *u8, pos: 0, err: 0 };
        let res = calc_parse_expr(&raw mut parser);
        if parser.err != 0 { return 1; }
        var num: [u8; 32] = [0; 32];
        rt_print("calc: (12 + 30) * 3 - 6 / 2 = ");
        if res < 0 {
            rt_print("-");
            let nlen = rt_fmt_u64((0 - res) as u64, &raw mut num[0], 32);
            rt_write(1, &raw num[0], nlen);
        } else {
            let nlen = rt_fmt_u64(res as u64, &raw mut num[0], 32);
            rt_write(1, &raw num[0], nlen);
        }
        rt_print("\n");
        if res != 123 { return 2; }
    }
    return 0;
}
