// Block Device Abstraction: RAM Disk / ATA PIO (Primary IDE 0x1F0) / VirtIO-Blk

import "./virtio.ak";
import "./ata.ak";

pub const BLK_KIND_RAM: u32    = 0;
pub const BLK_KIND_ATA: u32    = 1;
pub const BLK_KIND_VIRTIO: u32 = 2;

pub const BLK_SECTOR_SIZE: u64 = 512;

// Primary ATA PIO ports
pub const ATA_DATA: u16      = 0x1F0;
pub const ATA_ERR: u16       = 0x1F1;
pub const ATA_SECCOUNT: u16  = 0x1F2;
pub const ATA_LBA_LO: u16    = 0x1F3;
pub const ATA_LBA_MID: u16   = 0x1F4;
pub const ATA_LBA_HI: u16    = 0x1F5;
pub const ATA_DRIVE_SEL: u16 = 0x1F6;
pub const ATA_CMD_STAT: u16  = 0x1F7;
pub const ATA_ALT_STAT: u16  = 0x3F6;

@repr(C)
pub struct BlkDevice {
    pub kind: u32,
    pub sector_size: u32,
    pub total_sectors: u64,
    pub ram_base: u64,
    pub io_base: u16,
    pub drive_sel: u8,
    pub ready: u8,
    pub reads: u64,
    pub writes: u64,
}

pub func blk_init_ramdisk(dev: *mut BlkDevice, buf_addr: u64, total_bytes: u64) -> bool {
    if dev == null || buf_addr == 0 || total_bytes < BLK_SECTOR_SIZE { return false; }
    unsafe {
        (*dev).kind = BLK_KIND_RAM;
        (*dev).sector_size = 512;
        (*dev).total_sectors = total_bytes / 512;
        (*dev).ram_base = buf_addr;
        (*dev).io_base = 0;
        (*dev).drive_sel = 0;
        (*dev).ready = 1;
        (*dev).reads = 0;
        (*dev).writes = 0;
    }
    return true;
}

unsafe func blk_ata_wait_not_bsy(io_base: u16) -> bool {
    var spins: u64 = 0;
    while spins < 100000 {
        let st = inb(io_base + 7);
        if st == 0xFF { return false; } // Floating bus (no drive)
        if (st & 0x80) == 0 { return true; }
        asm("pause");
        spins += 1;
    }
    return false;
}

unsafe func blk_ata_wait_drq(io_base: u16) -> bool {
    var spins: u64 = 0;
    while spins < 100000 {
        let st = inb(io_base + 7);
        if (st & 0x01) != 0 || (st & 0x20) != 0 { return false; } // ERR or DF
        if (st & 0x80) == 0 && (st & 0x08) != 0 { return true; }
        asm("pause");
        spins += 1;
    }
    return false;
}

pub unsafe func blk_probe_ata(dev: *mut BlkDevice, io_base: u16, slave: bool) -> bool {
    if dev == null { return false; }
    var dsel: u8 = 0xA0;
    if slave { dsel = 0xB0; }
    outb(io_base + 6, dsel);
    outb(io_base + 2, 0);
    outb(io_base + 3, 0);
    outb(io_base + 4, 0);
    outb(io_base + 5, 0);
    outb(io_base + 7, ATA_CMD_IDENTIFY);
    let status = inb(io_base + 7);
    if status == 0 || status == 0xFF { return false; }
    if !blk_ata_wait_not_bsy(io_base) { return false; }
    if inb(io_base + 4) != 0 || inb(io_base + 5) != 0 { return false; } // Not ATA (ATAPI/SATA)
    if !blk_ata_wait_drq(io_base) { return false; }

    var secs28: u64 = 0;
    var w: u64 = 0;
    while w < 256 {
        let word = inw(io_base);
        if w == 60 { secs28 = secs28 | (word as u64); }
        if w == 61 { secs28 = secs28 | ((word as u64) << 16); }
        w += 1;
    }
    if secs28 == 0 { secs28 = 2048; }

    (*dev).kind = BLK_KIND_ATA;
    (*dev).sector_size = 512;
    (*dev).total_sectors = secs28;
    (*dev).ram_base = 0;
    (*dev).io_base = io_base;
    if slave { (*dev).drive_sel = 0xF0; } else { (*dev).drive_sel = 0xE0; }
    (*dev).ready = 1;
    (*dev).reads = 0;
    (*dev).writes = 0;
    return true;
}

pub func blk_read_sector(dev: *mut BlkDevice, lba: u64, dst512: *mut u8) -> bool {
    if dev == null || dst512 == null { return false; }
    unsafe {
        if (*dev).ready == 0 || lba >= (*dev).total_sectors { return false; }
        if (*dev).kind == BLK_KIND_RAM {
            let src = (*dev).ram_base + lba * 512;
            var i: u64 = 0;
            while i < 512 {
                volatile_write64(((dst512 as u64) + i) as *u8, volatile_read64((src + i) as *u8));
                i += 8;
            }
            (*dev).reads += 1;
            return true;
        }
        if (*dev).kind == BLK_KIND_ATA {
            let base = (*dev).io_base;
            if !blk_ata_wait_not_bsy(base) { return false; }
            outb(base + 6, (*dev).drive_sel | (((lba >> 24) & 0x0F) as u8));
            outb(base + 2, 1);
            outb(base + 3, (lba & 0xFF) as u8);
            outb(base + 4, ((lba >> 8) & 0xFF) as u8);
            outb(base + 5, ((lba >> 16) & 0xFF) as u8);
            outb(base + 7, ATA_CMD_READ_PIO);
            if !blk_ata_wait_drq(base) { return false; }
            var w: u64 = 0;
            while w < 256 {
                let word = inw(base);
                volatile_write16(((dst512 as u64) + w * 2) as *u8, word);
                w += 1;
            }
            (*dev).reads += 1;
            return true;
        }
    }
    return false;
}

pub func blk_write_sector(dev: *mut BlkDevice, lba: u64, src512: *u8) -> bool {
    if dev == null || src512 == null { return false; }
    unsafe {
        if (*dev).ready == 0 || lba >= (*dev).total_sectors { return false; }
        if (*dev).kind == BLK_KIND_RAM {
            let dst = (*dev).ram_base + lba * 512;
            var i: u64 = 0;
            while i < 512 {
                volatile_write64((dst + i) as *u8, volatile_read64(((src512 as u64) + i) as *u8));
                i += 8;
            }
            (*dev).writes += 1;
            return true;
        }
        if (*dev).kind == BLK_KIND_ATA {
            let base = (*dev).io_base;
            if !blk_ata_wait_not_bsy(base) { return false; }
            outb(base + 6, (*dev).drive_sel | (((lba >> 24) & 0x0F) as u8));
            outb(base + 2, 1);
            outb(base + 3, (lba & 0xFF) as u8);
            outb(base + 4, ((lba >> 8) & 0xFF) as u8);
            outb(base + 5, ((lba >> 16) & 0xFF) as u8);
            outb(base + 7, ATA_CMD_WRITE_PIO);
            if !blk_ata_wait_drq(base) { return false; }
            var w: u64 = 0;
            while w < 256 {
                let word = volatile_read16(((src512 as u64) + w * 2) as *u8);
                outw(base, word);
                w += 1;
            }
            outb(base + 7, ATA_CMD_FLUSH);
            blk_ata_wait_not_bsy(base);
            (*dev).writes += 1;
            return true;
        }
    }
    return false;
}
