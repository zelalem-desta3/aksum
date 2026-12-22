// Persistent Read/Write FAT32 Filesystem over BlkDevice
// Supports BPB formatting/mounting, FAT cluster allocation/freeing, 8.3 filenames,
// directory traversal/mkdir, file create/read/write/unlink, and clean remount persistence.

import "../drivers/blk.ak";

pub const FAT32_EOC: u32       = 0x0FFFFFF8;
pub const FAT32_ATTR_DIR: u8   = 0x10;
pub const FAT32_ATTR_ARCH: u8  = 0x20;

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
    pub dev: *mut BlkDevice,
    pub next_free_hint: u32,
}

@repr(C)
pub struct Fat32DirEntry {
    pub name: [u8; 11],
    pub attr: u8,
    pub first_cluster: u32,
    pub file_size: u32,
}

@repr(C)
struct FatSecBuf {
    pub b: [u8; 512],
}

@repr(C)
struct FatNameBuf {
    pub b: [u8; 32],
}

@repr(C)
struct Fat11Buf {
    pub b: [u8; 16],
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

func wr_le16(p: *mut u8, v: u16) -> void {
    unsafe {
        volatile_write8(p, (v & 0xFF) as u8);
        volatile_write8((p as u64 + 1) as *u8, ((v >> 8) & 0xFF) as u8);
    }
}

func wr_le32(p: *mut u8, v: u32) -> void {
    unsafe {
        volatile_write8(p, (v & 0xFF) as u8);
        volatile_write8((p as u64 + 1) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p as u64 + 2) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p as u64 + 3) as *u8, ((v >> 24) & 0xFF) as u8);
    }
}

func zero_512(buf: *mut u8) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 512 {
            volatile_write64(((buf as u64) + i) as *u8, 0);
            i += 8;
        }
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
        (*out).next_free_hint = 3;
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
        if (attr & 0x0F) == 0x0F { return false; }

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

func ascii_upper(ch: u8) -> u8 {
    if ch >= 97 && ch <= 122 { return (ch - 32) as u8; }
    return ch;
}

pub func fat32_make_83_name(in_name: *u8, out11: *mut u8) -> bool {
    if in_name == null || out11 == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < 11 {
            volatile_write8(((out11 as u64) + i) as *u8, 32);
            i += 1;
        }
        var p = in_name;
        while volatile_read8(p) == 47 { p = ((p as u64) + 1) as *u8; }
        if volatile_read8(p) == 0 { return false; }

        var ni: u64 = 0;
        var ei: u64 = 0;
        var in_ext = false;
        var idx: u64 = 0;
        while true {
            let ch = volatile_read8(((p as u64) + idx) as *u8);
            if ch == 0 || ch == 47 { break; }
            if ch == 46 {
                in_ext = true;
            } else if !in_ext {
                if ni < 8 {
                    volatile_write8(((out11 as u64) + ni) as *u8, ascii_upper(ch));
                    ni += 1;
                }
            } else {
                if ei < 3 {
                    volatile_write8(((out11 as u64) + 8 + ei) as *u8, ascii_upper(ch));
                    ei += 1;
                }
            }
            idx += 1;
        }
        return ni > 0 || ei > 0;
    }
}

func fat32_read_fat_entry(vol: *Fat32Volume, cluster: u32) -> u32 {
    unsafe {
        if vol == null || (*vol).dev == null { return 0x0FFFFFFF; }
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        let byte_off = (cluster as u64) * 4;
        let sec_off = byte_off / 512;
        let in_sec = byte_off % 512;
        if sec_off >= ((*vol).fat_size_sectors as u64) { return 0x0FFFFFFF; }
        let lba = ((*vol).fat_start_lba as u64) + sec_off;
        if !blk_read_sector((*vol).dev, lba, sp) { return 0x0FFFFFFF; }
        return rd_le32(((sp as u64) + in_sec) as *u8) & 0x0FFFFFFF;
    }
}

func fat32_write_fat_entry(vol: *Fat32Volume, cluster: u32, val: u32) -> bool {
    unsafe {
        if vol == null || (*vol).dev == null || cluster < 2 { return false; }
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        let byte_off = (cluster as u64) * 4;
        let sec_off = byte_off / 512;
        let in_sec = byte_off % 512;
        if sec_off >= ((*vol).fat_size_sectors as u64) { return false; }

        var f: u64 = 0;
        while f < ((*vol).num_fats as u64) {
            let lba = ((*vol).fat_start_lba as u64) + f * ((*vol).fat_size_sectors as u64) + sec_off;
            if !blk_read_sector((*vol).dev, lba, sp) { return false; }
            let cur = rd_le32(((sp as u64) + in_sec) as *u8) & 0xF0000000;
            wr_le32(((sp as u64) + in_sec) as *mut u8, cur | (val & 0x0FFFFFFF));
            if !blk_write_sector((*vol).dev, lba, sp as *u8) { return false; }
            f += 1;
        }
        return true;
    }
}

