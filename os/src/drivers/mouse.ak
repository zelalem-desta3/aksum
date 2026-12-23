// i8042 PS/2 Controller, PS/2 Mouse Driver & Lock-Free Input Event Queue
// Supports standard 3-byte PS/2 mouse packets (VirtualBox PS/2 Mouse, QEMU, Bochs, bare metal).
// NOTE: USB host controllers (UHCI/OHCI/EHCI/xHCI) and USB HID Tablet are detected on PCI
//       for diagnostics only; full USB HID stack is NOT implemented in this kernel.

import "./keyboard.ak";
import "./pci.ak";

pub const PS2_DATA_PORT: u16   = 0x60;
pub const PS2_STATUS_PORT: u16 = 0x64;
pub const PS2_CMD_PORT: u16    = 0x64;

pub const PS2_STS_OBF: u8 = 0x01; // Output Buffer Full (data ready to read from 0x60)
pub const PS2_STS_IBF: u8 = 0x02; // Input Buffer Full (wait before writing 0x60/0x64)
pub const PS2_STS_AUX: u8 = 0x20; // Byte in 0x60 is from second PS/2 port (mouse)

pub const MOUSE_BTN_LEFT: u8   = 0x01;
pub const MOUSE_BTN_RIGHT: u8  = 0x02;
pub const MOUSE_BTN_MIDDLE: u8 = 0x04;

pub const MOUSE_EV_CAP: u64 = 64;

@repr(C)
pub struct MouseEvent {
    pub x: i32,
    pub y: i32,
    pub dx: i32,
    pub dy: i32,
    pub buttons: u8,
    pub changed: u8,
    pub pad: u16,
}

@repr(C)
pub struct MouseState {
    pub present: u8,
    pub initialized: u8,
    pub cycle: u8,
    pub buttons: u8,
    pub prev_buttons: u8,
    pub kbd_ext_prefix: u8,
    pub packet: [u8; 3],
    pub pad0: u8,
    pub x: i32,
    pub y: i32,
    pub max_x: u32,
    pub max_y: u32,
    pub irq1_count: u64,
    pub irq12_count: u64,
    pub kbd_overflow_drops: u64,
    pub packets_ok: u64,
    pub resync_count: u64,
    pub overflow_packets: u64,
    pub ev_overflow_drops: u64,
    pub ev_head: u32,
    pub ev_tail: u32,
    pub events: [MouseEvent; 64],
}

pub func mouse_init(m: *mut MouseState, max_x: u32, max_y: u32) -> void {
    if m == null { return; }
    unsafe {
        (*m).present = 0;
        (*m).initialized = 0;
        (*m).cycle = 0;
        (*m).buttons = 0;
        (*m).prev_buttons = 0;
        (*m).kbd_ext_prefix = 0;
        (*m).packet[0] = 0;
        (*m).packet[1] = 0;
        (*m).packet[2] = 0;
        (*m).pad0 = 0;
        var w: u32 = max_x;
        var h: u32 = max_y;
        if w == 0 { w = 1024; }
        if h == 0 { h = 768; }
        (*m).max_x = w;
        (*m).max_y = h;
        (*m).x = (w / 2) as i32;
        (*m).y = (h / 2) as i32;
        (*m).irq1_count = 0;
        (*m).irq12_count = 0;
        (*m).kbd_overflow_drops = 0;
        (*m).packets_ok = 0;
        (*m).resync_count = 0;
        (*m).overflow_packets = 0;
        (*m).ev_overflow_drops = 0;
        (*m).ev_head = 0;
        (*m).ev_tail = 0;
        var i: u64 = 0;
        while i < MOUSE_EV_CAP {
            (*m).events[i].x = 0;
            (*m).events[i].y = 0;
            (*m).events[i].dx = 0;
            (*m).events[i].dy = 0;
            (*m).events[i].buttons = 0;
            (*m).events[i].changed = 0;
            (*m).events[i].pad = 0;
            i += 1;
        }
    }
}

pub func mouse_set_bounds(m: *mut MouseState, max_x: u32, max_y: u32, recenter: bool) -> void {
    if m == null { return; }
    unsafe {
        var w: u32 = max_x;
        var h: u32 = max_y;
        if w == 0 { w = 1; }
        if h == 0 { h = 1; }
        (*m).max_x = w;
        (*m).max_y = h;
        if recenter {
            (*m).x = (w / 2) as i32;
            (*m).y = (h / 2) as i32;
        } else {
            if (*m).x < 0 { (*m).x = 0; }
            if (*m).y < 0 { (*m).y = 0; }
            if (*m).x >= (w as i32) { (*m).x = (w as i32) - 1; }
            if (*m).y >= (h as i32) { (*m).y = (h as i32) - 1; }
        }
    }
}

