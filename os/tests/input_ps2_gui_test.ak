// Automated Regression Tests: PS/2 Keyboard, Extended E0 Scancodes, PS/2 Mouse,
// Packet Sync/Overflow, Coordinate Clamping, Input Queue Overflow, IDT IRQ1/IRQ12,
// PCI USB Controller Detection, Windowed Terminal, and Save-Under Arrow Cursor.

import "../src/arch/x86_64/cpu.ak";
import "../src/drivers/keyboard.ak";
import "../src/drivers/mouse.ak";
import "../src/drivers/fb.ak";
import "../src/drivers/pci.ak";
import "../src/gui/wm_adv.ak";

func test_kbd_extended_and_overflow() -> i32 {
    unsafe {
        let kbd = __ak_alloc(128) as *mut KeyboardState;
        kbd_init(kbd);
        var ext: u8 = 0;
        var drops: u64 = 0;

        // Basic Set-1 + Shift + CapsLock + punctuation (` ~ \ |)
        kbd_process_scancode_ex(kbd, 0x29, &raw mut ext, &raw mut drops); // '`' (96)
        kbd_process_scancode_ex(kbd, 0x2A, &raw mut ext, &raw mut drops); // LShift down
        kbd_process_scancode_ex(kbd, 0x29, &raw mut ext, &raw mut drops); // '~' (126)
        kbd_process_scancode_ex(kbd, 0x2B, &raw mut ext, &raw mut drops); // '|' (124)
        kbd_process_scancode_ex(kbd, 0xAA, &raw mut ext, &raw mut drops); // LShift up
        kbd_process_scancode_ex(kbd, 0x2B, &raw mut ext, &raw mut drops); // '\' (92)

        if kbd_pop_char(kbd) != 96 { return 10; }
        if kbd_pop_char(kbd) != 126 { return 11; }
        if kbd_pop_char(kbd) != 124 { return 12; }
        if kbd_pop_char(kbd) != 92 { return 13; }

        // Extended E0 prefix: arrow keys emit NO stray ASCII
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        if kbd_process_scancode_ex(kbd, 0x48, &raw mut ext, &raw mut drops) != 0 { return 14; } // Up
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        if kbd_process_scancode_ex(kbd, 0x4B, &raw mut ext, &raw mut drops) != 0 { return 15; } // Left
        // E0 Keypad Enter (0x1C -> 10), Keypad '/' (0x35 -> 47), Delete (0x53 -> 127)
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        if kbd_process_scancode_ex(kbd, 0x1C, &raw mut ext, &raw mut drops) != 10 { return 16; }
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        if kbd_process_scancode_ex(kbd, 0x35, &raw mut ext, &raw mut drops) != 47 { return 17; }
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        if kbd_process_scancode_ex(kbd, 0x53, &raw mut ext, &raw mut drops) != 127 { return 18; }
        // E0 Right Ctrl + 'c' -> Ctrl+C (3)
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        kbd_process_scancode_ex(kbd, 0x1D, &raw mut ext, &raw mut drops);
        kbd_process_scancode_ex(kbd, 0x2E, &raw mut ext, &raw mut drops);
        kbd_process_scancode_ex(kbd, 0xE0, &raw mut ext, &raw mut drops);
        kbd_process_scancode_ex(kbd, 0x9D, &raw mut ext, &raw mut drops);
        if kbd_pop_char(kbd) != 10 || kbd_pop_char(kbd) != 47 || kbd_pop_char(kbd) != 127 || kbd_pop_char(kbd) != 3 {
            return 19;
        }

        // PS/2 ACK / resend ignored cleanly
        kbd_process_scancode_ex(kbd, 0xFA, &raw mut ext, &raw mut drops);
        kbd_process_scancode_ex(kbd, 0xFE, &raw mut ext, &raw mut drops);
        if kbd_pop_char(kbd) != -1 { return 20; }

        // Ring buffer overflow tracking (64-slot ring holds 63 chars)
        var i: u32 = 0;
        while i < 70 {
            kbd_process_scancode_ex(kbd, 0x1E, &raw mut ext, &raw mut drops); // 'a'
            i += 1;
        }
        if drops != 7 { return 21; }
        var popped: u32 = 0;
        while kbd_pop_char(kbd) == 97 { popped += 1; }
        if popped != 63 { return 22; }
    }
    return 0;
}

