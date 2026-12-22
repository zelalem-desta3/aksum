// AKFS 0.4 — Hardened Persistent Block Filesystem backed by ATA PIO disk sectors (0x1F0)
// Layout:
//   LBA 0      : Primary Superblock ("AKFS0004" or compat "AKFS0003", version=4, max_files=16, write_seq, file_count, crc32)
//   LBA 1..16  : 16 Inode/Data records (1 x 512B sector each):
//                [0] in_use (u8), [1] kind (1=file, 2=dir), [2] name_len (u8), [3] flags (u8)
//                [4..7] data_len (u32), [8..47] name (40B), [48..507] data (460B), [508..511] inode_crc32
//   LBA 17     : Backup Superblock (atomic mirror of LBA 0 for torn-write / corruption recovery)

import "../drivers/ata.ak";
import "./vfs.ak";

pub const AKFS_MAX_FILES: u64    = 16;
pub const AKFS_MAX_NAME: u64     = 40;
pub const AKFS_MAX_DATA: u64     = 460;
pub const AKFS_KIND_FILE: u8     = 1;
pub const AKFS_KIND_DIR: u8      = 2;
pub const AKFS_VERSION: u32      = 4;
pub const AKFS_BACKUP_SB_LBA: u32 = 17;

@repr(C)
pub struct AkfsState {
    pub mounted: u32,
    pub io_base: u16,
    pub slave: u8,
    pub recovered_from_backup: u8,
    pub write_seq: u32,
    pub file_count: u32,
    pub total_sectors: u64,
    pub last_fsck_repaired: u32,
    pub last_fsck_ok: u32,
}

func akfs_wr32(p: u64, v: u32) -> void {
    unsafe {
        volatile_write8(p as *u8, (v & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 2) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p + 3) as *u8, ((v >> 24) & 0xFF) as u8);
    }
}

func akfs_rd32(p: u64) -> u32 {
    unsafe {
        return (volatile_read8(p as *u8) as u32) |
               ((volatile_read8((p + 1) as *u8) as u32) << 8) |
               ((volatile_read8((p + 2) as *u8) as u32) << 16) |
               ((volatile_read8((p + 3) as *u8) as u32) << 24);
    }
}

pub func akfs_checksum512(sec: *u8) -> u32 {
    var h: u32 = 2166136261;
    var i: u64 = 0;
    unsafe {
        while i < 508 {
            h = (h ^ (volatile_read8((sec as u64 + i) as *u8) as u32)) * 16777619;
            i += 1;
        }
    }
    return h;
}

func akfs_magic_v4_ok(sec: *u8) -> bool {
    let s = sec as u64;
    unsafe {
        return volatile_read8((s + 0) as *u8) == 65 && // A
               volatile_read8((s + 1) as *u8) == 75 && // K
               volatile_read8((s + 2) as *u8) == 70 && // F
               volatile_read8((s + 3) as *u8) == 83 && // S
               volatile_read8((s + 4) as *u8) == 48 && // 0
               volatile_read8((s + 5) as *u8) == 48 && // 0
               volatile_read8((s + 6) as *u8) == 48 && // 0
               volatile_read8((s + 7) as *u8) == 52;   // 4
    }
}

func akfs_magic_v3_ok(sec: *u8) -> bool {
    let s = sec as u64;
    unsafe {
        return volatile_read8((s + 0) as *u8) == 65 &&
               volatile_read8((s + 1) as *u8) == 75 &&
               volatile_read8((s + 2) as *u8) == 70 &&
               volatile_read8((s + 3) as *u8) == 83 &&
               volatile_read8((s + 4) as *u8) == 48 &&
               volatile_read8((s + 5) as *u8) == 48 &&
               volatile_read8((s + 6) as *u8) == 48 &&
               volatile_read8((s + 7) as *u8) == 51;   // 3
    }
}

func akfs_write_magic_v4(sec: *mut u8) -> void {
    let s = sec as u64;
    unsafe {
        volatile_write8((s + 0) as *u8, 65);
        volatile_write8((s + 1) as *u8, 75);
        volatile_write8((s + 2) as *u8, 70);
        volatile_write8((s + 3) as *u8, 83);
        volatile_write8((s + 4) as *u8, 48);
        volatile_write8((s + 5) as *u8, 48);
        volatile_write8((s + 6) as *u8, 48);
        volatile_write8((s + 7) as *u8, 52);
    }
}

func akfs_zero512(sec: *mut u8) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 512 {
            volatile_write8((sec as u64 + i) as *u8, 0);
            i += 1;
        }
    }
}

func akfs_name_eq(a: *u8, b: *u8) -> bool {
    var i: u64 = 0;
    unsafe {
        while i < AKFS_MAX_NAME {
            let ca = volatile_read8((a as u64 + i) as *u8);
            let cb = volatile_read8((b as u64 + i) as *u8);
            if ca != cb { return false; }
            if ca == 0 { return true; }
            i += 1;
        }
    }
    return true;
}