func mouse_push_event(m: *mut MouseState, x: i32, y: i32, dx: i32, dy: i32, buttons: u8, changed: u8) -> bool {
    unsafe {
        let next = ((*m).ev_head + 1) & 63;
        if next == (*m).ev_tail {
            (*m).ev_overflow_drops += 1;
            return false;
        }
        let idx = (*m).ev_head as u64;
        (*m).events[idx].x = x;
        (*m).events[idx].y = y;
        (*m).events[idx].dx = dx;
        (*m).events[idx].dy = dy;
        (*m).events[idx].buttons = buttons;
        (*m).events[idx].changed = changed;
        (*m).events[idx].pad = 0;
        (*m).ev_head = next;
        return true;
    }
}

pub func mouse_pop_event(m: *mut MouseState, out: *mut MouseEvent) -> bool {
    if m == null || out == null { return false; }
    unsafe {
        if (*m).ev_tail == (*m).ev_head { return false; }
        let idx = (*m).ev_tail as u64;
        (*out).x = (*m).events[idx].x;
        (*out).y = (*m).events[idx].y;
        (*out).dx = (*m).events[idx].dx;
        (*out).dy = (*m).events[idx].dy;
        (*out).buttons = (*m).events[idx].buttons;
        (*out).changed = (*m).events[idx].changed;
        (*out).pad = 0;
        (*m).ev_tail = ((*m).ev_tail + 1) & 63;
        return true;
    }
}

// Decode a single raw byte from the PS/2 auxiliary port (standard 3-byte packet).
// Returns true when a complete, valid packet was decoded and enqueued.
pub func mouse_process_byte(m: *mut MouseState, b: u8) -> bool {
    if m == null { return false; }
    unsafe {
        let cyc = (*m).cycle;
        if cyc == 0 {
            // Bit 3 (0x08) is always 1 on byte 0 of a valid PS/2 mouse packet.
            // Ignore ACK (0xFA) / BAT (0xAA) / device ID (0x00) / out-of-sync bytes.
            if (b & 0x08) == 0 {
                (*m).resync_count += 1;
                return false;
            }
            (*m).packet[0] = b;
            (*m).cycle = 1;
            return false;
        }
        if cyc == 1 {
            (*m).packet[1] = b;
            (*m).cycle = 2;
            return false;
        }
        // cyc == 2: complete 3-byte packet ready
        (*m).packet[2] = b;
        (*m).cycle = 0;

        let flags = (*m).packet[0];
        // Discard packet if hardware reports X or Y overflow (bits 6 or 7)
        if (flags & 0xC0) != 0 {
            (*m).overflow_packets += 1;
            return false;
        }

        // 9-bit two's complement sign extension for delta X / delta Y
        var dx: i32 = (*m).packet[1] as i32;
        if (flags & 0x10) != 0 { dx = dx - 256; }
        var dy: i32 = (*m).packet[2] as i32;
        if (flags & 0x20) != 0 { dy = dy - 256; }

        // PS/2 Y+ is upward; framebuffer Y+ is downward -> invert dy
        var nx: i32 = (*m).x + dx;
        var ny: i32 = (*m).y - dy;

        var lim_x: i32 = ((*m).max_x as i32) - 1;
        var lim_y: i32 = ((*m).max_y as i32) - 1;
        if lim_x < 0 { lim_x = 0; }
        if lim_y < 0 { lim_y = 0; }
        if nx < 0 { nx = 0; }
        if nx > lim_x { nx = lim_x; }
        if ny < 0 { ny = 0; }
        if ny > lim_y { ny = lim_y; }

        let btns: u8 = flags & 0x07;
        let changed: u8 = btns ^ (*m).buttons;
        (*m).prev_buttons = (*m).buttons;
        (*m).buttons = btns;
        (*m).x = nx;
        (*m).y = ny;
        (*m).packets_ok += 1;

        mouse_push_event(m, nx, ny, dx, dy, btns, changed);
        return true;
    }
}

// ---------- Low-Level i8042 PS/2 Controller Hardware Access ----------
unsafe func ps2_wait_write() -> bool {
    var spins: u32 = 0;
    while spins < 100000 {
        if (inb(PS2_STATUS_PORT) & PS2_STS_IBF) == 0 { return true; }
        asm("pause");
        spins += 1;
    }
    return false;
}

unsafe func ps2_wait_read() -> bool {
    var spins: u32 = 0;
    while spins < 100000 {
        if (inb(PS2_STATUS_PORT) & PS2_STS_OBF) != 0 { return true; }
        asm("pause");
        spins += 1;
    }
    return false;
}

unsafe func ps2_flush_output() -> void {
    var i: u32 = 0;
    while i < 64 {
        if (inb(PS2_STATUS_PORT) & PS2_STS_OBF) == 0 { return; }
        inb(PS2_DATA_PORT);
        i += 1;
    }
}

unsafe func ps2_mouse_write(cmd: u8) -> bool {
    if !ps2_wait_write() { return false; }
    outb(PS2_CMD_PORT, 0xD4); // Address second PS/2 port (mouse)
    if !ps2_wait_write() { return false; }
    outb(PS2_DATA_PORT, cmd);
    return true;
}

