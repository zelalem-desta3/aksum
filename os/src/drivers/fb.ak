// Linear 32-bpp Framebuffer Graphics Primitives & Built-in 5x7 Bitmap Font Console

@repr(C)
pub struct Framebuffer {
    pub base: u64,
    pub width: u32,
    pub height: u32,
    pub pitch: u32,
    pub bpp: u16,
    pub cursor_col: u32,
    pub cursor_row: u32,
    pub fg_color: u32,
    pub bg_color: u32,
}

pub func fb_init(fb: *mut Framebuffer, base: u64, width: u32, height: u32, pitch: u32, bpp: u16) -> void {
    if fb == null { return; }
    unsafe {
        (*fb).base = base;
        (*fb).width = width;
        (*fb).height = height;
        (*fb).pitch = pitch;
        (*fb).bpp = bpp;
        (*fb).cursor_col = 0;
        (*fb).cursor_row = 0;
        (*fb).fg_color = 0x00E6EDF3;
        (*fb).bg_color = 0x000D1117;
    }
}

pub func fb_rgb(r: u8, g: u8, b: u8) -> u32 {
    return ((r as u32) << 16) | ((g as u32) << 8) | (b as u32);
}

pub func fb_put_pixel(fb: *Framebuffer, x: u32, y: u32, color: u32) -> void {
    if fb == null { return; }
    unsafe {
        if (*fb).base == 0 || x >= (*fb).width || y >= (*fb).height { return; }
        var bpp_bytes: u64 = 4;
        if (*fb).bpp >= 24 { bpp_bytes = ((*fb).bpp / 8) as u64; }
        let addr = (*fb).base + (y as u64) * ((*fb).pitch as u64) + (x as u64) * bpp_bytes;
        volatile_write32(addr as *u8, color);
    }
}

pub func fb_get_pixel(fb: *Framebuffer, x: u32, y: u32) -> u32 {
    if fb == null { return 0; }
    unsafe {
        if (*fb).base == 0 || x >= (*fb).width || y >= (*fb).height { return 0; }
        var bpp_bytes: u64 = 4;
        if (*fb).bpp >= 24 { bpp_bytes = ((*fb).bpp / 8) as u64; }
        let addr = (*fb).base + (y as u64) * ((*fb).pitch as u64) + (x as u64) * bpp_bytes;
        return volatile_read32(addr as *u8);
    }
}

pub func fb_fill_rect(fb: *Framebuffer, x: u32, y: u32, w: u32, h: u32, color: u32) -> void {
    if fb == null { return; }
    unsafe {
        if (*fb).base == 0 || x >= (*fb).width || y >= (*fb).height { return; }
        var max_x = (*fb).width;
        if w < (*fb).width - x { max_x = x + w; }
        var max_y = (*fb).height;
        if h < (*fb).height - y { max_y = y + h; }
        var cy = y;
        while cy < max_y {
            var cx = x;
            let row_addr = (*fb).base + (cy as u64) * ((*fb).pitch as u64);
            while cx < max_x {
                volatile_write32((row_addr + (cx as u64) * 4) as *u8, color);
                cx += 1;
            }
            cy += 1;
        }
    }
}

pub func fb_draw_rect_outline(fb: *Framebuffer, x: u32, y: u32, w: u32, h: u32, color: u32) -> void {
    if w == 0 || h == 0 { return; }
    fb_fill_rect(fb, x, y, w, 1, color);
    fb_fill_rect(fb, x, y + h - 1, w, 1, color);
    fb_fill_rect(fb, x, y, 1, h, color);
    fb_fill_rect(fb, x + w - 1, y, 1, h, color);
}

pub func fb_clear(fb: *Framebuffer, color: u32) -> void {
    if fb == null { return; }
    unsafe {
        fb_fill_rect(fb, 0, 0, (*fb).width, (*fb).height, color);
    }
}

