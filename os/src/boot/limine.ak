// Limine Boot Protocol v2 structures and request tags

pub const LIMINE_COMMON_MAGIC_0: u64 = 0xc7b1dd30df4c8b88;
pub const LIMINE_COMMON_MAGIC_1: u64 = 0x0a82e883a194f07b;

pub const LIMINE_MEMMAP_USABLE: u64 = 0;
pub const LIMINE_MEMMAP_RESERVED: u64 = 1;
pub const LIMINE_MEMMAP_ACPI_RECLAIMABLE: u64 = 2;
pub const LIMINE_MEMMAP_ACPI_NVS: u64 = 3;
pub const LIMINE_MEMMAP_BAD_MEMORY: u64 = 4;
pub const LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE: u64 = 5;
pub const LIMINE_MEMMAP_KERNEL_AND_MODULES: u64 = 6;
pub const LIMINE_MEMMAP_FRAMEBUFFER: u64 = 7;

@repr(C)
pub struct LimineBaseRevision {
    pub id0: u64,
    pub id1: u64,
    pub revision: u64,
}

@repr(C)
pub struct LimineRequestHeader {
    pub id0: u64,
    pub id1: u64,
    pub id2: u64,
    pub id3: u64,
    pub revision: u64,
    pub response: u64,
}

@repr(C)
pub struct LimineHhdmResponse {
    pub revision: u64,
    pub offset: u64,
}

@repr(C)
pub struct LimineKernelAddressResponse {
    pub revision: u64,
    pub physical_base: u64,
    pub virtual_base: u64,
}

@repr(C)
pub struct LimineMemmapEntry {
    pub base: u64,
    pub length: u64,
    pub kind: u64,
}

@repr(C)
pub struct LimineMemmapResponse {
    pub revision: u64,
    pub entry_count: u64,
    pub entries_ptr: u64,
}

@repr(C)
pub struct LimineFramebuffer {
    pub address: u64,
    pub width: u64,
    pub height: u64,
    pub pitch: u64,
    pub bpp: u16,
    pub memory_model: u8,
    pub red_mask_size: u8,
    pub red_mask_shift: u8,
    pub green_mask_size: u8,
    pub green_mask_shift: u8,
    pub blue_mask_size: u8,
    pub blue_mask_shift: u8,
    pub unused0: u8,
    pub edid_size: u64,
    pub edid: u64,
    pub mode_count: u64,
    pub modes: u64,
}

@repr(C)
pub struct LimineFramebufferResponse {
    pub revision: u64,
    pub framebuffer_count: u64,
    pub framebuffers_ptr: u64,
}

@repr(C)
pub struct LimineRsdpResponse {
    pub revision: u64,
    pub address: u64,
}

@repr(C)
pub struct LimineSmpRequestHeader {
    pub id0: u64,
    pub id1: u64,
    pub id2: u64,
    pub id3: u64,
    pub revision: u64,
    pub response: u64,
    pub flags: u64,
}

@repr(C)
pub struct LimineSmpInfo {
    pub processor_id: u32,
    pub lapic_id: u32,
    pub reserved: u64,
    pub goto_address: u64,
    pub extra_argument: u64,
}

@repr(C)
pub struct LimineSmpResponse {
    pub revision: u64,
    pub flags: u32,
    pub bsp_lapic_id: u32,
    pub cpu_count: u64,
    pub cpus_ptr: u64,
}

pub func limine_revision_supported(rev: *LimineBaseRevision) -> bool {
    if rev == null { return false; }
    unsafe {
        return (*rev).revision == 0;
    }
}
