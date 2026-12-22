// Read-Only ISO-9660 Primary Volume Descriptor (PVD) & Full Directory Traversal / File Reader
// Supports standard ECMA-119 (case-insensitive, strips ';1') and Rock Ridge NM long filenames.

import "../drivers/atapi.ak";

@repr(C)
pub struct Iso9660Volume {
    pub valid: u32,
    pub block_size: u32,
    pub volume_blocks: u32,
    pub root_extent_lba: u32,
    pub root_data_len: u32,
    pub pad: u32,
    pub volume_id: [u8; 33],
}

@repr(C)
pub struct IsoDirEntry {
    pub valid: u32,
    pub is_dir: u32,
    pub extent_lba: u32,
    pub data_len: u32,
    pub name: [u8; 64],
}

func iso_rd32_le(p: u64) -> u32 {
    unsafe {
        return (volatile_read8(p as *u8) as u32) |
               ((volatile_read8((p + 1) as *u8) as u32) << 8) |
               ((volatile_read8((p + 2) as *u8) as u32) << 16) |
               ((volatile_read8((p + 3) as *u8) as u32) << 24);
    }
}

func iso_rd16_le(p: u64) -> u16 {
    unsafe {
        return (volatile_read8(p as *u8) as u16) |
               ((volatile_read8((p + 1) as *u8) as u16) << 8);
    }
}

func iso_lower(c: u8) -> u8 {
    if c >= 65 && c <= 90 { return c + 32; }
    return c;
}

func iso_name_eq_nocase(a: *u8, b: *u8) -> bool {
    var i: u64 = 0;
    unsafe {
        while i < 63 {
            let ca = iso_lower(volatile_read8((a as u64 + i) as *u8));
            let cb = iso_lower(volatile_read8((b as u64 + i) as *u8));
            if ca != cb { return false; }
            if ca == 0 { return true; }
            i += 1;
        }
    }
    return true;
}

pub func iso9660_parse_pvd(sector2048: *u8, len: u64, out: *mut Iso9660Volume) -> bool {
    if sector2048 == null || len < 2048 || out == null { return false; }
    let s = sector2048 as u64;
    unsafe {
        (*out).valid = 0;
        if volatile_read8(s as *u8) != 1 ||
           volatile_read8((s + 1) as *u8) != 67 || // 'C'
           volatile_read8((s + 2) as *u8) != 68 || // 'D'
           volatile_read8((s + 3) as *u8) != 48 || // '0'
           volatile_read8((s + 4) as *u8) != 48 || // '0'
           volatile_read8((s + 5) as *u8) != 49 || // '1'
           volatile_read8((s + 6) as *u8) != 1 {
            return false;
        }
        (*out).volume_blocks = iso_rd32_le(s + 80);
        (*out).block_size = iso_rd16_le(s + 128) as u32;
        if (*out).block_size != 2048 { return false; }
        (*out).root_extent_lba = iso_rd32_le(s + 156 + 2);
        (*out).root_data_len = iso_rd32_le(s + 156 + 10);
        var i: u64 = 0;
        var last_nonspace: u64 = 0;
        while i < 32 {
            let ch = volatile_read8((s + 40 + i) as *u8);
            (*out).volume_id[i] = ch;
            if ch != 32 && ch != 0 { last_nonspace = i + 1; }
            i += 1;
        }
        (*out).volume_id[last_nonspace] = 0;
        (*out).valid = 1;
    }
    return true;
}