// Reject empty paths, ".." traversal, and overly long names
func akfs_clean_name(name: *u8) -> *u8 {
    if name == null { return null; }
    var clean = name;
    unsafe {
        while volatile_read8(clean) == 47 { clean = (clean as u64 + 1) as *u8; }
        if volatile_read8(clean) == 0 { return null; }
        var i: u64 = 0;
        while i < AKFS_MAX_NAME {
            let c = volatile_read8((clean as u64 + i) as *u8);
            if c == 0 { return clean; }
            if c == 46 && volatile_read8((clean as u64 + i + 1) as *u8) == 46 {
                return null; // reject ".."
            }
            i += 1;
        }
    }
    return null;
}

unsafe func akfs_write_super_pair(fs: *mut AkfsState, sec_buf: *mut u8) -> bool {
    akfs_zero512(sec_buf);
    akfs_write_magic_v4(sec_buf);
    akfs_wr32(sec_buf as u64 + 8, AKFS_VERSION);
    akfs_wr32(sec_buf as u64 + 12, (*fs).write_seq);
    akfs_wr32(sec_buf as u64 + 16, (*fs).file_count);
    akfs_wr32(sec_buf as u64 + 508, akfs_checksum512(sec_buf as *u8));
    // Write backup superblock first, then primary superblock (torn-write protection)
    let ok_bak = ata_write_sector28((*fs).io_base, (*fs).slave != 0, AKFS_BACKUP_SB_LBA, sec_buf as *u8);
    let ok_pri = ata_write_sector28((*fs).io_base, (*fs).slave != 0, 0, sec_buf as *u8);
    return ok_bak && ok_pri;
}

pub unsafe func akfs_format(fs: *mut AkfsState, sec_buf: *mut u8) -> bool {
    if fs == null || sec_buf == null { return false; }
    akfs_zero512(sec_buf);
    var slot: u32 = 1;
    while slot <= (AKFS_MAX_FILES as u32) {
        if !ata_write_sector28((*fs).io_base, (*fs).slave != 0, slot, sec_buf as *u8) {
            return false;
        }
        slot += 1;
    }
    (*fs).mounted = 1;
    (*fs).write_seq = 1;
    (*fs).file_count = 0;
    (*fs).recovered_from_backup = 0;
    return akfs_write_super_pair(fs, sec_buf);
}

pub unsafe func akfs_sync_super(fs: *mut AkfsState, sec_buf: *mut u8) -> bool {
    if fs == null || (*fs).mounted == 0 || sec_buf == null { return false; }
    (*fs).write_seq += 1;
    return akfs_write_super_pair(fs, sec_buf);
}

pub unsafe func akfs_mount_or_format(fs: *mut AkfsState, io: u16, slave: bool, sec_buf: *mut u8, out_existed: *mut u8) -> bool {
    if fs == null || sec_buf == null { return false; }
    (*fs).mounted = 0;
    (*fs).io_base = io;
    (*fs).recovered_from_backup = 0;
    (*fs).last_fsck_repaired = 0;
    (*fs).last_fsck_ok = 0;
    if slave { (*fs).slave = 1; } else { (*fs).slave = 0; }
    var info = AtaDriveInfo { present: 0, io_base: io, ctrl_base: 0, slave: 0, lba48: 0, pad: 0, sectors: 0, model: [0; 44] };
    if !ata_identify(io, slave, &raw mut info) || info.sectors < 32 {
        return false;
    }
    (*fs).total_sectors = info.sectors;
    if !ata_read_sector28(io, slave, 0, sec_buf) { return false; }
    let pri_crc_ok = akfs_rd32(sec_buf as u64 + 508) == akfs_checksum512(sec_buf as *u8);
    if pri_crc_ok && (akfs_magic_v4_ok(sec_buf as *u8) || akfs_magic_v3_ok(sec_buf as *u8)) {
        (*fs).mounted = 1;
        (*fs).write_seq = akfs_rd32(sec_buf as u64 + 12);
        (*fs).file_count = akfs_rd32(sec_buf as u64 + 16);
        if out_existed != null { volatile_write8(out_existed, 1); }
        return true;
    }
    // Primary superblock corrupted or invalid -> try backup superblock (LBA 17)!
    if ata_read_sector28(io, slave, AKFS_BACKUP_SB_LBA, sec_buf) {
        let bak_crc_ok = akfs_rd32(sec_buf as u64 + 508) == akfs_checksum512(sec_buf as *u8);
        if bak_crc_ok && akfs_magic_v4_ok(sec_buf as *u8) {
            (*fs).mounted = 1;
            (*fs).write_seq = akfs_rd32(sec_buf as u64 + 12);
            (*fs).file_count = akfs_rd32(sec_buf as u64 + 16);
            (*fs).recovered_from_backup = 1;
            akfs_sync_super(fs, sec_buf); // repair primary immediately
            if out_existed != null { volatile_write8(out_existed, 1); }
            return true;
        }
    }
    if out_existed != null { volatile_write8(out_existed, 0); }
    return akfs_format(fs, sec_buf);
}

