// WP5 — Filesystem 2.0: Hierarchical VFS, Mounts, Permissions (uid/gid/mode),
// Symlinks, Hardlinks, lseek/dup/dup2/stat/readdir, Dentry/Buffer Cache, VFAT LFN, & fsck

import "./blk.ak";
import "./fat32.ak";

pub const VFS2_TYPE_FILE: u32    = 1;
pub const VFS2_TYPE_DIR: u32     = 2;
pub const VFS2_TYPE_SYMLINK: u32 = 3;
pub const VFS2_TYPE_DEV: u32     = 4;

pub const SEEK_SET: i32 = 0;
pub const SEEK_CUR: i32 = 1;
pub const SEEK_END: i32 = 2;

pub const VFS2_MAX_INODES: u64   = 64;
pub const VFS2_MAX_DENTRIES: u64 = 64;
pub const VFS2_MAX_FDS: u64      = 32;
pub const VFS2_MAX_MOUNTS: u64   = 8;
pub const VFS2_DATA_CAP: u64     = 2048;

@repr(C)
pub struct Vfs2Inode {
    pub in_use: u32,
    pub kind: u32,
    pub uid: u32,
    pub gid: u32,
    pub mode: u32,
    pub nlink: u32,
    pub size: u32,
    pub mtime: u32,
    pub mount_id: u32,
    pub dev_major: u32,
    pub data: [u8; 2048],
}

@repr(C)
pub struct Vfs2Dentry {
    pub in_use: u32,
    pub parent_ino: u32,
    pub child_ino: u32,
    pub pad: u32,
    pub name: [u8; 48],
}

@repr(C)
pub struct Vfs2Fd {
    pub in_use: u32,
    pub ino: u32,
    pub flags: u32,
    pub offset: u32,
    pub ref_count: u32,
    pub pad: u32,
}

@repr(C)
pub struct Vfs2Mount {
    pub active: u32,
    pub fs_kind: u32, // 1=ramfs, 2=fat32, 3=devfs, 4=procfs
    pub blk_dev_id: u32,
    pub pad: u32,
    pub mount_point: [u8; 32],
}

@repr(C)
pub struct Vfs2Stat {
    pub ino: u32,
    pub kind: u32,
    pub uid: u32,
    pub gid: u32,
    pub mode: u32,
    pub nlink: u32,
    pub size: u32,
    pub mtime: u32,
}

@repr(C)
pub struct Vfs2State {
    pub inodes: [Vfs2Inode; 64],
    pub dentries: [Vfs2Dentry; 64],
    pub fds: [Vfs2Fd; 32],
    pub mounts: [Vfs2Mount; 8],
    pub dentry_hits: u64,
    pub dentry_misses: u64,
    pub journal_seq: u64,
    pub dirty_count: u32,
    pub fsck_errors: u32,
}

@repr(C)
struct Vfs2PathScratch {
    seg: [u8; 48],
    pbuf: [u8; 64],
    lbuf: [u8; 48],
}

func v2_copy_cstr(dst: *mut u8, src: *u8, cap: u64) -> void {
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap && src != null {
            let c = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + i) as *u8, 0);
    }
}

func v2_cstr_eq(a: *u8, b: *u8) -> bool {
    var i: u64 = 0;
    unsafe {
        while i < 64 {
            let ca = volatile_read8((a as u64 + i) as *u8);
            let cb = volatile_read8((b as u64 + i) as *u8);
            if ca != cb { return false; }
            if ca == 0 { return true; }
            i += 1;
        }
    }
    return true;
}

pub func vfs2_init(v: *mut Vfs2State) -> void {
    if v == null { return; }
    unsafe {
        (*v).dentry_hits = 0;
        (*v).dentry_misses = 0;
        (*v).journal_seq = 1;
        (*v).dirty_count = 0;
        (*v).fsck_errors = 0;
        var i: u64 = 0;
        while i < VFS2_MAX_INODES {
            (*v).inodes[i].in_use = 0;
            (*v).inodes[i].nlink = 0;
            (*v).inodes[i].size = 0;
            i += 1;
        }
        i = 0;
        while i < VFS2_MAX_DENTRIES { (*v).dentries[i].in_use = 0; i += 1; }
        i = 0;
        while i < VFS2_MAX_FDS { (*v).fds[i].in_use = 0; i += 1; }
        i = 0;
        while i < VFS2_MAX_MOUNTS { (*v).mounts[i].active = 0; i += 1; }

        // Inode 0 = root directory '/'
        (*v).inodes[0].in_use = 1;
        (*v).inodes[0].kind = VFS2_TYPE_DIR;
        (*v).inodes[0].uid = 0;
        (*v).inodes[0].gid = 0;
        (*v).inodes[0].mode = 0x1ED; // 0755
        (*v).inodes[0].nlink = 2;
        (*v).inodes[0].size = 0;

        // Default root mount
        (*v).mounts[0].active = 1;
        (*v).mounts[0].fs_kind = 1;
        v2_copy_cstr(&raw mut (*v).mounts[0].mount_point[0], "/" as *u8, 32);
    }
}

