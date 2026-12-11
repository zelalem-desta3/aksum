/// AKSUM Standard Library: compress
/// Lossless RLE/LZ77 string compression and Adler-32 / CRC-32 checksums.

import "std/str";
import "std/collections";

func cmp_hex_digit(n: int): str {
    var d = n & 15;
    if (d < 10) { return __ak_i_to_str(d); }
    if (d == 10) { return "a"; }
    if (d == 11) { return "b"; }
    if (d == 12) { return "c"; }
    if (d == 13) { return "d"; }
    if (d == 14) { return "e"; }
    return "f";
}

func cmp_parse_hex_char(c: int): int {
    if (c >= 48 && c <= 57) { return c - 48; }
    if (c >= 97 && c <= 102) { return 10 + (c - 97); }
    if (c >= 65 && c <= 70) { return 10 + (c - 65); }
    return 0;
}

/// Compress a string using run-length + LZ77 back-reference encoding into valid UTF-8 ASCII tokens.
func lz_compress_str(s: str): str {
    var n = __ak_str_byte_len(s);
    if (n == 0) { return ""; }
    var p = __ak_str_ptr(s);
    var sb = sb_new();
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        /* 1. Check run of identical bytes >= 4 */
        var run = 1;
        while (i + run < n && run < 9999 && __ak_mem_read8(p, i + run) == b) {
            run += 1;
        }
        if (run >= 4) {
            sb_append(sb, "~r" + int_to_str(run) + "," + cmp_hex_digit(b >> 4) + cmp_hex_digit(b) + ";");
            i += run;
            continue;
        }
        /* 2. Check LZ77 back-reference match in sliding window (up to 512 bytes back) */
        var best_len = 0;
        var best_dist = 0;
        var win_start = i - 512;
        if (win_start < 0) { win_start = 0; }
        var j = i - 1;
        while (j >= win_start) {
            if (__ak_mem_read8(p, j) == b) {
                var mlen = 1;
                while (i + mlen < n && mlen < 255 && __ak_mem_read8(p, j + mlen) == __ak_mem_read8(p, i + mlen)) {
                    mlen += 1;
                }
                if (mlen > best_len) {
                    best_len = mlen;
                    best_dist = i - j;
                }
            }
            j -= 1;
        }
        if (best_len >= 6) {
            sb_append(sb, "~m" + int_to_str(best_dist) + "," + int_to_str(best_len) + ";");
            i += best_len;
            continue;
        }
        /* 3. Literal byte: safe printable ASCII except '~' (126) */
        if (b >= 32 && b <= 125) {
            sb_append_byte(sb, b);
        } else {
            sb_append(sb, "~x" + cmp_hex_digit(b >> 4) + cmp_hex_digit(b));
        }
        i += 1;
    }
    return sb_finish(sb);
}

