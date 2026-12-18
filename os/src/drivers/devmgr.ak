// WP6 — Unified Device Manager, PCI Driver Matching, BAR/IRQ Resource Tracking,
// Driver Lifecycle (probe/active/suspend/error recovery), & Userspace /dev Registry

import "./pci.ak";

pub const MAX_DEV_NODES: u64  = 32;
pub const MAX_DEV_DRIVERS: u64 = 16;

pub const BUS_ISA: u32    = 1;
pub const BUS_PCI: u32    = 2;
pub const BUS_ACPI: u32   = 3;
pub const BUS_VIRTIO: u32 = 4;

pub const DEV_STATE_UNBOUND: u32   = 0;
pub const DEV_STATE_BOUND: u32     = 1;
pub const DEV_STATE_ACTIVE: u32    = 2;
pub const DEV_STATE_SUSPENDED: u32 = 3;
pub const DEV_STATE_ERROR: u32     = 4;

@repr(C)
pub struct DriverDesc {
    pub id: u32,
    pub active: u32,
    pub vendor_match: u16, // 0xFFFF = wildcard
    pub device_match: u16, // 0xFFFF = wildcard
    pub class_match: u8,   // 0xFF = wildcard
    pub subclass_match: u8,
    pub pad: u16,
    pub name: [u8; 24],
}

@repr(C)
pub struct DevNode {
    pub id: u32,
    pub in_use: u32,
    pub parent_id: u32,
    pub bus_type: u32,
    pub vendor_id: u16,
    pub device_id: u16,
    pub class_code: u8,
    pub subclass: u8,
    pub irq_line: u8,
    pub state: u8,
    pub driver_id: u32,
    pub error_count: u32,
    pub bar0: u64,
    pub bar0_size: u64,
    pub name: [u8; 24],
}

@repr(C)
pub struct DeviceManager {
    pub devs: [DevNode; 32],
    pub drivers: [DriverDesc; 16],
    pub dev_count: u32,
    pub driver_count: u32,
    pub irq_alloc_mask: u32,
    pub next_dev_id: u32,
}

func dm_copy_str(dst: *mut u8, src: str, cap: u64) -> void {
    let p = src as *u8;
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap {
            let c = volatile_read8((p as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + i) as *u8, 0);
    }
}

pub func devmgr_init(dm: *mut DeviceManager) -> void {
    if dm == null { return; }
    unsafe {
        (*dm).dev_count = 0;
        (*dm).driver_count = 0;
        (*dm).irq_alloc_mask = 0x00000007; // IRQ0,1,2 reserved (PIT/KBD/Cascade)
        (*dm).next_dev_id = 1;
        var i: u64 = 0;
        while i < MAX_DEV_NODES {
            (*dm).devs[i].in_use = 0;
            (*dm).devs[i].id = 0;
            i += 1;
        }
        i = 0;
        while i < MAX_DEV_DRIVERS {
            (*dm).drivers[i].active = 0;
            (*dm).drivers[i].id = 0;
            i += 1;
        }
    }
}

pub func devmgr_register_driver(
    dm: *mut DeviceManager,
    vendor_match: u16,
    device_match: u16,
    class_match: u8,
    subclass_match: u8,
    name: str
) -> u32 {
    if dm == null { return 0; }
    unsafe {
        let idx = (*dm).driver_count as u64;
        if idx >= MAX_DEV_DRIVERS { return 0; }
        let id = (*dm).driver_count + 1;
        (*dm).drivers[idx].id = id;
        (*dm).drivers[idx].active = 1;
        (*dm).drivers[idx].vendor_match = vendor_match;
        (*dm).drivers[idx].device_match = device_match;
        (*dm).drivers[idx].class_match = class_match;
        (*dm).drivers[idx].subclass_match = subclass_match;
        dm_copy_str(&raw mut (*dm).drivers[idx].name[0], name, 24);
        (*dm).driver_count += 1;
        return id;
    }
}

// Check BAR overlap against existing bound devices
pub func devmgr_bar_available(dm: *DeviceManager, bar_addr: u64, bar_sz: u64) -> bool {
    if dm == null || bar_addr == 0 || bar_sz == 0 { return true; }
    let end_a = bar_addr + bar_sz;
    unsafe {
        var i: u64 = 0;
        while i < MAX_DEV_NODES {
            if (*dm).devs[i].in_use != 0 && (*dm).devs[i].bar0 != 0 && (*dm).devs[i].bar0_size != 0 {
                let s = (*dm).devs[i].bar0;
                let e = s + (*dm).devs[i].bar0_size;
                if bar_addr < e && end_a > s { return false; }
            }
            i += 1;
        }
    }
    return true;
}

