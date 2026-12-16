// AKSUM OS Framebuffer GUI Window Compositor, Terminal & Built-in Shell

import "../drivers/fb.ak";
import "../mm/pmm.ak";
import "../fs/vfs.ak";

pub const MAX_WINDOWS: u64 = 8;

@repr(C)
pub struct GuiWindow {
    pub id: u32,
    pub visible: u32,
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
    pub z_order: u32,
    pub title_bar_color: u32,
    pub body_color: u32,
    pub border_color: u32,
    pub title: [u8; 24],
}

@repr(C)
pub struct DesktopState {
    pub windows: [GuiWindow; 8],
    pub window_count: u32,
    pub focused_id: u32,
    pub wallpaper_color: u32,
    pub taskbar_color: u32,
    pub shell_cmd_count: u64,
}

func copy_cstr_fixed(dst: *mut u8, src: str, cap: u64) -> void {
    let s = src as *u8;
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap {
            let ch = volatile_read8((s as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, ch);
            if ch == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + i) as *u8, 0);
    }
}

func cstr_eq_str(buf: *u8, lit: str) -> bool {
    let p = lit as *u8;
    var i: u64 = 0;
    unsafe {
        while true {
            let a = volatile_read8((buf as u64 + i) as *u8);
            let b = volatile_read8((p as u64 + i) as *u8);
            if a != b { return false; }
            if a == 0 { return true; }
            i += 1;
        }
    }
    return false;
}

pub func desktop_init(d: *mut DesktopState) -> void {
    if d == null { return; }
    unsafe {
        (*d).window_count = 0;
        (*d).focused_id = 0;
        (*d).wallpaper_color = 0x000F172A;
        (*d).taskbar_color = 0x001E293B;
        (*d).shell_cmd_count = 0;
        var i: u64 = 0;
        while i < MAX_WINDOWS {
            (*d).windows[i].id = 0;
            (*d).windows[i].visible = 0;
            i += 1;
        }
    }
}

pub func desktop_create_window(
    d: *mut DesktopState,
    x: u32,
    y: u32,
    w: u32,
    h: u32,
    title: str,
    title_color: u32,
    body_color: u32
) -> u32 {
    if d == null { return 0; }
    unsafe {
        if (*d).window_count >= (MAX_WINDOWS as u32) { return 0; }
        let idx = (*d).window_count as u64;
        let id = (*d).window_count + 1;
        (*d).windows[idx].id = id;
        (*d).windows[idx].visible = 1;
        (*d).windows[idx].x = x;
        (*d).windows[idx].y = y;
        (*d).windows[idx].w = w;
        (*d).windows[idx].h = h;
        (*d).windows[idx].z_order = id;
        (*d).windows[idx].title_bar_color = title_color;
        (*d).windows[idx].body_color = body_color;
        (*d).windows[idx].border_color = 0x0038BDF8;
        copy_cstr_fixed(((d as u64) + idx * 64 + 40) as *mut u8, title, 24);
        (*d).window_count += 1;
        (*d).focused_id = id;
        return id;
    }
}

pub func desktop_render(d: *DesktopState, fb: *Framebuffer) -> void {
    if d == null || fb == null { return; }
    unsafe {
        fb_clear(fb, (*d).wallpaper_color);
        // Render windows in Z-order
        var z: u32 = 1;
        while z <= (*d).window_count {
            var i: u64 = 0;
            while i < ((*d).window_count as u64) {
                if (*d).windows[i].visible != 0 && (*d).windows[i].z_order == z {
                    let wx = (*d).windows[i].x;
                    let wy = (*d).windows[i].y;
                    let ww = (*d).windows[i].w;
                    let wh = (*d).windows[i].h;
                    fb_fill_rect(fb, wx, wy, ww, wh, (*d).windows[i].body_color);
                    var th: u32 = wh;
                    if th > 24 { th = 24; }
                    fb_fill_rect(fb, wx, wy, ww, th, (*d).windows[i].title_bar_color);
                    fb_draw_rect_outline(fb, wx, wy, ww, wh, (*d).windows[i].border_color);
                }
                i += 1;
            }
            z += 1;
        }
        // Bottom taskbar
        if (*fb).height >= 32 {
            fb_fill_rect(fb, 0, (*fb).height - 32, (*fb).width, 32, (*d).taskbar_color);
        }
    }
}

// Built-in OS shell command evaluator returning status code (0=ok, 1=unknown)
pub func os_shell_eval(
    d: *mut DesktopState,
    cmd_cstr: *u8,
    pmm: *PmmState,
    vfs: *VfsState,
    out_buf: *mut u8,
    out_cap: u64
) -> i32 {
    if d == null || cmd_cstr == null || out_buf == null || out_cap < 16 { return 1; }
    unsafe {
        (*d).shell_cmd_count += 1;
        if cstr_eq_str(cmd_cstr, "uname") {
            copy_cstr_fixed(out_buf, "AKSUM OS 0.1.0 x86_64", out_cap);
            return 0;
        }
        if cstr_eq_str(cmd_cstr, "help") {
            copy_cstr_fixed(out_buf, "help uname mem ls net", out_cap);
            return 0;
        }
        if cstr_eq_str(cmd_cstr, "mem") {
            if pmm != null && pmm_free_pages(pmm) > 0 {
                copy_cstr_fixed(out_buf, "PMM READY", out_cap);
            } else {
                copy_cstr_fixed(out_buf, "PMM EMPTY", out_cap);
            }
            return 0;
        }
        if cstr_eq_str(cmd_cstr, "ls") {
            if vfs != null && (*vfs).node_count > 0 {
                copy_cstr_fixed(out_buf, "/kernel /sys /dev", out_cap);
            } else {
                copy_cstr_fixed(out_buf, "/", out_cap);
            }
            return 0;
        }
        copy_cstr_fixed(out_buf, "UNKNOWN CMD", out_cap);
    }
    return 1;
}
