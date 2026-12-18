// WP13 — AKSUM OS Native Line & UTF-8 Text Editor (Ring-3 ELF64)
import "./user_rt.ak";

const EDIT_CAP: u64 = 4096;

@repr(C)
struct EditorBuffer {
    data: [u8; 4096],
    len: u64,
    cursor: u64,
    dirty: u8,
}

func ed_init(ed: *mut EditorBuffer) -> void {
    unsafe {
        rt_memset(&raw mut (*ed).data[0], 0, EDIT_CAP);
        (*ed).len = 0;
        (*ed).cursor = 0;
        (*ed).dirty = 0;
    }
}

func ed_insert_byte(ed: *mut EditorBuffer, ch: u8) -> bool {
    unsafe {
        if (*ed).len + 1 >= EDIT_CAP { return false; }
        var i: u64 = (*ed).len;
        while i > (*ed).cursor {
            (*ed).data[i] = (*ed).data[i - 1];
            i -= 1;
        }
        (*ed).data[(*ed).cursor] = ch;
        (*ed).cursor += 1;
        (*ed).len += 1;
        (*ed).dirty = 1;
        return true;
    }
}

func ed_insert_str(ed: *mut EditorBuffer, s: *u8) -> void {
    var i: u64 = 0;
    unsafe {
        while true {
            let c = volatile_read8((s as u64 + i) as *u8);
            if c == 0 { break; }
            ed_insert_byte(ed, c);
            i += 1;
        }
    }
}

func ed_backspace(ed: *mut EditorBuffer) -> bool {
    unsafe {
        if (*ed).cursor == 0 || (*ed).len == 0 { return false; }
        var i: u64 = (*ed).cursor - 1;
        while i + 1 < (*ed).len {
            (*ed).data[i] = (*ed).data[i + 1];
            i += 1;
        }
        (*ed).cursor -= 1;
        (*ed).len -= 1;
        (*ed).data[(*ed).len] = 0;
        (*ed).dirty = 1;
        return true;
    }
}

func ed_utf8_runes(ed: *EditorBuffer) -> u64 {
    unsafe {
        var count: u64 = 0;
        var i: u64 = 0;
        while i < (*ed).len {
            let b = (*ed).data[i];
            if (b & 0xC0) != 0x80 { count += 1; }
            i += 1;
        }
        return count;
    }
}

@no_mangle
pub func main() -> i32 {
    unsafe {
        let ed = rt_alloc(4160) as *mut EditorBuffer;
        if ed == null { return 1; }
        ed_init(ed);
        ed_insert_str(ed, "ሰላም AKSUM\n" as *u8);
        ed_insert_str(ed, "func main() -> i32 { return 0; }\n" as *u8);

        let runes = ed_utf8_runes(ed as *EditorBuffer);
        var num: [u8; 32] = [0; 32];
        let nlen = rt_fmt_u64(runes, &raw mut num[0], 32);
        rt_print("Editor runes: ");
        rt_write(1, &raw num[0], nlen);
        rt_print("\n");

        let fd = rt_open("/tmp/notes.ak", 1 | 64);
        if fd >= 0 {
            rt_write(fd, &raw (*ed).data[0], (*ed).len);
            rt_close(fd);
        }
        ed_backspace(ed);
    }
    return 0;
}
