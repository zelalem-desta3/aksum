/// AKSUM Standard Library: fs
/// Native Linux syscall filesystem and path utilities.

import "std/str";
import "std/collections";

func fs_stat_mode(path: str): int {
    var st = __ak_alloc(144);
    var r = __ak_syscall6(262, -100, __ak_str_ptr(path), st, 0, 0, 0);
    var mode = -1;
    if (r == 0) {
        mode = __ak_mem_read64(st, 24) & 0xFFFFFFFF;
    }
    __ak_free(st);
    return mode;
}

func fs_exists(path: str): bool {
    return fs_stat_mode(path) >= 0;
}

func fs_is_dir(path: str): bool {
    var m = fs_stat_mode(path);
    if (m < 0) { return false; }
    return (m & 0xF000) == 0x4000;
}

func fs_is_file(path: str): bool {
    var m = fs_stat_mode(path);
    if (m < 0) { return false; }
    return (m & 0xF000) == 0x8000;
}

func fs_file_size(path: str): int {
    var st = __ak_alloc(144);
    var r = __ak_syscall6(262, -100, __ak_str_ptr(path), st, 0, 0, 0);
    var sz = -1;
    if (r == 0) {
        sz = __ak_mem_read64(st, 48);
    }
    __ak_free(st);
    return sz;
}

func fs_read_text(path: str): str {
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), 0, 0, 0, 0);
    if (fd < 0) { return ""; }
    var sb = sb_new();
    var chunk_sz = 4096;
    var buf = __ak_alloc(chunk_sz);
    while (true) {
        var r = __ak_syscall6(0, fd, buf, chunk_sz, 0, 0, 0);
        if (r <= 0) { break; }
        sb_append_bytes(sb, buf, r);
    }
    __ak_free(buf);
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    return sb_finish(sb);
}

func fs_write_text(path: str, content: str): bool {
    var flags = 1 | 64 | 512;
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), flags, 420, 0, 0);
    if (fd < 0) { return false; }
    var p = __ak_str_ptr(content);
    var n = __ak_str_byte_len(content);
    var off = 0;
    var ok = true;
    while (off < n) {
        var w = __ak_syscall6(1, fd, p + off, n - off, 0, 0, 0);
        if (w <= 0) {
            ok = false;
            break;
        }
        off += w;
    }
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    return ok;
}

func fs_append_text(path: str, content: str): bool {
    var flags = 1 | 64 | 1024;
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), flags, 420, 0, 0);
    if (fd < 0) { return false; }
    var p = __ak_str_ptr(content);
    var n = __ak_str_byte_len(content);
    var off = 0;
    var ok = true;
    while (off < n) {
        var w = __ak_syscall6(1, fd, p + off, n - off, 0, 0, 0);
        if (w <= 0) {
            ok = false;
            break;
        }
        off += w;
    }
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    return ok;
}

func fs_mkdir(path: str): bool {
    var r = __ak_syscall6(258, -100, __ak_str_ptr(path), 493, 0, 0, 0);
    return r == 0 || r == -17;
}

func fs_remove(path: str): bool {
    return __ak_syscall6(263, -100, __ak_str_ptr(path), 0, 0, 0, 0) == 0;
}

func fs_rmdir(path: str): bool {
    return __ak_syscall6(263, -100, __ak_str_ptr(path), 512, 0, 0, 0) == 0;
}

func fs_rename(old_path: str, new_path: str): bool {
    return __ak_syscall6(264, -100, __ak_str_ptr(old_path), -100, __ak_str_ptr(new_path), 0, 0) == 0;
}

func fs_copy(src_path: str, dst_path: str): bool {
    var data = fs_read_text(src_path);
    if (!fs_exists(src_path)) { return false; }
    return fs_write_text(dst_path, data);
}

/// Returns a vec of entry names (strings) excluding "." and ".."
func fs_list_dir(path: str): int {
    var out = vec_new();
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), 0, 0, 0, 0);
    if (fd < 0) { return out; }
    var bsz = 8192;
    var buf = __ak_alloc(bsz);
    while (true) {
        var nread = __ak_syscall6(217, fd, buf, bsz, 0, 0, 0);
        if (nread <= 0) { break; }
        var pos = 0;
        while (pos < nread) {
            var lo = __ak_mem_read8(buf, pos + 16);
            var hi = __ak_mem_read8(buf, pos + 17);
            var reclen = lo + (hi << 8);
            if (reclen <= 0) { break; }
            var name_ptr = buf + pos + 19;
            var nlen = 0;
            while (__ak_mem_read8(name_ptr, nlen) != 0) {
                nlen += 1;
            }
            var ename = str_from_bytes(name_ptr, nlen);
            if (ename != "." && ename != "..") {
                svec_push(out, ename);
            }
            pos += reclen;
        }
    }
    __ak_free(buf);
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    return out;
}

func path_join(a: str, b: str): str {
    var alen = __ak_str_byte_len(a);
    var blen = __ak_str_byte_len(b);
    if (alen == 0) { return b; }
    if (blen == 0) { return a; }
    if (str_ends_with(a, "/")) {
        if (str_starts_with(b, "/")) {
            return a + str_slice_bytes(b, 1, blen);
        }
        return a + b;
    }
    if (str_starts_with(b, "/")) {
        return a + b;
    }
    return a + "/" + b;
}

func path_basename(p: str): str {
    var n = __ak_str_byte_len(p);
    var ptr = __ak_str_ptr(p);
    var i = n - 1;
    while (i >= 0) {
        if (__ak_mem_read8(ptr, i) == 47) {
            return str_slice_bytes(p, i + 1, n);
        }
        i -= 1;
    }
    return p;
}

func path_dirname(p: str): str {
    var n = __ak_str_byte_len(p);
    var ptr = __ak_str_ptr(p);
    var i = n - 1;
    while (i >= 0) {
        if (__ak_mem_read8(ptr, i) == 47) {
            if (i == 0) { return "/"; }
            return str_slice_bytes(p, 0, i);
        }
        i -= 1;
    }
    return ".";
}

func path_ext(p: str): str {
    var base = path_basename(p);
    var n = __ak_str_byte_len(base);
    var ptr = __ak_str_ptr(base);
    var i = n - 1;
    while (i > 0) {
        if (__ak_mem_read8(ptr, i) == 46) {
            return str_slice_bytes(base, i, n);
        }
        i -= 1;
    }
    return "";
}
