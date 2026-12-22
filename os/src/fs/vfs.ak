// Virtual Filesystem (VFS) + In-Memory RAMFS

pub const VFS_TYPE_FILE: u32 = 1;
pub const VFS_TYPE_DIR: u32  = 2;

pub const VFS_MAX_NODES: u64    = 32;
pub const VFS_MAX_NAME: u64     = 32;
pub const VFS_MAX_DATA: u64     = 1024;
pub const VFS_MAX_FDS: u64      = 16;

pub const VFS_O_RDONLY: u32 = 0;
pub const VFS_O_WRONLY: u32 = 1;
pub const VFS_O_RDWR: u32   = 2;
pub const VFS_O_CREAT: u32  = 4;
pub const VFS_O_TRUNC: u32  = 8;
pub const VFS_O_APPEND: u32 = 16;

@repr(C)
pub struct RamfsNode {
    pub in_use: u32,
    pub kind: u32,
    pub parent_ino: u32,
    pub size: u32,
    pub mode: u32,
    pub reserved: u32,
    pub name: [u8; 32],
    pub data: [u8; 1024],
}

@repr(C)
pub struct VfsFd {
    pub in_use: u32,
    pub ino: u32,
    pub flags: u32,
    pub offset: u32,
}

@repr(C)
pub struct VfsState {
    pub nodes: [RamfsNode; 32],
    pub fds: [VfsFd; 16],
    pub node_count: u32,
    pub cwd_ino: u32,
}

func vfs_cstr_eq(a: *u8, b: *u8, max_len: u64) -> bool {
    var i: u64 = 0;
    unsafe {
        while i < max_len {
            let ca = volatile_read8((a as u64 + i) as *u8);
            let cb = volatile_read8((b as u64 + i) as *u8);
            if ca != cb { return false; }
            if ca == 0 { return true; }
            i += 1;
        }
    }
    return true;
}

func vfs_copy_name(dst: *mut u8, src: *u8, max_len: u64) -> void {
    var i: u64 = 0;
    unsafe {
        while i + 1 < max_len {
            let ch = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, ch);
            if ch == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + i) as *u8, 0);
    }
}

pub func vfs_init(v: *mut VfsState) -> void {
    if v == null { return; }
    unsafe {
        (*v).node_count = 1;
        (*v).cwd_ino = 0;
        var i: u64 = 0;
        while i < VFS_MAX_NODES {
            (*v).nodes[i].in_use = 0;
            (*v).nodes[i].kind = 0;
            (*v).nodes[i].parent_ino = 0;
            (*v).nodes[i].size = 0;
            (*v).nodes[i].mode = 0;
            (*v).nodes[i].name[0] = 0;
            i += 1;
        }
        // Inode 0 is root '/'
        (*v).nodes[0].in_use = 1;
        (*v).nodes[0].kind = VFS_TYPE_DIR;
        (*v).nodes[0].parent_ino = 0;
        (*v).nodes[0].mode = 0x1ED; // 0755
        (*v).nodes[0].name[0] = 47; // '/'
        (*v).nodes[0].name[1] = 0;

        i = 0;
        while i < VFS_MAX_FDS {
            (*v).fds[i].in_use = 0;
            (*v).fds[i].ino = 0;
            (*v).fds[i].flags = 0;
            (*v).fds[i].offset = 0;
            i += 1;
        }
    }
}

func vfs_strip_leading_slash(path: str) -> *u8 {
    var p = path as *u8;
    unsafe {
        while volatile_read8(p) == 47 {
            p = (p as u64 + 1) as *u8;
        }
    }
    return p;
}

pub func vfs_find_ino(v: *VfsState, path: str) -> i32 {
    if v == null { return -1; }
    let clean = vfs_strip_leading_slash(path);
    unsafe {
        if volatile_read8(clean) == 0 { return 0; }
        var i: u64 = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use != 0 {
                let nm = ((v as u64) + i * 1080 + 24) as *u8;
                if vfs_cstr_eq(nm, clean, VFS_MAX_NAME) {
                    return i as i32;
                }
            }
            i += 1;
        }
    }
    return -1;
}

