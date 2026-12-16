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
        var max_x = x + w;
        if max_x > (*fb).width { max_x = (*fb).width; }
        var max_y = y + h;
        if max_y > (*fb).height { max_y = (*fb).height; }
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
    if c == 75 { return (0x7F << 0) | (0x08 << 7) | (0x14 << 14) | (0x22 << 21) | (0x41 << 28); } // K
    if c == 76 { return (0x7F << 0) | (0x40 << 7) | (0x40 << 14) | (0x40 << 21) | (0x40 << 28); } // L
    if c == 77 { return (0x7F << 0) | (0x02 << 7) | (0x0C << 14) | (0x02 << 21) | (0x7F << 28); } // M
    if c == 78 { return (0x7F << 0) | (0x04 << 7) | (0x08 << 14) | (0x10 << 21) | (0x7F << 28); } // N
    if c == 79 { return (0x3E << 0) | (0x41 << 7) | (0x41 << 14) | (0x41 << 21) | (0x3E << 28); } // O
    if c == 80 { return (0x7F << 0) | (0x09 << 7) | (0x09 << 14) | (0x09 << 21) | (0x06 << 28); } // P
    if c == 82 { return (0x7F << 0) | (0x09 << 7) | (0x19 << 14) | (0x29 << 21) | (0x46 << 28); } // R
    if c == 83 { return (0x46 << 0) | (0x49 << 7) | (0x49 << 14) | (0x49 << 21) | (0x31 << 28); } // S
    if c == 84 { return (0x01 << 0) | (0x01 << 7) | (0x7F << 14) | (0x01 << 21) | (0x01 << 28); } // T
    if c == 85 { return (0x3F << 0) | (0x40 << 7) | (0x40 << 14) | (0x40 << 21) | (0x3F << 28); } // U
    if c == 86 { return (0x1F << 0) | (0x20 << 7) | (0x40 << 14) | (0x20 << 21) | (0x1F << 28); } // V
    if c == 87 { return (0x3F << 0) | (0x40 << 7) | (0x38 << 14) | (0x40 << 21) | (0x3F << 28); } // W
    if c == 88 { return (0x63 << 0) | (0x14 << 7) | (0x08 << 14) | (0x14 << 21) | (0x63 << 28); } // X
    if c == 89 { return (0x07 << 0) | (0x08 << 7) | (0x70 << 14) | (0x08 << 21) | (0x07 << 28); } // Y
    if c == 90 { return (0x61 << 0) | (0x51 << 7) | (0x49 << 14) | (0x45 << 21) | (0x43 << 28); } // Z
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

pub func fb_console_write(fb: *mut Framebuffer, s: str) -> void {
    if fb == null { return; }
    let p = s as *u8;
    var i: u64 = 0;
    unsafe {
        while true {
            let ch = volatile_read8((p as u64 + i) as *u8);
            if ch == 0 { break; }
            fb_console_putc(fb, ch);
            i += 1;
        }
    }
}