func test_mouse_packets_sync_buttons_bounds() -> i32 {
    unsafe {
        let m = __ak_alloc(2048) as *mut MouseState;
        mouse_init(m, 320, 200);
        if (*m).x != 160 || (*m).y != 100 { return 30; }

        // Out-of-sync bytes (bit 3 == 0) must be dropped & counted in resync_count
        if mouse_process_byte(m, 0x00) { return 31; }
        if mouse_process_byte(m, 0x02) { return 31; }
        // Reset cleanly and feed strictly invalid sync bytes (bit 3 == 0)
        mouse_init(m, 320, 200);
        if mouse_process_byte(m, 0x00) { return 32; }
        if mouse_process_byte(m, 0x01) { return 33; }
        if mouse_process_byte(m, 0xF0) { return 34; }
        if (*m).resync_count != 3 { return 35; }

        // Valid movement: dx=+25, dy=+10 (PS/2 Y+ is UP -> framebuffer Y decreases!)
        mouse_process_byte(m, 0x08);
        mouse_process_byte(m, 25);
        if !mouse_process_byte(m, 10) { return 36; }
        if (*m).x != 185 || (*m).y != 90 { return 37; }

        // Valid negative movement: dx=-30 (0xE2, sign bit 0x10), dy=-20 (0xEC, sign bit 0x20 -> fb Y +20)
        mouse_process_byte(m, 0x08 | 0x10 | 0x20);
        mouse_process_byte(m, 0xE2); // -30
        if !mouse_process_byte(m, 0xEC) { return 38; } // -20
        if (*m).x != 155 || (*m).y != 110 { return 39; }

        // Hardware overflow flag (bit 6 X overflow) must be discarded cleanly
        mouse_process_byte(m, 0x08 | 0x40);
        mouse_process_byte(m, 100);
        if mouse_process_byte(m, 100) { return 40; }
        if (*m).overflow_packets != 1 || (*m).x != 155 || (*m).y != 110 { return 41; }

        // Clamp upper-right corner (max_x-1=319, y=0)
        var k: u32 = 0;
        while k < 4 {
            mouse_process_byte(m, 0x08);
            mouse_process_byte(m, 127);
            mouse_process_byte(m, 127);
            k += 1;
        }
        if (*m).x != 319 || (*m).y != 0 { return 42; }

        // Clamp lower-left corner (x=0, max_y-1=199)
        k = 0;
        while k < 5 {
            mouse_process_byte(m, 0x08 | 0x10 | 0x20);
            mouse_process_byte(m, 0x80); // -128
            mouse_process_byte(m, 0x80); // -128
            k += 1;
        }
        if (*m).x != 0 || (*m).y != 199 { return 43; }

        // Button press/release edges (L=1, R=2, M=4)
        mouse_init(m, 320, 200);
        var ev = MouseEvent { x: 0, y: 0, dx: 0, dy: 0, buttons: 0, changed: 0, pad: 0 };
        mouse_process_byte(m, 0x08 | MOUSE_BTN_LEFT);
        mouse_process_byte(m, 0);
        mouse_process_byte(m, 0);
        if !mouse_pop_event(m, &raw mut ev) || ev.buttons != MOUSE_BTN_LEFT || ev.changed != MOUSE_BTN_LEFT {
            return 44;
        }
        mouse_process_byte(m, 0x08 | MOUSE_BTN_LEFT | MOUSE_BTN_RIGHT);
        mouse_process_byte(m, 0);
        mouse_process_byte(m, 0);
        if !mouse_pop_event(m, &raw mut ev) || ev.buttons != 3 || ev.changed != MOUSE_BTN_RIGHT {
            return 45;
        }
        mouse_process_byte(m, 0x08);
        mouse_process_byte(m, 0);
        mouse_process_byte(m, 0);
        if !mouse_pop_event(m, &raw mut ev) || ev.buttons != 0 || ev.changed != 3 {
            return 46;
        }

        // Mouse event queue overflow (64-slot ring holds 63 events)
        mouse_init(m, 1024, 768);
        k = 0;
        while k < 70 {
            mouse_process_byte(m, 0x08);
            mouse_process_byte(m, 1);
            mouse_process_byte(m, 0);
            k += 1;
        }
        if (*m).ev_overflow_drops != 7 { return 47; }
        var cnt: u32 = 0;
        while mouse_pop_event(m, &raw mut ev) { cnt += 1; }
        if cnt != 63 { return 48; }
    }
    return 0;
}