/// Decompress a string previously produced by `lz_compress_str`.
func lz_decompress_str(s: str): str {
    var n = __ak_str_byte_len(s);
    if (n == 0) { return ""; }
    var p = __ak_str_ptr(s);
    var cap = n * 4 + 64;
    var out = __ak_alloc(cap);
    var out_len = 0;
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b == 126 && i + 1 < n) {
            var kind = __ak_mem_read8(p, i + 1);
            if (kind == 120 && i + 3 < n) { /* ~xHH */
                var hi = cmp_parse_hex_char(__ak_mem_read8(p, i + 2));
                var lo = cmp_parse_hex_char(__ak_mem_read8(p, i + 3));
                if (out_len + 1 >= cap) {
                    var ncap = cap * 2;
                    var nbuf = __ak_alloc(ncap);
                    var k = 0;
                    while (k < out_len) { __ak_mem_write8(nbuf, k, __ak_mem_read8(out, k)); k += 1; }
                    __ak_free(out); out = nbuf; cap = ncap;
                }
                __ak_mem_write8(out, out_len, (hi << 4) | lo);
                out_len += 1;
                i += 4;
                continue;
            } else if (kind == 114) { /* ~rLEN,HH; */
                var pos = i + 2;
                var rlen = 0;
                while (pos < n && __ak_mem_read8(p, pos) != 44) {
                    rlen = rlen * 10 + (__ak_mem_read8(p, pos) - 48);
                    pos += 1;
                }
                pos += 1;
                var byte_val = 0;
                if (pos + 1 < n) {
                    byte_val = (cmp_parse_hex_char(__ak_mem_read8(p, pos)) << 4) |
                               cmp_parse_hex_char(__ak_mem_read8(p, pos + 1));
                }
                while (pos < n && __ak_mem_read8(p, pos) != 59) { pos += 1; }
                while (out_len + rlen + 1 >= cap) {
                    var ncap = cap * 2 + rlen;
                    var nbuf = __ak_alloc(ncap);
                    var k = 0;
                    while (k < out_len) { __ak_mem_write8(nbuf, k, __ak_mem_read8(out, k)); k += 1; }
                    __ak_free(out); out = nbuf; cap = ncap;
                }
                var r = 0;
                while (r < rlen) {
                    __ak_mem_write8(out, out_len, byte_val);
                    out_len += 1;
                    r += 1;
                }
                i = pos + 1;
                continue;
            } else if (kind == 109) { /* ~mDIST,LEN; */
                var pos = i + 2;
                var dist = 0;
                while (pos < n && __ak_mem_read8(p, pos) != 44) {
                    dist = dist * 10 + (__ak_mem_read8(p, pos) - 48);
                    pos += 1;
                }
                pos += 1;
                var mlen = 0;
                while (pos < n && __ak_mem_read8(p, pos) != 59) {
                    mlen = mlen * 10 + (__ak_mem_read8(p, pos) - 48);
                    pos += 1;
                }
                while (out_len + mlen + 1 >= cap) {
                    var ncap = cap * 2 + mlen;
                    var nbuf = __ak_alloc(ncap);
                    var k = 0;
                    while (k < out_len) { __ak_mem_write8(nbuf, k, __ak_mem_read8(out, k)); k += 1; }
                    __ak_free(out); out = nbuf; cap = ncap;
                }
                var src_idx = out_len - dist;
                var r = 0;
                while (r < mlen) {
                    var bv = 0;
                    if (src_idx + r >= 0 && src_idx + r < out_len) {
                        bv = __ak_mem_read8(out, src_idx + r);
                    }
                    __ak_mem_write8(out, out_len, bv);
                    out_len += 1;
                    r += 1;
                }
                i = pos + 1;
                continue;
            }
        }
        if (out_len + 1 >= cap) {
            var ncap = cap * 2;
            var nbuf = __ak_alloc(ncap);
            var k = 0;
            while (k < out_len) { __ak_mem_write8(nbuf, k, __ak_mem_read8(out, k)); k += 1; }
            __ak_free(out); out = nbuf; cap = ncap;
        }
        __ak_mem_write8(out, out_len, b);
        out_len += 1;
        i += 1;
    }
    __ak_mem_write8(out, out_len, 0);
    return __ak_ptr_to_str(out);
}

/// Compute Adler-32 checksum over raw string bytes.
func adler32_str(s: str): int {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var a = 1;
    var b = 0;
    var i = 0;
    while (i < n) {
        a = (a + __ak_mem_read8(p, i)) % 65521;
        b = (b + a) % 65521;
        i += 1;
    }
    return (b << 16) | a;
}

/// Compute standard IEEE CRC-32 checksum over raw string bytes.
func crc32_str(s: str): int {
    var n = __ak_str_byte_len(s);
    var p = __ak_str_ptr(s);
    var crc = 0xFFFFFFFF;
    var i = 0;
    while (i < n) {
        crc = crc ^ __ak_mem_read8(p, i);
        var bit = 0;
        while (bit < 8) {
            if ((crc & 1) != 0) {
                crc = (crc >> 1) ^ 0xEDB88320;
            } else {
                crc = crc >> 1;
            }
            bit += 1;
        }
        i += 1;
    }
    return (crc ^ 0xFFFFFFFF) & 0xFFFFFFFF;
}
