/// AKSUM Standard Library: gui
/// Retained-mode Terminal UI (TUI) framebuffer, widgets, layout, and ANSI renderer.
/// For native X11 desktop windows, combine with `extern "C"` libX11 bindings (`-lX11`).

import "std/core";
import "std/io";
import "std/str";
import "std/collections";

/// Canvas layout (24 bytes): [0]=width, [8]=height, [16]=cells_buf (1 byte per cell)
func gui_canvas_new(width: int, height: int): int {
    var w = width;
    var h = height;
    if (w < 4) { w = 4; }
    if (h < 3) { h = 3; }
    var c = __ak_alloc(24);
    var cells = __ak_alloc(w * h);
    var i = 0;
    while (i < w * h) {
        __ak_mem_write8(cells, i, 32);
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
    var i = 0;
    while (i < w * h) {
        __ak_mem_write8(cells, i, 32);
        i += 1;
    }
}

func gui_canvas_set(c: int, x: int, y: int, ch_code: int): void {
    var w = __ak_mem_read64(c, 0);
    var h = __ak_mem_read64(c, 8);
    if (x < 0 || y < 0 || x >= w || y >= h) { return; }
    var cells = __ak_mem_read64(c, 16);
    __ak_mem_write8(cells, y * w + x, ch_code & 255);
}

func gui_draw_text(c: int, x: int, y: int, text: str): void {
    var n = __ak_str_byte_len(text);
    var p = __ak_str_ptr(text);
    var i = 0;
    while (i < n) {
        gui_canvas_set(c, x + i, y, __ak_mem_read8(p, i));
        i += 1;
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
    if (str_byte_len(title) > 0 && w > 4) {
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
            sb_append_byte(sb, __ak_mem_read8(cells, y * w + x));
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