pub func vfs_create_node(v: *mut VfsState, name: str, kind: u32) -> i32 {
    if v == null { return -1; }
    let clean = vfs_strip_leading_slash(name);
    unsafe {
        if volatile_read8(clean) == 0 { return 0; }
        let existing = vfs_find_ino(v as *VfsState, name);
        if existing >= 0 { return existing; }
        var i: u64 = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use == 0 {
                (*v).nodes[i].in_use = 1;
                (*v).nodes[i].kind = kind;
                (*v).nodes[i].parent_ino = 0;
                (*v).nodes[i].size = 0;
                if kind == VFS_TYPE_DIR {
                    (*v).nodes[i].mode = 0x1ED;
                } else {
                    (*v).nodes[i].mode = 0x1A4;
                }
                let dst = ((v as u64) + i * 1080 + 24) as *mut u8;
                vfs_copy_name(dst, clean, VFS_MAX_NAME);
                (*v).node_count += 1;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func vfs_open(v: *mut VfsState, path: str, flags: u32) -> i32 {
    if v == null { return -1; }
    var ino = vfs_find_ino(v as *VfsState, path);
    if ino < 0 {
        if (flags & VFS_O_CREAT) == 0 { return -1; }
        ino = vfs_create_node(v, path, VFS_TYPE_FILE);
        if ino < 0 { return -1; }
    }
    unsafe {
        if (flags & VFS_O_TRUNC) != 0 && (*v).nodes[ino as u64].kind == VFS_TYPE_FILE {
            (*v).nodes[ino as u64].size = 0;
        }
        var fd: u64 = 0;
        while fd < VFS_MAX_FDS {
            if (*v).fds[fd].in_use == 0 {
                (*v).fds[fd].in_use = 1;
                (*v).fds[fd].ino = ino as u32;
                (*v).fds[fd].flags = flags;
                (*v).fds[fd].offset = 0;
                return fd as i32;
            }
            fd += 1;
        }
    }
    return -1;
}

pub func vfs_open_cstr(v: *mut VfsState, path: *u8, flags: u32) -> i32 {
    if v == null || path == null { return -1; }
    var clean = path;
    unsafe {
        while volatile_read8(clean) == 47 {
            clean = (clean as u64 + 1) as *u8;
        }
        var ino: i32 = -1;
        if volatile_read8(clean) == 0 {
            ino = 0;
        } else {
            var i: u64 = 1;
            while i < VFS_MAX_NODES {
                if (*v).nodes[i].in_use != 0 {
                    let nm = ((v as u64) + i * 1080 + 24) as *u8;
                    if vfs_cstr_eq(nm, clean, VFS_MAX_NAME) {
                        ino = i as i32;
                        break;
                    }
                }
                i += 1;
            }
        }
        if ino < 0 {
            if (flags & VFS_O_CREAT) == 0 { return -1; }
            var i: u64 = 1;
            while i < VFS_MAX_NODES {
                if (*v).nodes[i].in_use == 0 {
                    (*v).nodes[i].in_use = 1;
                    (*v).nodes[i].kind = VFS_TYPE_FILE;
                    (*v).nodes[i].parent_ino = 0;
                    (*v).nodes[i].size = 0;
                    (*v).nodes[i].mode = 0x1A4;
                    let dst = ((v as u64) + i * 1080 + 24) as *mut u8;
                    vfs_copy_name(dst, clean, VFS_MAX_NAME);
                    (*v).node_count += 1;
                    ino = i as i32;
                    break;
                }
                i += 1;
            }
            if ino < 0 { return -1; }
        }
        if (flags & VFS_O_TRUNC) != 0 && (*v).nodes[ino as u64].kind == VFS_TYPE_FILE {
            (*v).nodes[ino as u64].size = 0;
        }
        var fd: u64 = 0;
        while fd < VFS_MAX_FDS {
            if (*v).fds[fd].in_use == 0 {
                (*v).fds[fd].in_use = 1;
                (*v).fds[fd].ino = ino as u32;
                (*v).fds[fd].flags = flags;
                if (flags & VFS_O_APPEND) != 0 && (*v).nodes[ino as u64].kind == VFS_TYPE_FILE {
                    (*v).fds[fd].offset = (*v).nodes[ino as u64].size;
                } else {
                    (*v).fds[fd].offset = 0;
                }
                return fd as i32;
            }
            fd += 1;
        }
    }
    return -1;
}

pub func vfs_close(v: *mut VfsState, fd: i32) -> bool {
    if v == null || fd < 0 || (fd as u64) >= VFS_MAX_FDS { return false; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return false; }
        (*v).fds[fd as u64].in_use = 0;
        (*v).fds[fd as u64].ino = 0;
        (*v).fds[fd as u64].offset = 0;
    }
    return true;
}

pub func vfs_write(v: *mut VfsState, fd: i32, buf: *u8, len: u64) -> i64 {
    if v == null || buf == null || fd < 0 || (fd as u64) >= VFS_MAX_FDS { return -1; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return -1; }
        let ino = (*v).fds[fd as u64].ino as u64;
        if ino >= VFS_MAX_NODES || (*v).nodes[ino].kind != VFS_TYPE_FILE { return -1; }
        var off = (*v).fds[fd as u64].offset as u64;
        var written: u64 = 0;
        while written < len && off < VFS_MAX_DATA {
            let b = volatile_read8((buf as u64 + written) as *u8);
            (*v).nodes[ino].data[off] = b;
            off += 1;
            written += 1;
        }
        (*v).fds[fd as u64].offset = off as u32;
        if off > ((*v).nodes[ino].size as u64) {
            (*v).nodes[ino].size = off as u32;
        }
        return written as i64;
    }
}

pub func vfs_read(v: *mut VfsState, fd: i32, dst: *mut u8, len: u64) -> i64 {
    if v == null || dst == null || fd < 0 || (fd as u64) >= VFS_MAX_FDS { return -1; }
    unsafe {
        if (*v).fds[fd as u64].in_use == 0 { return -1; }
        let ino = (*v).fds[fd as u64].ino as u64;
        if ino >= VFS_MAX_NODES || (*v).nodes[ino].kind != VFS_TYPE_FILE { return -1; }
        var off = (*v).fds[fd as u64].offset as u64;
        let sz = (*v).nodes[ino].size as u64;
        var rd: u64 = 0;
        while rd < len && off < sz {
            volatile_write8((dst as u64 + rd) as *u8, (*v).nodes[ino].data[off]);
            off += 1;
            rd += 1;
        }
        (*v).fds[fd as u64].offset = off as u32;
        return rd as i64;
    }
}

pub func vfs_unlink(v: *mut VfsState, path: str) -> bool {
    let ino = vfs_find_ino(v as *VfsState, path);
    if ino <= 0 { return false; }
    unsafe {
        (*v).nodes[ino as u64].in_use = 0;
        (*v).nodes[ino as u64].size = 0;
        if (*v).node_count > 1 { (*v).node_count -= 1; }
    }
    return true;
}

pub func vfs_is_valid_path(path: *u8) -> bool {
    if path == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < 64 {
            let c = volatile_read8((path as u64 + i) as *u8);
            if c == 0 { return i > 0; }
            if c == 46 && volatile_read8((path as u64 + i + 1) as *u8) == 46 {
                return false; // reject ".." traversal
            }
            i += 1;
        }
    }
    return false;
}

