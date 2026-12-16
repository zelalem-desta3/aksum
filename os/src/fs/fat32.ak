// FAT32 Boot Parameter Block (BPB), FAT Table, and 8.3 Directory Entry Parser

@repr(C)
pub struct Fat32Volume {
    pub bytes_per_sector: u16,
    pub sectors_per_cluster: u8,
    pub num_fats: u8,
    pub reserved_sectors: u16,
    pub fat_size_sectors: u32,
    pub total_sectors: u32,
    pub root_cluster: u32,
    pub fat_start_lba: u32,
    pub data_start_lba: u32,
    pub valid: u32,
}

@repr(C)
pub struct Fat32DirEntry {
    pub name: [u8; 11],
    pub attr: u8,
    pub first_cluster: u32,
    pub file_size: u32,
}

func rd_le16(p: *u8) -> u16 {
    unsafe {
        let b0 = volatile_read8(p) as u16;
        let b1 = volatile_read8((p as u64 + 1) as *u8) as u16;
        return b0 | (b1 << 8);
    }
}

func rd_le32(p: *u8) -> u32 {
    unsafe {
        let b0 = volatile_read8(p) as u32;
        let b1 = volatile_read8((p as u64 + 1) as *u8) as u32;
        let b2 = volatile_read8((p as u64 + 2) as *u8) as u32;
        let b3 = volatile_read8((p as u64 + 3) as *u8) as u32;
        return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
    }
}

pub func fat32_parse_bpb(sector0: *u8, out: *mut Fat32Volume) -> bool {
    if sector0 == null || out == null { return false; }
    unsafe {
        (*out).valid = 0;
        let sig = rd_le16((sector0 as u64 + 510) as *u8);
        if sig != 0xAA55 { return false; }

        let bps = rd_le16((sector0 as u64 + 11) as *u8);
        let spc = volatile_read8((sector0 as u64 + 13) as *u8);
        let rsv = rd_le16((sector0 as u64 + 14) as *u8);
        let nfats = volatile_read8((sector0 as u64 + 16) as *u8);
        let tot16 = rd_le16((sector0 as u64 + 19) as *u8);
        let fat16 = rd_le16((sector0 as u64 + 22) as *u8);
        let tot32 = rd_le32((sector0 as u64 + 32) as *u8);
        let fat32 = rd_le32((sector0 as u64 + 36) as *u8);
        let root_c = rd_le32((sector0 as u64 + 44) as *u8);

        if bps != 512 || spc == 0 || nfats == 0 || rsv == 0 || fat16 != 0 || fat32 == 0 {
            return false;
        }
        var eff_tot = tot32;
        if eff_tot == 0 { eff_tot = tot16 as u32; }
        if eff_tot == 0 || root_c < 2 { return false; }

        (*out).bytes_per_sector = bps;
        (*out).sectors_per_cluster = spc;
        (*out).num_fats = nfats;
        (*out).reserved_sectors = rsv;
        (*out).fat_size_sectors = fat32;
        (*out).total_sectors = eff_tot;
        (*out).root_cluster = root_c;
        (*out).fat_start_lba = rsv as u32;
        (*out).data_start_lba = (rsv as u32) + (nfats as u32) * fat32;
        (*out).valid = 1;
    }
    return true;
}

pub func fat32_cluster_to_lba(vol: *Fat32Volume, cluster: u32) -> u32 {
    if vol == null || cluster < 2 { return 0; }
    unsafe {
        if (*vol).valid == 0 { return 0; }
        return (*vol).data_start_lba + (cluster - 2) * ((*vol).sectors_per_cluster as u32);
    }
}

pub func fat32_next_cluster(fat_buf: *u8, fat_bytes: u64, cluster: u32) -> u32 {
    if fat_buf == null { return 0x0FFFFFFF; }
    let off = (cluster as u64) * 4;
    if off + 4 > fat_bytes { return 0x0FFFFFFF; }
    let val = rd_le32((fat_buf as u64 + off) as *u8) & 0x0FFFFFFF;
    return val;
}

pub func fat32_parse_dirent(raw32: *u8, out: *mut Fat32DirEntry) -> bool {
    if raw32 == null || out == null { return false; }
    unsafe {
        let first = volatile_read8(raw32);
        if first == 0x00 || first == 0xE5 { return false; }
        let attr = volatile_read8((raw32 as u64 + 11) as *u8);
        if (attr & 0x0F) == 0x0F { return false; } // Skip LFN entries

        var i: u64 = 0;
        while i < 11 {
            (*out).name[i] = volatile_read8((raw32 as u64 + i) as *u8);
            i += 1;
        }
        (*out).attr = attr;
        let hi = rd_le16((raw32 as u64 + 20) as *u8) as u32;
        let lo = rd_le16((raw32 as u64 + 26) as *u8) as u32;
        (*out).first_cluster = (hi << 16) | lo;
        (*out).file_size = rd_le32((raw32 as u64 + 28) as *u8);
    }
    return true;
}
