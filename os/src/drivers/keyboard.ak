// PS/2 Keyboard Set-1 Scancode Decoder & Ring Buffer

@repr(C)
pub struct KeyboardState {
    pub shift_down: u8,
    pub ctrl_down: u8,
    pub alt_down: u8,
    pub caps_lock: u8,
    pub head: u32,
    pub tail: u32,
    pub buf: [u8; 64],
}

pub func kbd_init(k: *mut KeyboardState) -> void {
    if k == null { return; }
    unsafe {
        (*k).shift_down = 0;
        (*k).ctrl_down = 0;
        (*k).alt_down = 0;
        (*k).caps_lock = 0;
        (*k).head = 0;
        (*k).tail = 0;
        var i: u64 = 0;
        while i < 64 { (*k).buf[i] = 0; i += 1; }
    }
}

func kbd_push_tracked(k: *mut KeyboardState, ch: u8, overflow_drops: *mut u64) -> void {
    if ch == 0 { return; }
    unsafe {
        let next = ((*k).head + 1) & 63;
        if next != (*k).tail {
            (*k).buf[(*k).head as u64] = ch;
            (*k).head = next;
        } else if overflow_drops != null {
            *overflow_drops += 1;
        }
    }
}

func kbd_push(k: *mut KeyboardState, ch: u8) -> void {
    kbd_push_tracked(k, ch, null);
}

pub func kbd_pop_char(k: *mut KeyboardState) -> i32 {
    if k == null { return -1; }
    unsafe {
        if (*k).tail == (*k).head { return -1; }
        let ch = (*k).buf[(*k).tail as u64];
        (*k).tail = ((*k).tail + 1) & 63;
        return ch as i32;
    }
}

func pick_u8(cond: bool, a: u8, b: u8) -> u8 {
    if cond { return a; }
    return b;
}

func scancode_set1_lookup(code: u8, shift: bool) -> u8 {
    // Number row
    if code == 0x02 { return pick_u8(shift, 33, 49); }  // 1 / !
    if code == 0x03 { return pick_u8(shift, 64, 50); }  // 2 / @
    if code == 0x04 { return pick_u8(shift, 35, 51); }  // 3 / #
    if code == 0x05 { return pick_u8(shift, 36, 52); }  // 4 / $
    if code == 0x06 { return pick_u8(shift, 37, 53); }  // 5 / %
    if code == 0x07 { return pick_u8(shift, 94, 54); }  // 6 / ^
    if code == 0x08 { return pick_u8(shift, 38, 55); }  // 7 / &
    if code == 0x09 { return pick_u8(shift, 42, 56); }  // 8 / *
    if code == 0x0A { return pick_u8(shift, 40, 57); }  // 9 / (
    if code == 0x0B { return pick_u8(shift, 41, 48); }  // 0 / )
    if code == 0x0C { return pick_u8(shift, 95, 45); }  // - / _
    if code == 0x0D { return pick_u8(shift, 43, 61); }  // = / +
    if code == 0x0E { return 8; }   // Backspace
    if code == 0x0F { return 9; }   // Tab
    // QWERTY row
    if code == 0x10 { return 113; } // q
    if code == 0x11 { return 119; } // w
    if code == 0x12 { return 101; } // e
    if code == 0x13 { return 114; } // r
    if code == 0x14 { return 116; } // t
    if code == 0x15 { return 121; } // y
    if code == 0x16 { return 117; } // u
    if code == 0x17 { return 105; } // i
    if code == 0x18 { return 111; } // o
    if code == 0x19 { return 112; } // p
    if code == 0x1A { return pick_u8(shift, 123, 91); }
    if code == 0x1B { return pick_u8(shift, 125, 93); }
    if code == 0x1C { return 10; }  // Enter
    // ASDF row
    if code == 0x1E { return 97; }  // a
    if code == 0x1F { return 115; } // s
    if code == 0x20 { return 100; } // d
    if code == 0x21 { return 102; } // f
    if code == 0x22 { return 103; } // g
    if code == 0x23 { return 104; } // h
    if code == 0x24 { return 106; } // j
    if code == 0x25 { return 107; } // k
    if code == 0x26 { return 108; } // l
    if code == 0x27 { return pick_u8(shift, 58, 59); }
    if code == 0x28 { return pick_u8(shift, 34, 39); }
    if code == 0x29 { return pick_u8(shift, 126, 96); } // ` / ~
    if code == 0x2B { return pick_u8(shift, 124, 92); } // \ / |
    // ZXCV row
    if code == 0x2C { return 122; } // z
    if code == 0x2D { return 120; } // x
    if code == 0x2E { return 99; }  // c
    if code == 0x2F { return 118; } // v
    if code == 0x30 { return 98; }  // b
    if code == 0x31 { return 110; } // n
    if code == 0x32 { return 109; } // m
    if code == 0x33 { return pick_u8(shift, 60, 44); }
    if code == 0x34 { return pick_u8(shift, 62, 46); }
    if code == 0x35 { return pick_u8(shift, 63, 47); }
    if code == 0x39 { return 32; }  // Space
    return 0;
}

