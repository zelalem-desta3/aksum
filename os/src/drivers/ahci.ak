// Real AHCI (SATA) Host Bus Adapter Driver for x86-64 Bare-Metal & QEMU ich9-ahci
// PCI class 0x01 / subclass 0x06 / prog_if 0x01 (e.g. Intel ICH9 0x8086:0x2922)
// Implements: ABAR BAR5 mapping, port detection, IDENTIFY (0xEC), READ DMA EXT (0x25),
// WRITE DMA EXT (0x35), TFES error detection, and bounded timeout handling.

import "./pci.ak";

pub const AHCI_SIG_ATA: u32   = 0x00000101;
pub const AHCI_SIG_ATAPI: u32 = 0xEB140101;

// HBA Generic Host Control registers
pub const AHCI_CAP: u64 = 0x00;
pub const AHCI_GHC: u64 = 0x04;
pub const AHCI_IS: u64  = 0x08;
pub const AHCI_PI: u64  = 0x0C;
pub const AHCI_VS: u64  = 0x10;

// Port register offsets (base = 0x100 + port * 0x80)
pub const AHCI_PxCLB: u64   = 0x00;
pub const AHCI_PxCLBU: u64  = 0x04;
pub const AHCI_PxFB: u64    = 0x08;
pub const AHCI_PxFBU: u64   = 0x0C;
pub const AHCI_PxIS: u64    = 0x10;
pub const AHCI_PxIE: u64    = 0x14;
pub const AHCI_PxCMD: u64   = 0x18;
pub const AHCI_PxTFD: u64   = 0x20;
pub const AHCI_PxSIG: u64   = 0x24;
pub const AHCI_PxSSTS: u64  = 0x28;
pub const AHCI_PxSERR: u64  = 0x30;
pub const AHCI_PxCI: u64    = 0x38;

pub const AHCI_ERR_OK: i32       = 0;
pub const AHCI_ERR_NODEV: i32    = -19;
pub const AHCI_ERR_IO: i32       = -5;
pub const AHCI_ERR_TIMEOUT: i32  = -110;
pub const AHCI_ERR_BOUNDS: i32   = -22;

@repr(C)
pub struct AhciController {
    pub present: u32,
    pub port_num: u32,
    pub version: u32,
    pub ports_impl: u32,
    pub mmio_base: u64,
    pub clb_va: u64,
    pub fb_va: u64,
    pub ctbl_va: u64,
    pub data_va: u64,
    pub clb_pa: u64,
    pub fb_pa: u64,
    pub ctbl_pa: u64,
    pub data_pa: u64,
    pub total_sectors: u64,
    pub read_ops: u64,
    pub write_ops: u64,
    pub err_count: u64,
    pub model: [u8; 41],
    pub pad: [u8; 7],
}

unsafe func ahci_rd(base: u64, off: u64) -> u32 {
    return volatile_read32((base + off) as *u8);
}

unsafe func ahci_wr(base: u64, off: u64, val: u32) -> void {
    volatile_write32((base + off) as *u8, val);
}

unsafe func ahci_port_base(ctrl: *AhciController) -> u64 {
    return (*ctrl).mmio_base + 0x100 + ((*ctrl).port_num as u64) * 0x80;
}

unsafe func ahci_stop_cmd(pbase: u64) -> void {
    var cmd = ahci_rd(pbase, AHCI_PxCMD);
    cmd = cmd & (0xFFFFFFFF ^ ((1 << 0) | (1 << 4))); // clear ST, FRE
    ahci_wr(pbase, AHCI_PxCMD, cmd);
    var spins: u64 = 0;
    while spins < 200000 {
        let c = ahci_rd(pbase, AHCI_PxCMD);
        if (c & ((1 << 14) | (1 << 15))) == 0 { break; } // FR, CR clear
        asm("pause");
        spins += 1;
    }
}