// Parse one directory record name into out_name (prefers Rock Ridge NM entry if present; strips ';1')
unsafe func iso_extract_name(rec: u64, rec_len: u64, out_name: *mut u8) -> u64 {
    let id_len = volatile_read8((rec + 32) as *u8) as u64;
    if id_len == 1 {
        let b0 = volatile_read8((rec + 33) as *u8);
        if b0 == 0 {
            volatile_write8(out_name, 46); // "."
            volatile_write8((out_name as u64 + 1) as *u8, 0);
            return 1;
        }
        if b0 == 1 {
            volatile_write8(out_name, 46);
            volatile_write8((out_name as u64 + 1) as *u8, 46);
            volatile_write8((out_name as u64 + 2) as *u8, 0);
            return 2;
        }
    }

    // Check Rock Ridge System Use Area (SUSP) for 'NM' entry
    var su_off: u64 = 33 + id_len;
    if (su_off & 1) != 0 { su_off += 1; }
    var rr_len: u64 = 0;
    while su_off + 4 <= rec_len {
        let s0 = volatile_read8((rec + su_off) as *u8);
        let s1 = volatile_read8((rec + su_off + 1) as *u8);
        let slen = volatile_read8((rec + su_off + 2) as *u8) as u64;
        if slen < 4 || su_off + slen > rec_len { break; }
        if s0 == 78 && s1 == 77 && slen > 5 { // 'N','M'
            let nm_bytes = slen - 5;
            var k: u64 = 0;
            while k < nm_bytes && rr_len + 1 < 64 {
                volatile_write8((out_name as u64 + rr_len) as *u8, volatile_read8((rec + su_off + 5 + k) as *u8));
                rr_len += 1;
                k += 1;
            }
        }
        su_off += slen;
    }
    if rr_len > 0 {
        volatile_write8((out_name as u64 + rr_len) as *u8, 0);
        return rr_len;
    }

    // Standard ECMA-119 fallback (strip ';1' version suffix)
    var out_n: u64 = 0;
    var i: u64 = 0;
    while i < id_len && out_n + 1 < 64 {
        let ch = volatile_read8((rec + 33 + i) as *u8);
        if ch == 59 { break; } // ';'
        volatile_write8((out_name as u64 + out_n) as *u8, ch);
        out_n += 1;
        i += 1;
    }
    // Strip trailing dot on extensionless ISO names
    if out_n > 0 && volatile_read8((out_name as u64 + out_n - 1) as *u8) == 46 {
        out_n -= 1;
    }
    volatile_write8((out_name as u64 + out_n) as *u8, 0);
    return out_n;
}

pub unsafe func iso9660_mount(drv: *mut AtapiDrive, sec2048: *mut u8, out_vol: *mut Iso9660Volume) -> bool {
    if drv == null || (*drv).present == 0 || sec2048 == null || out_vol == null { return false; }
    var lba: u32 = 16;
    while lba < 24 {
        if !atapi_read_sector2048(drv, lba, sec2048) { return false; }
        let kind = volatile_read8(sec2048 as *u8);
        if kind == 1 {
            return iso9660_parse_pvd(sec2048 as *u8, 2048, out_vol);
        }
        if kind == 0xFF { return false; }
        lba += 1;
    }
    return false;
}

// Find a direct child entry by name (case-insensitive) inside directory extent [dir_lba, dir_len)
pub unsafe func iso9660_find_in_dir(
    drv: *mut AtapiDrive,
    dir_lba: u32,
    dir_len: u32,
    target_name: *u8,
    sec2048: *mut u8,
    out_entry: *mut IsoDirEntry
) -> bool {
    if drv == null || target_name == null || sec2048 == null || out_entry == null { return false; }
    (*out_entry).valid = 0;
    let total_secs = ((dir_len as u64) + 2047) / 2048;
    var s: u64 = 0;
    while s < total_secs && s < 32 {
        if !atapi_read_sector2048(drv, dir_lba + (s as u32), sec2048) { return false; }
        var off: u64 = 0;
        let base = sec2048 as u64;
        while off + 33 < 2048 {
            let rec_len = volatile_read8((base + off) as *u8) as u64;
            if rec_len == 0 { break; }
            if off + rec_len > 2048 { break; }
            var nm_buf: [u8; 64] = [0; 64];
            iso_extract_name(base + off, rec_len, (&raw mut nm_buf[0] as u64) as *mut u8);
            if iso_name_eq_nocase((&raw nm_buf[0] as u64) as *u8, target_name) {
                (*out_entry).valid = 1;
                let flags = volatile_read8((base + off + 25) as *u8);
                if (flags & 0x02) != 0 { (*out_entry).is_dir = 1; } else { (*out_entry).is_dir = 0; }
                (*out_entry).extent_lba = iso_rd32_le(base + off + 2);
                (*out_entry).data_len = iso_rd32_le(base + off + 10);
                var k: u64 = 0;
                while k < 64 {
                    (*out_entry).name[k] = nm_buf[k];
                    if nm_buf[k] == 0 { break; }
                    k += 1;
                }
                return true;
            }
            off += rec_len;
        }
        s += 1;
    }
    return false;
}

