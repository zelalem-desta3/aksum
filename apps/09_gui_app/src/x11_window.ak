/// Native X11 desktop window + retained-mode pixel UI renderer linked dynamically with `-lX11`.
import "std/io";
import "std/fs";
import "std/gui";

extern "C" {
    func XOpenDisplay(display_name: *u8): *u8;
    func XDefaultScreen(display: *u8): i32;
    func XDefaultVisual(display: *u8, screen: i32): *u8;
    func XDefaultDepth(display: *u8, screen: i32): i32;
    func XRootWindow(display: *u8, screen: i32): u64;
    func XBlackPixel(display: *u8, screen: i32): u64;
    func XWhitePixel(display: *u8, screen: i32): u64;
    func XCreateSimpleWindow(display: *u8, parent: u64, x: i32, y: i32,
                             w: u32, h: u32, bw: u32, border: u64, bg: u64): u64;
    func XCreateGC(display: *u8, d: u64, valuemask: u64, values: *u8): *u8;
    func XFreeGC(display: *u8, gc: *u8): i32;
    func XCreateImage(display: *u8, visual: *u8, depth: u32, format: i32,
                      offset: i32, data: *u8, width: u32, height: u32,
                      bitmap_pad: i32, bytes_per_line: i32): *u8;
    func XPutImage(display: *u8, d: u64, gc: *u8, image: *u8,
                   src_x: i32, src_y: i32, dst_x: i32, dst_y: i32,
                   w: u32, h: u32): i32;
    func XFree(data: *u8): i32;
    func XStoreName(display: *u8, win: u64, title: *u8): i32;
    func XMapWindow(display: *u8, win: u64): i32;
    func XFlush(display: *u8): i32;
    func XCloseDisplay(display: *u8): i32;
}

func build_demo_scene(w: int, h: int): int {
    var bg = gui_rgba(18, 22, 32, 255);
    var panel_bg = gui_rgba(30, 38, 56, 255);
    var fg = gui_rgba(235, 242, 255, 255);
    var accent = gui_rgba(64, 156, 255, 255);

    var ui = gui_ui_new(bg);
    gui_ui_add_panel(ui, 16, 16, w - 32, h - 32, "አክሱም 2.3 GUI", fg, panel_bg);
    gui_ui_add_label(ui, 36, 68, "ሰላም ዓለም — Native Framebuffer", fg);
    gui_ui_add_button(ui, 36, 120, 180, 44, "ቀጥል / Run", fg, accent);

    var fb = gui_fb_new(w, h);
    var fh = 0;
    var noto = "/usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf";
    if (fs_exists(noto) && gui_typography_available()) {
        fh = gui_font_load(noto, 22);
    }
    gui_ui_render_fb(ui, fb, fh);
    if (fh != 0) { gui_font_free(fh); }
    gui_ui_free(ui);
    return fb;
}

func main(): int {
    var fb = build_demo_scene(480, 240);
    if (!gui_x11_display_available()) {
        var cv = gui_canvas_new(40, 7);
        gui_draw_box(cv, 0, 0, 40, 7, "AKSUM X11 Headless Fallback");
        gui_draw_text(cv, 2, 2, "DISPLAY unset; ARGB32 FB ready");
        gui_draw_progress(cv, 2, 4, 36, 100);
        gui_present(cv);
        gui_canvas_free(cv);
        gui_fb_free(fb);
        return 0;
    }
    unsafe {
        var dpy = XOpenDisplay(0 as *u8);
        if ((dpy as i64) == 0) {
            gui_fb_free(fb);
            io_println("XOpenDisplay returned null");
            return 1;
        }
        var scr = XDefaultScreen(dpy);
        var vis = XDefaultVisual(dpy, scr);
        var depth = XDefaultDepth(dpy, scr);
        var root = XRootWindow(dpy, scr);
        var win = XCreateSimpleWindow(dpy, root, 40, 40, 480 as u32, 240 as u32, 2 as u32,
                                      XBlackPixel(dpy, scr), XWhitePixel(dpy, scr));
        XStoreName(dpy, win, "AKSUM 2.3 Native X11" as *u8);
        XMapWindow(dpy, win);
        var gc = XCreateGC(dpy, win, 0 as u64, 0 as *u8);
        var px_ptr = gui_fb_pixels_ptr(fb);
        var img = XCreateImage(dpy, vis, depth as u32, 2 as i32, 0 as i32,
                               px_ptr as *u8, 480 as u32, 240 as u32, 32 as i32, 480 * 4);
        if ((img as i64) != 0) {
            XPutImage(dpy, win, gc, img, 0 as i32, 0 as i32, 0 as i32, 0 as i32, 480 as u32, 240 as u32);
            XFree(img);
        }
        XFreeGC(dpy, gc);
        XFlush(dpy);
        XCloseDisplay(dpy);
    }
    gui_fb_free(fb);
    return 0;
}