unsafe func ahci_start_cmd(pbase: u64) -> void {
    var spins: u64 = 0;
    while (ahci_rd(pbase, AHCI_PxCMD) & (1 << 15)) != 0 && spins < 200000 {
        asm("pause");
        spins += 1;
    }
    let cmd = ahci_rd(pbase, AHCI_PxCMD);
    ahci_wr(pbase, AHCI_PxCMD, cmd | (1 << 4) | (1 << 0)); // FRE | ST
}

unsafe func ahci_issue_slot0(ctrl: *mut AhciController, fis_cmd: u8, lba: u64, count: u16, is_write: bool, bytes: u32) -> i32 {
    let pbase = ahci_port_base(ctrl as *AhciController);
    // Clear interrupt/error status
    ahci_wr(pbase, AHCI_PxIS, 0xFFFFFFFF);
    ahci_wr(pbase, AHCI_PxSERR, 0xFFFFFFFF);

    // Wait for BSY/DRQ clear
    var wait: u64 = 0;
    while (ahci_rd(pbase, AHCI_PxTFD) & 0x88) != 0 && wait < 300000 {
        asm("pause");
        wait += 1;
    }
    if wait >= 300000 {
        (*ctrl).err_count += 1;
        return AHCI_ERR_TIMEOUT;
    }

    // Build Command Header 0 (32 bytes at clb_va)
    let hdr = (*ctrl).clb_va;
    var i: u64 = 0;
    while i < 32 { volatile_write8((hdr + i) as *u8, 0); i += 1; }
    var flags: u16 = 5; // CFL = 5 DWORDs (20 bytes H2D FIS)
    if is_write { flags = flags | (1 << 6); } // W bit
    volatile_write16((hdr + 0) as *u8, flags);
    volatile_write16((hdr + 2) as *u8, 1); // PRDTL = 1 entry
    volatile_write32((hdr + 4) as *u8, 0); // PRDBC = 0
    volatile_write32((hdr + 8) as *u8, ((*ctrl).ctbl_pa & 0xFFFFFFFF) as u32);
    volatile_write32((hdr + 12) as *u8, (((*ctrl).ctbl_pa >> 32) & 0xFFFFFFFF) as u32);

    // Build Command Table (FIS at +0x00, PRDT[0] at +0x80)
    let ct = (*ctrl).ctbl_va;
    i = 0;
    while i < 256 { volatile_write8((ct + i) as *u8, 0); i += 1; }

    // Register H2D FIS (type 0x27)
    volatile_write8((ct + 0) as *u8, 0x27);
    volatile_write8((ct + 1) as *u8, 0x80); // C=1 (command)
    volatile_write8((ct + 2) as *u8, fis_cmd);
    volatile_write8((ct + 3) as *u8, 0);    // features
    volatile_write8((ct + 4) as *u8, (lba & 0xFF) as u8);
    volatile_write8((ct + 5) as *u8, ((lba >> 8) & 0xFF) as u8);
    volatile_write8((ct + 6) as *u8, ((lba >> 16) & 0xFF) as u8);
    volatile_write8((ct + 7) as *u8, 0x40); // LBA mode
    volatile_write8((ct + 8) as *u8, ((lba >> 24) & 0xFF) as u8);
    volatile_write8((ct + 9) as *u8, ((lba >> 32) & 0xFF) as u8);
    volatile_write8((ct + 10) as *u8, ((lba >> 40) & 0xFF) as u8);
    volatile_write8((ct + 11) as *u8, 0);   // features high
    volatile_write8((ct + 12) as *u8, (count & 0xFF) as u8);
    volatile_write8((ct + 13) as *u8, ((count >> 8) & 0xFF) as u8);

    // PRDT entry 0 at ct + 0x80
    volatile_write32((ct + 0x80) as *u8, ((*ctrl).data_pa & 0xFFFFFFFF) as u32);
    volatile_write32((ct + 0x84) as *u8, (((*ctrl).data_pa >> 32) & 0xFFFFFFFF) as u32);
    volatile_write32((ct + 0x88) as *u8, 0);
    volatile_write32((ct + 0x8C) as *u8, (bytes - 1) | (1 << 31));

    mfence();
    ahci_wr(pbase, AHCI_PxCI, 1); // issue slot 0

    var spins: u64 = 0;
    while spins < 800000 {
        let ci = ahci_rd(pbase, AHCI_PxCI);
        let isr = ahci_rd(pbase, AHCI_PxIS);
        if (isr & (1 << 30)) != 0 { // TFES (Task File Error Status)
            (*ctrl).err_count += 1;
            ahci_wr(pbase, AHCI_PxIS, 0xFFFFFFFF);
            return AHCI_ERR_IO;
        }
        if (ci & 1) == 0 {
            mfence();
            return AHCI_ERR_OK;
        }
        asm("pause");
        spins += 1;
    }
    (*ctrl).err_count += 1;
    return AHCI_ERR_TIMEOUT;
}

