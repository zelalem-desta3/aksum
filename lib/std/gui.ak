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
    if (cp >= 0x1AB0 && cp <= 0x1AFF) { return true; }
    if (cp >= 0x1DC0 && cp <= 0x1DFF) { return true; }
    if (cp >= 0xFE20 && cp <= 0xFE2F) { return true; }
    return false;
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
        if (!gui_is_combining_cp(cp)) {
            cells += 1;
        }
        idx += adv;
    }
    return cells;
}

/// Normalize UTF-8 text: strip BOM, canonicalize Ethiopic combining gemination/vowel marks
/// (e.g. U+135F + U+135E or U+135E + U+135F -> U+135D), and validate UTF-8 codepoints.
func gui_normalize_ethiopic_nfc(s: str): str {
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
            if ((prev == 0x135F && cp == 0x135E) || (prev == 0x135E && cp == 0x135F)) {
                vec_set(cps, clen - 1, 0x135D);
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
