// WP6 — ACPI Table Discovery & Parser (RSDP, RSDT/XSDT, MADT/APIC, FADT/FACP)

pub const ACPI_MAX_LAPICS: u64  = 16;
pub const ACPI_MAX_IOAPICS: u64 = 4;
pub const ACPI_MAX_ISOS: u64    = 16;

@repr(C)
pub struct AcpiLapicInfo {
    pub acpi_cpu_id: u8,
    pub lapic_id: u8,
    pub enabled: u8,
    pub online_capable: u8,
}

@repr(C)
pub struct AcpiIoapicInfo {
    pub id: u8,
    pub pad0: u8,
    pub pad1: u16,
    pub mmio_addr: u32,
    pub gsi_base: u32,
}

@repr(C)
pub struct AcpiIsoInfo {
    pub bus: u8,
    pub source_irq: u8,
    pub flags: u16,
    pub gsi: u32,
}

@repr(C)
pub struct AcpiInfo {
    pub valid: u32,
    pub revision: u8,
    pub sci_int: u8,
    pub century_reg: u8,
    pub pad: u8,
    pub rsdt_phys: u64,
    pub xsdt_phys: u64,
    pub lapic_phys_addr: u32,
    pub flags: u32,
    pub pm1a_cnt_port: u32,
    pub pm_timer_port: u32,
    pub lapic_count: u32,
    pub ioapic_count: u32,
    pub iso_count: u32,
    pub lapics: [AcpiLapicInfo; 16],
    pub ioapics: [AcpiIoapicInfo; 4],
    pub isos: [AcpiIsoInfo; 16],
}

func acpi_rd16(p: u64) -> u16 {
    unsafe {
        return (volatile_read8(p as *u8) as u16) | ((volatile_read8((p + 1) as *u8) as u16) << 8);
    }
}

func acpi_rd32(p: u64) -> u32 {
    unsafe {
        return (volatile_read8(p as *u8) as u32) |
               ((volatile_read8((p + 1) as *u8) as u32) << 8) |
               ((volatile_read8((p + 2) as *u8) as u32) << 16) |
               ((volatile_read8((p + 3) as *u8) as u32) << 24);
    }
}

func acpi_rd64(p: u64) -> u64 {
    return (acpi_rd32(p) as u64) | ((acpi_rd32(p + 4) as u64) << 32);
}

pub func acpi_checksum_ok(ptr: *u8, len: u64) -> bool {
    if ptr == null || len == 0 { return false; }
    var sum: u32 = 0;
    var i: u64 = 0;
    unsafe {
        while i < len {
            sum += volatile_read8((ptr as u64 + i) as *u8) as u32;
            i += 1;
        }
    }
    return (sum & 0xFF) == 0;
}

pub func acpi_init_info(out: *mut AcpiInfo) -> void {
    if out == null { return; }
    unsafe {
        (*out).valid = 0;
        (*out).revision = 0;
        (*out).sci_int = 9;
        (*out).century_reg = 0;
        (*out).rsdt_phys = 0;
        (*out).xsdt_phys = 0;
        (*out).lapic_phys_addr = 0xFEE00000;
        (*out).flags = 0;
        (*out).pm1a_cnt_port = 0;
        (*out).pm_timer_port = 0;
        (*out).lapic_count = 0;
        (*out).ioapic_count = 0;
        (*out).iso_count = 0;
    }
}

// Parse RSDP v1 (20B) or v2 (36B)
pub func acpi_parse_rsdp(rsdp: *u8, out: *mut AcpiInfo) -> bool {
    if rsdp == null || out == null { return false; }
    acpi_init_info(out);
    let p = rsdp as u64;
    unsafe {
        // Check "RSD PTR " signature
        if volatile_read8(p as *u8) != 82 || volatile_read8((p + 1) as *u8) != 83 ||
           volatile_read8((p + 2) as *u8) != 68 || volatile_read8((p + 3) as *u8) != 32 ||
           volatile_read8((p + 4) as *u8) != 80 || volatile_read8((p + 5) as *u8) != 84 ||
           volatile_read8((p + 6) as *u8) != 82 || volatile_read8((p + 7) as *u8) != 32 {
            return false;
        }
        if !acpi_checksum_ok(rsdp, 20) { return false; }
        let rev = volatile_read8((p + 15) as *u8);
        (*out).revision = rev;
        (*out).rsdt_phys = acpi_rd32(p + 16) as u64;
        if rev >= 2 {
            let ext_len = acpi_rd32(p + 20) as u64;
            if ext_len < 36 || !acpi_checksum_ok(rsdp, ext_len) { return false; }
            (*out).xsdt_phys = acpi_rd64(p + 24);
        }
        (*out).valid = 1;
    }
    return true;
}