// Compact 5x7 bitmap font encoded as 5 columns of 7-bit bitmasks packed into u64
// Bits [0..6] = col0, [7..13] = col1, [14..20] = col2, [21..27] = col3, [28..34] = col4.
pub func glyph_5x7(ch: u8) -> u64 {
    // Space (32)
    if ch == 32 { return 0x0; }
    // ':' (58)
    if ch == 58 { return (0x36 << 14); }
    // '-' (45)
    if ch == 45 { return (0x08 << 7) | (0x08 << 14) | (0x08 << 21); }
    // '.' (46)
    if ch == 46 { return (0x60 << 7) | (0x60 << 14); }
    // '/' (47)
    if ch == 47 { return (0x20 << 0) | (0x10 << 7) | (0x08 << 14) | (0x04 << 21) | (0x02 << 28); }
    // '0'..'9'
    if ch == 48 { return (0x3E << 0) | (0x51 << 7) | (0x49 << 14) | (0x45 << 21) | (0x3E << 28); }
    if ch == 49 { return (0x00 << 0) | (0x42 << 7) | (0x7F << 14) | (0x40 << 21) | (0x00 << 28); }
    if ch == 50 { return (0x42 << 0) | (0x61 << 7) | (0x51 << 14) | (0x49 << 21) | (0x46 << 28); }
    if ch == 51 { return (0x21 << 0) | (0x41 << 7) | (0x45 << 14) | (0x4B << 21) | (0x31 << 28); }
    if ch == 52 { return (0x18 << 0) | (0x14 << 7) | (0x12 << 14) | (0x7F << 21) | (0x10 << 28); }
    if ch == 53 { return (0x27 << 0) | (0x45 << 7) | (0x45 << 14) | (0x45 << 21) | (0x39 << 28); }
    if ch == 54 { return (0x3C << 0) | (0x4A << 7) | (0x49 << 14) | (0x49 << 21) | (0x30 << 28); }
    if ch == 55 { return (0x01 << 0) | (0x71 << 7) | (0x09 << 14) | (0x05 << 21) | (0x03 << 28); }
    if ch == 56 { return (0x36 << 0) | (0x49 << 7) | (0x49 << 14) | (0x49 << 21) | (0x36 << 28); }
    if ch == 57 { return (0x06 << 0) | (0x49 << 7) | (0x49 << 14) | (0x29 << 21) | (0x1E << 28); }
    // Uppercase 'A'..'Z' (65..90) + normalize lowercase 'a'..'z' (97..122)
    var c = ch;
    if c >= 97 && c <= 122 { c = (c - 32) as u8; }
    if c == 65 { return (0x7E << 0) | (0x11 << 7) | (0x11 << 14) | (0x11 << 21) | (0x7E << 28); } // A
    if c == 66 { return (0x7F << 0) | (0x49 << 7) | (0x49 << 14) | (0x49 << 21) | (0x36 << 28); } // B
    if c == 67 { return (0x3E << 0) | (0x41 << 7) | (0x41 << 14) | (0x41 << 21) | (0x22 << 28); } // C
    if c == 68 { return (0x7F << 0) | (0x41 << 7) | (0x41 << 14) | (0x22 << 21) | (0x1C << 28); } // D
    if c == 69 { return (0x7F << 0) | (0x49 << 7) | (0x49 << 14) | (0x49 << 21) | (0x41 << 28); } // E
    if c == 70 { return (0x7F << 0) | (0x09 << 7) | (0x09 << 14) | (0x09 << 21) | (0x01 << 28); } // F
    if c == 71 { return (0x3E << 0) | (0x41 << 7) | (0x49 << 14) | (0x49 << 21) | (0x7A << 28); } // G
    if c == 72 { return (0x7F << 0) | (0x08 << 7) | (0x08 << 14) | (0x08 << 21) | (0x7F << 28); } // H
    if c == 73 { return (0x00 << 0) | (0x41 << 7) | (0x7F << 14) | (0x41 << 21) | (0x00 << 28); } // I
    if c == 74 { return (0x20 << 0) | (0x40 << 7) | (0x41 << 14) | (0x3F << 21) | (0x01 << 28); } // J
    if c == 75 { return (0x7F << 0) | (0x08 << 7) | (0x14 << 14) | (0x22 << 21) | (0x41 << 28); } // K
    if c == 76 { return (0x7F << 0) | (0x40 << 7) | (0x40 << 14) | (0x40 << 21) | (0x40 << 28); } // L
    if c == 77 { return (0x7F << 0) | (0x02 << 7) | (0x0C << 14) | (0x02 << 21) | (0x7F << 28); } // M
    if c == 78 { return (0x7F << 0) | (0x04 << 7) | (0x08 << 14) | (0x10 << 21) | (0x7F << 28); } // N
    if c == 79 { return (0x3E << 0) | (0x41 << 7) | (0x41 << 14) | (0x41 << 21) | (0x3E << 28); } // O
    if c == 80 { return (0x7F << 0) | (0x09 << 7) | (0x09 << 14) | (0x09 << 21) | (0x06 << 28); } // P
    if c == 81 { return (0x3E << 0) | (0x41 << 7) | (0x51 << 14) | (0x21 << 21) | (0x5E << 28); } // Q
    if c == 82 { return (0x7F << 0) | (0x09 << 7) | (0x19 << 14) | (0x29 << 21) | (0x46 << 28); } // R
    if c == 83 { return (0x46 << 0) | (0x49 << 7) | (0x49 << 14) | (0x49 << 21) | (0x31 << 28); } // S
    if c == 84 { return (0x01 << 0) | (0x01 << 7) | (0x7F << 14) | (0x01 << 21) | (0x01 << 28); } // T
    if c == 85 { return (0x3F << 0) | (0x40 << 7) | (0x40 << 14) | (0x40 << 21) | (0x3F << 28); } // U
    if c == 86 { return (0x1F << 0) | (0x20 << 7) | (0x40 << 14) | (0x20 << 21) | (0x1F << 28); } // V
    if c == 87 { return (0x3F << 0) | (0x40 << 7) | (0x38 << 14) | (0x40 << 21) | (0x3F << 28); } // W
    if c == 88 { return (0x63 << 0) | (0x14 << 7) | (0x08 << 14) | (0x14 << 21) | (0x63 << 28); } // X
    if c == 89 { return (0x07 << 0) | (0x08 << 7) | (0x70 << 14) | (0x08 << 21) | (0x07 << 28); } // Y
    if c == 90 { return (0x61 << 0) | (0x51 << 7) | (0x49 << 14) | (0x45 << 21) | (0x43 << 28); } // Z
    // Punctuation
    if ch == 33 { return (0x5F << 14); } // !
    if ch == 34 { return (0x07 << 7) | (0x07 << 21); } // "
    if ch == 35 { return (0x14 << 0) | (0x7F << 7) | (0x14 << 14) | (0x7F << 21) | (0x14 << 28); } // #
    if ch == 36 { return (0x24 << 0) | (0x2A << 7) | (0x7F << 14) | (0x2A << 21) | (0x12 << 28); } // $
    if ch == 37 { return (0x23 << 0) | (0x13 << 7) | (0x08 << 14) | (0x64 << 21) | (0x62 << 28); } // %
    if ch == 38 { return (0x36 << 0) | (0x49 << 7) | (0x55 << 14) | (0x22 << 21) | (0x50 << 28); } // &
    if ch == 39 { return (0x07 << 14); } // '
    if ch == 40 { return (0x1C << 7) | (0x22 << 14) | (0x41 << 21); } // (
    if ch == 41 { return (0x41 << 7) | (0x22 << 14) | (0x1C << 21); } // )
    if ch == 42 { return (0x14 << 0) | (0x08 << 7) | (0x3E << 14) | (0x08 << 21) | (0x14 << 28); } // *
    if ch == 43 { return (0x08 << 0) | (0x08 << 7) | (0x3E << 14) | (0x08 << 21) | (0x08 << 28); } // +
    if ch == 44 { return (0x40 << 7) | (0x30 << 14); } // ,
    if ch == 59 { return (0x40 << 7) | (0x36 << 14); } // ;
    if ch == 60 { return (0x08 << 0) | (0x14 << 7) | (0x22 << 14) | (0x41 << 21); } // <
    if ch == 61 { return (0x14 << 7) | (0x14 << 14) | (0x14 << 21); } // =
    if ch == 62 { return (0x41 << 7) | (0x22 << 14) | (0x14 << 21) | (0x08 << 28); } // >
    if ch == 63 { return (0x02 << 0) | (0x01 << 7) | (0x51 << 14) | (0x09 << 21) | (0x06 << 28); } // ?
    if ch == 64 { return (0x3E << 0) | (0x41 << 7) | (0x5D << 14) | (0x55 << 21) | (0x1E << 28); } // @
    if ch == 91 { return (0x7F << 7) | (0x41 << 14); } // [
    if ch == 92 { return (0x02 << 0) | (0x04 << 7) | (0x08 << 14) | (0x10 << 21) | (0x20 << 28); } // \
    if ch == 93 { return (0x41 << 7) | (0x7F << 14); } // ]
    if ch == 94 { return (0x04 << 0) | (0x02 << 7) | (0x01 << 14) | (0x02 << 21) | (0x04 << 28); } // ^
    if ch == 95 { return (0x40 << 0) | (0x40 << 7) | (0x40 << 14) | (0x40 << 21) | (0x40 << 28); } // _
    if ch == 96 { return (0x01 << 7) | (0x02 << 14); } // `
    if ch == 123 { return (0x08 << 0) | (0x36 << 7) | (0x41 << 14); } // {
    if ch == 124 { return (0x7F << 14); } // |
    if ch == 125 { return (0x41 << 14) | (0x36 << 21) | (0x08 << 28); } // }
    if ch == 126 { return (0x08 << 0) | (0x04 << 7) | (0x08 << 14) | (0x10 << 21) | (0x08 << 28); } // ~
    // Fallback box glyph
    return (0x7F << 0) | (0x41 << 7) | (0x41 << 14) | (0x41 << 21) | (0x7F << 28);
}