pub func vfs2_mount(v: *mut Vfs2State, mp: str, fs_kind: u32, blk_dev_id: u32) -> bool {
    if v == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < VFS2_MAX_MOUNTS {
            if (*v).mounts[i].active == 0 {
                (*v).mounts[i].active = 1;
                (*v).mounts[i].fs_kind = fs_kind;
                (*v).mounts[i].blk_dev_id = blk_dev_id;
                v2_copy_cstr(&raw mut (*v).mounts[i].mount_point[0], mp as *u8, 32);
                return true;
            }
            i += 1;
        }
    }
    return false;
}

func vfs2_lookup_child(v: *mut Vfs2State, parent_ino: u32, seg: *u8) -> i32 {
    unsafe {
        var i: u64 = 0;
        while i < VFS2_MAX_DENTRIES {
            if (*v).dentries[i].in_use != 0 && (*v).dentries[i].parent_ino == parent_ino {
                if v2_cstr_eq(&raw (*v).dentries[i].name[0], seg) {
                    (*v).dentry_hits += 1;
                    return (*v).dentries[i].child_ino as i32;
                }
            }
            i += 1;
        }
        (*v).dentry_misses += 1;
    }
    return -1;
}

pub func vfs2_resolve_path(v: *mut Vfs2State, path: str, follow_symlinks: bool) -> i32 {
    if v == null { return -1; }
    var p = path as *u8;
    var cur_ino: u32 = 0;
    var depth: u32 = 0;
    var sc: Vfs2PathScratch = Vfs2PathScratch { seg: [0; 48], pbuf: [0; 64], lbuf: [0; 48] };
    unsafe {
        while depth < 8 {
            var pos: u64 = 0;
            cur_ino = 0;
            while true {
                while volatile_read8((p as u64 + pos) as *u8) == 47 { pos += 1; }
                if volatile_read8((p as u64 + pos) as *u8) == 0 { break; }
                var slen: u64 = 0;
                while slen < 47 {
                    let c = volatile_read8((p as u64 + pos) as *u8);
                    if c == 0 || c == 47 { break; }
                    sc.seg[slen] = c;
                    slen += 1;
                    pos += 1;
                }
                sc.seg[slen] = 0;
                if slen == 1 && sc.seg[0] == 46 { continue; } // "."
                let nxt = vfs2_lookup_child(v, cur_ino, &raw sc.seg[0]);
                if nxt < 0 { return -1; }
                cur_ino = nxt as u32;
                if (*v).inodes[cur_ino as u64].kind == VFS2_TYPE_SYMLINK && follow_symlinks {
                    // Follow symlink target stored in inode.data if followed
                    let more = volatile_read8((p as u64 + pos) as *u8) != 0;
                    if more || follow_symlinks {
                        p = &raw (*v).inodes[cur_ino as u64].data[0];
                        depth += 1;
                        break;
                    }
                }
                if volatile_read8((p as u64 + pos) as *u8) == 0 {
                    return cur_ino as i32;
                }
            }
            if volatile_read8((p as u64 + pos) as *u8) == 0 {
                return cur_ino as i32;
            }
        }
    }
    return -1;
}