func fat32_max_cluster(vol: *Fat32Volume) -> u32 {
    unsafe {
        if (*vol).total_sectors <= (*vol).data_start_lba { return 2; }
        let data_secs = (*vol).total_sectors - (*vol).data_start_lba;
        return 2 + (data_secs / ((*vol).sectors_per_cluster as u32));
    }
}

func fat32_zero_cluster(vol: *Fat32Volume, cluster: u32) -> bool {
    unsafe {
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        zero_512(sp);
        let base_lba = fat32_cluster_to_lba(vol, cluster) as u64;
        var s: u64 = 0;
        while s < ((*vol).sectors_per_cluster as u64) {
            if !blk_write_sector((*vol).dev, base_lba + s, sp as *u8) { return false; }
            s += 1;
        }
    }
    return true;
}

func fat32_alloc_cluster(vol: *mut Fat32Volume) -> u32 {
    unsafe {
        let max_c = fat32_max_cluster(vol as *Fat32Volume);
        var c = (*vol).next_free_hint;
        if c < 2 || c >= max_c { c = 2; }
        var checked: u32 = 2;
        while checked < max_c {
            if fat32_read_fat_entry(vol as *Fat32Volume, c) == 0 {
                if !fat32_write_fat_entry(vol as *Fat32Volume, c, 0x0FFFFFFF) { return 0; }
                fat32_zero_cluster(vol as *Fat32Volume, c);
                (*vol).next_free_hint = c + 1;
                return c;
            }
            c += 1;
            if c >= max_c { c = 2; }
            checked += 1;
        }
    }
    return 0;
}

func fat32_free_chain(vol: *Fat32Volume, first_cluster: u32) -> void {
    var c = first_cluster;
    var guard: u32 = 0;
    while c >= 2 && c < FAT32_EOC && guard < 65536 {
        let nxt = fat32_read_fat_entry(vol, c);
        fat32_write_fat_entry(vol, c, 0);
        c = nxt;
        guard += 1;
    }
}

pub func fat32_format(dev: *mut BlkDevice, vol: *mut Fat32Volume, sectors_per_cluster: u8) -> bool {
    if dev == null || vol == null { return false; }
    unsafe {
        if (*dev).ready == 0 || (*dev).total_sectors < 64 { return false; }
        var spc = sectors_per_cluster;
        if spc == 0 { spc = 1; }
        let total = (*dev).total_sectors as u32;
        let rsv: u16 = 8;
        let nfats: u8 = 2;
        var fat_secs: u32 = ((total / (spc as u32)) * 4 + 511) / 512;
        if fat_secs == 0 { fat_secs = 1; }

        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        zero_512(sp);

        volatile_write8(sp, 0xEB);
        volatile_write8((sp as u64 + 1) as *u8, 0x58);
        volatile_write8((sp as u64 + 2) as *u8, 0x90);
        wr_le16((sp as u64 + 11) as *mut u8, 512);
        volatile_write8((sp as u64 + 13) as *u8, spc);
        wr_le16((sp as u64 + 14) as *mut u8, rsv);
        volatile_write8((sp as u64 + 16) as *u8, nfats);
        volatile_write8((sp as u64 + 21) as *u8, 0xF8);
        wr_le32((sp as u64 + 32) as *mut u8, total);
        wr_le32((sp as u64 + 36) as *mut u8, fat_secs);
        wr_le32((sp as u64 + 44) as *mut u8, 2);
        wr_le16((sp as u64 + 510) as *mut u8, 0xAA55);

        if !blk_write_sector(dev, 0, sp as *u8) { return false; }

        zero_512(sp);
        var lba: u64 = 1;
        let data_start = (rsv as u64) + (nfats as u64) * (fat_secs as u64);
        while lba < data_start {
            if !blk_write_sector(dev, lba, sp as *u8) { return false; }
            lba += 1;
        }

        if !fat32_mount(dev, vol) { return false; }
        fat32_write_fat_entry(vol as *Fat32Volume, 0, 0x0FFFFFF8);
        fat32_write_fat_entry(vol as *Fat32Volume, 1, 0x0FFFFFFF);
        fat32_write_fat_entry(vol as *Fat32Volume, 2, 0x0FFFFFFF);
        fat32_zero_cluster(vol as *Fat32Volume, 2);
        return true;
    }
}

