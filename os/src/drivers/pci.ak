// PCI Configuration Space Enumeration (Legacy 0xCF8/0xCFC & ECAM Address Decode)

pub const PCI_CONFIG_ADDR_PORT: u16 = 0xCF8;
pub const PCI_CONFIG_DATA_PORT: u16 = 0xCFC;

@repr(C)
pub struct PciDevice {
    pub bus: u8,
    pub dev: u8,
    pub fn_num: u8,
    pub irq_line: u8,
    pub vendor_id: u16,
    pub device_id: u16,
    pub class_code: u8,
    pub subclass: u8,
    pub prog_if: u8,
    pub header_type: u8,
    pub bar0: u32,
    pub bar1: u32,
}

pub func pci_cfg_addr(bus: u8, dev: u8, fn_num: u8, offset: u8) -> u32 {
    let b = (bus as u32) << 16;
    let d = ((dev & 0x1F) as u32) << 11;
    let f = ((fn_num & 0x07) as u32) << 8;
    let o = (offset & 0xFC) as u32;
    return 0x80000000 | b | d | f | o;
}

pub func pci_ecam_addr(ecam_base: u64, bus: u8, dev: u8, fn_num: u8, offset: u16) -> u64 {
    return ecam_base +
           ((bus as u64) << 20) +
           (((dev & 0x1F) as u64) << 15) +
           (((fn_num & 0x07) as u64) << 12) +
           ((offset & 0xFFC) as u64);
}

pub func pci_decode_header(
    bus: u8,
    dev: u8,
    fn_num: u8,
    reg0: u32,
    reg2: u32,
    reg3: u32,
    bar0: u32,
    bar1: u32,
    reg3c: u32,
    out: *mut PciDevice
) -> bool {
    let vendor = (reg0 & 0xFFFF) as u16;
    if vendor == 0xFFFF || vendor == 0x0000 { return false; }
    if out == null { return false; }
    unsafe {
        (*out).bus = bus;
        (*out).dev = dev;
        (*out).fn_num = fn_num;
        (*out).vendor_id = vendor;
        (*out).device_id = ((reg0 >> 16) & 0xFFFF) as u16;
        (*out).prog_if = ((reg2 >> 8) & 0xFF) as u8;
        (*out).subclass = ((reg2 >> 16) & 0xFF) as u8;
        (*out).class_code = ((reg2 >> 24) & 0xFF) as u8;
        (*out).header_type = ((reg3 >> 16) & 0xFF) as u8;
        (*out).bar0 = bar0;
        (*out).bar1 = bar1;
        (*out).irq_line = (reg3c & 0xFF) as u8;
    }
    return true;
}

pub unsafe func pci_read32(bus: u8, dev: u8, fn_num: u8, offset: u8) -> u32 {
    outl(PCI_CONFIG_ADDR_PORT, pci_cfg_addr(bus, dev, fn_num, offset));
    return inl(PCI_CONFIG_DATA_PORT);
}

pub unsafe func pci_write32(bus: u8, dev: u8, fn_num: u8, offset: u8, val: u32) -> void {
    outl(PCI_CONFIG_ADDR_PORT, pci_cfg_addr(bus, dev, fn_num, offset));
    outl(PCI_CONFIG_DATA_PORT, val);
}

pub unsafe func pci_enable_bus_master(bus: u8, dev: u8, fn_num: u8) -> u32 {
    let cmd = pci_read32(bus, dev, fn_num, 0x04);
    let updated = cmd | 0x07; // I/O + Memory Space + Bus Master Enable
    pci_write32(bus, dev, fn_num, 0x04, updated);
    return updated;
}

pub unsafe func pci_scan_bus(bus: u8, out_arr: *mut PciDevice, cap: u64) -> u64 {
    if out_arr == null || cap == 0 { return 0; }
    var count: u64 = 0;
    var dev: u8 = 0;
    while dev < 32 && count < cap {
        let r0_0 = pci_read32(bus, dev, 0, 0x00);
        if (r0_0 & 0xFFFF) != 0xFFFF {
            let r3_0 = pci_read32(bus, dev, 0, 0x0C);
            var max_fn: u8 = 1;
            if ((r3_0 >> 16) & 0x80) != 0 { max_fn = 8; }
            var fn_i: u8 = 0;
            while fn_i < max_fn && count < cap {
                let r0 = pci_read32(bus, dev, fn_i, 0x00);
                if (r0 & 0xFFFF) != 0xFFFF {
                    let r2 = pci_read32(bus, dev, fn_i, 0x08);
                    let r3 = pci_read32(bus, dev, fn_i, 0x0C);
                    let b0 = pci_read32(bus, dev, fn_i, 0x10);
                    let b1 = pci_read32(bus, dev, fn_i, 0x14);
                    let r3c = pci_read32(bus, dev, fn_i, 0x3C);
                    let slot = (out_arr as u64 + count * 20) as *mut PciDevice;
                    if pci_decode_header(bus, dev, fn_i, r0, r2, r3, b0, b1, r3c, slot) {
                        count += 1;
                    }
                }
                fn_i += 1;
            }
        }
        dev += 1;
    }
    return count;
}
