// COM1 Serial Port Driver (16550 UART at 0x3F8) + Kernel Formatting Helpers

pub const COM1_PORT: u16 = 0x3F8;

pub unsafe func serial_init(port: u16) -> void {
    outb(port + 1, 0x00); // Disable interrupts
    outb(port + 3, 0x80); // Enable DLAB
    outb(port + 0, 0x01); // 115200 baud low byte (divisor = 1)
    outb(port + 1, 0x00); // divisor high byte
    outb(port + 3, 0x03); // 8N1
    outb(port + 2, 0xC7); // Enable FIFO, clear them, 14-byte threshold
    outb(port + 4, 0x0B); // IRQs enabled, RTS/DSR set
}

pub unsafe func serial_tx_ready(port: u16) -> bool {
    return (inb(port + 5) & 0x20) != 0;
}

pub unsafe func serial_putc(port: u16, ch: u8) -> void {
    var spins: u64 = 0;
    while !serial_tx_ready(port) && spins < 100000 {
        asm("pause");
        spins += 1;
    }
    outb(port, ch);
}

pub unsafe func serial_rx_ready(port: u16) -> bool {
    return (inb(port + 5) & 0x01) != 0;
}

pub unsafe func serial_getc_nonblock(port: u16) -> i32 {
    if !serial_rx_ready(port) {
        return -1;
    }
    return inb(port) as i32;
}

pub unsafe func serial_write_cstr(port: u16, s: str) -> void {
    let p = s as *u8;
    var i: u64 = 0;
    while true {
        let ch = volatile_read8((p as u64 + i) as *u8);
        if ch == 0 { break; }
        if ch == 10 { serial_putc(port, 13); }
        serial_putc(port, ch);
        i += 1;
    }
}

pub unsafe func serial_write_hex64(port: u16, v: u64) -> void {
    serial_putc(port, 48); // '0'
    serial_putc(port, 120); // 'x'
    var shift: i64 = 60;
    while shift >= 0 {
        let nib = ((v >> (shift as u64)) & 0x0F) as u8;
        var ch: u8 = (87 + nib) as u8;
        if nib < 10 { ch = (48 + nib) as u8; }
        serial_putc(port, ch);
        shift -= 4;
    }
}

pub unsafe func serial_write_u64(port: u16, v: u64) -> void {
    if v == 0 {
        serial_putc(port, 48);
        return;
    }
    var buf: [u8; 24] = [0; 24];
    var len: u64 = 0;
    var cur = v;
    while cur > 0 && len < 24 {
        let rem = (cur % 10) as u8;
        buf[len] = (48 + rem) as u8;
        cur = cur / 10;
        len += 1;
    }
    while len > 0 {
        len -= 1;
        serial_putc(port, buf[len]);
    }
}

// Pure buffer-oriented formatting helpers (host-testable without hardware ports)
pub func fmt_u64_dec(v: u64, dst: *mut u8, cap: u64) -> u64 {
    if dst == null || cap == 0 { return 0; }
    unsafe {
        if v == 0 {
            if cap >= 2 {
                volatile_write8(dst, 48);
                volatile_write8((dst as u64 + 1) as *u8, 0);
                return 1;
            }
            volatile_write8(dst, 0);
            return 0;
        }
        var tmp: [u8; 24] = [0; 24];
        var n: u64 = 0;
        var cur = v;
        while cur > 0 && n < 24 {
            tmp[n] = (48 + (cur % 10) as u8) as u8;
            cur = cur / 10;
            n += 1;
        }
        var out_len: u64 = 0;
        while n > 0 && out_len + 1 < cap {
            n -= 1;
            volatile_write8((dst as u64 + out_len) as *u8, tmp[n]);
            out_len += 1;
        }
        volatile_write8((dst as u64 + out_len) as *u8, 0);
        return out_len;
    }
}

pub func fmt_hex64(v: u64, dst: *mut u8, cap: u64) -> u64 {
    if dst == null || cap < 3 { return 0; }
    unsafe {
        volatile_write8(dst, 48);
        volatile_write8((dst as u64 + 1) as *u8, 120);
        var idx: u64 = 2;
        var shift: i64 = 60;
        while shift >= 0 && idx + 1 < cap {
            let nib = ((v >> (shift as u64)) & 0x0F) as u8;
            var ch: u8 = (87 + nib) as u8;
            if nib < 10 { ch = (48 + nib) as u8; }
            volatile_write8((dst as u64 + idx) as *u8, ch);
            idx += 1;
            shift -= 4;
        }
        volatile_write8((dst as u64 + idx) as *u8, 0);
        return idx;
    }
}