pub func fat32_mount(dev: *mut BlkDevice, vol: *mut Fat32Volume) -> bool {
    if dev == null || vol == null { return false; }
    unsafe {
        var sec0: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec0) as *mut u8;
        if !blk_read_sector(dev, 0, sp) { return false; }
        if !fat32_parse_bpb(sp as *u8, vol) { return false; }
        (*vol).dev = dev;
        return true;
    }
}

func name11_eq(a: *u8, b: *u8) -> bool {
    var i: u64 = 0;
    unsafe {
        while i < 11 {
            if volatile_read8((a as u64 + i) as *u8) != volatile_read8((b as u64 + i) as *u8) {
                return false;
            }
            i += 1;
        }
    }
    return true;
}

func write_dirent_raw(raw32: *mut u8, name11: *u8, attr: u8, cluster: u32, size: u32) -> void {
    unsafe {
        var i: u64 = 0;
        while i < 32 {
            volatile_write8(((raw32 as u64) + i) as *u8, 0);
            i += 1;
        }
        i = 0;
        while i < 11 {
            volatile_write8(((raw32 as u64) + i) as *u8, volatile_read8(((name11 as u64) + i) as *u8));
            i += 1;
        }
        volatile_write8(((raw32 as u64) + 11) as *u8, attr);
        wr_le16(((raw32 as u64) + 20) as *mut u8, ((cluster >> 16) & 0xFFFF) as u16);
        wr_le16(((raw32 as u64) + 26) as *mut u8, (cluster & 0xFFFF) as u16);
        wr_le32(((raw32 as u64) + 28) as *mut u8, size);
    }
}

func fat32_find_in_dir(
    vol: *Fat32Volume,
    dir_cluster: u32,
    name11: *u8,
    out_de: *mut Fat32DirEntry,
    out_lba: *mut u64,
    out_off: *mut u64
) -> bool {
    unsafe {
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        var c = dir_cluster;
        var guard: u32 = 0;
        while c >= 2 && c < FAT32_EOC && guard < 256 {
            let base_lba = fat32_cluster_to_lba(vol, c) as u64;
            var s: u64 = 0;
            while s < ((*vol).sectors_per_cluster as u64) {
                let lba = base_lba + s;
                if !blk_read_sector((*vol).dev, lba, sp) { return false; }
                var off: u64 = 0;
                while off < 512 {
                    let ent = ((sp as u64) + off) as *u8;
                    let first = volatile_read8(ent);
                    if first == 0x00 { return false; }
                    if first != 0xE5 {
                        var de: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
                        if fat32_parse_dirent(ent, &raw mut de) {
                            if name11_eq(ent, name11) {
                                if out_de != null {
                                    var k: u64 = 0;
                                    while k < 11 { (*out_de).name[k] = de.name[k]; k += 1; }
                                    (*out_de).attr = de.attr;
                                    (*out_de).first_cluster = de.first_cluster;
                                    (*out_de).file_size = de.file_size;
                                }
                                if out_lba != null { volatile_write64(out_lba as *u8, lba); }
                                if out_off != null { volatile_write64(out_off as *u8, off); }
                                return true;
                            }
                        }
                    }
                    off += 32;
                }
                s += 1;
            }
            c = fat32_read_fat_entry(vol, c);
            guard += 1;
        }
    }
    return false;
}

func fat32_alloc_dirent_slot(vol: *mut Fat32Volume, dir_cluster: u32, out_lba: *mut u64, out_off: *mut u64) -> bool {
    unsafe {
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        var c = dir_cluster;
        var prev_c = c;
        while c >= 2 && c < FAT32_EOC {
            let base_lba = fat32_cluster_to_lba(vol as *Fat32Volume, c) as u64;
            var s: u64 = 0;
            while s < ((*vol).sectors_per_cluster as u64) {
                let lba = base_lba + s;
                if !blk_read_sector((*vol).dev, lba, sp) { return false; }
                var off: u64 = 0;
                while off < 512 {
                    let first = volatile_read8(((sp as u64) + off) as *u8);
                    if first == 0x00 || first == 0xE5 {
                        volatile_write64(out_lba as *u8, lba);
                        volatile_write64(out_off as *u8, off);
                        return true;
                    }
                    off += 32;
                }
                s += 1;
            }
            prev_c = c;
            c = fat32_read_fat_entry(vol as *Fat32Volume, c);
        }
        let nc = fat32_alloc_cluster(vol);
        if nc == 0 { return false; }
        fat32_write_fat_entry(vol as *Fat32Volume, prev_c, nc);
        volatile_write64(out_lba as *u8, fat32_cluster_to_lba(vol as *Fat32Volume, nc) as u64);
        volatile_write64(out_off as *u8, 0);
        return true;
    }
}