unsafe func ps2_mouse_wait_ack() -> bool {
    var tries: u32 = 0;
    while tries < 8 {
        if !ps2_wait_read() { return false; }
        let st = inb(PS2_STATUS_PORT);
        let b = inb(PS2_DATA_PORT);
        if b == 0xFA { return true; }
        if (st & PS2_STS_AUX) != 0 && b == 0xFE { return false; }
        tries += 1;
    }
    return false;
}

// Initialize i8042 PS/2 controller (both keyboard IRQ1 and mouse IRQ12) and enable mouse streaming.
// Safe with bounded timeouts: never hangs if aux port is absent or unresponsive.
pub unsafe func ps2_init_controller_and_mouse(m: *mut MouseState, max_x: u32, max_y: u32) -> bool {
    mouse_init(m, max_x, max_y);
    if m == null { return false; }

    // 1. Disable both ports during reconfiguration to prevent stray bytes
    if ps2_wait_write() { outb(PS2_CMD_PORT, 0xAD); }
    if ps2_wait_write() { outb(PS2_CMD_PORT, 0xA7); }
    ps2_flush_output();

    // 2. Read controller config byte, enable IRQ1 (bit 0) + IRQ12 (bit 1),
    //    enable both clocks (clear bits 4 & 5), keep Set-1 translation (bit 6)
    var cfg: u8 = 0x43;
    if ps2_wait_write() {
        outb(PS2_CMD_PORT, 0x20);
        if ps2_wait_read() {
            cfg = inb(PS2_DATA_PORT);
        }
    }
    cfg = (cfg | 0x03 | 0x40) & 0xCF; // Set bits 0,1,6; clear bits 4,5
    if ps2_wait_write() {
        outb(PS2_CMD_PORT, 0x60);
        if ps2_wait_write() {
            outb(PS2_DATA_PORT, cfg);
        }
    }

    // 3. Re-enable first PS/2 port (keyboard) and second PS/2 port (mouse)
    if ps2_wait_write() { outb(PS2_CMD_PORT, 0xAE); }
    if ps2_wait_write() { outb(PS2_CMD_PORT, 0xA8); }
    ps2_flush_output();

    // 4. Configure PS/2 mouse: Set Defaults (0xF6) and Enable Data Reporting (0xF4)
    var ok_def = false;
    var ok_en = false;
    if ps2_mouse_write(0xF6) {
        ok_def = ps2_mouse_wait_ack();
    }
    if ps2_mouse_write(0xF4) {
        ok_en = ps2_mouse_wait_ack();
    }
    ps2_flush_output();

    (*m).initialized = 1;
    if ok_def && ok_en {
        (*m).present = 1;
        return true;
    }
    if ok_en {
        (*m).present = 1;
        return true;
    }
    (*m).present = 0;
    return false;
}

// Drain pending i8042 output buffer bytes and demultiplex strictly using status bit 5 (AUX).
// Safe to call from both IRQ1 (vector 33) and IRQ12 (vector 44) handlers (zero spinlocks).
pub unsafe func ps2_drain_controller(kbd: *mut KeyboardState, m: *mut MouseState) -> u32 {
    var drained: u32 = 0;
    while drained < 32 {
        let st = inb(PS2_STATUS_PORT);
        if (st & PS2_STS_OBF) == 0 { break; }
        let data = inb(PS2_DATA_PORT);
        drained += 1;
        if (st & PS2_STS_AUX) != 0 {
            if m != null {
                mouse_process_byte(m, data);
            }
        } else {
            if kbd != null && m != null {
                kbd_process_scancode_ex(kbd, data, &raw mut (*m).kbd_ext_prefix, &raw mut (*m).kbd_overflow_drops);
            } else if kbd != null {
                kbd_process_scancode(kbd, data);
            }
        }
    }
    return drained;
}

// Count USB host controllers on PCI (class 0x0C, subclass 0x03) for honest diagnostics:
// prog_if: 0x00=UHCI, 0x10=OHCI, 0x20=EHCI, 0x30=xHCI
pub func pci_count_usb_controllers(devs: *PciDevice, count: u64, out_mask: *mut u32) -> u32 {
    if devs == null { return 0; }
    var found: u32 = 0;
    var mask: u32 = 0;
    var i: u64 = 0;
    unsafe {
        while i < count {
            let pd = ((devs as u64) + i * 20) as *PciDevice;
            if (*pd).class_code == 0x0C && (*pd).subclass == 0x03 {
                found += 1;
                if (*pd).prog_if == 0x00 { mask = mask | 1; }      // UHCI
                else if (*pd).prog_if == 0x10 { mask = mask | 2; } // OHCI
                else if (*pd).prog_if == 0x20 { mask = mask | 4; } // EHCI
                else if (*pd).prog_if == 0x30 { mask = mask | 8; } // xHCI
            }
            i += 1;
        }
        if out_mask != null { *out_mask = mask; }
    }
    return found;
}