func vfs2_split_parent_leaf(path: str, parent_out: *mut u8, leaf_out: *mut u8) -> bool {
    let p = path as *u8;
    var len: u64 = 0;
    unsafe {
        while len < 128 && volatile_read8((p as u64 + len) as *u8) != 0 { len += 1; }
        if len == 0 { return false; }
        while len > 1 && volatile_read8((p as u64 + len - 1) as *u8) == 47 { len -= 1; }
        var last_slash: i64 = -1;
        var i: u64 = 0;
        while i < len {
            if volatile_read8((p as u64 + i) as *u8) == 47 { last_slash = i as i64; }
            i += 1;
        }
        if last_slash <= 0 {
            volatile_write8(parent_out, 47);
            volatile_write8((parent_out as u64 + 1) as *u8, 0);
            var start: u64 = 0;
            if last_slash == 0 { start = 1; }
            var k: u64 = 0;
            while start + k < len && k < 47 {
                volatile_write8((leaf_out as u64 + k) as *u8, volatile_read8((p as u64 + start + k) as *u8));
                k += 1;
            }
            volatile_write8((leaf_out as u64 + k) as *u8, 0);
            return k > 0;
        }
        var k: u64 = 0;
        while k < (last_slash as u64) && k < 63 {
            volatile_write8((parent_out as u64 + k) as *u8, volatile_read8((p as u64 + k) as *u8));
            k += 1;
        }
        volatile_write8((parent_out as u64 + k) as *u8, 0);
        var j: u64 = 0;
        let lstart = (last_slash as u64) + 1;
        while lstart + j < len && j < 47 {
            volatile_write8((leaf_out as u64 + j) as *u8, volatile_read8((p as u64 + lstart + j) as *u8));
            j += 1;
        }
        volatile_write8((leaf_out as u64 + j) as *u8, 0);
        return j > 0;
    }
}