pub func fb_draw_char(fb: *Framebuffer, px: u32, py: u32, ch: u8, fg: u32, bg: u32, scale: u32) -> void {
    var sc: u32 = scale;
    if sc == 0 { sc = 1; }
    let bits = glyph_5x7(ch);
    var col: u32 = 0;
    while col < 5 {
        let col_bits = ((bits >> ((col * 7) as u64)) & 0x7F) as u32;
        var row: u32 = 0;
        while row < 7 {
            let on = ((col_bits >> row) & 1) != 0;
            var c = bg;
            if on { c = fg; }
            fb_fill_rect(fb, px + col * sc, py + row * sc, sc, sc, c);
            row += 1;
        }
        col += 1;
    }
    // 1-column inter-char spacing
    fb_fill_rect(fb, px + 5 * sc, py, sc, 7 * sc, bg);
}

pub func fb_console_putc(fb: *mut Framebuffer, ch: u8) -> void {
    if fb == null { return; }
    unsafe {
        if (*fb).width < 12 || (*fb).height < 16 { return; }
        let cell_w: u32 = 12;
        let cell_h: u32 = 16;
        let cols = (*fb).width / cell_w;
        let rows = (*fb).height / cell_h;
        if ch == 10 {
            (*fb).cursor_col = 0;
            (*fb).cursor_row += 1;
            if (*fb).cursor_row >= rows { (*fb).cursor_row = 0; }
            return;
        }
        if ch == 13 {
            (*fb).cursor_col = 0;
            return;
        }
        if ch == 8 || ch == 127 {
            if (*fb).cursor_col > 0 {
                (*fb).cursor_col -= 1;
                let px = (*fb).cursor_col * cell_w;
                let py = (*fb).cursor_row * cell_h;
                fb_fill_rect(fb as *Framebuffer, px, py, cell_w, cell_h, (*fb).bg_color);
            }
            return;
        }
        let px = (*fb).cursor_col * cell_w;
        let py = (*fb).cursor_row * cell_h;
        fb_draw_char(fb as *Framebuffer, px, py, ch, (*fb).fg_color, (*fb).bg_color, 2);
        (*fb).cursor_col += 1;
        if (*fb).cursor_col >= cols {
            (*fb).cursor_col = 0;
            (*fb).cursor_row += 1;
            if (*fb).cursor_row >= rows { (*fb).cursor_row = 0; }
        }
    }
}