pub unsafe func ahci_init(
    ctrl: *mut AhciController,
    pci_devs: *PciDevice,
    pci_cnt: u64,
    hhdm_off: u64,
    clb_va: u64, clb_pa: u64,
    fb_va: u64, fb_pa: u64,
    ctbl_va: u64, ctbl_pa: u64,
    data_va: u64, data_pa: u64
) -> bool {
    if ctrl == null || pci_devs == null { return false; }
    (*ctrl).present = 0;
    (*ctrl).total_sectors = 0;
    (*ctrl).read_ops = 0;
    (*ctrl).write_ops = 0;
    (*ctrl).err_count = 0;
    (*ctrl).model[0] = 0;

    var found = false;
    var bus: u8 = 0;
    var dev: u8 = 0;
    var fn_num: u8 = 0;
    var i: u64 = 0;
    while i < pci_cnt {
        let pd = ((pci_devs as u64) + i * 20) as *PciDevice;
        if (*pd).class_code == 0x01 && (*pd).subclass == 0x06 && (*pd).prog_if == 0x01 {
            bus = (*pd).bus;
            dev = (*pd).dev;
            fn_num = (*pd).fn_num;
            found = true;
            break;
        }
        i += 1;
    }
    if !found { return false; }

    pci_enable_bus_master(bus, dev, fn_num);
    let bar5 = pci_read32(bus, dev, fn_num, 0x24) & 0xFFFFFFF0;
    if bar5 == 0 { return false; }

    let mmio = hhdm_off + (bar5 as u64);
    (*ctrl).mmio_base = mmio;
    (*ctrl).clb_va = clb_va; (*ctrl).clb_pa = clb_pa;
    (*ctrl).fb_va = fb_va;   (*ctrl).fb_pa = fb_pa;
    (*ctrl).ctbl_va = ctbl_va; (*ctrl).ctbl_pa = ctbl_pa;
    (*ctrl).data_va = data_va; (*ctrl).data_pa = data_pa;

    // Enable AHCI mode (GHC.AE = bit 31)
    let ghc = ahci_rd(mmio, AHCI_GHC);
    ahci_wr(mmio, AHCI_GHC, ghc | (1 << 31));
    (*ctrl).version = ahci_rd(mmio, AHCI_VS);
    let pi = ahci_rd(mmio, AHCI_PI);
    (*ctrl).ports_impl = pi;

    var port: u32 = 0;
    var found_port = false;
    while port < 32 {
        if (pi & ((1 as u32) << port)) != 0 {
            let pbase = mmio + 0x100 + (port as u64) * 0x80;
            let ssts = ahci_rd(pbase, AHCI_PxSSTS);
            let det = ssts & 0x0F;
            let sig = ahci_rd(pbase, AHCI_PxSIG);
            if det == 3 && sig == AHCI_SIG_ATA {
                (*ctrl).port_num = port;
                found_port = true;
                break;
            }
        }
        port += 1;
    }
    if !found_port { return false; }

    let pbase = ahci_port_base(ctrl as *AhciController);
    ahci_stop_cmd(pbase);
    var z: u64 = 0;
    while z < 1024 { volatile_write8((clb_va + z) as *u8, 0); z += 1; }
    z = 0;
    while z < 256 { volatile_write8((fb_va + z) as *u8, 0); z += 1; }

    ahci_wr(pbase, AHCI_PxCLB, (clb_pa & 0xFFFFFFFF) as u32);
    ahci_wr(pbase, AHCI_PxCLBU, ((clb_pa >> 32) & 0xFFFFFFFF) as u32);
    ahci_wr(pbase, AHCI_PxFB, (fb_pa & 0xFFFFFFFF) as u32);
    ahci_wr(pbase, AHCI_PxFBU, ((fb_pa >> 32) & 0xFFFFFFFF) as u32);
    ahci_wr(pbase, AHCI_PxSERR, 0xFFFFFFFF);
    ahci_wr(pbase, AHCI_PxIS, 0xFFFFFFFF);
    ahci_start_cmd(pbase);

    // Run IDENTIFY DEVICE (0xEC)
    let rc = ahci_issue_slot0(ctrl, 0xEC, 0, 1, false, 512);
    if rc != AHCI_ERR_OK { return false; }

    // Words 100..103 = 48-bit LBA max sectors
    let lo = volatile_read32((data_va + 200) as *u8) as u64;
    let hi = volatile_read32((data_va + 204) as *u8) as u64;
    (*ctrl).total_sectors = lo | (hi << 32);
    if (*ctrl).total_sectors == 0 {
        (*ctrl).total_sectors = volatile_read32((data_va + 120) as *u8) as u64; // words 60..61
    }

    // Words 27..46 (byte offset 54..93) = model string (byte-swapped pairs)
    var m: u64 = 0;
    while m < 40 {
        let a = volatile_read8((data_va + 54 + m + 1) as *u8);
        let b = volatile_read8((data_va + 54 + m) as *u8);
        (*ctrl).model[m] = a;
        (*ctrl).model[m + 1] = b;
        m += 2;
    }
    (*ctrl).model[40] = 0;
    // Trim trailing spaces
    var end_i: i64 = 39;
    while end_i >= 0 && (*ctrl).model[end_i as u64] == 32 {
        (*ctrl).model[end_i as u64] = 0;
        end_i -= 1;
    }

    (*ctrl).present = 1;
    return true;
}

