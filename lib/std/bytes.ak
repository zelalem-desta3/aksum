/// AKSUM Standard Library: bytes
/// Binary byte buffers with little-endian and big-endian integer codecs and hex encoding.

import "std/str";

/// ByteBuffer layout (24 bytes): [0]=data_ptr, [8]=len, [16]=cap
func bytes_new(init_cap: int): int {
    var cap = init_cap;
    if (cap < 16) { cap = 16; }
    var b = __ak_alloc(24);
    __ak_mem_write64(b, 0, __ak_alloc(cap));
    __ak_mem_write64(b, 8, 0);
    __ak_mem_write64(b, 16, cap);
    return b;
}

func bytes_ensure(b: int, extra: int): void {
    var n = __ak_mem_read64(b, 8);
    var cap = __ak_mem_read64(b, 16);
    if (n + extra <= cap) { return; }
    var ncap = cap * 2;
    while (ncap < n + extra) { ncap *= 2; }
    var old_d = __ak_mem_read64(b, 0);
    var new_d = __ak_alloc(ncap);
    var i = 0;
    while (i < n) {
        __ak_mem_write8(new_d, i, __ak_mem_read8(old_d, i));
        i += 1;
    }
    __ak_free(old_d);
    __ak_mem_write64(b, 0, new_d);
    __ak_mem_write64(b, 16, ncap);
}

func bytes_len(b: int): int {
    if (b == 0) { return 0; }
    return __ak_mem_read64(b, 8);
}

func bytes_ptr(b: int): int {
    if (b == 0) { return 0; }
    return __ak_mem_read64(b, 0);
}

func bytes_clear(b: int): void {
    if (b != 0) { __ak_mem_write64(b, 8, 0); }
}

func bytes_free(b: int): void {
    if (b == 0) { return; }
    var d = __ak_mem_read64(b, 0);
    if (d != 0) { __ak_free(d); }
    __ak_free(b);
}

func bytes_push_u8(b: int, v: int): void {
    bytes_ensure(b, 1);
    var n = __ak_mem_read64(b, 8);
    var d = __ak_mem_read64(b, 0);
    __ak_mem_write8(d, n, v & 255);
    __ak_mem_write64(b, 8, n + 1);
}

func bytes_push_u16_le(b: int, v: int): void {
    bytes_push_u8(b, v & 255);
    bytes_push_u8(b, (v >> 8) & 255);
}

func bytes_push_u32_le(b: int, v: int): void {
    bytes_push_u8(b, v & 255);
    bytes_push_u8(b, (v >> 8) & 255);
    bytes_push_u8(b, (v >> 16) & 255);
    bytes_push_u8(b, (v >> 24) & 255);
}

func bytes_push_u64_le(b: int, v: int): void {
    var i = 0;
    while (i < 8) {
        bytes_push_u8(b, (v >> (i * 8)) & 255);
        i += 1;
    }
}

func bytes_push_u16_be(b: int, v: int): void {
    bytes_push_u8(b, (v >> 8) & 255);
    bytes_push_u8(b, v & 255);
}

func bytes_push_u32_be(b: int, v: int): void {
    bytes_push_u8(b, (v >> 24) & 255);
    bytes_push_u8(b, (v >> 16) & 255);
    bytes_push_u8(b, (v >> 8) & 255);
    bytes_push_u8(b, v & 255);
}

func bytes_push_str(b: int, s: str): void {
    var slen = __ak_str_byte_len(s);
    if (slen <= 0) { return; }
    bytes_ensure(b, slen);
    var n = __ak_mem_read64(b, 8);
    var d = __ak_mem_read64(b, 0);
    var sp = __ak_str_ptr(s);
    var i = 0;
    while (i < slen) {
        __ak_mem_write8(d, n + i, __ak_mem_read8(sp, i));
        i += 1;
    }
    __ak_mem_write64(b, 8, n + slen);
}

func bytes_from_str(s: str): int {
    var n = __ak_str_byte_len(s);
    var b = bytes_new(n + 16);
    bytes_push_str(b, s);
    return b;
}

func bytes_get_u8(b: int, off: int): int {
    var n = __ak_mem_read64(b, 8);
    if (off < 0 || off >= n) { return 0; }
    return __ak_mem_read8(__ak_mem_read64(b, 0), off);
}

func bytes_read_u16_le(b: int, off: int): int {
    return bytes_get_u8(b, off) | (bytes_get_u8(b, off + 1) << 8);
}

func bytes_read_u32_le(b: int, off: int): int {
    return bytes_get_u8(b, off) |
           (bytes_get_u8(b, off + 1) << 8) |
           (bytes_get_u8(b, off + 2) << 16) |
           (bytes_get_u8(b, off + 3) << 24);
}

func bytes_read_u16_be(b: int, off: int): int {
    return (bytes_get_u8(b, off) << 8) | bytes_get_u8(b, off + 1);
}

func bytes_read_u32_be(b: int, off: int): int {
    return (bytes_get_u8(b, off) << 24) |
           (bytes_get_u8(b, off + 1) << 16) |
           (bytes_get_u8(b, off + 2) << 8) |
           bytes_get_u8(b, off + 3);
}

func bytes_to_str(b: int): str {
    var n = bytes_len(b);
    var out = __ak_alloc(n + 1);
    var d = __ak_mem_read64(b, 0);
    var i = 0;
    while (i < n) {
        __ak_mem_write8(out, i, __ak_mem_read8(d, i));
        i += 1;
    }
    __ak_mem_write8(out, n, 0);
    return __ak_ptr_to_str(out);
}

func bytes_hex_nibble(v: int): int {
    var d = v & 15;
    if (d < 10) { return 48 + d; }
    return 97 + (d - 10);
}

func bytes_to_hex(b: int): str {
    var n = bytes_len(b);
    var out = __ak_alloc(n * 2 + 1);
    var d = __ak_mem_read64(b, 0);
    var i = 0;
    while (i < n) {
        var v = __ak_mem_read8(d, i);
        __ak_mem_write8(out, i * 2, bytes_hex_nibble(v >> 4));
        __ak_mem_write8(out, i * 2 + 1, bytes_hex_nibble(v));
        i += 1;
    }
    __ak_mem_write8(out, n * 2, 0);
    return __ak_ptr_to_str(out);
}
