// WP6 — CMOS Real-Time Clock (MC146818) Driver & Unix Epoch Converter

pub const CMOS_ADDR_PORT: u16 = 0x70;
pub const CMOS_DATA_PORT: u16 = 0x71;

@repr(C)
pub struct RtcDateTime {
    pub year: u16,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
    pub second: u8,
    pub pad: u8,
}

pub func bcd_to_bin(val: u8) -> u8 {
    return (val & 0x0F) + ((val >> 4) * 10);
}

pub func is_leap_year(y: u64) -> bool {
    return ((y % 4) == 0 && (y % 100) != 0) || ((y % 400) == 0);
}

pub func rtc_to_unix_sec(dt: *RtcDateTime) -> u64 {
    if dt == null { return 0; }
    unsafe {
        let y = (*dt).year as u64;
        if y < 1970 { return 0; }
        var days: u64 = 0;
        var cur_y: u64 = 1970;
        while cur_y < y {
            if is_leap_year(cur_y) { days += 366; } else { days += 365; }
            cur_y += 1;
        }
        var mdays: [u64; 12] = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
        if is_leap_year(y) { mdays[1] = 29; }
        var m: u64 = 1;
        while m < ((*dt).month as u64) && m <= 12 {
            days += mdays[m - 1];
            m += 1;
        }
        if (*dt).day > 0 { days += ((*dt).day as u64) - 1; }
        return days * 86400 +
               ((*dt).hour as u64) * 3600 +
               ((*dt).minute as u64) * 60 +
               ((*dt).second as u64);
    }
}

pub unsafe func cmos_read_reg(reg: u8) -> u8 {
    outb(CMOS_ADDR_PORT, reg | 0x80); // Keep NMI disabled while selecting
    return inb(CMOS_DATA_PORT);
}

pub unsafe func rtc_read_datetime(out: *mut RtcDateTime) -> bool {
    if out == null { return false; }
    var spins: u64 = 0;
    while (cmos_read_reg(0x0A) & 0x80) != 0 && spins < 10000 {
        asm("pause");
        spins += 1;
    }
    var sec = cmos_read_reg(0x00);
    var min = cmos_read_reg(0x02);
    var hr = cmos_read_reg(0x04);
    var day = cmos_read_reg(0x07);
    var mon = cmos_read_reg(0x08);
    var yr = cmos_read_reg(0x09);
    let reg_b = cmos_read_reg(0x0B);

    if (reg_b & 0x04) == 0 {
        sec = bcd_to_bin(sec);
        min = bcd_to_bin(min);
        let pm = (hr & 0x80) != 0;
        hr = bcd_to_bin(hr & 0x7F);
        if pm && (reg_b & 0x02) == 0 { hr = (hr + 12) % 24; }
        day = bcd_to_bin(day);
        mon = bcd_to_bin(mon);
        yr = bcd_to_bin(yr);
    }
    (*out).second = sec;
    (*out).minute = min;
    (*out).hour = hr;
    (*out).day = day;
    (*out).month = mon;
    (*out).year = 2000 + (yr as u16);
    (*out).pad = 0;
    return true;
}