pub func devmgr_alloc_irq(dm: *mut DeviceManager, preferred_irq: u8) -> i32 {
    if dm == null { return -1; }
    unsafe {
        if preferred_irq >= 3 && preferred_irq < 32 {
            let bit = (1 as u32) << (preferred_irq as u32);
            if ((*dm).irq_alloc_mask & bit) == 0 {
                (*dm).irq_alloc_mask = (*dm).irq_alloc_mask | bit;
                return preferred_irq as i32;
            }
        }
        var irq: u32 = 3;
        while irq < 32 {
            let bit = (1 as u32) << irq;
            if ((*dm).irq_alloc_mask & bit) == 0 {
                (*dm).irq_alloc_mask = (*dm).irq_alloc_mask | bit;
                return irq as i32;
            }
            irq += 1;
        }
    }
    return -1;
}

pub func devmgr_add_pci_device(dm: *mut DeviceManager, pci: *PciDevice, parent_id: u32, bar0_size: u64, name: str) -> u32 {
    if dm == null || pci == null { return 0; }
    unsafe {
        let idx = (*dm).dev_count as u64;
        if idx >= MAX_DEV_NODES { return 0; }
        let bar_val = ((*pci).bar0 & 0xFFFFFFF0) as u64;
        if !devmgr_bar_available(dm as *DeviceManager, bar_val, bar0_size) { return 0; }

        let id = (*dm).next_dev_id;
        (*dm).next_dev_id += 1;
        (*dm).devs[idx].id = id;
        (*dm).devs[idx].in_use = 1;
        (*dm).devs[idx].parent_id = parent_id;
        (*dm).devs[idx].bus_type = BUS_PCI;
        (*dm).devs[idx].vendor_id = (*pci).vendor_id;
        (*dm).devs[idx].device_id = (*pci).device_id;
        (*dm).devs[idx].class_code = (*pci).class_code;
        (*dm).devs[idx].subclass = (*pci).subclass;
        let irq = devmgr_alloc_irq(dm, (*pci).irq_line);
        if irq >= 0 { (*dm).devs[idx].irq_line = irq as u8; } else { (*dm).devs[idx].irq_line = (*pci).irq_line; }
        (*dm).devs[idx].state = DEV_STATE_UNBOUND as u8;
        (*dm).devs[idx].driver_id = 0;
        (*dm).devs[idx].error_count = 0;
        (*dm).devs[idx].bar0 = bar_val;
        (*dm).devs[idx].bar0_size = bar0_size;
        dm_copy_str(&raw mut (*dm).devs[idx].name[0], name, 24);
        (*dm).dev_count += 1;
        return id;
    }
}

pub func devmgr_probe_and_bind_all(dm: *mut DeviceManager) -> u32 {
    if dm == null { return 0; }
    var bound: u32 = 0;
    unsafe {
        var i: u64 = 0;
        while i < ((*dm).dev_count as u64) {
            if (*dm).devs[i].in_use != 0 && (*dm).devs[i].state == (DEV_STATE_UNBOUND as u8) {
                var d: u64 = 0;
                while d < ((*dm).driver_count as u64) {
                    if (*dm).drivers[d].active != 0 {
                        let v_ok = (*dm).drivers[d].vendor_match == 0xFFFF || (*dm).drivers[d].vendor_match == (*dm).devs[i].vendor_id;
                        let p_ok = (*dm).drivers[d].device_match == 0xFFFF || (*dm).drivers[d].device_match == (*dm).devs[i].device_id;
                        let c_ok = (*dm).drivers[d].class_match == 0xFF || (*dm).drivers[d].class_match == (*dm).devs[i].class_code;
                        let sc_ok = (*dm).drivers[d].subclass_match == 0xFF || (*dm).drivers[d].subclass_match == (*dm).devs[i].subclass;
                        if v_ok && p_ok && c_ok && sc_ok {
                            (*dm).devs[i].driver_id = (*dm).drivers[d].id;
                            (*dm).devs[i].state = DEV_STATE_ACTIVE as u8;
                            bound += 1;
                            break;
                        }
                    }
                    d += 1;
                }
            }
            i += 1;
        }
    }
    return bound;
}

pub func devmgr_report_error_and_recover(dm: *mut DeviceManager, dev_id: u32) -> bool {
    if dm == null || dev_id == 0 { return false; }
    unsafe {
        var i: u64 = 0;
        while i < ((*dm).dev_count as u64) {
            if (*dm).devs[i].in_use != 0 && (*dm).devs[i].id == dev_id {
                (*dm).devs[i].error_count += 1;
                if (*dm).devs[i].error_count >= 3 {
                    // Quarantine device after repeated faults
                    (*dm).devs[i].state = DEV_STATE_ERROR as u8;
                    return false;
                }
                // Soft reset recovery back to ACTIVE
                (*dm).devs[i].state = DEV_STATE_ACTIVE as u8;
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func devmgr_suspend_device(dm: *mut DeviceManager, dev_id: u32) -> bool {
    if dm == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < ((*dm).dev_count as u64) {
            if (*dm).devs[i].in_use != 0 && (*dm).devs[i].id == dev_id {
                if (*dm).devs[i].state == (DEV_STATE_ACTIVE as u8) {
                    (*dm).devs[i].state = DEV_STATE_SUSPENDED as u8;
                    return true;
                }
            }
            i += 1;
        }
    }
    return false;
}