// Write a file or directory entry with per-inode CRC32; enforces disk-full error cleanly
pub unsafe func akfs_save_entry(fs: *mut AkfsState, name: *u8, kind: u8, data: *u8, len: u64, sec_buf: *mut u8) -> bool {
    if fs == null || (*fs).mounted == 0 || sec_buf == null { return false; }
    let clean = akfs_clean_name(name);
    if clean == null { return false; }
    var eff_len = len;
    if kind == AKFS_KIND_DIR { eff_len = 0; }
    if eff_len > AKFS_MAX_DATA { eff_len = AKFS_MAX_DATA; }

    var target_slot: u32 = 0;
    var first_free: u32 = 0;
    var s: u32 = 1;
    var found_existing = false;
    while s <= (AKFS_MAX_FILES as u32) {
        if !ata_read_sector28((*fs).io_base, (*fs).slave != 0, s, sec_buf) { return false; }
        let used = volatile_read8(sec_buf as *u8);
        if used != 0 {
            if akfs_name_eq((sec_buf as u64 + 8) as *u8, clean) {
                target_slot = s;
                found_existing = true;
                break;
            }
        } else if first_free == 0 {
            first_free = s;
        }
        s += 1;
    }
    if target_slot == 0 { target_slot = first_free; }
    if target_slot == 0 { return false; } // Disk full (all 16 slots occupied)

    akfs_zero512(sec_buf);
    volatile_write8(sec_buf as *u8, 1);
    volatile_write8((sec_buf as u64 + 1) as *u8, kind);
    var nl: u64 = 0;
    while nl + 1 < AKFS_MAX_NAME {
        let ch = volatile_read8((clean as u64 + nl) as *u8);
        if ch == 0 { break; }
        volatile_write8((sec_buf as u64 + 8 + nl) as *u8, ch);
        nl += 1;
    }
    volatile_write8((sec_buf as u64 + 2) as *u8, nl as u8);
    volatile_write8((sec_buf as u64 + 3) as *u8, 0xA4); // inode v4 CRC marker
    akfs_wr32(sec_buf as u64 + 4, eff_len as u32);
    var bi: u64 = 0;
    while bi < eff_len && data != null {
        volatile_write8((sec_buf as u64 + 48 + bi) as *u8, volatile_read8((data as u64 + bi) as *u8));
        bi += 1;
    }
    akfs_wr32(sec_buf as u64 + 508, akfs_checksum512(sec_buf as *u8));
    if !ata_write_sector28((*fs).io_base, (*fs).slave != 0, target_slot, sec_buf as *u8) {
        return false;
    }
    if !found_existing {
        (*fs).file_count += 1;
    }
    return akfs_sync_super(fs, sec_buf);
}

pub unsafe func akfs_save_file(fs: *mut AkfsState, name: *u8, data: *u8, len: u64, sec_buf: *mut u8) -> bool {
    return akfs_save_entry(fs, name, AKFS_KIND_FILE, data, len, sec_buf);
}

pub unsafe func akfs_mkdir(fs: *mut AkfsState, name: *u8, sec_buf: *mut u8) -> bool {
    return akfs_save_entry(fs, name, AKFS_KIND_DIR, null, 0, sec_buf);
}

pub unsafe func akfs_delete_file(fs: *mut AkfsState, name: *u8, sec_buf: *mut u8) -> bool {
    if fs == null || (*fs).mounted == 0 || sec_buf == null { return false; }
    let clean = akfs_clean_name(name);
    if clean == null { return false; }
    var s: u32 = 1;
    while s <= (AKFS_MAX_FILES as u32) {
        if !ata_read_sector28((*fs).io_base, (*fs).slave != 0, s, sec_buf) { return false; }
        if volatile_read8(sec_buf as *u8) != 0 && akfs_name_eq((sec_buf as u64 + 8) as *u8, clean) {
            akfs_zero512(sec_buf);
            if !ata_write_sector28((*fs).io_base, (*fs).slave != 0, s, sec_buf as *u8) {
                return false;
            }
            if (*fs).file_count > 0 { (*fs).file_count -= 1; }
            return akfs_sync_super(fs, sec_buf);
        }
        s += 1;
    }
    return false;
}

