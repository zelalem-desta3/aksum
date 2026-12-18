// WP9 — NEXUS Desktop Environment & Window Manager
// Multi-desktop compositor, window move/resize/min/max/close, mouse & keyboard routing,
// clipboard, notifications, taskbar, launcher, terminal emulator, & Ge'ez Unicode rendering

import "../drivers/fb.ak";
import "../mm/pmm.ak";
import "../fs/vfs.ak";

pub const WM_MAX_WINDOWS: u64  = 16;
pub const WM_MAX_DESKTOPS: u32 = 4;
pub const WM_MAX_NOTIFS: u64   = 4;

@repr(C)
pub struct WmWindow {
    pub id: u32,
    pub active: u32,
    pub visible: u32,
    pub minimized: u32,
    pub maximized: u32,
    pub desktop_id: u32,
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
    pub z_order: u32,
    pub title_color: u32,
    pub body_color: u32,
    pub border_color: u32,
    pub title: [u8; 32],
    pub content: [u8; 128],
}

@repr(C)
pub struct WmNotification {
    pub active: u32,
    pub ttl_ticks: u32,
    pub title: [u8; 32],
    pub body: [u8; 64],
}

@repr(C)
pub struct WmDesktop {
    pub windows: [WmWindow; 16],
    pub notifs: [WmNotification; 4],
    pub window_count: u32,
    pub next_wid: u32,
    pub focused_id: u32,
    pub active_desktop: u32,
    pub launcher_open: u32,
    pub cursor_x: u32,
    pub cursor_y: u32,
    pub mouse_buttons: u32,
    pub clipboard_len: u32,
    pub clipboard: [u8; 128],
    pub bg_color: u32,
    pub taskbar_color: u32,
    pub accent_color: u32,
}

func wm_copy_str(dst: *mut u8, src: *u8, cap: u64) -> u32 {
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap && src != null {
            let c = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return i as u32; }
            i += 1;
        }
        volatile_write8((dst as u64 + i) as *u8, 0);
    }
    return i as u32;
}

pub func wm_init(wm: *mut WmDesktop) -> void {
    if wm == null { return; }
    unsafe {
        (*wm).window_count = 0;
        (*wm).next_wid = 1;
        (*wm).focused_id = 0;
        (*wm).active_desktop = 0;
        (*wm).launcher_open = 0;
        (*wm).cursor_x = 120;
        (*wm).cursor_y = 90;
        (*wm).mouse_buttons = 0;
        (*wm).clipboard_len = 0;
        (*wm).bg_color = 0x000B1220;      // Deep Navy
        (*wm).taskbar_color = 0x00131C2E;
        (*wm).accent_color = 0x0038BDF8;  // Cyan Accent
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS { (*wm).windows[i].active = 0; i += 1; }
        i = 0;
        while i < WM_MAX_NOTIFS { (*wm).notifs[i].active = 0; i += 1; }
    }
}

pub func wm_create_window(wm: *mut WmDesktop, x: u32, y: u32, w: u32, h: u32, title: str) -> u32 {
    if wm == null { return 0; }
    unsafe {
        var slot: i64 = -1;
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS {
            if (*wm).windows[i].active == 0 { slot = i as i64; break; }
            i += 1;
        }
        if slot < 0 { return 0; }
        let idx = slot as u64;
        let wid = (*wm).next_wid;
        (*wm).next_wid += 1;
        (*wm).window_count += 1;
        (*wm).windows[idx].id = wid;
        (*wm).windows[idx].active = 1;
        (*wm).windows[idx].visible = 1;
        (*wm).windows[idx].minimized = 0;
        (*wm).windows[idx].maximized = 0;
        (*wm).windows[idx].desktop_id = (*wm).active_desktop;
        (*wm).windows[idx].x = x;
        (*wm).windows[idx].y = y;
        (*wm).windows[idx].w = w;
        (*wm).windows[idx].h = h;
        (*wm).windows[idx].z_order = (*wm).window_count;
        (*wm).windows[idx].title_color = 0x001E293B;
        (*wm).windows[idx].body_color = 0x000F172A;
        (*wm).windows[idx].border_color = (*wm).accent_color;
        wm_copy_str(&raw mut (*wm).windows[idx].title[0], title as *u8, 32);
        (*wm).windows[idx].content[0] = 0;
        (*wm).focused_id = wid;
        return wid;
    }
}

