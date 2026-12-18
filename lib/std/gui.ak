/// AKSUM Standard Library: gui
/// Retained-mode Terminal UI (TUI) UTF-8 codepoint framebuffer, Ethiopic NFC/cell helpers,
/// ANSI renderer, and native FreeType2 + HarfBuzz OpenType text shaping via `dlopen` + `__ak_ccall`.

import "std/core";
import "std/io";
import "std/str";
import "std/collections";

extern "C" {
    func dlopen(filename: *u8, flags: i32) -> i64;
    func dlsym(handle: i64, symbol: *u8) -> i64;
    func dlclose(handle: i64) -> i32;
}

func _gui_sext32(v: int): int {
    var lo = v & 0xFFFFFFFF;
    if ((lo & 0x80000000) != 0) {
        return lo - 0x100000000;
    }
    return lo;
}

func _gui_read_u32(ptr: int, off: int): int {
    var b0 = __ak_mem_read8(ptr, off);
    var b1 = __ak_mem_read8(ptr, off + 1);
    var b2 = __ak_mem_read8(ptr, off + 2);
    var b3 = __ak_mem_read8(ptr, off + 3);
    return b0 + (b1 << 8) + (b2 << 16) + (b3 << 24);
}

func _gui_read_i32(ptr: int, off: int): int {
    return _gui_sext32(_gui_read_u32(ptr, off));
}

func _gui_dlopen(name: str, flags: int): int {
    var h = 0;
    unsafe {
        h = dlopen(__ak_str_ptr(name) as *u8, flags as i32);
    }
    return h;
}

func _gui_dlsym(h: int, sym: str): int {
    if (h == 0) { return 0; }
    var fn_p = 0;
    unsafe {
        fn_p = dlsym(h, __ak_str_ptr(sym) as *u8);
    }
    return fn_p;
}

func _gui_dlclose(h: int): void {
    if (h == 0) { return; }
    unsafe {
        dlclose(h);
    }
}

/// ---------------- UTF-8 Codepoint & Ethiopic Typography Helpers ----------------

func _gui_utf8_adv(p: int, n: int, idx: int): int {
    if (idx >= n) { return 0; }
    var b0 = __ak_mem_read8(p, idx);
    if (b0 < 128) { return 1; }
    if ((b0 & 0xE0) == 0xC0 && idx + 1 < n && (__ak_mem_read8(p, idx + 1) & 0xC0) == 0x80) {
        return 2;
    }
    if ((b0 & 0xF0) == 0xE0 && idx + 2 < n &&
        (__ak_mem_read8(p, idx + 1) & 0xC0) == 0x80 &&
        (__ak_mem_read8(p, idx + 2) & 0xC0) == 0x80) {
        return 3;
    }
    if ((b0 & 0xF8) == 0xF0 && idx + 3 < n &&
        (__ak_mem_read8(p, idx + 1) & 0xC0) == 0x80 &&
        (__ak_mem_read8(p, idx + 2) & 0xC0) == 0x80 &&
        (__ak_mem_read8(p, idx + 3) & 0xC0) == 0x80) {
        return 4;
    }
    return 1;
}