// Consistency check & automatic repair: validates primary/backup superblocks and every inode slot CRC
pub unsafe func akfs_fsck(fs: *mut AkfsState, sec_buf: *mut u8) -> u32 {
    if fs == null || (*fs).mounted == 0 || sec_buf == null { return 0; }
    var repaired: u32 = 0;

    // 1. Verify primary & backup superblocks
    var pri_ok = false;
    var bak_ok = false;
    var pri_seq: u32 = 0;
    var bak_seq: u32 = 0;
    if ata_read_sector28((*fs).io_base, (*fs).slave != 0, 0, sec_buf) {
        if akfs_magic_v4_ok(sec_buf as *u8) && akfs_rd32(sec_buf as u64 + 508) == akfs_checksum512(sec_buf as *u8) {
            pri_ok = true;
            pri_seq = akfs_rd32(sec_buf as u64 + 12);
        }
    }
    if ata_read_sector28((*fs).io_base, (*fs).slave != 0, AKFS_BACKUP_SB_LBA, sec_buf) {
        if akfs_magic_v4_ok(sec_buf as *u8) && akfs_rd32(sec_buf as u64 + 508) == akfs_checksum512(sec_buf as *u8) {
            bak_ok = true;
            bak_seq = akfs_rd32(sec_buf as u64 + 12);
        }
    }
    if !pri_ok && bak_ok {
        (*fs).write_seq = bak_seq;
        (*fs).recovered_from_backup = 1;
        repaired += 1;
    } else if pri_ok && !bak_ok {
        (*fs).write_seq = pri_seq;
        repaired += 1;
    } else if !pri_ok && !bak_ok {
        repaired += 1;
    }

    // 2. Scan all 16 inode sectors; clear corrupted/torn inodes with invalid CRC or absurd length
    var live_count: u32 = 0;
    var s: u32 = 1;
    while s <= (AKFS_MAX_FILES as u32) {
        if ata_read_sector28((*fs).io_base, (*fs).slave != 0, s, sec_buf) {
            let used = volatile_read8(sec_buf as *u8);
            if used != 0 {
                let dlen = akfs_rd32(sec_buf as u64 + 4) as u64;
                let nlen = volatile_read8((sec_buf as u64 + 2) as *u8) as u64;
                let marker = volatile_read8((sec_buf as u64 + 3) as *u8);
                var bad = (dlen > AKFS_MAX_DATA) || (nlen == 0) || (nlen >= AKFS_MAX_NAME);
                if marker == 0xA4 {
                    if akfs_rd32(sec_buf as u64 + 508) != akfs_checksum512(sec_buf as *u8) {
                        bad = true;
                    }
                }
                if bad {
                    akfs_zero512(sec_buf);
                    ata_write_sector28((*fs).io_base, (*fs).slave != 0, s, sec_buf as *u8);
                    repaired += 1;
                } else {
                    live_count += 1;
                }
            }
        }
        s += 1;
    }
    if (*fs).file_count != live_count {
        (*fs).file_count = live_count;
        repaired += 1;
    }
    if repaired > 0 {
        akfs_sync_super(fs, sec_buf);
    }
    (*fs).last_fsck_repaired = repaired;
    (*fs).last_fsck_ok = 1;
    return repaired;
}

pub unsafe func akfs_load_into_vfs(fs: *mut AkfsState, vfs: *mut VfsState, sec_buf: *mut u8) -> u32 {
    if fs == null || (*fs).mounted == 0 || vfs == null || sec_buf == null { return 0; }
    var loaded: u32 = 0;
    var s: u32 = 1;
    while s <= (AKFS_MAX_FILES as u32) {
        if ata_read_sector28((*fs).io_base, (*fs).slave != 0, s, sec_buf) {
            if volatile_read8(sec_buf as *u8) != 0 {
                let kind = volatile_read8((sec_buf as u64 + 1) as *u8);
                let marker = volatile_read8((sec_buf as u64 + 3) as *u8);
                let name_ptr = (sec_buf as u64 + 8) as *u8;
                let data_len = akfs_rd32(sec_buf as u64 + 4) as u64;
                if marker == 0xA4 && akfs_rd32(sec_buf as u64 + 508) != akfs_checksum512(sec_buf as *u8) {
                    // Skip torn/corrupted inode during mount
                    s += 1;
                    continue;
                }
                if kind == AKFS_KIND_DIR {
                    vfs_mkdir_cstr(vfs, name_ptr);
                    loaded += 1;
                } else {
                    var eff_len = data_len;
                    if eff_len > AKFS_MAX_DATA { eff_len = AKFS_MAX_DATA; }
                    let fd = vfs_open_cstr(vfs, name_ptr, VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
                    if fd >= 0 {
                        if eff_len > 0 {
                            vfs_write(vfs, fd, (sec_buf as u64 + 48) as *u8, eff_len);
                        }
                        vfs_close(vfs, fd);
                        loaded += 1;
                    }
                }
            }
        }
        s += 1;
    }
    (*fs).file_count = loaded;
    return loaded;
}