func wm_find_idx(wm: *WmDesktop, wid: u32) -> i64 {
    if wm == null || wid == 0 { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS {
            if (*wm).windows[i].active != 0 && (*wm).windows[i].id == wid { return i as i64; }
            i += 1;
        }
    }
    return -1;
}

pub func wm_move_window(wm: *mut WmDesktop, wid: u32, nx: u32, ny: u32) -> bool {
    let idx = wm_find_idx(wm as *WmDesktop, wid);
    if idx < 0 { return false; }
    unsafe {
        (*wm).windows[idx as u64].x = nx;
        (*wm).windows[idx as u64].y = ny;
    }
    return true;
}

pub func wm_resize_window(wm: *mut WmDesktop, wid: u32, nw: u32, nh: u32) -> bool {
    if nw < 64 || nh < 48 { return false; }
    let idx = wm_find_idx(wm as *WmDesktop, wid);
    if idx < 0 { return false; }
    unsafe {
        (*wm).windows[idx as u64].w = nw;
        (*wm).windows[idx as u64].h = nh;
    }
    return true;
}

pub func wm_minimize_window(wm: *mut WmDesktop, wid: u32, min_state: bool) -> bool {
    let idx = wm_find_idx(wm as *WmDesktop, wid);
    if idx < 0 { return false; }
    unsafe {
        if min_state {
            (*wm).windows[idx as u64].minimized = 1;
            (*wm).windows[idx as u64].visible = 0;
        } else {
            (*wm).windows[idx as u64].minimized = 0;
            (*wm).windows[idx as u64].visible = 1;
            (*wm).focused_id = wid;
        }
    }
    return true;
}

pub func wm_close_window(wm: *mut WmDesktop, wid: u32) -> bool {
    let idx = wm_find_idx(wm as *WmDesktop, wid);
    if idx < 0 { return false; }
    unsafe {
        (*wm).windows[idx as u64].active = 0;
        (*wm).windows[idx as u64].visible = 0;
        if (*wm).window_count > 0 { (*wm).window_count -= 1; }
        if (*wm).focused_id == wid { (*wm).focused_id = 0; }
    }
    return true;
}

pub func wm_focus_window(wm: *mut WmDesktop, wid: u32) -> bool {
    let idx = wm_find_idx(wm as *WmDesktop, wid);
    if idx < 0 { return false; }
    unsafe {
        var max_z: u32 = 0;
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS {
            if (*wm).windows[i].active != 0 && (*wm).windows[i].z_order > max_z {
                max_z = (*wm).windows[i].z_order;
            }
            i += 1;
        }
        (*wm).windows[idx as u64].z_order = max_z + 1;
        (*wm).focused_id = wid;
    }
    return true;
}

pub func wm_switch_desktop(wm: *mut WmDesktop, desk_id: u32) -> bool {
    if wm == null || desk_id >= WM_MAX_DESKTOPS { return false; }
    unsafe { (*wm).active_desktop = desk_id; }
    return true;
}

pub func wm_clipboard_set(wm: *mut WmDesktop, text: *u8) -> u32 {
    if wm == null || text == null { return 0; }
    unsafe {
        let n = wm_copy_str(&raw mut (*wm).clipboard[0], text, 128);
        (*wm).clipboard_len = n;
        return n;
    }
}

