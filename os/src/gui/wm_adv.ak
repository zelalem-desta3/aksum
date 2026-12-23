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
    pub screen_w: u32,
    pub screen_h: u32,
    pub drag_wid: u32,
    pub drag_off_x: u32,
    pub drag_off_y: u32,
    pub cursor_saved: u32,
    pub cursor_bg_x: u32,
    pub cursor_bg_y: u32,
    pub cursor_bg: [u32; 192], // 12x16 save-under buffer (768 B)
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
        (*wm).screen_w = 1024;
        (*wm).screen_h = 768;
        (*wm).drag_wid = 0;
        (*wm).drag_off_x = 0;
        (*wm).drag_off_y = 0;
        (*wm).cursor_saved = 0;
        (*wm).cursor_bg_x = 0;
        (*wm).cursor_bg_y = 0;
        var i: u64 = 0;
        while i < WM_MAX_WINDOWS { (*wm).windows[i].active = 0; i += 1; }
        i = 0;
        while i < WM_MAX_NOTIFS { (*wm).notifs[i].active = 0; i += 1; }
        i = 0;
        while i < 192 { (*wm).cursor_bg[i] = 0; i += 1; }
    }
}

pub func wm_set_screen_bounds(wm: *mut WmDesktop, width: u32, height: u32, recenter: bool) -> void {
    if wm == null { return; }
    unsafe {
        var w: u32 = width;
        var h: u32 = height;
        if w == 0 { w = 1; }
        if h == 0 { h = 1; }
        (*wm).screen_w = w;
        (*wm).screen_h = h;
        if recenter {
            (*wm).cursor_x = w / 2;
            (*wm).cursor_y = h / 2;
        } else {
            if (*wm).cursor_x >= w { (*wm).cursor_x = w - 1; }
            if (*wm).cursor_y >= h { (*wm).cursor_y = h - 1; }
        }
    }
}

// 12x16 arrow cursor bitmap: row value = 2 bits/pixel? Simpler: two 12-bit masks (outline & fill) per row.
func wm_cursor_row_outline(row: u32) -> u32 {
    if row == 0 { return 0x800; }
    if row == 1 { return 0xC00; }
    if row == 2 { return 0xE00; }
    if row == 3 { return 0xF00; }
    if row == 4 { return 0xF80; }
    if row == 5 { return 0xFC0; }
    if row == 6 { return 0xFE0; }
    if row == 7 { return 0xFF0; }
    if row == 8 { return 0xFF8; }
    if row == 9 { return 0xFFC; }
    if row == 10 { return 0xFE0; }
    if row == 11 { return 0xEE0; }
    if row == 12 { return 0xC70; }
    if row == 13 { return 0x070; }
    if row == 14 { return 0x038; }
    if row == 15 { return 0x038; }
    return 0;
}

func wm_cursor_row_fill(row: u32) -> u32 {
    if row == 0 || row == 1 { return 0; }
    if row == 2 { return 0x400; }
    if row == 3 { return 0x600; }
    if row == 4 { return 0x700; }
    if row == 5 { return 0x780; }
    if row == 6 { return 0x7C0; }
    if row == 7 { return 0x7E0; }
    if row == 8 { return 0x7F0; }
    if row == 9 { return 0x700; }
    if row == 10 { return 0x6C0; }
    if row == 11 { return 0x460; }
    if row == 12 { return 0x020; }
    if row == 13 { return 0x030; }
    if row == 14 { return 0x010; }
    return 0;
}

pub func wm_cursor_hide(wm: *mut WmDesktop, fb: *Framebuffer) -> void {
    if wm == null || fb == null { return; }
    unsafe {
        if (*wm).cursor_saved == 0 || (*fb).base == 0 { return; }
        let bx = (*wm).cursor_bg_x;
        let by = (*wm).cursor_bg_y;
        var r: u32 = 0;
        while r < 16 {
            var c: u32 = 0;
            while c < 12 {
                if bx + c < (*fb).width && by + r < (*fb).height {
                    fb_put_pixel(fb, bx + c, by + r, (*wm).cursor_bg[(r * 12 + c) as u64]);
                }
                c += 1;
            }
            r += 1;
        }
        (*wm).cursor_saved = 0;
    }
}

pub func wm_cursor_show(wm: *mut WmDesktop, fb: *Framebuffer) -> void {
    if wm == null || fb == null { return; }
    unsafe {
        if (*fb).base == 0 { return; }
        if (*wm).cursor_saved != 0 {
            wm_cursor_hide(wm, fb);
        }
        let cx = (*wm).cursor_x;
        let cy = (*wm).cursor_y;
        (*wm).cursor_bg_x = cx;
        (*wm).cursor_bg_y = cy;
        var r: u32 = 0;
        while r < 16 {
            let om = wm_cursor_row_outline(r);
            let fm = wm_cursor_row_fill(r);
            var c: u32 = 0;
            while c < 12 {
                if cx + c < (*fb).width && cy + r < (*fb).height {
                    (*wm).cursor_bg[(r * 12 + c) as u64] = fb_get_pixel(fb, cx + c, cy + r);
                    let bit = (1 as u32) << (11 - c);
                    if (fm & bit) != 0 {
                        fb_put_pixel(fb, cx + c, cy + r, 0x00F8FAFC);
                    } else if (om & bit) != 0 {
                        fb_put_pixel(fb, cx + c, cy + r, 0x00020617);
                    }
                }
                c += 1;
            }
            r += 1;
        }
        (*wm).cursor_saved = 1;
    }
}

