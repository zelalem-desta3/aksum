/// AKSUM 2.1 Self-Hosting Compiler — Common Utilities & Byte Buffer
/// Pure AKSUM implementation with growable byte buffer, diagnostics, and path helpers.

import "std/core";
import "std/str";
import "std/io";
import "std/fs";
import "std/collections";

func sh_version(): str {
    return "3.0.1";
}

/// Global error counter box
func sh_err_new(): int {
    var b = __ak_alloc(8);
    __ak_mem_write64(b, 0, 0);
    return b;
}

func sh_err_inc(eb: int): void {
    if (eb == 0) { return; }
    __ak_mem_write64(eb, 0, __ak_mem_read64(eb, 0) + 1);
}

func sh_err_count(eb: int): int {
    if (eb == 0) { return 0; }
    return __ak_mem_read64(eb, 0);
}

func sh_diag_error(eb: int, file: str, line: int, col: int, msg: str): void {
    sh_err_inc(eb);
    io_eprintln(file + ":" + int_to_str(line) + ":" + int_to_str(col) + ": error: " + msg);
}

/// Alignment utility (align must be power of two)
func sh_align_up(val: int, align: int): int {
    if (align <= 1) { return val; }
    var rem = val % align;
    if (rem == 0) { return val; }
    return val + (align - rem);
}

/// ByteBuf layout: [0]=data_ptr, [8]=len, [16]=cap
func bb_new(): int {
    var bb = __ak_alloc(24);
    var cap = 4096;
    var data = __ak_alloc(cap);
    __ak_mem_write64(bb, 0, data);
    __ak_mem_write64(bb, 8, 0);
    __ak_mem_write64(bb, 16, cap);
    return bb;
}

func bb_new_cap(cap: int): int {
    var c = cap;
    if (c < 64) { c = 64; }
    var bb = __ak_alloc(24);
    var data = __ak_alloc(c);
    __ak_mem_write64(bb, 0, data);
    __ak_mem_write64(bb, 8, 0);
    __ak_mem_write64(bb, 16, c);
    return bb;
}

func bb_free(bb: int): void {
    if (bb == 0) { return; }
    var d = __ak_mem_read64(bb, 0);
    if (d != 0) { __ak_free(d); }
    __ak_free(bb);
}

func bb_len(bb: int): int {
    return __ak_mem_read64(bb, 8);
}

func bb_data(bb: int): int {
    return __ak_mem_read64(bb, 0);
}

func bb_ensure(bb: int, extra: int): void {
    var len = __ak_mem_read64(bb, 8);
    var cap = __ak_mem_read64(bb, 16);
    var need = len + extra;
    if (need <= cap) { return; }
    var ncap = cap * 2;
    while (ncap < need) { ncap *= 2; }
    var old_d = __ak_mem_read64(bb, 0);
    var new_d = __ak_alloc(ncap);
    var i = 0;
    while (i < len) {
        __ak_mem_write8(new_d, i, __ak_mem_read8(old_d, i));
        i += 1;
    }
    __ak_free(old_d);
    __ak_mem_write64(bb, 0, new_d);
    __ak_mem_write64(bb, 16, ncap);
}

func bb_push_u8(bb: int, v: int): void {
    bb_ensure(bb, 1);
    var n = __ak_mem_read64(bb, 8);
    var d = __ak_mem_read64(bb, 0);
    __ak_mem_write8(d, n, v & 255);
    __ak_mem_write64(bb, 8, n + 1);
}

func bb_push_u16_le(bb: int, v: int): void {
    bb_ensure(bb, 2);
    var n = __ak_mem_read64(bb, 8);
    var d = __ak_mem_read64(bb, 0);
    __ak_mem_write8(d, n, v & 255);
    __ak_mem_write8(d, n + 1, (v >> 8) & 255);
    __ak_mem_write64(bb, 8, n + 2);
}

func bb_push_u32_le(bb: int, v: int): void {
    bb_ensure(bb, 4);
    var n = __ak_mem_read64(bb, 8);
    var d = __ak_mem_read64(bb, 0);
    __ak_mem_write8(d, n, v & 255);
    __ak_mem_write8(d, n + 1, (v >> 8) & 255);
    __ak_mem_write8(d, n + 2, (v >> 16) & 255);
    __ak_mem_write8(d, n + 3, (v >> 24) & 255);
    __ak_mem_write64(bb, 8, n + 4);
}

func bb_push_u64_le(bb: int, v: int): void {
    bb_ensure(bb, 8);
    var n = __ak_mem_read64(bb, 8);
    var d = __ak_mem_read64(bb, 0);
    __ak_mem_write64(d, n, v);
    __ak_mem_write64(bb, 8, n + 8);
}

func bb_push_bytes(bb: int, ptr: int, count: int): void {
    if (count <= 0) { return; }
    bb_ensure(bb, count);
    var n = __ak_mem_read64(bb, 8);
    var d = __ak_mem_read64(bb, 0);
    var i = 0;
    while (i < count) {
        __ak_mem_write8(d, n + i, __ak_mem_read8(ptr, i));
        i += 1;
    }
    __ak_mem_write64(bb, 8, n + count);
}