// ---------- Windowed Scrolling Terminal Viewport ----------
@repr(C)
pub struct FbTerminal {
    pub active: u32,
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
    pub scale: u32,
    pub cols: u32,
    pub rows: u32,
    pub col: u32,
    pub row: u32,
    pub fg_color: u32,
    pub bg_color: u32,
}

pub func fb_term_init(t: *mut FbTerminal, x: u32, y: u32, w: u32, h: u32, scale: u32, fg: u32, bg: u32) -> void {
    if t == null { return; }
    var sc: u32 = scale;
    if sc == 0 { sc = 1; }
    let cw: u32 = 6 * sc;
    let ch: u32 = 9 * sc;
    unsafe {
        (*t).x = x;
        (*t).y = y;
        (*t).w = w;
        (*t).h = h;
        (*t).scale = sc;
        (*t).cols = w / cw;
        (*t).rows = h / ch;
        (*t).col = 0;
        (*t).row = 0;
        (*t).fg_color = fg;
        (*t).bg_color = bg;
        if (*t).cols > 0 && (*t).rows > 0 { (*t).active = 1; } else { (*t).active = 0; }
    }
}

pub func fb_term_clear(t: *mut FbTerminal, fb: *Framebuffer) -> void {
    if t == null || fb == null { return; }
    unsafe {
        if (*t).active == 0 { return; }
        fb_fill_rect(fb, (*t).x, (*t).y, (*t).w, (*t).h, (*t).bg_color);
        (*t).col = 0;
        (*t).row = 0;
    }
}