pub func vfs_mkdir_cstr(v: *mut VfsState, path: *u8) -> i32 {
    if v == null || !vfs_is_valid_path(path) { return -1; }
    var clean = path;
    unsafe {
        while volatile_read8(clean) == 47 { clean = (clean as u64 + 1) as *u8; }
        if volatile_read8(clean) == 0 { return 0; }
        var i: u64 = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use != 0 {
                let nm = ((v as u64) + i * 1080 + 24) as *u8;
                if vfs_cstr_eq(nm, clean, VFS_MAX_NAME) {
                    return i as i32;
                }
            }
            i += 1;
        }
        i = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use == 0 {
                (*v).nodes[i].in_use = 1;
                (*v).nodes[i].kind = VFS_TYPE_DIR;
                (*v).nodes[i].parent_ino = 0;
                (*v).nodes[i].size = 0;
                (*v).nodes[i].mode = 0x1ED;
                let dst = ((v as u64) + i * 1080 + 24) as *mut u8;
                vfs_copy_name(dst, clean, VFS_MAX_NAME);
                (*v).node_count += 1;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func vfs_unlink_cstr(v: *mut VfsState, path: *u8) -> bool {
    if v == null || !vfs_is_valid_path(path) { return false; }
    var clean = path;
    unsafe {
        while volatile_read8(clean) == 47 { clean = (clean as u64 + 1) as *u8; }
        if volatile_read8(clean) == 0 { return false; } // cannot unlink root '/'
        var i: u64 = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use != 0 {
                let nm = ((v as u64) + i * 1080 + 24) as *u8;
                if vfs_cstr_eq(nm, clean, VFS_MAX_NAME) {
                    (*v).nodes[i].in_use = 0;
                    (*v).nodes[i].size = 0;
                    if (*v).node_count > 1 { (*v).node_count -= 1; }
                    return true;
                }
            }
            i += 1;
        }
    }
    return false;
}

pub func vfs_resolve_ino(v: *VfsState, path: *u8) -> i32 {
    if v == null || path == null { return -1; }
    var clean = path;
    unsafe {
        while volatile_read8(clean) == 47 { clean = (clean as u64 + 1) as *u8; }
        if volatile_read8(clean) == 0 { return 0; }
        var i: u64 = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use != 0 {
                let nm = ((v as u64) + i * 1080 + 24) as *u8;
                if vfs_cstr_eq(nm, clean, VFS_MAX_NAME) {
                    return i as i32;
                }
            }
            i += 1;
        }
    }
    return -1;
}