func fat32_resolve_parent(vol: *Fat32Volume, path: str, out_dir_cluster: *mut u32, out_leaf11: *mut u8) -> bool {
    unsafe {
        if vol == null || (*vol).valid == 0 { return false; }
        var p = path as *u8;
        while volatile_read8(p) == 47 { p = ((p as u64) + 1) as *u8; }
        if volatile_read8(p) == 0 { return false; }

        var cur_dir = (*vol).root_cluster;
        var seg: FatNameBuf = FatNameBuf { b: [0; 32] };
        let segp = (&raw mut seg) as *mut u8;
        var nm11: Fat11Buf = Fat11Buf { b: [0; 16] };
        let nm11p = (&raw mut nm11) as *mut u8;

        while true {
            var slen: u64 = 0;
            while slen < 31 {
                let ch = volatile_read8(((p as u64) + slen) as *u8);
                if ch == 0 || ch == 47 { break; }
                volatile_write8(((segp as u64) + slen) as *u8, ch);
                slen += 1;
            }
            volatile_write8(((segp as u64) + slen) as *u8, 0);
            p = ((p as u64) + slen) as *u8;
            while volatile_read8(p) == 47 { p = ((p as u64) + 1) as *u8; }

            if !fat32_make_83_name(segp as *u8, nm11p) {
                return false;
            }
            if volatile_read8(p) == 0 {
                volatile_write32(out_dir_cluster as *u8, cur_dir);
                var k: u64 = 0;
                while k < 11 {
                    volatile_write8(((out_leaf11 as u64) + k) as *u8, volatile_read8(((nm11p as u64) + k) as *u8));
                    k += 1;
                }
                return true;
            }
            var de: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
            if !fat32_find_in_dir(vol, cur_dir, nm11p as *u8, &raw mut de, null, null) {
                return false;
            }
            if (de.attr & FAT32_ATTR_DIR) == 0 || de.first_cluster < 2 { return false; }
            cur_dir = de.first_cluster;
        }
    }
}

pub func fat32_mkdir(vol: *mut Fat32Volume, path: str) -> bool {
    if vol == null { return false; }
    unsafe {
        if (*vol).valid == 0 { return false; }
        var parent_c: u32 = 0;
        var nm11: Fat11Buf = Fat11Buf { b: [0; 16] };
        let nm11p = (&raw mut nm11) as *mut u8;
        if !fat32_resolve_parent(vol as *Fat32Volume, path, &raw mut parent_c, nm11p) {
            return false;
        }
        var existing: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
        if fat32_find_in_dir(vol as *Fat32Volume, parent_c, nm11p as *u8, &raw mut existing, null, null) {
            return (existing.attr & FAT32_ATTR_DIR) != 0;
        }
        let dir_c = fat32_alloc_cluster(vol);
        if dir_c == 0 { return false; }
        var slot_lba: u64 = 0;
        var slot_off: u64 = 0;
        if !fat32_alloc_dirent_slot(vol, parent_c, &raw mut slot_lba, &raw mut slot_off) {
            fat32_free_chain(vol as *Fat32Volume, dir_c);
            return false;
        }
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        if !blk_read_sector((*vol).dev, slot_lba, sp) { return false; }
        write_dirent_raw(((sp as u64) + slot_off) as *mut u8, nm11p as *u8, FAT32_ATTR_DIR, dir_c, 0);
        return blk_write_sector((*vol).dev, slot_lba, sp as *u8);
    }
}