pub func fb_term_scroll_up(t: *mut FbTerminal, fb: *Framebuffer) -> void {
    if t == null || fb == null { return; }
    unsafe {
        if (*t).active == 0 || (*fb).base == 0 || (*t).rows < 2 { return; }
        let line_h: u32 = 9 * (*t).scale;
        let copy_h: u32 = ((*t).rows - 1) * line_h;
        var row_y: u32 = 0;
        while row_y < copy_h {
            let dst_y = (*t).y + row_y;
            let src_y = dst_y + line_h;
            if src_y >= (*fb).height { break; }
            let dst_row = (*fb).base + (dst_y as u64) * ((*fb).pitch as u64) + ((*t).x as u64) * 4;
            let src_row = (*fb).base + (src_y as u64) * ((*fb).pitch as u64) + ((*t).x as u64) * 4;
            var px: u32 = 0;
            while px < (*t).w && (*t).x + px < (*fb).width {
                let c = volatile_read32((src_row + (px as u64) * 4) as *u8);
                volatile_write32((dst_row + (px as u64) * 4) as *u8, c);
                px += 1;
            }
            row_y += 1;
        }
        fb_fill_rect(fb, (*t).x, (*t).y + copy_h, (*t).w, line_h, (*t).bg_color);
        (*t).row = (*t).rows - 1;
        (*t).col = 0;
    }
}

pub func fb_term_putc(t: *mut FbTerminal, fb: *Framebuffer, ch: u8) -> void {
    if t == null || fb == null { return; }
    unsafe {
        if (*t).active == 0 || (*fb).base == 0 { return; }
        let cw: u32 = 6 * (*t).scale;
        let lh: u32 = 9 * (*t).scale;
        if ch == 13 {
            (*t).col = 0;
            return;
        }
        if ch == 10 {
            (*t).col = 0;
            (*t).row += 1;
            if (*t).row >= (*t).rows {
                fb_term_scroll_up(t, fb);
            }
            return;
        }
        if ch == 8 || ch == 127 {
            if (*t).col > 0 {
                (*t).col -= 1;
                let px = (*t).x + (*t).col * cw;
                let py = (*t).y + (*t).row * lh;
                fb_fill_rect(fb, px, py, cw, lh, (*t).bg_color);
            }
            return;
        }
        if ch == 9 {
            var sp: u32 = 0;
            while sp < 4 {
                fb_term_putc(t, fb, 32);
                sp += 1;
            }
            return;
        }
        if ch < 32 { return; }
        let px = (*t).x + (*t).col * cw;
        let py = (*t).y + (*t).row * lh;
        fb_draw_char(fb, px, py, ch, (*t).fg_color, (*t).bg_color, (*t).scale);
        (*t).col += 1;
        if (*t).col >= (*t).cols {
            (*t).col = 0;
            (*t).row += 1;
            if (*t).row >= (*t).rows {
                fb_term_scroll_up(t, fb);
            }
        }
    }
}