pub func wm_cursor_move(wm: *mut WmDesktop, fb: *Framebuffer, nx: u32, ny: u32) -> void {
    if wm == null || fb == null { return; }
    unsafe {
        wm_cursor_hide(wm, fb);
        var cx = nx;
        var cy = ny;
        if (*fb).width > 0 && cx >= (*fb).width { cx = (*fb).width - 1; }
        if (*fb).height > 0 && cy >= (*fb).height { cy = (*fb).height - 1; }
        (*wm).cursor_x = cx;
        (*wm).cursor_y = cy;
        wm_cursor_show(wm, fb);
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
        var cx = mx;
        var cy = my;
        if (*wm).screen_w > 0 && cx >= (*wm).screen_w { cx = (*wm).screen_w - 1; }
        if screen_h > 0 && cy >= screen_h { cy = screen_h - 1; }
        (*wm).cursor_x = cx;
        (*wm).cursor_y = cy;
        (*wm).mouse_buttons = 1;
        // Taskbar hit-test (bottom 32px): launcher button [0..84]
        if screen_h >= 32 && cy >= screen_h - 32 && cx < 84 {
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
                if cx >= wx && cx < wx + (*wm).windows[i].w &&
                   cy >= wy && cy < wy + (*wm).windows[i].h {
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
            // Close button in top-right 20x22 of title bar (guard width >= 20)
            let ww = (*wm).windows[b].w;
            let title_y = (*wm).windows[b].y;
            if ww >= 20 && cx >= (*wm).windows[b].x + ww - 20 && cy >= title_y && cy < title_y + 22 {
                wm_close_window(wm, wid);
                (*wm).drag_wid = 0;
                return wid;
            }
            wm_focus_window(wm, wid);
            if cy >= title_y && cy < title_y + 24 {
                (*wm).drag_wid = wid;
                (*wm).drag_off_x = cx - (*wm).windows[b].x;
                (*wm).drag_off_y = cy - title_y;
            }
            return wid;
        }
        (*wm).drag_wid = 0;
    }
    return 0;
}

// Handles mouse movement & button release/drag. Returns true if window layout changed (needs full redraw).
pub func wm_handle_mouse_move(wm: *mut WmDesktop, mx: u32, my: u32, buttons: u32, screen_w: u32, screen_h: u32) -> bool {
    if wm == null { return false; }
    var needs_redraw = false;
    unsafe {
        var cx = mx;
        var cy = my;
        if screen_w > 0 && cx >= screen_w { cx = screen_w - 1; }
        if screen_h > 0 && cy >= screen_h { cy = screen_h - 1; }
        let prev_btns = (*wm).mouse_buttons;
        (*wm).cursor_x = cx;
        (*wm).cursor_y = cy;
        (*wm).mouse_buttons = buttons;

        // Left button pressed edge -> dispatch click
        if (buttons & 1) != 0 && (prev_btns & 1) == 0 {
            let old_launcher = (*wm).launcher_open;
            let old_focus = (*wm).focused_id;
            let hit = wm_handle_mouse_click(wm, cx, cy, screen_h);
            (*wm).mouse_buttons = buttons;
            if (*wm).launcher_open != old_launcher || (*wm).focused_id != old_focus || hit != 0 {
                needs_redraw = true;
            }
            return needs_redraw;
        }
        // Left button released -> stop dragging
        if (buttons & 1) == 0 {
            (*wm).drag_wid = 0;
            return false;
        }
        // Left button held -> drag active title-bar window within screen bounds
        if (*wm).drag_wid != 0 {
            var nx: u32 = 0;
            var ny: u32 = 0;
            if cx > (*wm).drag_off_x { nx = cx - (*wm).drag_off_x; }
            if cy > (*wm).drag_off_y { ny = cy - (*wm).drag_off_y; }
            if screen_w > 32 && nx > screen_w - 32 { nx = screen_w - 32; }
            if screen_h > 64 && ny > screen_h - 64 { ny = screen_h - 64; }
            wm_move_window(wm, (*wm).drag_wid, nx, ny);
            needs_redraw = true;
        }
    }
    return needs_redraw;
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
            if (*wm).launcher_open != 0 && (*fb).height >= 140 {
                fb_fill_rect(fb, 4, ty - 104, 176, 100, 0x001E293B);
                fb_draw_rect_outline(fb, 4, ty - 104, 176, 100, (*wm).accent_color);
                fb_draw_utf8_text(fb, 12, ty - 92, "AKSUM OS 0.9" as *u8, 0x0038BDF8, 0x001E293B, 1);
                fb_draw_utf8_text(fb, 12, ty - 74, "PS/2 KBD + MOUSE" as *u8, 0x00E6EDF3, 0x001E293B, 1);
                fb_draw_utf8_text(fb, 12, ty - 56, "TYPE 'input' CMD" as *u8, 0x00CBD5E1, 0x001E293B, 1);
                fb_draw_utf8_text(fb, 12, ty - 34, "AKFSv4 + TLS 1.3" as *u8, 0x0094A3B8, 0x001E293B, 1);
            }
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
    }
}