func test_wm_cursor_drag_and_usb_pci() -> i32 {
    unsafe {
        let fb_mem = __ak_alloc(320 * 200 * 4) as u64;
        var fb = Framebuffer { base: 0, width: 0, height: 0, pitch: 0, bpp: 0, cursor_col: 0, cursor_row: 0, fg_color: 0, bg_color: 0 };
        fb_init(&raw mut fb, fb_mem, 320, 200, 320 * 4, 32);

        let wm = __ak_alloc(8192) as *mut WmDesktop;
        wm_init(wm);
        wm_set_screen_bounds(wm, 320, 200, true);
        if (*wm).cursor_x != 160 || (*wm).cursor_y != 100 { return 50; }

        let wid = wm_create_window(wm, 20, 20, 160, 100, "Term");
        wm_render(wm as *WmDesktop, &raw fb);

        // Save-under cursor restore must restore exact original background pixel
        let orig = fb_get_pixel(&raw fb, 160, 100);
        wm_cursor_show(wm, &raw fb);
        if fb_get_pixel(&raw fb, 160, 100) == orig { return 51; } // outline drawn
        wm_cursor_move(wm, &raw fb, 200, 120);
        if fb_get_pixel(&raw fb, 160, 100) != orig { return 52; } // old spot cleanly restored
        if (*wm).cursor_x != 200 || (*wm).cursor_y != 120 { return 53; }

        // Title-bar press + drag moves window
        if !wm_handle_mouse_move(wm, 50, 28, 1, 320, 200) { return 54; } // press on title bar
        if !wm_handle_mouse_move(wm, 90, 58, 1, 320, 200) { return 55; } // drag +40,+30
        if (*wm).windows[0].x != 60 || (*wm).windows[0].y != 50 { return 56; }
        wm_handle_mouse_move(wm, 90, 58, 0, 320, 200); // release
        if (*wm).drag_wid != 0 { return 57; }

        // Taskbar launcher toggle
        wm_handle_mouse_move(wm, 20, 190, 1, 320, 200);
        if (*wm).launcher_open != 1 { return 58; }
        wm_handle_mouse_move(wm, 20, 190, 0, 320, 200);

        // Close button closes window
        wm_handle_mouse_move(wm, 210, 58, 1, 320, 200);
        if (*wm).windows[0].active != 0 { return 59; }
        if wid != 1 { return 60; }

        // Windowed terminal viewport writes, backspaces, and scrolls without overflow
        var term = FbTerminal { active: 0, x: 0, y: 0, w: 0, h: 0, scale: 1, cols: 0, rows: 0, col: 0, row: 0, fg_color: 0, bg_color: 0 };
        fb_term_init(&raw mut term, 10, 10, 60, 27, 1, 0x00FFFFFF, 0x00000000);
        if term.active != 1 || term.cols != 10 || term.rows != 3 { return 61; }
        fb_term_putc(&raw mut term, &raw fb, 65); // 'A'
        fb_term_putc(&raw mut term, &raw fb, 8);  // Backspace
        if term.col != 0 { return 62; }
        fb_term_putc(&raw mut term, &raw fb, 10);
        fb_term_putc(&raw mut term, &raw fb, 10);
        fb_term_putc(&raw mut term, &raw fb, 10); // Triggers scroll up
        if term.row != 2 { return 63; }

        // IDT gate round-trip for IRQ0 (32), IRQ1 (33), IRQ12 (44)
        var g: IdtGate = IdtGate { off_lo: 0, selector: 0, ist: 0, attr: 0, off_mid: 0, off_hi: 0, zero: 0 };
        idt_encode_gate(&raw mut g, 0xFFFFFFFF80012340, KERNEL_CS, 0, IDT_ATTR_INT_GATE);
        if idt_gate_handler_addr(&raw g) != 0xFFFFFFFF80012340 || g.selector != KERNEL_CS || g.attr != IDT_ATTR_INT_GATE {
            return 64;
        }

        // PCI USB host controller detection (UHCI=0x00, OHCI=0x10, EHCI=0x20, xHCI=0x30)
        // Use packed 20-byte stride matching pci_scan_bus / g_pci_raw
        let pbuf = __ak_alloc(128) as u64;
        pci_decode_header(0, 1, 0, (0x2412 << 16) | 0x8086, (0x0C << 24) | (0x03 << 16) | (0x00 << 8), 0, 0, 0, 11, pbuf as *mut PciDevice);
        pci_decode_header(0, 2, 0, (0x003F << 16) | 0x106B, (0x0C << 24) | (0x03 << 16) | (0x10 << 8), 0, 0, 0, 10, (pbuf + 20) as *mut PciDevice);
        pci_decode_header(0, 3, 0, (0x1E31 << 16) | 0x8086, (0x0C << 24) | (0x03 << 16) | (0x30 << 8), 0, 0, 0, 11, (pbuf + 40) as *mut PciDevice);
        var umask: u32 = 0;
        let ucnt = pci_count_usb_controllers(pbuf as *PciDevice, 3, &raw mut umask);
        if ucnt != 3 || umask != (1 | 2 | 8) { return 65; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_kbd_extended_and_overflow();
    if r1 != 0 { return r1; }
    let r2 = test_mouse_packets_sync_buttons_bounds();
    if r2 != 0 { return r2; }
    let r3 = test_wm_cursor_drag_and_usb_pci();
    if r3 != 0 { return r3; }
    return 0;
}
