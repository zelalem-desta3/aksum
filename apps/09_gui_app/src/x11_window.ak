/// Native X11 desktop window variant compiled & linked dynamically with `-lX11`.
import "std/io";
import "std/gui";

extern "C" {
    func XOpenDisplay(display_name: *u8): *u8;
    func XDefaultScreen(display: *u8): i32;
    func XRootWindow(display: *u8, screen: i32): u64;
    func XBlackPixel(display: *u8, screen: i32): u64;
    func XWhitePixel(display: *u8, screen: i32): u64;
    func XCreateSimpleWindow(display: *u8, parent: u64, x: i32, y: i32,
                             w: u32, h: u32, bw: u32, border: u64, bg: u64): u64;
    func XStoreName(display: *u8, win: u64, title: *u8): i32;
    func XMapWindow(display: *u8, win: u64): i32;
    func XFlush(display: *u8): i32;
    func XCloseDisplay(display: *u8): i32;
}

func main(): int {
    if (!gui_x11_display_available()) {
        var cv = gui_canvas_new(36, 7);
        gui_draw_box(cv, 0, 0, 36, 7, "AKSUM X11 Headless Fallback");
        gui_draw_text(cv, 2, 2, "DISPLAY not set; TUI active");
        gui_draw_progress(cv, 2, 4, 32, 100);
        gui_present(cv);
        gui_canvas_free(cv);
        return 0;
    }
    unsafe {
        var dpy = XOpenDisplay(0 as *u8);
        if ((dpy as i64) == 0) {
            io_println("XOpenDisplay returned null");
            return 1;
        }
        var scr = XDefaultScreen(dpy);
        var root = XRootWindow(dpy, scr);
        var win = XCreateSimpleWindow(dpy, root, 40, 40, 640 as u32, 400 as u32, 2 as u32,
                                      XBlackPixel(dpy, scr), XWhitePixel(dpy, scr));
        XStoreName(dpy, win, "AKSUM 2.0 Native X11" as *u8);
        XMapWindow(dpy, win);
        XFlush(dpy);
        XCloseDisplay(dpy);
    }
    return 0;
}