pub func kbd_process_scancode_ex(
    k: *mut KeyboardState,
    sc: u8,
    ext_prefix: *mut u8,
    overflow_drops: *mut u64
) -> u8 {
    if k == null { return 0; }
    unsafe {
        // Ignore PS/2 ACK (0xFA) / resend / BAT completion bytes if seen on port 0x60
        if sc == 0xFA || sc == 0xFE || sc == 0xAA {
            if sc == 0xAA && (ext_prefix == null || *ext_prefix == 0) {
                // Note: 0xAA is also Left Shift break in Set 1; always clear shift_down!
                (*k).shift_down = 0;
            }
            return 0;
        }
        // Extended E0 prefix handling (Right Ctrl/Alt, Arrows, Delete, Numpad Enter/Slash)
        if sc == 0xE0 {
            if ext_prefix != null { *ext_prefix = 1; }
            return 0;
        }
        if ext_prefix != null && *ext_prefix != 0 {
            *ext_prefix = 0;
            if sc == 0x1D { (*k).ctrl_down = 1; return 0; }
            if sc == 0x9D { (*k).ctrl_down = 0; return 0; }
            if sc == 0x38 { (*k).alt_down = 1; return 0; }
            if sc == 0xB8 { (*k).alt_down = 0; return 0; }
            if (sc & 0x80) != 0 { return 0; }
            if sc == 0x1C { kbd_push_tracked(k, 10, overflow_drops); return 10; }   // Keypad Enter
            if sc == 0x35 { kbd_push_tracked(k, 47, overflow_drops); return 47; }   // Keypad '/'
            if sc == 0x53 { kbd_push_tracked(k, 127, overflow_drops); return 127; } // Delete
            // Arrows/Home/End/PgUp/PgDn ignored as plain ASCII so they never emit stray bytes
            return 0;
        }

        if sc == 0x2A || sc == 0x36 { (*k).shift_down = 1; return 0; }
        if sc == 0xAA || sc == 0xB6 { (*k).shift_down = 0; return 0; }
        if sc == 0x1D { (*k).ctrl_down = 1; return 0; }
        if sc == 0x9D { (*k).ctrl_down = 0; return 0; }
        if sc == 0x38 { (*k).alt_down = 1; return 0; }
        if sc == 0xB8 { (*k).alt_down = 0; return 0; }
        if sc == 0x3A {
            if (*k).caps_lock == 0 { (*k).caps_lock = 1; } else { (*k).caps_lock = 0; }
            return 0;
        }

        if (sc & 0x80) != 0 { return 0; } // Key release

        let shifted = (*k).shift_down != 0;
        var ch = scancode_set1_lookup(sc, shifted);
        if ch >= 97 && ch <= 122 {
            let upper = (shifted && (*k).caps_lock == 0) || (!shifted && (*k).caps_lock != 0);
            if upper { ch = (ch - 32) as u8; }
        }
        if (*k).ctrl_down != 0 && (ch == 99 || ch == 67) {
            ch = 3; // ETX / Ctrl+C
        }
        if ch != 0 { kbd_push_tracked(k, ch, overflow_drops); }
        return ch;
    }
}

pub func kbd_process_scancode(k: *mut KeyboardState, sc: u8) -> u8 {
    return kbd_process_scancode_ex(k, sc, null, null);
}

pub unsafe func kbd_poll_ps2(k: *mut KeyboardState) -> u8 {
    let st = inb(0x64);
    if (st & 0x01) == 0 { return 0; }
    // Do NOT consume PS/2 auxiliary (mouse) bytes as keyboard scancodes!
    if (st & 0x20) != 0 { return 0; }
    let sc = inb(0x60);
    return kbd_process_scancode(k, sc);
}