pub func vfs_getcwd(v: *VfsState, out: *mut u8, cap: u64) -> void {
    if out == null || cap < 2 { return; }
    unsafe {
        if v == null || (*v).cwd_ino == 0 || ((*v).cwd_ino as u64) >= VFS_MAX_NODES {
            volatile_write8(out, 47); // '/'
            volatile_write8((out as u64 + 1) as *u8, 0);
            return;
        }
        let ino = (*v).cwd_ino as u64;
        volatile_write8(out, 47); // '/'
        let nm = ((v as u64) + ino * 1080 + 24) as *u8;
        var i: u64 = 0;
        while i + 2 < cap {
            let c = volatile_read8((nm as u64 + i) as *u8);
            volatile_write8((out as u64 + 1 + i) as *u8, c);
            if c == 0 { return; }
            i += 1;
        }
        volatile_write8((out as u64 + i + 1) as *u8, 0);
    }
}

pub func vfs_chdir_cstr(v: *mut VfsState, path: *u8) -> bool {
    if v == null || !vfs_is_valid_path(path) { return false; }
    let ino = vfs_resolve_ino(v as *VfsState, path);
    if ino < 0 { return false; }
    unsafe {
        if (*v).nodes[ino as u64].kind != VFS_TYPE_DIR { return false; }
        (*v).cwd_ino = ino as u32;
    }
    return true;
}

pub func vfs_copy_cstr(v: *mut VfsState, src_path: *u8, dst_path: *u8) -> bool {
    if v == null || !vfs_is_valid_path(src_path) || !vfs_is_valid_path(dst_path) { return false; }
    let src_ino = vfs_resolve_ino(v as *VfsState, src_path);
    if src_ino <= 0 { return false; }
    unsafe {
        if (*v).nodes[src_ino as u64].kind != VFS_TYPE_FILE { return false; }
        let dfd = vfs_open_cstr(v, dst_path, VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
        if dfd < 0 { return false; }
        let sz = (*v).nodes[src_ino as u64].size as u64;
        var i: u64 = 0;
        while i < sz && i < VFS_MAX_DATA {
            let dino = (*v).fds[dfd as u64].ino as u64;
            (*v).nodes[dino].data[i] = (*v).nodes[src_ino as u64].data[i];
            i += 1;
        }
        let dino = (*v).fds[dfd as u64].ino as u64;
        (*v).nodes[dino].size = sz as u32;
        vfs_close(v, dfd);
    }
    return true;
}

pub func vfs_move_cstr(v: *mut VfsState, src_path: *u8, dst_path: *u8) -> bool {
    if !vfs_copy_cstr(v, src_path, dst_path) { return false; }
    return vfs_unlink_cstr(v, src_path);
}