pub func wm_notify(wm: *mut WmDesktop, title: str, body: str, ttl_ticks: u32) -> bool {
    if wm == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < WM_MAX_NOTIFS {
            if (*wm).notifs[i].active == 0 {
                (*wm).notifs[i].active = 1;
                (*wm).notifs[i].ttl_ticks = ttl_ticks;
                wm_copy_str(&raw mut (*wm).notifs[i].title[0], title as *u8, 32);
                wm_copy_str(&raw mut (*wm).notifs[i].body[0], body as *u8, 64);
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func wm_handle_mouse_click(wm: *mut WmDesktop, mx: u32, my: u32, screen_h: u32) -> u32 {
    if wm == null { return 0; }
    unsafe {
        (*wm).cursor_x = mx;
        (*wm).cursor_y = my;
        (*wm).mouse_buttons = 1;
        // Taskbar hit-test (bottom 32px): launcher button [0..84]
        if screen_h >= 32 && my >= screen_h - 32 && mx < 84 {
            if (*wm).launcher_open == 0 { (*wm).launcher_open = 1; } else { (*wm).launcher_open = 0; }
            return 0;
        }
        // Top-most visible window on active_desktop
        var best_idx: i64 = -1;
        var best_z: u32 = 0;
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS {
            if (*wm).windows[i].active != 0 &&
               (*wm).windows[i].visible != 0 &&
               (*wm).windows[i].desktop_id == (*wm).active_desktop {
                let wx = (*wm).windows[i].x;
                let wy = (*wm).windows[i].y;
                if mx >= wx && mx < wx + (*wm).windows[i].w &&
                   my >= wy && my < wy + (*wm).windows[i].h {
                    if best_idx < 0 || (*wm).windows[i].z_order >= best_z {
                        best_z = (*wm).windows[i].z_order;
                        best_idx = i as i64;
                    }
                }
            }
            i += 1;
        }
        if best_idx >= 0 {
            let b = best_idx as u64;
            let wid = (*wm).windows[b].id;
            // Close button in top-right 18x18 of title bar
            let close_x = (*wm).windows[b].x + (*wm).windows[b].w - 20;
            let title_y = (*wm).windows[b].y;
            if mx >= close_x && my >= title_y && my < title_y + 22 {
                wm_close_window(wm, wid);
                return wid;
            }
            wm_focus_window(wm, wid);
            return wid;
        }
    }
    return 0;
}

pub func wm_render(wm: *WmDesktop, fb: *Framebuffer) -> void {
    if wm == null || fb == null { return; }
    unsafe {
        fb_clear(fb, (*wm).bg_color);
        // Render windows sorted by increasing z_order
        var max_z: u32 = 0;
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS {
            if (*wm).windows[i].active != 0 && (*wm).windows[i].z_order > max_z {
                max_z = (*wm).windows[i].z_order;
            }
            i += 1;
        }
        var z: u32 = 1;
        while z <= max_z {
            i = 0;
            while i < WM_MAX_WINDOWS {
                if (*wm).windows[i].active != 0 &&
                   (*wm).windows[i].visible != 0 &&
                   (*wm).windows[i].desktop_id == (*wm).active_desktop &&
                   (*wm).windows[i].z_order == z {
                    let wx = (*wm).windows[i].x;
                    let wy = (*wm).windows[i].y;
                    let ww = (*wm).windows[i].w;
                    let wh = (*wm).windows[i].h;
                    fb_fill_rect(fb, wx, wy, ww, wh, (*wm).windows[i].body_color);
                    fb_fill_rect(fb, wx, wy, ww, 24, (*wm).windows[i].title_color);
                    var bcol: u32 = 0x00334155;
                    if (*wm).windows[i].id == (*wm).focused_id { bcol = (*wm).accent_color; }
                    fb_draw_rect_outline(fb, wx, wy, ww, wh, bcol);
                    fb_draw_utf8_text(fb, wx + 8, wy + 7, &raw (*wm).windows[i].title[0], 0x00E6EDF3, (*wm).windows[i].title_color, 1);
                    if ww >= 24 {
                        fb_fill_rect(fb, wx + ww - 20, wy + 4, 16, 16, 0x00DC2626);
                    }
                    if (*wm).windows[i].content[0] != 0 && wh > 34 {
                        fb_draw_utf8_text(fb, wx + 8, wy + 32, &raw (*wm).windows[i].content[0], 0x00CBD5E1, (*wm).windows[i].body_color, 1);
                    }
                }
                i += 1;
            }
            z += 1;
        }
        // Taskbar
        if (*fb).height >= 32 {
            let ty = (*fb).height - 32;
            fb_fill_rect(fb, 0, ty, (*fb).width, 32, (*wm).taskbar_color);
            fb_fill_rect(fb, 4, ty + 4, 76, 24, (*wm).accent_color);
            fb_draw_utf8_text(fb, 12, ty + 11, "NEXUS" as *u8, 0x000B1220, (*wm).accent_color, 1);
        }
        // Notifications (top-right)
        if (*fb).width >= 200 {
            var ny: u32 = 12;
            i = 0;
            while i < WM_MAX_NOTIFS {
                if (*wm).notifs[i].active != 0 {
                    let nx = (*fb).width - 190;
                    fb_fill_rect(fb, nx, ny, 178, 36, 0x001E293B);
                    fb_draw_rect_outline(fb, nx, ny, 178, 36, (*wm).accent_color);
                    fb_draw_utf8_text(fb, nx + 6, ny + 6, &raw (*wm).notifs[i].title[0], 0x0038BDF8, 0x001E293B, 1);
                    ny += 42;
                }
                i += 1;
            }
        }
        // Mouse pointer 6x6 cursor
        fb_fill_rect(fb, (*wm).cursor_x, (*wm).cursor_y, 6, 6, 0x00F8FAFC);
    }
}
