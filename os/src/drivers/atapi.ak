// Real ATAPI Optical Drive Driver (ISO-9660 2048-byte sectors via IDE PACKET + SCSI READ(10))
// Probes Primary (0x1F0/0x3F6) & Secondary (0x170/0x376) Master/Slave for ATAPI signature (0x14, 0xEB).

pub const ATAPI_PRIMARY_IO: u16     = 0x1F0;
pub const ATAPI_PRIMARY_CTRL: u16   = 0x3F6;
pub const ATAPI_SECONDARY_IO: u16   = 0x170;
pub const ATAPI_SECONDARY_CTRL: u16 = 0x376;

pub const ATAPI_SR_BSY: u8  = 0x80;
pub const ATAPI_SR_DRQ: u8  = 0x08;
pub const ATAPI_SR_ERR: u8  = 0x01;
pub const ATAPI_SR_DF: u8   = 0x20;
pub const ATAPI_CMD_PACKET: u8 = 0xA0;

@repr(C)
pub struct AtapiDrive {
    pub present: u32,
    pub io_base: u16,
    pub ctrl_base: u16,
    pub slave: u8,
    pub pad: u8,
    pub sectors_read: u64,
}

unsafe func atapi_delay400(ctrl: u16) -> void {
    inb(ctrl);
    inb(ctrl);
    inb(ctrl);
    inb(ctrl);
}

unsafe func atapi_wait_not_bsy(io: u16) -> bool {
    var spins: u64 = 0;
    while spins < 200000 {
        let st = inb(io + 7);
        if st == 0xFF { return false; }
        if (st & ATAPI_SR_BSY) == 0 { return true; }
        asm("pause");
        spins += 1;
    }
    return false;
}

unsafe func atapi_wait_drq(io: u16) -> bool {
    var spins: u64 = 0;
    while spins < 300000 {
        let st = inb(io + 7);
        if st == 0xFF { return false; }
        if (st & (ATAPI_SR_ERR | ATAPI_SR_DF)) != 0 { return false; }
        if (st & ATAPI_SR_BSY) == 0 && (st & ATAPI_SR_DRQ) != 0 { return true; }
        asm("pause");
        spins += 1;
    }
    return false;
}

unsafe func atapi_check_slot(io: u16, ctrl: u16, slave: bool) -> bool {
    var sel: u8 = 0xA0;
    if slave { sel = 0xB0; }
    outb(io + 6, sel);
    atapi_delay400(ctrl);
    // Reset drive registers via IDENTIFY to reveal ATAPI signature (0x14, 0xEB)
    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, 0xEC); // ATA IDENTIFY — ATAPI aborts and loads 0x14/0xEB into LBA mid/hi
    atapi_delay400(ctrl);
    let st = inb(io + 7);
    if st == 0 || st == 0xFF { return false; }
    atapi_wait_not_bsy(io);
    let mid = inb(io + 4);
    let hi = inb(io + 5);
    return mid == 0x14 && hi == 0xEB;
}

pub unsafe func atapi_detect(out: *mut AtapiDrive) -> bool {
    if out == null { return false; }
    (*out).present = 0;
    (*out).sectors_read = 0;

    // Check Secondary Master first (standard QEMU -cdrom location), then Secondary Slave, Primary Slave, Primary Master
    if atapi_check_slot(ATAPI_SECONDARY_IO, ATAPI_SECONDARY_CTRL, false) {
        (*out).present = 1; (*out).io_base = ATAPI_SECONDARY_IO; (*out).ctrl_base = ATAPI_SECONDARY_CTRL; (*out).slave = 0;
        return true;
    }
    if atapi_check_slot(ATAPI_SECONDARY_IO, ATAPI_SECONDARY_CTRL, true) {
        (*out).present = 1; (*out).io_base = ATAPI_SECONDARY_IO; (*out).ctrl_base = ATAPI_SECONDARY_CTRL; (*out).slave = 1;
        return true;
    }
    if atapi_check_slot(ATAPI_PRIMARY_IO, ATAPI_PRIMARY_CTRL, true) {
        (*out).present = 1; (*out).io_base = ATAPI_PRIMARY_IO; (*out).ctrl_base = ATAPI_PRIMARY_CTRL; (*out).slave = 1;
        return true;
    }
    if atapi_check_slot(ATAPI_PRIMARY_IO, ATAPI_PRIMARY_CTRL, false) {
        (*out).present = 1; (*out).io_base = ATAPI_PRIMARY_IO; (*out).ctrl_base = ATAPI_PRIMARY_CTRL; (*out).slave = 0;
        return true;
    }
    return false;
}

// Read one 2048-byte CD-ROM sector using ATAPI PACKET (0xA0) + SCSI READ(10) (0x28)
pub unsafe func atapi_read_sector2048(drv: *mut AtapiDrive, lba: u32, dst2048: *mut u8) -> bool {
    if drv == null || (*drv).present == 0 || dst2048 == null { return false; }
    let io = (*drv).io_base;
    let ctrl = (*drv).ctrl_base;
    var sel: u8 = 0xA0;
    if (*drv).slave != 0 { sel = 0xB0; }

    var attempt: u32 = 0;
    while attempt < 3 {
        if !atapi_wait_not_bsy(io) { attempt += 1; continue; }
        outb(io + 6, sel);
        atapi_delay400(ctrl);
        outb(io + 1, 0x00);      // Features: PIO
        outb(io + 4, 0x00);      // Byte count low  (2048 & 0xFF)
        outb(io + 5, 0x08);      // Byte count high (2048 >> 8)
        outb(io + 7, ATAPI_CMD_PACKET);
        if !atapi_wait_drq(io) { attempt += 1; continue; }

        // 12-byte SCSI READ(10) packet (6 little-endian 16-bit words)
        let w0: u16 = 0x0028; // opcode 0x28, flags 0
        let w1: u16 = (((lba >> 24) & 0xFF) as u16) | ((((lba >> 16) & 0xFF) as u16) << 8);
        let w2: u16 = (((lba >> 8) & 0xFF) as u16) | (((lba & 0xFF) as u16) << 8);
        let w3: u16 = 0x0000; // group=0, count hi=0
        let w4: u16 = 0x0001; // count lo=1 (Wait: byte 8=0x01, byte 9=0x00 -> LE word 0x0001)
        let w5: u16 = 0x0000;
        outw(io, w0);
        outw(io, w1);
        outw(io, w2);
        outw(io, w3);
        outw(io, w4);
        outw(io, w5);

        if !atapi_wait_drq(io) { attempt += 1; continue; }
        // Read byte count from controller (normally 2048)
        let cnt_lo = inb(io + 4) as u64;
        let cnt_hi = inb(io + 5) as u64;
        var bcnt = cnt_lo | (cnt_hi << 8);
        if bcnt == 0 || bcnt > 2048 { bcnt = 2048; }
        let words = bcnt / 2;
        var i: u64 = 0;
        while i < words {
            let w = inw(io);
            volatile_write16((dst2048 as u64 + i * 2) as *u8, w);
            i += 1;
        }
        atapi_wait_not_bsy(io);
        (*drv).sectors_read += 1;
        return true;
    }
    return false;
}