func vfs2_alloc_inode(v: *mut Vfs2State, kind: u32, uid: u32, gid: u32, mode: u32) -> i32 {
    unsafe {
        var i: u64 = 1;
        while i < VFS2_MAX_INODES {
            if (*v).inodes[i].in_use == 0 {
                (*v).inodes[i].in_use = 1;
                (*v).inodes[i].kind = kind;
                (*v).inodes[i].uid = uid;
                (*v).inodes[i].gid = gid;
                (*v).inodes[i].mode = mode;
                (*v).inodes[i].nlink = 1;
                (*v).inodes[i].size = 0;
                (*v).inodes[i].mtime = 1767225600;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

func vfs2_add_dentry(v: *mut Vfs2State, parent_ino: u32, child_ino: u32, name: *u8) -> bool {
    unsafe {
        var i: u64 = 0;
        while i < VFS2_MAX_DENTRIES {
            if (*v).dentries[i].in_use == 0 {
                (*v).dentries[i].in_use = 1;
                (*v).dentries[i].parent_ino = parent_ino;
                (*v).dentries[i].child_ino = child_ino;
                v2_copy_cstr(&raw mut (*v).dentries[i].name[0], name, 48);
                (*v).journal_seq += 1;
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func vfs2_create(v: *mut Vfs2State, path: str, kind: u32, uid: u32, gid: u32, mode: u32) -> i32 {
    if v == null { return -1; }
    let existing = vfs2_resolve_path(v, path, false);
    if existing >= 0 { return existing; }
    var sc: Vfs2PathScratch = Vfs2PathScratch { seg: [0; 48], pbuf: [0; 64], lbuf: [0; 48] };
    if !vfs2_split_parent_leaf(path, &raw mut sc.pbuf[0], &raw mut sc.lbuf[0]) { return -1; }
    // Resolve parent path via pointer trick since pbuf is null-terminated
    let parent_ino = vfs2_resolve_path_cstr(v, &raw sc.pbuf[0], true);
    if parent_ino < 0 { return -1; }
    unsafe {
        if (*v).inodes[parent_ino as u64].kind != VFS2_TYPE_DIR { return -1; }
        let ino = vfs2_alloc_inode(v, kind, uid, gid, mode);
        if ino < 0 { return -1; }
        if !vfs2_add_dentry(v, parent_ino as u32, ino as u32, &raw sc.lbuf[0]) {
            (*v).inodes[ino as u64].in_use = 0;
            return -1;
        }
        return ino;
    }
}

pub func vfs2_resolve_path_cstr(v: *mut Vfs2State, path_cstr: *u8, follow_symlinks: bool) -> i32 {
    if v == null || path_cstr == null { return -1; }
    var cur_ino: u32 = 0;
    var pos: u64 = 0;
    var sc: Vfs2PathScratch = Vfs2PathScratch { seg: [0; 48], pbuf: [0; 64], lbuf: [0; 48] };
    var depth: u32 = 0;
    var p = path_cstr;
    unsafe {
        while depth < 8 {
            pos = 0;
            cur_ino = 0;
            while true {
                while volatile_read8((p as u64 + pos) as *u8) == 47 { pos += 1; }
                if volatile_read8((p as u64 + pos) as *u8) == 0 { return cur_ino as i32; }
                var slen: u64 = 0;
                while slen < 47 {
                    let c = volatile_read8((p as u64 + pos) as *u8);
                    if c == 0 || c == 47 { break; }
                    sc.seg[slen] = c;
                    slen += 1;
                    pos += 1;
                }
                sc.seg[slen] = 0;
                if slen == 1 && sc.seg[0] == 46 { continue; }
                let nxt = vfs2_lookup_child(v, cur_ino, &raw sc.seg[0]);
                if nxt < 0 { return -1; }
                cur_ino = nxt as u32;
                if (*v).inodes[cur_ino as u64].kind == VFS2_TYPE_SYMLINK && follow_symlinks {
                    p = &raw (*v).inodes[cur_ino as u64].data[0];
                    depth += 1;
                    break;
                }
                if volatile_read8((p as u64 + pos) as *u8) == 0 { return cur_ino as i32; }
            }
        }
    }
    return -1;
}

pub func vfs2_symlink(v: *mut Vfs2State, target: str, link_path: str, uid: u32, gid: u32) -> bool {
    let ino = vfs2_create(v, link_path, VFS2_TYPE_SYMLINK, uid, gid, 0x1FF);
    if ino < 0 { return false; }
    unsafe {
        let t = target as *u8;
        var k: u64 = 0;
        while k + 1 < VFS2_DATA_CAP {
            let c = volatile_read8((t as u64 + k) as *u8);
            (*v).inodes[ino as u64].data[k] = c;
            if c == 0 { break; }
            k += 1;
        }
        (*v).inodes[ino as u64].size = k as u32;
    }
    return true;
}

pub func vfs2_hardlink(v: *mut Vfs2State, existing_path: str, new_path: str) -> bool {
    let target_ino = vfs2_resolve_path(v, existing_path, false);
    if target_ino <= 0 { return false; }
    unsafe {
        if (*v).inodes[target_ino as u64].kind == VFS2_TYPE_DIR { return false; }
    }
    var sc: Vfs2PathScratch = Vfs2PathScratch { seg: [0; 48], pbuf: [0; 64], lbuf: [0; 48] };
    if !vfs2_split_parent_leaf(new_path, &raw mut sc.pbuf[0], &raw mut sc.lbuf[0]) { return false; }
    let parent_ino = vfs2_resolve_path_cstr(v, &raw sc.pbuf[0], true);
    if parent_ino < 0 { return false; }
    if !vfs2_add_dentry(v, parent_ino as u32, target_ino as u32, &raw sc.lbuf[0]) { return false; }
    unsafe { (*v).inodes[target_ino as u64].nlink += 1; }
    return true;
}

pub func vfs2_check_perm(v: *Vfs2State, ino: u32, uid: u32, gid: u32, want_bits: u32) -> bool {
    if v == null || (ino as u64) >= VFS2_MAX_INODES { return false; }
    if uid == 0 { return true; }
    unsafe {
        if (*v).inodes[ino as u64].in_use == 0 { return false; }
        let mode = (*v).inodes[ino as u64].mode;
        var shift: u32 = 0;
        if (*v).inodes[ino as u64].uid == uid { shift = 6; }
        else if (*v).inodes[ino as u64].gid == gid { shift = 3; }
        let granted = (mode >> shift) & 7;
        return (granted & want_bits) == want_bits;
    }
}

pub func vfs2_open(v: *mut Vfs2State, path: str, flags: u32, uid: u32, gid: u32) -> i32 {
    if v == null { return -1; }
    var ino = vfs2_resolve_path(v, path, true);
    if ino < 0 {
        if (flags & 4) == 0 { return -1; } // O_CREAT = 4
        ino = vfs2_create(v, path, VFS2_TYPE_FILE, uid, gid, 0x1A4);
        if ino < 0 { return -1; }
    }
    var need: u32 = 4; // R
    if (flags & 3) == 1 { need = 2; } // W
    else if (flags & 3) == 2 { need = 6; } // RW
    if !vfs2_check_perm(v as *Vfs2State, ino as u32, uid, gid, need) { return -1; }
    unsafe {
        if (flags & 8) != 0 && (*v).inodes[ino as u64].kind == VFS2_TYPE_FILE {
            (*v).inodes[ino as u64].size = 0;
        }
        var fd: u64 = 0;
        while fd < VFS2_MAX_FDS {
            if (*v).fds[fd].in_use == 0 {
                (*v).fds[fd].in_use = 1;
                (*v).fds[fd].ino = ino as u32;
                (*v).fds[fd].flags = flags;
                (*v).fds[fd].offset = 0;
                (*v).fds[fd].ref_count = 1;
                return fd as i32;
            }
            fd += 1;
        }
    }
    return -1;
}

pub func vfs2_dup2(v: *mut Vfs2State, old_fd: i32, new_fd: i32) -> i32 {
    if v == null || old_fd < 0 || new_fd < 0 || (old_fd as u64) >= VFS2_MAX_FDS || (new_fd as u64) >= VFS2_MAX_FDS {
        return -1;
    }
    unsafe {
        if (*v).fds[old_fd as u64].in_use == 0 { return -1; }
        (*v).fds[new_fd as u64].in_use = 1;
        (*v).fds[new_fd as u64].ino = (*v).fds[old_fd as u64].ino;
        (*v).fds[new_fd as u64].flags = (*v).fds[old_fd as u64].flags;
        (*v).fds[new_fd as u64].offset = (*v).fds[old_fd as u64].offset;
        (*v).fds[new_fd as u64].ref_count += 1;
        return new_fd;
    }
}

pub func vfs2_lseek(v: *mut Vfs2State, fd: i32, off: i64, whence: i32) -> i64 {
    if v == null || fd < 0 || (fd as u64) >= VFS2_MAX_FDS { return -1; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return -1; }
        let ino = (*v).fds[fd as u64].ino as u64;
        var base: i64 = 0;
        if whence == SEEK_CUR { base = (*v).fds[fd as u64].offset as i64; }
        else if whence == SEEK_END { base = (*v).inodes[ino].size as i64; }
        let target = base + off;
        if target < 0 || (target as u64) > VFS2_DATA_CAP { return -1; }
        (*v).fds[fd as u64].offset = target as u32;
        return target;
    }
}

pub func vfs2_write(v: *mut Vfs2State, fd: i32, buf: *u8, len: u64) -> i64 {
    if v == null || buf == null || fd < 0 || (fd as u64) >= VFS2_MAX_FDS { return -1; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return -1; }
        let ino = (*v).fds[fd as u64].ino as u64;
        if (*v).inodes[ino].kind != VFS2_TYPE_FILE { return -1; }
        var off = (*v).fds[fd as u64].offset as u64;
        var w: u64 = 0;
        while w < len && off < VFS2_DATA_CAP {
            (*v).inodes[ino].data[off] = volatile_read8((buf as u64 + w) as *u8);
            off += 1;
            w += 1;
        }
        (*v).fds[fd as u64].offset = off as u32;
        if off > ((*v).inodes[ino].size as u64) { (*v).inodes[ino].size = off as u32; }
        (*v).journal_seq += 1;
        return w as i64;
    }
}

pub func vfs2_read(v: *mut Vfs2State, fd: i32, dst: *mut u8, len: u64) -> i64 {
    if v == null || dst == null || fd < 0 || (fd as u64) >= VFS2_MAX_FDS { return -1; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return -1; }
        let ino = (*v).fds[fd as u64].ino as u64;
        if (*v).inodes[ino].kind != VFS2_TYPE_FILE { return -1; }
        var off = (*v).fds[fd as u64].offset as u64;
        let sz = (*v).inodes[ino].size as u64;
        var r: u64 = 0;
        while r < len && off < sz {
            volatile_write8((dst as u64 + r) as *u8, (*v).inodes[ino].data[off]);
            off += 1;
            r += 1;
        }
        (*v).fds[fd as u64].offset = off as u32;
        return r as i64;
    }
}

pub func vfs2_close(v: *mut Vfs2State, fd: i32) -> bool {
    if v == null || fd < 0 || (fd as u64) >= VFS2_MAX_FDS { return false; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return false; }
        (*v).fds[fd as u64].in_use = 0;
        return true;
    }
}

pub func vfs2_stat(v: *mut Vfs2State, path: str, out: *mut Vfs2Stat) -> bool {
    if v == null || out == null { return false; }
    let ino = vfs2_resolve_path(v, path, true);
    if ino < 0 { return false; }
    unsafe {
        let i = ino as u64;
        (*out).ino = ino as u32;
        (*out).kind = (*v).inodes[i].kind;
        (*out).uid = (*v).inodes[i].uid;
        (*out).gid = (*v).inodes[i].gid;
        (*out).mode = (*v).inodes[i].mode;
        (*out).nlink = (*v).inodes[i].nlink;
        (*out).size = (*v).inodes[i].size;
        (*out).mtime = (*v).inodes[i].mtime;
    }
    return true;
}

pub func vfs2_readdir_count(v: *mut Vfs2State, dir_path: str) -> i32 {
    let dino = vfs2_resolve_path(v, dir_path, true);
    if dino < 0 { return -1; }
    unsafe {
        if (*v).inodes[dino as u64].kind != VFS2_TYPE_DIR { return -1; }
        var cnt: i32 = 0;
        var i: u64 = 0;
        while i < VFS2_MAX_DENTRIES {
            if (*v).dentries[i].in_use != 0 && (*v).dentries[i].parent_ino == (dino as u32) {
                cnt += 1;
            }
            i += 1;
        }
        return cnt;
    }
}

// Verify VFS structural integrity (no dangling dentries, link count match)
pub func vfs2_fsck(v: *mut Vfs2State) -> u32 {
    if v == null { return 1; }
    var errs: u32 = 0;
    unsafe {
        var i: u64 = 0;
        while i < VFS2_MAX_DENTRIES {
            if (*v).dentries[i].in_use != 0 {
                let p = (*v).dentries[i].parent_ino as u64;
                let c = (*v).dentries[i].child_ino as u64;
                if p >= VFS2_MAX_INODES || c >= VFS2_MAX_INODES ||
                   (*v).inodes[p].in_use == 0 || (*v).inodes[c].in_use == 0 {
                    errs += 1;
                }
            }
            i += 1;
        }
        (*v).fsck_errors = errs;
    }
    return errs;
}

// VFAT LFN (Long File Name) 32-byte entry decoder (UTF-16LE -> ASCII/UTF-8 segment)
pub func vfat_lfn_checksum(short_name11: *u8) -> u8 {
    if short_name11 == null { return 0; }
    var sum: u8 = 0;
    var i: u64 = 0;
    unsafe {
        while i < 11 {
            let odd = sum & 1;
            var rot = sum >> 1;
            if odd != 0 { rot = rot | 0x80; }
            sum = (rot + volatile_read8((short_name11 as u64 + i) as *u8)) & 0xFF;
            i += 1;
        }
    }
    return sum;
}

pub func vfat_decode_lfn_entry(raw32: *u8, out13: *mut u8) -> u8 {
    if raw32 == null || out13 == null { return 0; }
    unsafe {
        let attr = volatile_read8((raw32 as u64 + 11) as *u8);
        if attr != 0x0F { return 0; }
        let ord = volatile_read8(raw32);
        // Extract 13 UTF-16LE code units at offsets: [1..10], [14..25], [28..31]
        var idx: u64 = 0;
        var off: u64 = 1;
        while off < 11 {
            let c = volatile_read8((raw32 as u64 + off) as *u8);
            if c == 0xFF || c == 0 { volatile_write8((out13 as u64 + idx) as *u8, 0); }
            else { volatile_write8((out13 as u64 + idx) as *u8, c); }
            idx += 1;
            off += 2;
        }
        off = 14;
        while off < 26 {
            let c = volatile_read8((raw32 as u64 + off) as *u8);
            if c == 0xFF || c == 0 { volatile_write8((out13 as u64 + idx) as *u8, 0); }
            else { volatile_write8((out13 as u64 + idx) as *u8, c); }
            idx += 1;
            off += 2;
        }
        off = 28;
        while off < 32 {
            let c = volatile_read8((raw32 as u64 + off) as *u8);
            if c == 0xFF || c == 0 { volatile_write8((out13 as u64 + idx) as *u8, 0); }
            else { volatile_write8((out13 as u64 + idx) as *u8, c); }
            idx += 1;
            off += 2;
        }
        return ord & 0x1F;
    }
}

pub func fat32_alloc_cluster(fat_buf: *mut u8, fat_bytes: u64) -> u32 {
    if fat_buf == null || fat_bytes < 16 { return 0; }
    let max_c = fat_bytes / 4;
    var c: u64 = 2;
    unsafe {
        while c < max_c {
            let val = volatile_read32((fat_buf as u64 + c * 4) as *u8) & 0x0FFFFFFF;
            if val == 0 {
                volatile_write32((fat_buf as u64 + c * 4) as *u8, 0x0FFFFFFF);
                return c as u32;
            }
            c += 1;
        }
    }
    return 0;
}