pub func fb_console_putc_cp(fb: *mut Framebuffer, cp: u32) -> void {
    if fb == null { return; }
    if cp < 128 {
        fb_console_putc(fb, cp as u8);
        return;
    }
    unsafe {
        if (*fb).base == 0 || (*fb).width < 12 || (*fb).height < 16 { return; }
        let cols = (*fb).width / 8;
        let rows = (*fb).height / 16;
        if cp >= 0x1200 && cp <= 0x137F {
            let g = ethiopic_glyph_8x8(cp);
            let px = (*fb).cursor_col * 8;
            let py = (*fb).cursor_row * 16;
            var r: u32 = 0;
            while r < 8 {
                let rbits = ((g >> ((r * 8) as u64)) & 0xFF) as u32;
                var c: u32 = 0;
                while c < 8 {
                    let on = ((rbits >> (7 - c)) & 1) != 0;
                    var col = (*fb).bg_color;
                    if on { col = (*fb).fg_color; }
                    fb_put_pixel(fb as *Framebuffer, px + c, py + r, col);
                    c += 1;
                }
                r += 1;
            }
        } else {
            fb_console_putc(fb, 63); // '?' fallback for unmapped non-ASCII
            return;
        }
        (*fb).cursor_col += 1;
        if (*fb).cursor_col >= cols {
            (*fb).cursor_col = 0;
            (*fb).cursor_row += 1;
            if (*fb).cursor_row >= rows { (*fb).cursor_row = 0; }
        }
    }
}

pub func fb_console_write(fb: *mut Framebuffer, s: str) -> void {
    if fb == null { return; }
    let p = s as *u8;
    var i: u64 = 0;
    unsafe {
        while true {
            var adv: u64 = 0;
            let cp = utf8_next_cp((p as u64 + i) as *u8, &raw mut adv);
            if cp == 0 || adv == 0 { break; }
            fb_console_putc_cp(fb, cp);
            i += adv;
        }
    }
}

