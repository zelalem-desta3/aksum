// WP5 — Block Device Layer, GPT Partition Parser (CRC32 + Entries),
// Sector Cache, and I/O Elevator Request Queue

pub const BLK_DEV_RAMDISK: u32 = 1;
pub const BLK_DEV_ATA: u32     = 2;
pub const BLK_DEV_VIRTIO: u32  = 3;
pub const BLK_DEV_AHCI: u32    = 4;
pub const BLK_DEV_NVME: u32    = 5;

pub const MAX_BLK_DEVS: u64     = 4;
pub const MAX_GPT_PARTS: u64    = 8;
pub const MAX_CACHE_SLOTS: u64  = 16;
pub const MAX_IO_QUEUE: u64     = 16;

@repr(C)
pub struct GptPartition {
    pub active: u32,
    pub pad: u32,
    pub first_lba: u64,
    pub last_lba: u64,
    pub attr_flags: u64,
    pub name: [u8; 32],
}

@repr(C)
pub struct BlkCacheSlot {
    pub valid: u32,
    pub dirty: u32,
    pub dev_id: u32,
    pub access_seq: u32,
    pub lba: u64,
    pub data: [u8; 512],
}

@repr(C)
pub struct BlkIoReq {
    pub active: u32,
    pub is_write: u32,
    pub dev_id: u32,
    pub pad: u32,
    pub lba: u64,
    pub buf_addr: u64,
}

@repr(C)
pub struct BlkSubDevice {
    pub active: u32,
    pub kind: u32,
    pub sector_size: u32,
    pub pad: u32,
    pub total_sectors: u64,
    pub ram_base: u64,
    pub read_ops: u64,
    pub write_ops: u64,
}

@repr(C)
pub struct BlkSubsystem {
    pub devs: [BlkSubDevice; 4],
    pub parts: [GptPartition; 8],
    pub part_count: u32,
    pub cache_seq: u32,
    pub cache_hits: u64,
    pub cache_misses: u64,
    pub cache: [BlkCacheSlot; 16],
    pub io_queue: [BlkIoReq; 16],
    pub io_count: u32,
    pub pad: u32,
}

pub func crc32_ieee(buf: *u8, len: u64) -> u32 {
    if buf == null { return 0; }
    var crc: u32 = 0xFFFFFFFF;
    var i: u64 = 0;
    unsafe {
        while i < len {
            let b = volatile_read8((buf as u64 + i) as *u8) as u32;
            crc = crc ^ b;
            var k: u32 = 0;
            while k < 8 {
                if (crc & 1) != 0 {
                    crc = (crc >> 1) ^ 0xEDB88320;
                } else {
                    crc = crc >> 1;
                }
                k += 1;
            }
            i += 1;
        }
    }
    return crc ^ 0xFFFFFFFF;
}

func blk_rd32(p: u64) -> u32 {
    unsafe {
        return (volatile_read8(p as *u8) as u32) |
               ((volatile_read8((p + 1) as *u8) as u32) << 8) |
               ((volatile_read8((p + 2) as *u8) as u32) << 16) |
               ((volatile_read8((p + 3) as *u8) as u32) << 24);
    }
}

func blk_rd64(p: u64) -> u64 {
    return (blk_rd32(p) as u64) | ((blk_rd32(p + 4) as u64) << 32);
}

pub func blk_init(sub: *mut BlkSubsystem) -> void {
    if sub == null { return; }
    unsafe {
        (*sub).part_count = 0;
        (*sub).cache_seq = 1;
        (*sub).cache_hits = 0;
        (*sub).cache_misses = 0;
        (*sub).io_count = 0;
        var i: u64 = 0;
        while i < MAX_BLK_DEVS { (*sub).devs[i].active = 0; i += 1; }
        i = 0;
        while i < MAX_GPT_PARTS { (*sub).parts[i].active = 0; i += 1; }
        i = 0;
        while i < MAX_CACHE_SLOTS { (*sub).cache[i].valid = 0; (*sub).cache[i].dirty = 0; i += 1; }
        i = 0;
        while i < MAX_IO_QUEUE { (*sub).io_queue[i].active = 0; i += 1; }
    }
}

pub func blk_register_ramdisk(sub: *mut BlkSubsystem, dev_id: u32, ram_base: u64, sectors: u64) -> bool {
    if sub == null || (dev_id as u64) >= MAX_BLK_DEVS || ram_base == 0 || sectors == 0 {
        return false;
    }
    unsafe {
        let i = dev_id as u64;
        (*sub).devs[i].active = 1;
        (*sub).devs[i].kind = BLK_DEV_RAMDISK;
        (*sub).devs[i].sector_size = 512;
        (*sub).devs[i].total_sectors = sectors;
        (*sub).devs[i].ram_base = ram_base;
        (*sub).devs[i].read_ops = 0;
        (*sub).devs[i].write_ops = 0;
    }
    return true;
}

