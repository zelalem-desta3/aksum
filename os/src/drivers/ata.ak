// WP6 — ATA PIO Block Driver (Primary Bus 0x1F0/0x3F6, IDENTIFY, LBA28 R/W)

pub const ATA_PRIMARY_IO: u16   = 0x1F0;
pub const ATA_PRIMARY_CTRL: u16 = 0x3F6;

pub const ATA_SR_BSY: u8  = 0x80;
pub const ATA_SR_DRDY: u8 = 0x40;
pub const ATA_SR_DF: u8   = 0x20;
pub const ATA_SR_DRQ: u8  = 0x08;
pub const ATA_SR_ERR: u8  = 0x01;

pub const ATA_CMD_READ_PIO: u8  = 0x20;
pub const ATA_CMD_WRITE_PIO: u8 = 0x30;
pub const ATA_CMD_FLUSH: u8     = 0xE7;
pub const ATA_CMD_IDENTIFY: u8  = 0xEC;

@repr(C)
pub struct AtaDriveInfo {
    pub present: u32,
    pub io_base: u16,
    pub ctrl_base: u16,
    pub slave: u8,
    pub lba48: u8,
    pub pad: u16,
    pub sectors: u64,
    pub model: [u8; 44],
}

pub func ata_parse_identify(words256: *u16, out: *mut AtaDriveInfo) -> bool {
    if words256 == null || out == null { return false; }
    let w = words256 as u64;
    unsafe {
        let w0 = volatile_read16(w as *u8);
        if w0 == 0 || w0 == 0xFFFF {
            (*out).present = 0;
            return false;
        }
        (*out).present = 1;
        // Words 60-61: LBA28 sector count
        let lba28_lo = volatile_read16((w + 60 * 2) as *u8) as u64;
        let lba28_hi = volatile_read16((w + 61 * 2) as *u8) as u64;
        var sectors = lba28_lo | (lba28_hi << 16);
        let cmd83 = volatile_read16((w + 83 * 2) as *u8);
        if (cmd83 & (1 << 10)) != 0 {
            (*out).lba48 = 1;
            let s0 = volatile_read16((w + 100 * 2) as *u8) as u64;
            let s1 = volatile_read16((w + 101 * 2) as *u8) as u64;
            let s2 = volatile_read16((w + 102 * 2) as *u8) as u64;
            let s3 = volatile_read16((w + 103 * 2) as *u8) as u64;
            let lba48_s = s0 | (s1 << 16) | (s2 << 32) | (s3 << 48);
            if lba48_s > sectors { sectors = lba48_s; }
        } else {
            (*out).lba48 = 0;
        }
        (*out).sectors = sectors;

        // Model string: words 27..46 (big-endian byte order per 16-bit word)
        var i: u64 = 0;
        while i < 20 {
            let word = volatile_read16((w + (27 + i) * 2) as *u8);
            (*out).model[i * 2] = ((word >> 8) & 0xFF) as u8;
            (*out).model[i * 2 + 1] = (word & 0xFF) as u8;
            i += 1;
        }
        (*out).model[40] = 0;
    }
    return true;
}

unsafe func ata_wait_not_bsy(io: u16) -> bool {
    var spins: u64 = 0;
    while spins < 100000 {
        let st = inb(io + 7);
        if st == 0xFF { return false; } // Floating bus (no drive)
        if (st & ATA_SR_BSY) == 0 { return true; }
        spins += 1;
    }
    return false;
}

unsafe func ata_wait_drq(io: u16) -> bool {
    var spins: u64 = 0;
    while spins < 100000 {
        let st = inb(io + 7);
        if (st & (ATA_SR_ERR | ATA_SR_DF)) != 0 { return false; }
        if (st & ATA_SR_BSY) == 0 && (st & ATA_SR_DRQ) != 0 { return true; }
        spins += 1;
    }
    return false;
}

@repr(C)
struct AtaIdentifyScratch {
    words: [u16; 256],
}

pub unsafe func ata_identify(io: u16, slave: bool, out: *mut AtaDriveInfo) -> bool {
    if out == null { return false; }
    (*out).present = 0;
    (*out).io_base = io;
    if slave { (*out).slave = 1; } else { (*out).slave = 0; }
    var sel: u8 = 0xA0;
    if slave { sel = 0xB0; }
    outb(io + 6, sel);
    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, ATA_CMD_IDENTIFY);
    let st = inb(io + 7);
    if st == 0 || st == 0xFF { return false; }
    if !ata_wait_not_bsy(io) { return false; }
    if inb(io + 4) != 0 || inb(io + 5) != 0 { return false; } // ATAPI/SATA non-ATA
    if !ata_wait_drq(io) { return false; }

    var sc: AtaIdentifyScratch = AtaIdentifyScratch { words: [0; 256] };
    var i: u64 = 0;
    while i < 256 {
        sc.words[i] = inw(io);
        i += 1;
    }
    return ata_parse_identify(&raw sc.words[0], out);
}

pub unsafe func ata_read_sector28(io: u16, slave: bool, lba: u32, dst512: *mut u8) -> bool {
    if dst512 == null { return false; }
    if !ata_wait_not_bsy(io) { return false; }
    var drv: u8 = 0xE0;
    if slave { drv = 0xF0; }
    outb(io + 6, drv | (((lba >> 24) & 0x0F) as u8));
    outb(io + 2, 1);
    outb(io + 3, (lba & 0xFF) as u8);
    outb(io + 4, ((lba >> 8) & 0xFF) as u8);
    outb(io + 5, ((lba >> 16) & 0xFF) as u8);
    outb(io + 7, ATA_CMD_READ_PIO);
    if !ata_wait_drq(io) { return false; }
    var i: u64 = 0;
    while i < 256 {
        let w = inw(io);
        volatile_write16((dst512 as u64 + i * 2) as *u8, w);
        i += 1;
    }
    return true;
}

pub unsafe func ata_write_sector28(io: u16, slave: bool, lba: u32, src512: *u8) -> bool {
    if src512 == null { return false; }
    if !ata_wait_not_bsy(io) { return false; }
    var drv: u8 = 0xE0;
    if slave { drv = 0xF0; }
    outb(io + 6, drv | (((lba >> 24) & 0x0F) as u8));
    outb(io + 2, 1);
    outb(io + 3, (lba & 0xFF) as u8);
    outb(io + 4, ((lba >> 8) & 0xFF) as u8);
    outb(io + 5, ((lba >> 16) & 0xFF) as u8);
    outb(io + 7, ATA_CMD_WRITE_PIO);
    if !ata_wait_drq(io) { return false; }
    var i: u64 = 0;
    while i < 256 {
        let w = volatile_read16((src512 as u64 + i * 2) as *u8);
        outw(io, w);
        i += 1;
    }
    outb(io + 7, ATA_CMD_FLUSH);
    ata_wait_not_bsy(io);
    return true;
}