func bb_push_str(bb: int, s: str): void {
    bb_push_bytes(bb, __ak_str_ptr(s), __ak_str_byte_len(s));
}

func bb_push_cstr(bb: int, s: str): int {
    var off = bb_len(bb);
    bb_push_str(bb, s);
    bb_push_u8(bb, 0);
    return off;
}

func bb_push_zero(bb: int, count: int): void {
    if (count <= 0) { return; }
    bb_ensure(bb, count);
    var n = __ak_mem_read64(bb, 8);
    var d = __ak_mem_read64(bb, 0);
    var i = 0;
    while (i < count) {
        __ak_mem_write8(d, n + i, 0);
        i += 1;
    }
    __ak_mem_write64(bb, 8, n + count);
}

func bb_align(bb: int, align: int): void {
    var cur = bb_len(bb);
    var target = sh_align_up(cur, align);
    if (target > cur) { bb_push_zero(bb, target - cur); }
}

func bb_patch_u32_le(bb: int, off: int, v: int): void {
    var d = __ak_mem_read64(bb, 0);
    __ak_mem_write8(d, off, v & 255);
    __ak_mem_write8(d, off + 1, (v >> 8) & 255);
    __ak_mem_write8(d, off + 2, (v >> 16) & 255);
    __ak_mem_write8(d, off + 3, (v >> 24) & 255);
}

func bb_patch_u64_le(bb: int, off: int, v: int): void {
    var d = __ak_mem_read64(bb, 0);
    __ak_mem_write64(d, off, v);
}

func bb_write_file(bb: int, path: str, mode: int): bool {
    var flags = 1 | 64 | 512;
    var fd = __ak_syscall6(257, -100, __ak_str_ptr(path), flags, mode, 0, 0);
    if (fd < 0) { return false; }
    var d = bb_data(bb);
    var n = bb_len(bb);
    var off = 0;
    var ok = true;
    while (off < n) {
        var w = __ak_syscall6(1, fd, d + off, n - off, 0, 0, 0);
        if (w <= 0) {
            ok = false;
            break;
        }
        off += w;
    }
    __ak_syscall6(3, fd, 0, 0, 0, 0, 0);
    return ok;
}

/// Path utilities
func sh_path_dir(p: str): str {
    var n = str_byte_len(p);
    var i = n - 1;
    while (i >= 0) {
        if (str_byte_at(p, i) == 47) {
            if (i == 0) { return "/"; }
            return str_slice_bytes(p, 0, i);
        }
        i -= 1;
    }
    return ".";
}

func sh_path_join(a: str, b: str): str {
    if (b == "") { return a; }
    if (str_byte_at(b, 0) == 47) { return b; }
    if (a == "" || a == ".") { return b; }
    if (str_ends_with(a, "/")) { return a + b; }
    return a + "/" + b;
}

func sh_path_normalize(p: str): str {
    var is_abs = str_byte_at(p, 0) == 47;
    var parts = str_split(p, "/");
    var stack = vec_new();
    var i = 0;
    var n = len(parts);
    while (i < n) {
        var seg = str_split_get(parts, i);
        if (seg == "" || seg == ".") {
            i += 1;
            continue;
        }
        if (seg == "..") {
            if (vec_len(stack) > 0 && svec_get(stack, vec_len(stack) - 1) != "..") {
                vec_pop(stack);
            } else if (!is_abs) {
                svec_push(stack, "..");
            }
        } else {
            svec_push(stack, seg);
        }
        i += 1;
    }
    var sb = sb_new();
    if (is_abs) { sb_append(sb, "/"); }
    var k = 0;
    var m = vec_len(stack);
    while (k < m) {
        if (k > 0) { sb_append(sb, "/"); }
        sb_append(sb, svec_get(stack, k));
        k += 1;
    }
    var out = sb_finish(sb);
    vec_free(stack);
    if (out == "") {
        if (is_abs) { return "/"; }
        return ".";
    }
    return out;
}

/// Mangle symbol names cleanly (compatible with AKSUM runtime conventions)
func sh_mangle_fn(name: str): str {
    if (name == "main" || name == "ዋና") { return "aksum_entry"; }
    var p = __ak_str_ptr(name);
    var n = __ak_str_byte_len(name);
    var ascii = true;
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        var ok = (b >= 97 && b <= 122) || (b >= 65 && b <= 90) || (b >= 48 && b <= 57) || b == 95;
        if (!ok) { ascii = false; break; }
        i += 1;
    }
    if (ascii) { return "aksum_fn_" + name; }
    var sb = sb_new();
    sb_append(sb, "aksum_u_");
    i = 0;
    var hex_digits = "0123456789abcdef";
    var hp = __ak_str_ptr(hex_digits);
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        sb_append_byte(sb, __ak_mem_read8(hp, (b >> 4) & 15));
        sb_append_byte(sb, __ak_mem_read8(hp, b & 15));
        i += 1;
    }
    return sb_finish(sb);
}