// UTF-8 decoder: returns codepoint and advances *bytes_read (1..4)
pub func utf8_next_cp(p: *u8, bytes_read: *mut u64) -> u32 {
    if p == null {
        if bytes_read != null { unsafe { *bytes_read = 0; } }
        return 0;
    }
    unsafe {
        let b0 = volatile_read8(p) as u32;
        if b0 == 0 {
            if bytes_read != null { *bytes_read = 0; }
            return 0;
        }
        if b0 < 0x80 {
            if bytes_read != null { *bytes_read = 1; }
            return b0;
        }
        if (b0 & 0xE0) == 0xC0 {
            let b1 = volatile_read8((p as u64 + 1) as *u8) as u32;
            if bytes_read != null { *bytes_read = 2; }
            return ((b0 & 0x1F) << 6) | (b1 & 0x3F);
        }
        if (b0 & 0xF0) == 0xE0 {
            let b1 = volatile_read8((p as u64 + 1) as *u8) as u32;
            let b2 = volatile_read8((p as u64 + 2) as *u8) as u32;
            if bytes_read != null { *bytes_read = 3; }
            return ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
        }
        let b1 = volatile_read8((p as u64 + 1) as *u8) as u32;
        let b2 = volatile_read8((p as u64 + 2) as *u8) as u32;
        let b3 = volatile_read8((p as u64 + 3) as *u8) as u32;
        if bytes_read != null { *bytes_read = 4; }
        return ((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
    }
}

// 8x8 Ethiopic Ge'ez Fidel bitmap glyph (row-packed u64: row r in bits [r*8 .. r*8+7])
// Covers core Ge'ez syllable families (U+1200..U+137F) + vowel-order diacritic strokes
pub func ethiopic_glyph_8x8(cp: u32) -> u64 {
    if cp < 0x1200 || cp > 0x137F { return 0; }
    if cp == 0x1362 { // Ethiopic Full Stop '።' (4 dots)
        return (0x24 as u64) << 16 | (0x24 as u64) << 40;
    }
    if cp == 0x1363 { // Ethiopic Comma '፣'
        return (0x24 as u64) << 16 | (0x24 as u64) << 32 | (0x08 as u64) << 40;
    }
    let rel = cp - 0x1200;
    let fam = rel / 8;
    let order = rel % 8; // 0=Ge'ez, 1=Ka'ib, 2=Salis, 3=Rabi, 4=Hamis, 5=Sadis, 6=Sabi
    // Base family shapes (8x8) for key Ge'ez families (ሀ, ለ, ሐ, መ, ሠ, ረ, ሰ, ቀ, በ, ተ, ኀ, ነ, አ, ከ, ወ, ዘ, የ, ደ, ገ, ጠ, ጸ, ፈ, ፐ)
    var base: u64 = 0x7E4242424242427E;
    if fam == 0 { base = 0x004242427E424242; }       // ሀ (Ha)
    else if fam == 1 { base = 0x007E424242424222; }  // ለ (La)
    else if fam == 2 { base = 0x005A5A5A7E181818; }  // ሐ (Hha)
    else if fam == 3 { base = 0x0042427E5A5A4242; }  // መ (Ma)
    else if fam == 4 { base = 0x007E427E42424242; }  // ሠ (Sza)
    else if fam == 5 { base = 0x000202027E404040; }  // ረ (Ra)
    else if fam == 6 { base = 0x0042427E4242427E; }  // ሰ (Sa)
    else if fam == 10 { base = 0x003C427E42423C00; } // ቀ (Qa)
    else if fam == 12 { base = 0x0042424242427E00; } // በ (Ba)
    else if fam == 14 { base = 0x0010107C10101000; } // ተ (Ta)
    else if fam == 18 { base = 0x004262524A464200; } // ነ (Na)
    else if fam == 20 { base = 0x0042427E18181800; } // አ (Glottal A)
    else if fam == 22 { base = 0x0042447844424200; } // ከ (Ka)
    else if fam == 26 { base = 0x003C42425A423C00; } // ወ (Wa)
    else if fam == 32 { base = 0x0042241818244200; } // የ (Ya)
    else if fam == 34 { base = 0x004242427E3C0000; } // ደ (Da)
    else if fam == 38 { base = 0x007E020202423C00; } // ገ (Ga)
    else if fam == 48 { base = 0x003C427E42424200; } // ፈ (Fa)
    else {
        // Deterministic unique 8x8 silhouette for remaining families
        base = ((0x3C | ((fam & 3) as u64)) << 8) | (0x42 << 16) | (0x7E << 24) | (0x42 << 32) | ((0x42 | ((fam & 4) as u64)) << 40);
    }
    // Apply Ge'ez vowel-order diacritic marker (orders 1..6)
    if order == 1 { base = base | ((0x0C as u64) << 24); }
    else if order == 2 { base = base | ((0x0C as u64) << 48); }
    else if order == 3 { base = base | ((0x04 as u64) << 56); }
    else if order == 4 { base = base | ((0x18 as u64) << 56); }
    else if order == 5 { base = base | ((0x30 as u64) << 8); }
    else if order == 6 { base = base | ((0x06 as u64) << 8); }
    return base;
}

pub func fb_draw_utf8_text(fb: *Framebuffer, start_x: u32, start_y: u32, text: *u8, fg: u32, bg: u32, scale: u32) -> u32 {
    if fb == null || text == null { return 0; }
    var sc: u32 = scale;
    if sc == 0 { sc = 1; }
    var cx = start_x;
    var cy = start_y;
    var pos: u64 = 0;
    var count: u32 = 0;
    unsafe {
        while true {
            var adv: u64 = 0;
            let cp = utf8_next_cp((text as u64 + pos) as *u8, &raw mut adv);
            if cp == 0 || adv == 0 { break; }
            pos += adv;
            if cp == 10 {
                cx = start_x;
                cy += 9 * sc;
                continue;
            }
            if cp < 128 {
                fb_draw_char(fb, cx, cy, cp as u8, fg, bg, sc);
                cx += 6 * sc;
            } else if cp >= 0x1200 && cp <= 0x137F {
                let g = ethiopic_glyph_8x8(cp);
                var row: u32 = 0;
                while row < 8 {
                    let rbits = ((g >> ((row * 8) as u64)) & 0xFF) as u32;
                    var col: u32 = 0;
                    while col < 8 {
                        let on = ((rbits >> (7 - col)) & 1) != 0;
                        var c = bg;
                        if on { c = fg; }
                        fb_fill_rect(fb, cx + col * sc, cy + row * sc, sc, sc, c);
                        col += 1;
                    }
                    row += 1;
                }
                cx += 9 * sc;
            } else {
                fb_draw_char(fb, cx, cy, 63, fg, bg, sc);
                cx += 6 * sc;
            }
            count += 1;
        }
    }
    return count;
}