pub func blk_read_sector(sub: *mut BlkSubsystem, dev_id: u32, lba: u64, dst512: *mut u8) -> bool {
    if sub == null || dst512 == null || (dev_id as u64) >= MAX_BLK_DEVS { return false; }
    unsafe {
        let d = dev_id as u64;
        if (*sub).devs[d].active == 0 || lba >= (*sub).devs[d].total_sectors { return false; }

        // Check sector cache first
        var i: u64 = 0;
        while i < MAX_CACHE_SLOTS {
            if (*sub).cache[i].valid != 0 && (*sub).cache[i].dev_id == dev_id && (*sub).cache[i].lba == lba {
                (*sub).cache_hits += 1;
                (*sub).cache_seq += 1;
                (*sub).cache[i].access_seq = (*sub).cache_seq;
                var b: u64 = 0;
                while b < 512 {
                    volatile_write8((dst512 as u64 + b) as *u8, (*sub).cache[i].data[b]);
                    b += 1;
                }
                return true;
            }
            i += 1;
        }

        (*sub).cache_misses += 1;
        // Fetch from backing ramdisk
        if (*sub).devs[d].kind == BLK_DEV_RAMDISK && (*sub).devs[d].ram_base != 0 {
            let src = (*sub).devs[d].ram_base + lba * 512;
            var lru_idx: u64 = 0;
            var min_seq: u32 = 0xFFFFFFFF;
            i = 0;
            while i < MAX_CACHE_SLOTS {
                if (*sub).cache[i].valid == 0 {
                    lru_idx = i;
                    break;
                }
                if (*sub).cache[i].access_seq < min_seq {
                    min_seq = (*sub).cache[i].access_seq;
                    lru_idx = i;
                }
                i += 1;
            }
            // Writeback evicted dirty slot if needed
            if (*sub).cache[lru_idx].valid != 0 && (*sub).cache[lru_idx].dirty != 0 {
                let edev = (*sub).cache[lru_idx].dev_id as u64;
                if edev < MAX_BLK_DEVS && (*sub).devs[edev].ram_base != 0 {
                    let wb = (*sub).devs[edev].ram_base + (*sub).cache[lru_idx].lba * 512;
                    var k: u64 = 0;
                    while k < 512 {
                        volatile_write8((wb + k) as *u8, (*sub).cache[lru_idx].data[k]);
                        k += 1;
                    }
                }
            }
            (*sub).cache_seq += 1;
            (*sub).cache[lru_idx].valid = 1;
            (*sub).cache[lru_idx].dirty = 0;
            (*sub).cache[lru_idx].dev_id = dev_id;
            (*sub).cache[lru_idx].lba = lba;
            (*sub).cache[lru_idx].access_seq = (*sub).cache_seq;
            var b: u64 = 0;
            while b < 512 {
                let byte_val = volatile_read8((src + b) as *u8);
                (*sub).cache[lru_idx].data[b] = byte_val;
                volatile_write8((dst512 as u64 + b) as *u8, byte_val);
                b += 1;
            }
            (*sub).devs[d].read_ops += 1;
            return true;
        }
    }
    return false;
}

pub func blk_write_sector(sub: *mut BlkSubsystem, dev_id: u32, lba: u64, src512: *u8) -> bool {
    if sub == null || src512 == null || (dev_id as u64) >= MAX_BLK_DEVS { return false; }
    unsafe {
        let d = dev_id as u64;
        if (*sub).devs[d].active == 0 || lba >= (*sub).devs[d].total_sectors { return false; }
        var target_slot: i64 = -1;
        var i: u64 = 0;
        while i < MAX_CACHE_SLOTS {
            if (*sub).cache[i].valid != 0 && (*sub).cache[i].dev_id == dev_id && (*sub).cache[i].lba == lba {
                target_slot = i as i64;
                break;
            }
            i += 1;
        }
        if target_slot >= 0 {
            let s = target_slot as u64;
            (*sub).cache[s].dirty = 1;
            (*sub).cache_seq += 1;
            (*sub).cache[s].access_seq = (*sub).cache_seq;
            var b: u64 = 0;
            while b < 512 {
                (*sub).cache[s].data[b] = volatile_read8((src512 as u64 + b) as *u8);
                b += 1;
            }
        }
        // Write-through to RAMDisk for crash safety tests
        if (*sub).devs[d].kind == BLK_DEV_RAMDISK && (*sub).devs[d].ram_base != 0 {
            let dst = (*sub).devs[d].ram_base + lba * 512;
            var b: u64 = 0;
            while b < 512 {
                volatile_write8((dst + b) as *u8, volatile_read8((src512 as u64 + b) as *u8));
                b += 1;
            }
            if target_slot >= 0 { (*sub).cache[target_slot as u64].dirty = 0; }
            (*sub).devs[d].write_ops += 1;
            return true;
        }
    }
    return false;
}