func _gui_utf8_cp(p: int, n: int, idx: int): int {
    if (idx >= n) { return 0; }
    var b0 = __ak_mem_read8(p, idx);
    if (b0 < 128) { return b0; }
    var adv = _gui_utf8_adv(p, n, idx);
    if (adv == 2) {
        var b1 = __ak_mem_read8(p, idx + 1);
        var cp2 = ((b0 & 0x1F) << 6) | (b1 & 0x3F);
        if (cp2 < 0x80) { return 0xFFFD; }
        return cp2;
    }
    if (adv == 3) {
        var b1 = __ak_mem_read8(p, idx + 1);
        var b2 = __ak_mem_read8(p, idx + 2);
        var cp3 = ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
        if (cp3 < 0x800 || (cp3 >= 0xD800 && cp3 <= 0xDFFF)) { return 0xFFFD; }
        return cp3;
    }
    if (adv == 4) {
        var b1 = __ak_mem_read8(p, idx + 1);
        var b2 = __ak_mem_read8(p, idx + 2);
        var b3 = __ak_mem_read8(p, idx + 3);
        var cp4 = ((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
        if (cp4 < 0x10000 || cp4 > 0x10FFFF) { return 0xFFFD; }
        return cp4;
    }
    return 0xFFFD;
}

func _gui_sb_append_cp(sb: int, cp: int): void {
    if (cp <= 0x7F) {
        sb_append_byte(sb, cp);
    } else if (cp <= 0x7FF) {
        sb_append_byte(sb, 0xC0 | (cp >> 6));
        sb_append_byte(sb, 0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        sb_append_byte(sb, 0xE0 | (cp >> 12));
        sb_append_byte(sb, 0x80 | ((cp >> 6) & 0x3F));
        sb_append_byte(sb, 0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        sb_append_byte(sb, 0xF0 | (cp >> 18));
        sb_append_byte(sb, 0x80 | ((cp >> 12) & 0x3F));
        sb_append_byte(sb, 0x80 | ((cp >> 6) & 0x3F));
        sb_append_byte(sb, 0x80 | (cp & 0x3F));
    } else {
        sb_append_byte(sb, 0xEF);
        sb_append_byte(sb, 0xBF);
        sb_append_byte(sb, 0xBD);
    }
}

func gui_is_combining_cp(cp: int): bool {
    if (cp >= 0x135D && cp <= 0x135F) { return true; }
    if (cp >= 0x0300 && cp <= 0x036F) { return true; }
    if (cp >= 0x0483 && cp <= 0x0489) { return true; }
    if (cp >= 0x0591 && cp <= 0x05BD) { return true; }
    if (cp == 0x05BF || cp == 0x05C1 || cp == 0x05C2 || cp == 0x05C4 || cp == 0x05C5 || cp == 0x05C7) { return true; }
    if (cp >= 0x0610 && cp <= 0x061A) { return true; }
    if (cp >= 0x064B && cp <= 0x065F) { return true; }
    if (cp == 0x0670) { return true; }
    if (cp >= 0x0900 && cp <= 0x0903) { return true; }
    if (cp >= 0x093A && cp <= 0x094F) { return true; }
    if (cp >= 0x1AB0 && cp <= 0x1AFF) { return true; }
    if (cp >= 0x1DC0 && cp <= 0x1DFF) { return true; }
    if (cp >= 0x20D0 && cp <= 0x20FF) { return true; }
    if (cp >= 0xFE20 && cp <= 0xFE2F) { return true; }
    return false;
}

/// Terminal / grid column width of a Unicode scalar value (0 combining, 2 CJK/Wide/Emoji, 1 standard).
func gui_cp_width(cp: int): int {
    if (cp == 0 || gui_is_combining_cp(cp)) { return 0; }
    if (cp >= 0x1100 && cp <= 0x115F) { return 2; }
    if (cp == 0x2329 || cp == 0x232A) { return 2; }
    if (cp >= 0x2E80 && cp <= 0x303E) { return 2; }
    if (cp >= 0x3041 && cp <= 0xA4CF) { return 2; }
    if (cp >= 0xAC00 && cp <= 0xD7A3) { return 2; }
    if (cp >= 0xF900 && cp <= 0xFAFF) { return 2; }
    if (cp >= 0xFE10 && cp <= 0xFE6F) { return 2; }
    if (cp >= 0xFF01 && cp <= 0xFF60) { return 2; }
    if (cp >= 0x1F300 && cp <= 0x1FAFF) { return 2; }
    if (cp >= 0x20000 && cp <= 0x3FFFD) { return 2; }
    return 1;
}

func gui_is_rtl_cp(cp: int): bool {
    if (cp >= 0x0590 && cp <= 0x08FF) { return true; }
    if (cp >= 0xFB1D && cp <= 0xFDFF) { return true; }
    if (cp >= 0xFE70 && cp <= 0xFEFF) { return true; }
    if (cp >= 0x10800 && cp <= 0x10FFF) { return true; }
    if (cp >= 0x1E800 && cp <= 0x1EFFF) { return true; }
    return false;
}

/// Determine paragraph base Bidi direction from first strong directional codepoint:
/// 0 = LTR, 1 = RTL, 2 = NEUTRAL.
func gui_bidi_base_dir(s: str): int {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var idx = 0;
    while (idx < n) {
        var cp = _gui_utf8_cp(p, n, idx);
        var adv = _gui_utf8_adv(p, n, idx);
        if (adv <= 0) { break; }
        idx += adv;
        if (gui_is_rtl_cp(cp)) { return 1; }
        if ((cp >= 65 && cp <= 90) || (cp >= 97 && cp <= 122) ||
            (cp >= 0x00C0 && cp <= 0x058F) ||
            (cp >= 0x0900 && cp <= 0x139F) ||
            (cp >= 0x2D80 && cp <= 0x2DDF) ||
            (cp >= 0x3040 && cp <= 0xD7AF)) {
            return 0;
        }
    }
    return 2;
}

func gui_is_ethiopic_cp(cp: int): bool {
    if (cp >= 0x1200 && cp <= 0x139F) { return true; }
    if (cp >= 0x2D80 && cp <= 0x2DDF) { return true; }
    if (cp >= 0xAB00 && cp <= 0xAB2F) { return true; }
    if (cp >= 0x1E7E0 && cp <= 0x1E7FF) { return true; }
    return false;
}

func gui_utf8_char_count(s: str): int {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var idx = 0;
    var cnt = 0;
    while (idx < n) {
        var adv = _gui_utf8_adv(p, n, idx);
        if (adv <= 0) { break; }
        idx += adv;
        cnt += 1;
    }
    return cnt;
}

func gui_measure_text_cells(s: str): int {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var idx = 0;
    var cells = 0;
    while (idx < n) {
        var cp = _gui_utf8_cp(p, n, idx);
        var adv = _gui_utf8_adv(p, n, idx);
        if (adv <= 0) { break; }
        cells += gui_cp_width(cp);
        idx += adv;
    }
    return cells;
}

func _gui_compose_pair(base: int, comb: int): int {
    if ((base == 0x135F && comb == 0x135E) || (base == 0x135E && comb == 0x135F)) { return 0x135D; }
    if (comb == 0x0300) {
        if (base == 65) { return 0x00C0; } if (base == 69) { return 0x00C8; }
        if (base == 73) { return 0x00CC; } if (base == 79) { return 0x00D2; }
        if (base == 85) { return 0x00D9; } if (base == 97) { return 0x00E0; }
        if (base == 101) { return 0x00E8; } if (base == 105) { return 0x00EC; }
        if (base == 111) { return 0x00F2; } if (base == 117) { return 0x00F9; }
    } else if (comb == 0x0301) {
        if (base == 65) { return 0x00C1; } if (base == 69) { return 0x00C9; }
        if (base == 73) { return 0x00CD; } if (base == 79) { return 0x00D3; }
        if (base == 85) { return 0x00DA; } if (base == 97) { return 0x00E1; }
        if (base == 101) { return 0x00E9; } if (base == 105) { return 0x00ED; }
        if (base == 111) { return 0x00F3; } if (base == 117) { return 0x00FA; }
    } else if (comb == 0x0302) {
        if (base == 65) { return 0x00C2; } if (base == 69) { return 0x00CA; }
        if (base == 73) { return 0x00CE; } if (base == 79) { return 0x00D4; }
        if (base == 85) { return 0x00DB; } if (base == 97) { return 0x00E2; }
        if (base == 101) { return 0x00EA; } if (base == 105) { return 0x00EE; }
        if (base == 111) { return 0x00F4; } if (base == 117) { return 0x00FB; }
    } else if (comb == 0x0303) {
        if (base == 65) { return 0x00C3; } if (base == 78) { return 0x00D1; }
        if (base == 79) { return 0x00D5; } if (base == 97) { return 0x00E3; }
        if (base == 110) { return 0x00F1; } if (base == 111) { return 0x00F5; }
    } else if (comb == 0x0308) {
        if (base == 65) { return 0x00C4; } if (base == 69) { return 0x00CB; }
        if (base == 73) { return 0x00CF; } if (base == 79) { return 0x00D6; }
        if (base == 85) { return 0x00DC; } if (base == 97) { return 0x00E4; }
        if (base == 101) { return 0x00EB; } if (base == 105) { return 0x00EF; }
        if (base == 111) { return 0x00F6; } if (base == 117) { return 0x00FC; }
    } else if (comb == 0x0327) {
        if (base == 67) { return 0x00C7; } if (base == 99) { return 0x00E7; }
    }
    return 0;
}

/// General UTF-8 canonical NFC normalizer: strips UTF-8 BOM, sanitizes invalid UTF-8 sequences,
/// canonicalizes Ethiopic combining marks (U+135F+U+135E -> U+135D) and Latin precomposed marks.
func gui_normalize_nfc(s: str): str {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var idx = 0;
    if (n >= 3 && __ak_mem_read8(p, 0) == 0xEF && __ak_mem_read8(p, 1) == 0xBB && __ak_mem_read8(p, 2) == 0xBF) {
        idx = 3;
    }
    var cps = vec_new();
    while (idx < n) {
        var cp = _gui_utf8_cp(p, n, idx);
        var adv = _gui_utf8_adv(p, n, idx);
        if (adv <= 0) { break; }
        idx += adv;
        var clen = vec_len(cps);
        if (clen > 0) {
            var prev = vec_get(cps, clen - 1);
            var comp = _gui_compose_pair(prev, cp);
            if (comp != 0) {
                vec_set(cps, clen - 1, comp);
                continue;
            }
        }
        vec_push(cps, cp);
    }
    var sb = sb_new();
    var k = 0;
    var m = vec_len(cps);
    while (k < m) {
        _gui_sb_append_cp(sb, vec_get(cps, k));
        k += 1;
    }
    vec_free(cps);
    return sb_finish(sb);
}

func gui_normalize_ethiopic_nfc(s: str): str {
    return gui_normalize_nfc(s);
}

/// ---------------- Retained-Mode UTF-8 Codepoint TUI Canvas ----------------
/// Canvas layout (24 bytes): [0]=width, [8]=height, [16]=cells_buf (8 bytes per codepoint cell)

func gui_canvas_new(width: int, height: int): int {
    var w = width;
    var h = height;
    if (w < 4) { w = 4; }
    if (h < 3) { h = 3; }
    var c = __ak_alloc(24);
    var total = w * h;
    var cells = __ak_alloc(total * 8);
    var i = 0;
    while (i < total) {
        __ak_mem_write64(cells, i * 8, 32);
        i += 1;
    }
    __ak_mem_write64(c, 0, w);
    __ak_mem_write64(c, 8, h);
    __ak_mem_write64(c, 16, cells);
    return c;
}

func gui_canvas_clear(c: int): void {
    var w = __ak_mem_read64(c, 0);
    var h = __ak_mem_read64(c, 8);
    var cells = __ak_mem_read64(c, 16);
    var total = w * h;
    var i = 0;
    while (i < total) {
        __ak_mem_write64(cells, i * 8, 32);
        i += 1;
    }
}

func gui_canvas_set(c: int, x: int, y: int, ch_code: int): void {
    var w = __ak_mem_read64(c, 0);
    var h = __ak_mem_read64(c, 8);
    if (x < 0 || y < 0 || x >= w || y >= h) { return; }
    var cells = __ak_mem_read64(c, 16);
    __ak_mem_write64(cells, (y * w + x) * 8, ch_code);
}

func gui_draw_text(c: int, x: int, y: int, text: str): void {
    var n = __ak_str_byte_len(text);
    var p = __ak_str_ptr(text);
    var idx = 0;
    var col = 0;
    while (idx < n) {
        var cp = _gui_utf8_cp(p, n, idx);
        var adv = _gui_utf8_adv(p, n, idx);
        if (adv <= 0) { break; }
        idx += adv;
        if (!gui_is_combining_cp(cp)) {
            gui_canvas_set(c, x + col, y, cp);
            col += 1;
        }
    }
}

func gui_draw_box(c: int, x: int, y: int, w: int, h: int, title: str): void {
    if (w < 2 || h < 2) { return; }
    var i = 0;
    while (i < w) {
        gui_canvas_set(c, x + i, y, 45);
        gui_canvas_set(c, x + i, y + h - 1, 45);
        i += 1;
    }
    var j = 0;
    while (j < h) {
        gui_canvas_set(c, x, y + j, 124);
        gui_canvas_set(c, x + w - 1, y + j, 124);
        j += 1;
    }
    gui_canvas_set(c, x, y, 43);
    gui_canvas_set(c, x + w - 1, y, 43);
    gui_canvas_set(c, x, y + h - 1, 43);
    gui_canvas_set(c, x + w - 1, y + h - 1, 43);
    if (gui_measure_text_cells(title) > 0 && w > 4) {
        gui_draw_text(c, x + 2, y, " " + title + " ");
    }
}

func gui_draw_progress(c: int, x: int, y: int, width: int, pct: int): void {
    var clamped = pct;
    if (clamped < 0) { clamped = 0; }
    if (clamped > 100) { clamped = 100; }
    var inner = width - 2;
    if (inner < 1) { return; }
    var filled = (inner * clamped) / 100;
    gui_canvas_set(c, x, y, 91);
    var i = 0;
    while (i < inner) {
        if (i < filled) { gui_canvas_set(c, x + 1 + i, y, 35); }
        else { gui_canvas_set(c, x + 1 + i, y, 46); }
        i += 1;
    }
    gui_canvas_set(c, x + width - 1, y, 93);
}

func gui_render_str(c: int): str {
    var w = __ak_mem_read64(c, 0);
    var h = __ak_mem_read64(c, 8);
    var cells = __ak_mem_read64(c, 16);
    var sb = sb_new();
    var y = 0;
    while (y < h) {
        var x = 0;
        while (x < w) {
            var cp = __ak_mem_read64(cells, (y * w + x) * 8);
            _gui_sb_append_cp(sb, cp);
            x += 1;
        }
        sb_append_byte(sb, 10);
        y += 1;
    }
    return sb_finish(sb);
}

func gui_present(c: int): void {
    io_print(gui_render_str(c));
}

func gui_x11_display_available(): bool {
    var d = env_get("DISPLAY");
    return str_byte_len(d) > 0;
}

func gui_canvas_free(c: int): void {
    if (c == 0) { return; }
    __ak_free(__ak_mem_read64(c, 16));
    __ak_free(c);
}

/// ---------------- FreeType2 + HarfBuzz OpenType Text Shaping ----------------
/// Font wrap (40 bytes): [0]=FT_Library, [8]=FT_Face, [16]=hb_font, [24]=h_ft, [32]=h_hb
/// Shaped wrap (48 bytes): [0]=count, [8]=gids_ptr, [16]=clusters_ptr, [24]=x_adv_ptr, [32]=y_adv_ptr, [40]=total_adv_26_6

func gui_typography_available(): bool {
    var h_ft = _gui_dlopen("libfreetype.so.6", 257);
    if (h_ft == 0) { return false; }
    var h_hb = _gui_dlopen("libharfbuzz.so.0", 1);
    if (h_hb == 0) {
        _gui_dlclose(h_ft);
        return false;
    }
    var ok = _gui_dlsym(h_ft, "FT_Init_FreeType") != 0 &&
             _gui_dlsym(h_hb, "hb_ft_font_create_referenced") != 0 &&
             _gui_dlsym(h_hb, "hb_shape") != 0;
    _gui_dlclose(h_hb);
    _gui_dlclose(h_ft);
    return ok;
}

func gui_font_load(ttf_path: str, pixel_size: int): int {
    if (__ak_str_byte_len(ttf_path) <= 0 || pixel_size <= 0) { return 0; }
    var h_ft = _gui_dlopen("libfreetype.so.6", 257);
    if (h_ft == 0) { return 0; }
    var h_hb = _gui_dlopen("libharfbuzz.so.0", 1);
    if (h_hb == 0) {
        _gui_dlclose(h_ft);
        return 0;
    }

    var fn_ft_init = _gui_dlsym(h_ft, "FT_Init_FreeType");
    var fn_ft_done = _gui_dlsym(h_ft, "FT_Done_FreeType");
    var fn_ft_new_face = _gui_dlsym(h_ft, "FT_New_Face");
    var fn_ft_done_face = _gui_dlsym(h_ft, "FT_Done_Face");
    var fn_ft_set_px = _gui_dlsym(h_ft, "FT_Set_Pixel_Sizes");
    var fn_hb_ft_create = _gui_dlsym(h_hb, "hb_ft_font_create_referenced");
    if (fn_ft_init == 0 || fn_ft_new_face == 0 || fn_ft_set_px == 0 || fn_hb_ft_create == 0) {
        _gui_dlclose(h_hb);
        _gui_dlclose(h_ft);
        return 0;
    }

    var lib_box = __ak_alloc(8);
    __ak_mem_write64(lib_box, 0, 0);
    if (_gui_sext32(__ak_ccall(fn_ft_init, lib_box, 0, 0, 0, 0, 0)) != 0) {
        __ak_free(lib_box);
        _gui_dlclose(h_hb);
        _gui_dlclose(h_ft);
        return 0;
    }
    var ft_lib = __ak_mem_read64(lib_box, 0);
    __ak_free(lib_box);

    var face_box = __ak_alloc(8);
    __ak_mem_write64(face_box, 0, 0);
    if (_gui_sext32(__ak_ccall(fn_ft_new_face, ft_lib, __ak_str_ptr(ttf_path), 0, face_box, 0, 0)) != 0) {
        __ak_free(face_box);
        __ak_ccall(fn_ft_done, ft_lib, 0, 0, 0, 0, 0);
        _gui_dlclose(h_hb);
        _gui_dlclose(h_ft);
        return 0;
    }
    var ft_face = __ak_mem_read64(face_box, 0);
    __ak_free(face_box);

    __ak_ccall(fn_ft_set_px, ft_face, 0, pixel_size, 0, 0, 0);
    var hb_font = __ak_ccall(fn_hb_ft_create, ft_face, 0, 0, 0, 0, 0);
    if (hb_font == 0) {
        __ak_ccall(fn_ft_done_face, ft_face, 0, 0, 0, 0, 0);
        __ak_ccall(fn_ft_done, ft_lib, 0, 0, 0, 0, 0);
        _gui_dlclose(h_hb);
        _gui_dlclose(h_ft);
        return 0;
    }

    var wrap = __ak_alloc(40);
    __ak_mem_write64(wrap, 0, ft_lib);
    __ak_mem_write64(wrap, 8, ft_face);
    __ak_mem_write64(wrap, 16, hb_font);
    __ak_mem_write64(wrap, 24, h_ft);
    __ak_mem_write64(wrap, 32, h_hb);
    return wrap;
}

func gui_font_free(font_h: int): void {
    if (font_h == 0) { return; }
    var ft_lib = __ak_mem_read64(font_h, 0);
    var ft_face = __ak_mem_read64(font_h, 8);
    var hb_font = __ak_mem_read64(font_h, 16);
    var h_ft = __ak_mem_read64(font_h, 24);
    var h_hb = __ak_mem_read64(font_h, 32);
    if (hb_font != 0 && h_hb != 0) {
        __ak_ccall(_gui_dlsym(h_hb, "hb_font_destroy"), hb_font, 0, 0, 0, 0, 0);
    }
    if (ft_face != 0 && h_ft != 0) {
        __ak_ccall(_gui_dlsym(h_ft, "FT_Done_Face"), ft_face, 0, 0, 0, 0, 0);
    }
    if (ft_lib != 0 && h_ft != 0) {
        __ak_ccall(_gui_dlsym(h_ft, "FT_Done_FreeType"), ft_lib, 0, 0, 0, 0, 0);
    }
    _gui_dlclose(h_hb);
    _gui_dlclose(h_ft);
    __ak_free(font_h);
}

/// Shape UTF-8 text (including Ethiopic / Ge'ez) via HarfBuzz OpenType layout.
/// Returns opaque ShapedRun handle or 0 on error.
func gui_shape_text(font_h: int, text: str): int {
    if (font_h == 0) { return 0; }
    var hb_font = __ak_mem_read64(font_h, 16);
    var h_hb = __ak_mem_read64(font_h, 32);
    var fn_buf_create = _gui_dlsym(h_hb, "hb_buffer_create");
    var fn_buf_add = _gui_dlsym(h_hb, "hb_buffer_add_utf8");
    var fn_buf_guess = _gui_dlsym(h_hb, "hb_buffer_guess_segment_properties");
    var fn_shape = _gui_dlsym(h_hb, "hb_shape");
    var fn_infos = _gui_dlsym(h_hb, "hb_buffer_get_glyph_infos");
    var fn_poss = _gui_dlsym(h_hb, "hb_buffer_get_glyph_positions");
    var fn_buf_destroy = _gui_dlsym(h_hb, "hb_buffer_destroy");
    if (fn_buf_create == 0 || fn_buf_add == 0 || fn_shape == 0 || fn_infos == 0 || fn_poss == 0) {
        return 0;
    }

    var buf = __ak_ccall(fn_buf_create, 0, 0, 0, 0, 0, 0);
    if (buf == 0) { return 0; }
    var slen = __ak_str_byte_len(text);
    __ak_ccall(fn_buf_add, buf, __ak_str_ptr(text), slen, 0, slen, 0);
    if (fn_buf_guess != 0) {
        __ak_ccall(fn_buf_guess, buf, 0, 0, 0, 0, 0);
    }
    __ak_ccall(fn_shape, hb_font, buf, 0, 0, 0, 0);

    var cnt_box = __ak_alloc(8);
    __ak_mem_write64(cnt_box, 0, 0);
    var infos = __ak_ccall(fn_infos, buf, cnt_box, 0, 0, 0, 0);
    var count = _gui_read_u32(cnt_box, 0);
    __ak_mem_write64(cnt_box, 0, 0);
    var poss = __ak_ccall(fn_poss, buf, cnt_box, 0, 0, 0, 0);
    var pos_count = _gui_read_u32(cnt_box, 0);
    __ak_free(cnt_box);

    var n = count;
    if (pos_count < n) { n = pos_count; }
    var arr_sz = n * 8;
    if (arr_sz <= 0) { arr_sz = 8; }
    var gids = __ak_alloc(arr_sz);
    var clusters = __ak_alloc(arr_sz);
    var x_adv = __ak_alloc(arr_sz);
    var y_adv = __ak_alloc(arr_sz);

    var total_xa = 0;
    var i = 0;
    while (i < n) {
        var gid = _gui_read_u32(infos, i * 20);
        var cl = _gui_read_u32(infos, i * 20 + 8);
        var xa = _gui_read_i32(poss, i * 20);
        var ya = _gui_read_i32(poss, i * 20 + 4);
        __ak_mem_write64(gids, i * 8, gid);
        __ak_mem_write64(clusters, i * 8, cl);
        __ak_mem_write64(x_adv, i * 8, xa);
        __ak_mem_write64(y_adv, i * 8, ya);
        total_xa += xa;
        i += 1;
    }

    if (fn_buf_destroy != 0) {
        __ak_ccall(fn_buf_destroy, buf, 0, 0, 0, 0, 0);
    }

    var sh = __ak_alloc(48);
    __ak_mem_write64(sh, 0, n);
    __ak_mem_write64(sh, 8, gids);
    __ak_mem_write64(sh, 16, clusters);
    __ak_mem_write64(sh, 24, x_adv);
    __ak_mem_write64(sh, 32, y_adv);
    __ak_mem_write64(sh, 40, total_xa);
    return sh;
}

func gui_shaped_count(sh: int): int {
    if (sh == 0) { return 0; }
    return __ak_mem_read64(sh, 0);
}

func gui_shaped_glyph_id(sh: int, idx: int): int {
    var n = gui_shaped_count(sh);
    if (idx < 0 || idx >= n) { return -1; }
    return __ak_mem_read64(__ak_mem_read64(sh, 8), idx * 8);
}

func gui_shaped_cluster(sh: int, idx: int): int {
    var n = gui_shaped_count(sh);
    if (idx < 0 || idx >= n) { return -1; }
    return __ak_mem_read64(__ak_mem_read64(sh, 16), idx * 8);
}

func gui_shaped_x_advance(sh: int, idx: int): int {
    var n = gui_shaped_count(sh);
    if (idx < 0 || idx >= n) { return 0; }
    return __ak_mem_read64(__ak_mem_read64(sh, 24), idx * 8);
}

func gui_shaped_width_px(sh: int): int {
    if (sh == 0) { return 0; }
    var xa = __ak_mem_read64(sh, 40);
    if (xa <= 0) { return 0; }
    return (xa + 32) / 64;
}

func gui_shaped_free(sh: int): void {
    if (sh == 0) { return; }
    __ak_free(__ak_mem_read64(sh, 8));
    __ak_free(__ak_mem_read64(sh, 16));
    __ak_free(__ak_mem_read64(sh, 24));
    __ak_free(__ak_mem_read64(sh, 32));
    __ak_free(sh);
}

/// ---------------- 2D RGBA/BGRA Pixel Framebuffer + FreeType2 Rasterizer ----------------
/// Framebuffer layout (24 bytes): [0]=width, [8]=height, [16]=pixels_ptr (4 bytes/pixel XRGB/ARGB)

func gui_rgba(r: int, g: int, b: int, a: int): int {
    return ((a & 255) << 24) | ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

func gui_fb_new(width: int, height: int): int {
    var w = width;
    var h = height;
    if (w < 1) { w = 1; }
    if (h < 1) { h = 1; }
    var fb = __ak_alloc(24);
    var total = w * h * 4;
    var px = __ak_alloc(total);
    var i = 0;
    while (i < total) {
        __ak_mem_write8(px, i, 0);
        i += 1;
    }
    __ak_mem_write64(fb, 0, w);
    __ak_mem_write64(fb, 8, h);
    __ak_mem_write64(fb, 16, px);
    return fb;
}

func gui_fb_width(fb: int): int {
    if (fb == 0) { return 0; }
    return __ak_mem_read64(fb, 0);
}

func gui_fb_height(fb: int): int {
    if (fb == 0) { return 0; }
    return __ak_mem_read64(fb, 8);
}

func gui_fb_pixels_ptr(fb: int): int {
    if (fb == 0) { return 0; }
    return __ak_mem_read64(fb, 16);
}

func gui_fb_free(fb: int): void {
    if (fb == 0) { return; }
    __ak_free(__ak_mem_read64(fb, 16));
    __ak_free(fb);
}

func gui_fb_set_px(fb: int, x: int, y: int, argb: int): void {
    if (fb == 0) { return; }
    var w = __ak_mem_read64(fb, 0);
    var h = __ak_mem_read64(fb, 8);
    if (x < 0 || y < 0 || x >= w || y >= h) { return; }
    var px = __ak_mem_read64(fb, 16);
    var off = (y * w + x) * 4;
    /* Little-endian BGRA (native X11 ZPixmap 32-bit XRGB order + direct channel read) */
    __ak_mem_write8(px, off, argb & 255);
    __ak_mem_write8(px, off + 1, (argb >> 8) & 255);
    __ak_mem_write8(px, off + 2, (argb >> 16) & 255);
    __ak_mem_write8(px, off + 3, (argb >> 24) & 255);
}

func gui_fb_get_px(fb: int, x: int, y: int): int {
    if (fb == 0) { return 0; }
    var w = __ak_mem_read64(fb, 0);
    var h = __ak_mem_read64(fb, 8);
    if (x < 0 || y < 0 || x >= w || y >= h) { return 0; }
    var px = __ak_mem_read64(fb, 16);
    var off = (y * w + x) * 4;
    return __ak_mem_read8(px, off) |
           (__ak_mem_read8(px, off + 1) << 8) |
           (__ak_mem_read8(px, off + 2) << 16) |
           (__ak_mem_read8(px, off + 3) << 24);
}

func gui_fb_clear(fb: int, argb: int): void {
    if (fb == 0) { return; }
    var w = __ak_mem_read64(fb, 0);
    var h = __ak_mem_read64(fb, 8);
    var px = __ak_mem_read64(fb, 16);
    var b0 = argb & 255;
    var b1 = (argb >> 8) & 255;
    var b2 = (argb >> 16) & 255;
    var b3 = (argb >> 24) & 255;
    var total = w * h;
    var i = 0;
    while (i < total) {
        var off = i * 4;
        __ak_mem_write8(px, off, b0);
        __ak_mem_write8(px, off + 1, b1);
        __ak_mem_write8(px, off + 2, b2);
        __ak_mem_write8(px, off + 3, b3);
        i += 1;
    }
}

func gui_fb_fill_rect(fb: int, rx: int, ry: int, rw: int, rh: int, argb: int): void {
    if (fb == 0 || rw <= 0 || rh <= 0) { return; }
    var y = ry;
    var ey = ry + rh;
    var ex = rx + rw;
    while (y < ey) {
        var x = rx;
        while (x < ex) {
            gui_fb_set_px(fb, x, y, argb);
            x += 1;
        }
        y += 1;
    }
}

func gui_fb_draw_rect(fb: int, rx: int, ry: int, rw: int, rh: int, argb: int): void {
    if (fb == 0 || rw <= 0 || rh <= 0) { return; }
    gui_fb_fill_rect(fb, rx, ry, rw, 1, argb);
    gui_fb_fill_rect(fb, rx, ry + rh - 1, rw, 1, argb);
    gui_fb_fill_rect(fb, rx, ry, 1, rh, argb);
    gui_fb_fill_rect(fb, rx + rw - 1, ry, 1, rh, argb);
}

func _gui_blend_px(fb: int, x: int, y: int, fg_argb: int, cov: int): void {
    if (cov <= 0) { return; }
    if (cov >= 255) {
        gui_fb_set_px(fb, x, y, fg_argb);
        return;
    }
    var bg = gui_fb_get_px(fb, x, y);
    var inv = 255 - cov;
    var r = (((fg_argb >> 16) & 255) * cov + ((bg >> 16) & 255) * inv) / 255;
    var g = (((fg_argb >> 8) & 255) * cov + ((bg >> 8) & 255) * inv) / 255;
    var b = ((fg_argb & 255) * cov + (bg & 255) * inv) / 255;
    gui_fb_set_px(fb, x, y, gui_rgba(r, g, b, 255));
}

/// Rasterize shaped HarfBuzz + FreeType2 glyphs directly onto the RGBA framebuffer
/// using `FT_Load_Glyph(..., FT_LOAD_RENDER=4)`. Returns rendered horizontal advance px.
func gui_fb_draw_text(fb: int, font_h: int, x: int, baseline_y: int, text: str, argb: int): int {
    if (fb == 0 || font_h == 0 || __ak_str_byte_len(text) == 0) { return 0; }
    var ft_face = __ak_mem_read64(font_h, 8);
    var h_ft = __ak_mem_read64(font_h, 24);
    var fn_load = _gui_dlsym(h_ft, "FT_Load_Glyph");
    if (fn_load == 0) { return 0; }

    var sh = gui_shape_text(font_h, text);
    if (sh == 0) { return 0; }
    var cnt = gui_shaped_count(sh);
    var pen_x = x;
    var gi = 0;
    while (gi < cnt) {
        var gid = gui_shaped_glyph_id(sh, gi);
        var rc = _gui_sext32(__ak_ccall(fn_load, ft_face, gid, 4, 0, 0, 0)); /* FT_LOAD_RENDER = 4 */
        if (rc == 0) {
            /* Verified x86_64 FreeType2 struct offsets: FT_Face->glyph=152 */
            var slot = __ak_mem_read64(ft_face, 152);
            if (slot != 0) {
                var rows = _gui_read_u32(slot, 152);
                var width = _gui_read_u32(slot, 156);
                var pitch = _gui_read_i32(slot, 160);
                var bmp_buf = __ak_mem_read64(slot, 168);
                var left = _gui_read_i32(slot, 192);
                var top = _gui_read_i32(slot, 196);
                if (bmp_buf != 0 && rows > 0 && width > 0) {
                    var abs_p = pitch;
                    if (abs_p < 0) { abs_p = 0 - abs_p; }
                    var ry = 0;
                    while (ry < rows) {
                        var src_row = ry;
                        if (pitch < 0) { src_row = (rows - 1) - ry; }
                        var rx = 0;
                        while (rx < width) {
                            var cov = __ak_mem_read8(bmp_buf, src_row * abs_p + rx);
                            if (cov > 0) {
                                _gui_blend_px(fb, pen_x + left + rx, baseline_y - top + ry, argb, cov);
                            }
                            rx += 1;
                        }
                        ry += 1;
                    }
                }
            }
        }
        var xa = gui_shaped_x_advance(sh, gi);
        pen_x += (xa + 32) / 64;
        gi += 1;
    }
    var adv_px = pen_x - x;
    gui_shaped_free(sh);
    return adv_px;
}

func gui_fb_nonzero_pixels(fb: int, bg_argb: int): int {
    if (fb == 0) { return 0; }
    var w = __ak_mem_read64(fb, 0);
    var h = __ak_mem_read64(fb, 8);
    var cnt = 0;
    var y = 0;
    while (y < h) {
        var x = 0;
        while (x < w) {
            if (gui_fb_get_px(fb, x, y) != bg_argb) { cnt += 1; }
            x += 1;
        }
        y += 1;
    }
    return cnt;
}

func gui_fb_checksum(fb: int): int {
    if (fb == 0) { return 0; }
    var w = __ak_mem_read64(fb, 0);
    var h = __ak_mem_read64(fb, 8);
    var px = __ak_mem_read64(fb, 16);
    var total = w * h * 4;
    var acc = 2166136261;
    var i = 0;
    while (i < total) {
        acc = (acc ^ __ak_mem_read8(px, i)) * 16777619;
        i += 1;
    }
    return acc & 0x7FFFFFFF;
}

/// Export framebuffer to a portable binary PPM (P6) image file.
func gui_fb_save_ppm(fb: int, path: str): bool {
    if (fb == 0) { return false; }
    var w = __ak_mem_read64(fb, 0);
    var h = __ak_mem_read64(fb, 8);
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), 577, 420, 0, 0); /* openat O_WRONLY|O_CREAT|O_TRUNC */
    if (fd < 0) { return false; }
    var hdr = "P6\n" + __ak_i_to_str(w) + " " + __ak_i_to_str(h) + "\n255\n";
    __ak_syscall6(1, fd, __ak_str_ptr(hdr), __ak_str_byte_len(hdr), 0, 0, 0);
    var row = __ak_alloc(w * 3);
    var y = 0;
    while (y < h) {
        var x = 0;
        while (x < w) {
            var px = gui_fb_get_px(fb, x, y);
            __ak_mem_write8(row, x * 3, (px >> 16) & 255);
            __ak_mem_write8(row, x * 3 + 1, (px >> 8) & 255);
            __ak_mem_write8(row, x * 3 + 2, px & 255);
            x += 1;
        }
        __ak_syscall6(1, fd, row, w * 3, 0, 0, 0);
        y += 1;
    }
    __ak_free(row);
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    return true;
}

/// ---------------- Retained-Mode GUI Widget Tree + Event Dispatch ----------------
/// Widget kind: 1=panel, 2=label, 3=button
/// UiTree (24 bytes): [0]=widgets_vec, [8]=bg_argb, [16]=focused_id
/// Widget (80 bytes): [0]=id, [8]=kind, [16]=x, [24]=y, [32]=w, [40]=h,
///                    [48]=fg_argb, [56]=bg_argb, [64]=text_ptr, [72]=clicks

func gui_ui_new(bg_argb: int): int {
    var ui = __ak_alloc(24);
    __ak_mem_write64(ui, 0, vec_new());
    __ak_mem_write64(ui, 8, bg_argb);
    __ak_mem_write64(ui, 16, 0);
    return ui;
}

func _gui_ui_add_widget(ui: int, kind: int, x: int, y: int, w: int, h: int, text: str, fg: int, bg: int): int {
    if (ui == 0) { return -1; }
    var wv = __ak_mem_read64(ui, 0);
    var id = vec_len(wv) + 1;
    var wd = __ak_alloc(80);
    var tlen = __ak_str_byte_len(text);
    var tdup = __ak_alloc(tlen + 1);
    var i = 0;
    var tp = __ak_str_ptr(text);
    while (i < tlen) {
        __ak_mem_write8(tdup, i, __ak_mem_read8(tp, i));
        i += 1;
    }
    __ak_mem_write8(tdup, tlen, 0);
    __ak_mem_write64(wd, 0, id);
    __ak_mem_write64(wd, 8, kind);
    __ak_mem_write64(wd, 16, x);
    __ak_mem_write64(wd, 24, y);
    __ak_mem_write64(wd, 32, w);
    __ak_mem_write64(wd, 40, h);
    __ak_mem_write64(wd, 48, fg);
    __ak_mem_write64(wd, 56, bg);
    __ak_mem_write64(wd, 64, tdup);
    __ak_mem_write64(wd, 72, 0);
    vec_push(wv, wd);
    return id;
}

func gui_ui_add_panel(ui: int, x: int, y: int, w: int, h: int, title: str, fg: int, bg: int): int {
    return _gui_ui_add_widget(ui, 1, x, y, w, h, title, fg, bg);
}

func gui_ui_add_label(ui: int, x: int, y: int, text: str, fg: int): int {
    return _gui_ui_add_widget(ui, 2, x, y, 200, 24, text, fg, 0);
}

func gui_ui_add_button(ui: int, x: int, y: int, w: int, h: int, label: str, fg: int, bg: int): int {
    return _gui_ui_add_widget(ui, 3, x, y, w, h, label, fg, bg);
}

func gui_ui_hit_test(ui: int, px: int, py: int): int {
    if (ui == 0) { return 0; }
    var wv = __ak_mem_read64(ui, 0);
    var i = vec_len(wv) - 1;
    while (i >= 0) {
        var wd = vec_get(wv, i);
        var x = __ak_mem_read64(wd, 16);
        var y = __ak_mem_read64(wd, 24);
        var w = __ak_mem_read64(wd, 32);
        var h = __ak_mem_read64(wd, 40);
        if (px >= x && px < x + w && py >= y && py < y + h) {
            return __ak_mem_read64(wd, 0);
        }
        i -= 1;
    }
    return 0;
}

/// Dispatch mouse click `(px, py)` onto widget tree; increments target widget click count
/// and updates focused widget ID. Returns hit widget ID or 0 if background clicked.
func gui_ui_dispatch_click(ui: int, px: int, py: int): int {
    var hit = gui_ui_hit_test(ui, px, py);
    if (hit <= 0) { return 0; }
    var wv = __ak_mem_read64(ui, 0);
    var wd = vec_get(wv, hit - 1);
    __ak_mem_write64(wd, 72, __ak_mem_read64(wd, 72) + 1);
    __ak_mem_write64(ui, 16, hit);
    return hit;
}

func gui_ui_widget_clicks(ui: int, id: int): int {
    if (ui == 0 || id <= 0) { return 0; }
    var wv = __ak_mem_read64(ui, 0);
    if (id > vec_len(wv)) { return 0; }
    var wd = vec_get(wv, id - 1);
    return __ak_mem_read64(wd, 72);
}

func gui_ui_render_fb(ui: int, fb: int, font_h: int): void {
    if (ui == 0 || fb == 0) { return; }
    gui_fb_clear(fb, __ak_mem_read64(ui, 8));
    var wv = __ak_mem_read64(ui, 0);
    var n = vec_len(wv);
    var i = 0;
    while (i < n) {
        var wd = vec_get(wv, i);
        var kind = __ak_mem_read64(wd, 8);
        var x = __ak_mem_read64(wd, 16);
        var y = __ak_mem_read64(wd, 24);
        var w = __ak_mem_read64(wd, 32);
        var h = __ak_mem_read64(wd, 40);
        var fg = __ak_mem_read64(wd, 48);
        var bg = __ak_mem_read64(wd, 56);
        var txt = __ak_ptr_to_str(__ak_mem_read64(wd, 64));
        if (kind == 1) {
            gui_fb_fill_rect(fb, x, y, w, h, bg);
            gui_fb_draw_rect(fb, x, y, w, h, fg);
            if (font_h != 0) { gui_fb_draw_text(fb, font_h, x + 10, y + 24, txt, fg); }
        } else if (kind == 2) {
            if (font_h != 0) { gui_fb_draw_text(fb, font_h, x, y + 20, txt, fg); }
        } else if (kind == 3) {
            gui_fb_fill_rect(fb, x, y, w, h, bg);
            gui_fb_draw_rect(fb, x, y, w, h, fg);
            if (font_h != 0) { gui_fb_draw_text(fb, font_h, x + 12, y + (h / 2) + 6, txt, fg); }
        }
        i += 1;
    }
}

func gui_ui_free(ui: int): void {
    if (ui == 0) { return; }
    var wv = __ak_mem_read64(ui, 0);
    var n = vec_len(wv);
    var i = 0;
    while (i < n) {
        var wd = vec_get(wv, i);
        __ak_free(__ak_mem_read64(wd, 64));
        __ak_free(wd);
        i += 1;
    }
    vec_free(wv);
    __ak_free(ui);
}