// Resolve an absolute path like "/apps/selam_demo.elf" (rejects ".." traversal)
pub unsafe func iso9660_resolve_path(
    drv: *mut AtapiDrive,
    vol: *Iso9660Volume,
    path: *u8,
    sec2048: *mut u8,
    out_entry: *mut IsoDirEntry
) -> bool {
    if drv == null || vol == null || (*vol).valid == 0 || path == null || out_entry == null {
        return false;
    }
    var cur_lba = (*vol).root_extent_lba;
    var cur_len = (*vol).root_data_len;
    var p = path;
    while volatile_read8(p) == 47 { p = (p as u64 + 1) as *u8; }
    if volatile_read8(p) == 0 {
        (*out_entry).valid = 1;
        (*out_entry).is_dir = 1;
        (*out_entry).extent_lba = cur_lba;
        (*out_entry).data_len = cur_len;
        (*out_entry).name[0] = 47;
        (*out_entry).name[1] = 0;
        return true;
    }

    var comp: [u8; 64] = [0; 64];
    while volatile_read8(p) != 0 {
        var clen: u64 = 0;
        while volatile_read8(p) != 0 && volatile_read8(p) != 47 && clen + 1 < 64 {
            comp[clen] = volatile_read8(p);
            clen += 1;
            p = (p as u64 + 1) as *u8;
        }
        comp[clen] = 0;
        while volatile_read8(p) == 47 { p = (p as u64 + 1) as *u8; }
        // Reject parent traversal
        if clen == 2 && comp[0] == 46 && comp[1] == 46 { return false; }
        if !iso9660_find_in_dir(drv, cur_lba, cur_len, (&raw comp[0] as u64) as *u8, sec2048, out_entry) {
            return false;
        }
        if volatile_read8(p) != 0 {
            if (*out_entry).is_dir == 0 { return false; }
            cur_lba = (*out_entry).extent_lba;
            cur_len = (*out_entry).data_len;
        }
    }
    return true;
}

// Read file bytes from an ISO-9660 extent into dst (returns bytes read, or 0 on error)
pub unsafe func iso9660_read_file(
    drv: *mut AtapiDrive,
    entry: *IsoDirEntry,
    dst: *mut u8,
    max_cap: u64,
    sec2048: *mut u8
) -> u64 {
    if drv == null || entry == null || (*entry).valid == 0 || (*entry).is_dir != 0 || dst == null {
        return 0;
    }
    let fsize = (*entry).data_len as u64;
    if fsize == 0 || fsize > max_cap { return 0; }
    var remaining = fsize;
    var written: u64 = 0;
    var lba = (*entry).extent_lba;
    while remaining > 0 {
        if !atapi_read_sector2048(drv, lba, sec2048) { return 0; }
        var chunk = remaining;
        if chunk > 2048 { chunk = 2048; }
        var i: u64 = 0;
        while i < chunk {
            volatile_write8((dst as u64 + written + i) as *u8, volatile_read8((sec2048 as u64 + i) as *u8));
            i += 1;
        }
        written += chunk;
        remaining -= chunk;
        lba += 1;
    }
    return written;
}

// Enumerate entries in a directory extent into out_entries[0..max_entries)
pub unsafe func iso9660_list_dir(
    drv: *mut AtapiDrive,
    dir_lba: u32,
    dir_len: u32,
    sec2048: *mut u8,
    out_entries: *mut IsoDirEntry,
    max_entries: u64
) -> u64 {
    if drv == null || sec2048 == null || out_entries == null || max_entries == 0 { return 0; }
    var count: u64 = 0;
    let total_secs = ((dir_len as u64) + 2047) / 2048;
    var s: u64 = 0;
    while s < total_secs && s < 16 && count < max_entries {
        if !atapi_read_sector2048(drv, dir_lba + (s as u32), sec2048) { return count; }
        var off: u64 = 0;
        let base = sec2048 as u64;
        while off + 33 < 2048 && count < max_entries {
            let rec_len = volatile_read8((base + off) as *u8) as u64;
            if rec_len == 0 { break; }
            if off + rec_len > 2048 { break; }
            var nm_buf: [u8; 64] = [0; 64];
            let nlen = iso_extract_name(base + off, rec_len, (&raw mut nm_buf[0] as u64) as *mut u8);
            // Skip "." and ".."
            let is_dot = (nlen == 1 && nm_buf[0] == 46) || (nlen == 2 && nm_buf[0] == 46 && nm_buf[1] == 46);
            if !is_dot {
                let dst = ((out_entries as u64) + count * 80) as *mut IsoDirEntry;
                (*dst).valid = 1;
                let flags = volatile_read8((base + off + 25) as *u8);
                if (flags & 0x02) != 0 { (*dst).is_dir = 1; } else { (*dst).is_dir = 0; }
                (*dst).extent_lba = iso_rd32_le(base + off + 2);
                (*dst).data_len = iso_rd32_le(base + off + 10);
                var k: u64 = 0;
                while k < 64 {
                    (*dst).name[k] = nm_buf[k];
                    if nm_buf[k] == 0 { break; }
                    k += 1;
                }
                count += 1;
            }
            off += rec_len;
        }
        s += 1;
    }
    return count;
}