pub func acpi_sig_match(sdt: *u8, a: u8, b: u8, c: u8, d: u8) -> bool {
    if sdt == null { return false; }
    let p = sdt as u64;
    unsafe {
        return volatile_read8(p as *u8) == a &&
               volatile_read8((p + 1) as *u8) == b &&
               volatile_read8((p + 2) as *u8) == c &&
               volatile_read8((p + 3) as *u8) == d;
    }
}

// Parse MADT ("APIC") into AcpiInfo
pub func acpi_parse_madt(madt: *u8, out: *mut AcpiInfo) -> bool {
    if madt == null || out == null { return false; }
    if !acpi_sig_match(madt, 65, 80, 73, 67) { return false; } // "APIC"
    let p = madt as u64;
    let total_len = acpi_rd32(p + 4) as u64;
    if total_len < 44 || !acpi_checksum_ok(madt, total_len) { return false; }
    unsafe {
        (*out).lapic_phys_addr = acpi_rd32(p + 36);
        (*out).flags = acpi_rd32(p + 40);
        (*out).lapic_count = 0;
        (*out).ioapic_count = 0;
        (*out).iso_count = 0;

        var off: u64 = 44;
        while off + 2 <= total_len {
            let rec_type = volatile_read8((p + off) as *u8);
            let rec_len = volatile_read8((p + off + 1) as *u8) as u64;
            if rec_len < 2 || off + rec_len > total_len { break; }

            if rec_type == 0 && rec_len >= 8 && ((*out).lapic_count as u64) < ACPI_MAX_LAPICS {
                let idx = (*out).lapic_count as u64;
                let flags = acpi_rd32(p + off + 4);
                (*out).lapics[idx].acpi_cpu_id = volatile_read8((p + off + 2) as *u8);
                (*out).lapics[idx].lapic_id = volatile_read8((p + off + 3) as *u8);
                if (flags & 1) != 0 { (*out).lapics[idx].enabled = 1; } else { (*out).lapics[idx].enabled = 0; }
                if (flags & 2) != 0 { (*out).lapics[idx].online_capable = 1; } else { (*out).lapics[idx].online_capable = 0; }
                (*out).lapic_count += 1;
            } else if rec_type == 1 && rec_len >= 12 && ((*out).ioapic_count as u64) < ACPI_MAX_IOAPICS {
                let idx = (*out).ioapic_count as u64;
                (*out).ioapics[idx].id = volatile_read8((p + off + 2) as *u8);
                (*out).ioapics[idx].mmio_addr = acpi_rd32(p + off + 4);
                (*out).ioapics[idx].gsi_base = acpi_rd32(p + off + 8);
                (*out).ioapic_count += 1;
            } else if rec_type == 2 && rec_len >= 10 && ((*out).iso_count as u64) < ACPI_MAX_ISOS {
                let idx = (*out).iso_count as u64;
                (*out).isos[idx].bus = volatile_read8((p + off + 2) as *u8);
                (*out).isos[idx].source_irq = volatile_read8((p + off + 3) as *u8);
                (*out).isos[idx].gsi = acpi_rd32(p + off + 4);
                (*out).isos[idx].flags = acpi_rd16(p + off + 8);
                (*out).iso_count += 1;
            }
            off += rec_len;
        }
    }
    return true;
}

// Parse FADT ("FACP")
pub func acpi_parse_fadt(fadt: *u8, out: *mut AcpiInfo) -> bool {
    if fadt == null || out == null { return false; }
    if !acpi_sig_match(fadt, 70, 65, 67, 80) { return false; } // "FACP"
    let p = fadt as u64;
    let total_len = acpi_rd32(p + 4) as u64;
    if total_len < 116 || !acpi_checksum_ok(fadt, total_len) { return false; }
    unsafe {
        (*out).sci_int = acpi_rd16(p + 46) as u8;
        (*out).pm1a_cnt_port = acpi_rd32(p + 64);
        (*out).pm_timer_port = acpi_rd32(p + 76);
        (*out).century_reg = volatile_read8((p + 108) as *u8);
    }
    return true;
}