pub unsafe func ahci_read_sector(ctrl: *mut AhciController, lba: u64, dst512: *mut u8) -> i32 {
    if ctrl == null || (*ctrl).present == 0 || dst512 == null { return AHCI_ERR_NODEV; }
    if lba >= (*ctrl).total_sectors { return AHCI_ERR_BOUNDS; }
    let rc = ahci_issue_slot0(ctrl, 0x25, lba, 1, false, 512); // READ DMA EXT
    if rc != AHCI_ERR_OK { return rc; }
    var i: u64 = 0;
    while i < 512 {
        volatile_write8(((dst512 as u64) + i) as *u8, volatile_read8(((*ctrl).data_va + i) as *u8));
        i += 1;
    }
    (*ctrl).read_ops += 1;
    return AHCI_ERR_OK;
}

pub unsafe func ahci_write_sector(ctrl: *mut AhciController, lba: u64, src512: *u8) -> i32 {
    if ctrl == null || (*ctrl).present == 0 || src512 == null { return AHCI_ERR_NODEV; }
    if lba >= (*ctrl).total_sectors { return AHCI_ERR_BOUNDS; }
    var i: u64 = 0;
    while i < 512 {
        volatile_write8(((*ctrl).data_va + i) as *u8, volatile_read8(((src512 as u64) + i) as *u8));
        i += 1;
    }
    let rc = ahci_issue_slot0(ctrl, 0x35, lba, 1, true, 512); // WRITE DMA EXT
    if rc != AHCI_ERR_OK { return rc; }
    (*ctrl).write_ops += 1;
    return AHCI_ERR_OK;
}