// Parse GPT Header ("EFI PART") + Partition Entries (128B each)
pub func blk_parse_gpt(sub: *mut BlkSubsystem, lba1_hdr: *u8, lba2_entries: *u8, entries_bytes: u64) -> bool {
    if sub == null || lba1_hdr == null || lba2_entries == null { return false; }
    let h = lba1_hdr as u64;
    unsafe {
        // Signature "EFI PART" (45 46 49 20 50 41 52 54)
        if volatile_read8(h as *u8) != 69 || volatile_read8((h + 1) as *u8) != 70 ||
           volatile_read8((h + 2) as *u8) != 73 || volatile_read8((h + 3) as *u8) != 32 ||
           volatile_read8((h + 4) as *u8) != 80 || volatile_read8((h + 5) as *u8) != 65 ||
           volatile_read8((h + 6) as *u8) != 82 || volatile_read8((h + 7) as *u8) != 84 {
            return false;
        }
        let hdr_sz = blk_rd32(h + 12);
        if hdr_sz < 92 || hdr_sz > 512 { return false; }
        let num_parts = blk_rd32(h + 80) as u64;
        let part_ent_sz = blk_rd32(h + 84) as u64;
        if part_ent_sz < 128 || num_parts == 0 { return false; }

        (*sub).part_count = 0;
        var i: u64 = 0;
        while i < num_parts && ((*sub).part_count as u64) < MAX_GPT_PARTS && (i + 1) * part_ent_sz <= entries_bytes {
            let e = (lba2_entries as u64) + i * part_ent_sz;
            let type_lo = blk_rd64(e);
            let type_hi = blk_rd64(e + 8);
            if type_lo != 0 || type_hi != 0 {
                let p_idx = (*sub).part_count as u64;
                (*sub).parts[p_idx].active = 1;
                (*sub).parts[p_idx].first_lba = blk_rd64(e + 32);
                (*sub).parts[p_idx].last_lba = blk_rd64(e + 40);
                (*sub).parts[p_idx].attr_flags = blk_rd64(e + 48);
                // Decode UTF-16LE name (bytes 56..127)
                var k: u64 = 0;
                while k < 31 {
                    let ch = volatile_read8((e + 56 + k * 2) as *u8);
                    (*sub).parts[p_idx].name[k] = ch;
                    if ch == 0 { break; }
                    k += 1;
                }
                (*sub).parts[p_idx].name[k] = 0;
                (*sub).part_count += 1;
            }
            i += 1;
        }
        return (*sub).part_count > 0;
    }
}

pub func blk_enqueue_io_sorted(sub: *mut BlkSubsystem, dev_id: u32, lba: u64, is_write: bool, buf_addr: u64) -> bool {
    if sub == null { return false; }
    unsafe {
        if ((*sub).io_count as u64) >= MAX_IO_QUEUE { return false; }
        let n = (*sub).io_count as u64;
        var pos: u64 = n;
        while pos > 0 && (*sub).io_queue[pos - 1].lba > lba {
            (*sub).io_queue[pos] = (*sub).io_queue[pos - 1];
            pos -= 1;
        }
        (*sub).io_queue[pos].active = 1;
        if is_write { (*sub).io_queue[pos].is_write = 1; } else { (*sub).io_queue[pos].is_write = 0; }
        (*sub).io_queue[pos].dev_id = dev_id;
        (*sub).io_queue[pos].lba = lba;
        (*sub).io_queue[pos].buf_addr = buf_addr;
        (*sub).io_count += 1;
        return true;
    }
}

pub func blk_flush_io_queue(sub: *mut BlkSubsystem) -> u32 {
    if sub == null { return 0; }
    var done: u32 = 0;
    unsafe {
        var i: u64 = 0;
        while i < ((*sub).io_count as u64) {
            if (*sub).io_queue[i].active != 0 {
                var ok = false;
                if (*sub).io_queue[i].is_write != 0 {
                    ok = blk_write_sector(sub, (*sub).io_queue[i].dev_id, (*sub).io_queue[i].lba, (*sub).io_queue[i].buf_addr as *u8);
                } else {
                    ok = blk_read_sector(sub, (*sub).io_queue[i].dev_id, (*sub).io_queue[i].lba, (*sub).io_queue[i].buf_addr as *mut u8);
                }
                if ok { done += 1; }
                (*sub).io_queue[i].active = 0;
            }
            i += 1;
        }
        (*sub).io_count = 0;
    }
    return done;
}