pub func fat32_write_file(vol: *mut Fat32Volume, path: str, data: *u8, len: u64) -> i64 {
    if vol == null { return -1; }
    unsafe {
        if (*vol).valid == 0 { return -1; }
        var parent_c: u32 = 0;
        var nm11: Fat11Buf = Fat11Buf { b: [0; 16] };
        let nm11p = (&raw mut nm11) as *mut u8;
        if !fat32_resolve_parent(vol as *Fat32Volume, path, &raw mut parent_c, nm11p) {
            return -1;
        }

        var de: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
        var slot_lba: u64 = 0;
        var slot_off: u64 = 0;
        if fat32_find_in_dir(vol as *Fat32Volume, parent_c, nm11p as *u8, &raw mut de, &raw mut slot_lba, &raw mut slot_off) {
            if (de.attr & FAT32_ATTR_DIR) != 0 { return -1; }
            if de.first_cluster >= 2 { fat32_free_chain(vol as *Fat32Volume, de.first_cluster); }
        } else {
            if !fat32_alloc_dirent_slot(vol, parent_c, &raw mut slot_lba, &raw mut slot_off) { return -1; }
        }

        var first_c: u32 = 0;
        var prev_c: u32 = 0;
        var written: u64 = 0;
        let clus_bytes = ((*vol).sectors_per_cluster as u64) * 512;
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;

        if len > 0 && data != null {
            while written < len {
                let nc = fat32_alloc_cluster(vol);
                if nc == 0 { return -1; }
                if first_c == 0 { first_c = nc; }
                if prev_c != 0 { fat32_write_fat_entry(vol as *Fat32Volume, prev_c, nc); }
                prev_c = nc;

                let base_lba = fat32_cluster_to_lba(vol as *Fat32Volume, nc) as u64;
                var s: u64 = 0;
                while s < ((*vol).sectors_per_cluster as u64) && written < len {
                    zero_512(sp);
                    var b: u64 = 0;
                    while b < 512 && written < len {
                        volatile_write8(((sp as u64) + b) as *u8, volatile_read8(((data as u64) + written) as *u8));
                        b += 1;
                        written += 1;
                    }
                    if !blk_write_sector((*vol).dev, base_lba + s, sp as *u8) { return -1; }
                    s += 1;
                }
                if clus_bytes == 0 { break; }
            }
        }

        if !blk_read_sector((*vol).dev, slot_lba, sp) { return -1; }
        write_dirent_raw(((sp as u64) + slot_off) as *mut u8, nm11p as *u8, FAT32_ATTR_ARCH, first_c, len as u32);
        if !blk_write_sector((*vol).dev, slot_lba, sp as *u8) { return -1; }
        return written as i64;
    }
}

pub func fat32_read_file(vol: *Fat32Volume, path: str, dst: *mut u8, cap: u64) -> i64 {
    if vol == null || dst == null { return -1; }
    unsafe {
        if (*vol).valid == 0 { return -1; }
        var parent_c: u32 = 0;
        var nm11: Fat11Buf = Fat11Buf { b: [0; 16] };
        let nm11p = (&raw mut nm11) as *mut u8;
        if !fat32_resolve_parent(vol, path, &raw mut parent_c, nm11p) {
            return -1;
        }
        var de: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
        if !fat32_find_in_dir(vol, parent_c, nm11p as *u8, &raw mut de, null, null) {
            return -1;
        }
        if (de.attr & FAT32_ATTR_DIR) != 0 { return -1; }

        var to_read = de.file_size as u64;
        if to_read > cap { to_read = cap; }
        var rd: u64 = 0;
        var c = de.first_cluster;
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        while rd < to_read && c >= 2 && c < FAT32_EOC {
            let base_lba = fat32_cluster_to_lba(vol, c) as u64;
            var s: u64 = 0;
            while s < ((*vol).sectors_per_cluster as u64) && rd < to_read {
                if !blk_read_sector((*vol).dev, base_lba + s, sp) { return -1; }
                var b: u64 = 0;
                while b < 512 && rd < to_read {
                    volatile_write8(((dst as u64) + rd) as *u8, volatile_read8(((sp as u64) + b) as *u8));
                    b += 1;
                    rd += 1;
                }
                s += 1;
            }
            c = fat32_read_fat_entry(vol, c);
        }
        return rd as i64;
    }
}

pub func fat32_unlink(vol: *mut Fat32Volume, path: str) -> bool {
    if vol == null { return false; }
    unsafe {
        if (*vol).valid == 0 { return false; }
        var parent_c: u32 = 0;
        var nm11: Fat11Buf = Fat11Buf { b: [0; 16] };
        let nm11p = (&raw mut nm11) as *mut u8;
        if !fat32_resolve_parent(vol as *Fat32Volume, path, &raw mut parent_c, nm11p) {
            return false;
        }
        var de: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
        var slot_lba: u64 = 0;
        var slot_off: u64 = 0;
        if !fat32_find_in_dir(vol as *Fat32Volume, parent_c, nm11p as *u8, &raw mut de, &raw mut slot_lba, &raw mut slot_off) {
            return false;
        }
        if de.first_cluster >= 2 {
            fat32_free_chain(vol as *Fat32Volume, de.first_cluster);
        }
        var sec: FatSecBuf = FatSecBuf { b: [0; 512] };
        let sp = (&raw mut sec) as *mut u8;
        if !blk_read_sector((*vol).dev, slot_lba, sp) { return false; }
        volatile_write8(((sp as u64) + slot_off) as *u8, 0xE5);
        return blk_write_sector((*vol).dev, slot_lba, sp as *u8);
    }
}
