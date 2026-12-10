/// AKSUM Standard Library: crypto
/// RFC 6234 SHA-256 cryptographic hash and hexadecimal encoding utilities.

import "std/str";

func hex_digit(n: int): int {
    var v = n & 15;
    if (v < 10) { return 48 + v; }
    return 87 + v;
}

func hex_encode(ptr: int, blen: int): str {
    var out = __ak_alloc(blen * 2 + 1);
    var i = 0;
    while (i < blen) {
        var b = __ak_mem_read8(ptr, i);
        __ak_mem_write8(out, i * 2, hex_digit(b >> 4));
        __ak_mem_write8(out, i * 2 + 1, hex_digit(b & 15));
        i += 1;
    }
    __ak_mem_write8(out, blen * 2, 0);
    return __ak_ptr_to_str(out);
}

func hex_encode_str(s: str): str {
    return hex_encode(__ak_str_ptr(s), __ak_str_byte_len(s));
}

func sha_rotr32(x: int, n: int): int {
    var u = x & 0xFFFFFFFF;
    return ((u >> n) | (u << (32 - n))) & 0xFFFFFFFF;
}

func sha256_k(idx: int): int {
    var tbl = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    ];
    return tbl[idx];
}

func sha256_bytes_hex(ptr: int, msg_len: int): str {
    var total_len = ((msg_len + 9 + 63) / 64) * 64;
    var padded = __ak_alloc(total_len);
    var i = 0;
    while (i < msg_len) {
        __ak_mem_write8(padded, i, __ak_mem_read8(ptr, i));
        i += 1;
    }
    __ak_mem_write8(padded, msg_len, 0x80);
    i = msg_len + 1;
    while (i < total_len - 8) {
        __ak_mem_write8(padded, i, 0);
        i += 1;
    }
    var bit_len = msg_len * 8;
    i = 0;
    while (i < 8) {
        var shift = (7 - i) * 8;
        __ak_mem_write8(padded, total_len - 8 + i, (bit_len >> shift) & 255);
        i += 1;
    }

    var h0 = 0x6a09e667;
    var h1 = 0xbb67ae85;
    var h2 = 0x3c6ef372;
    var h3 = 0xa54ff53a;
    var h4 = 0x510e527f;
    var h5 = 0x9b05688c;
    var h6 = 0x1f83d9ab;
    var h7 = 0x5be0cd19;

    var w = __ak_alloc(64 * 8);
    var off = 0;
    while (off < total_len) {
        var j = 0;
        while (j < 16) {
            var b0 = __ak_mem_read8(padded, off + j * 4);
            var b1 = __ak_mem_read8(padded, off + j * 4 + 1);
            var b2 = __ak_mem_read8(padded, off + j * 4 + 2);
            var b3 = __ak_mem_read8(padded, off + j * 4 + 3);
            var word = (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
            __ak_mem_write64(w, j * 8, word & 0xFFFFFFFF);
            j += 1;
        }
        while (j < 64) {
            var w15 = __ak_mem_read64(w, (j - 15) * 8);
            var w2 = __ak_mem_read64(w, (j - 2) * 8);
            var s0 = sha_rotr32(w15, 7) ^ sha_rotr32(w15, 18) ^ (w15 >> 3);
            var s1 = sha_rotr32(w2, 17) ^ sha_rotr32(w2, 19) ^ (w2 >> 10);
            var w16 = __ak_mem_read64(w, (j - 16) * 8);
            var w7 = __ak_mem_read64(w, (j - 7) * 8);
            __ak_mem_write64(w, j * 8, (w16 + s0 + w7 + s1) & 0xFFFFFFFF);
            j += 1;
        }

        var a = h0;
        var b = h1;
        var c = h2;
        var d = h3;
        var e = h4;
        var f = h5;
        var g = h6;
        var h = h7;

        j = 0;
        while (j < 64) {
            var S1 = sha_rotr32(e, 6) ^ sha_rotr32(e, 11) ^ sha_rotr32(e, 25);
            var ch = (e & f) ^ ((~e) & g);
            var wj = __ak_mem_read64(w, j * 8);
            var temp1 = (h + S1 + ch + sha256_k(j) + wj) & 0xFFFFFFFF;
            var S0 = sha_rotr32(a, 2) ^ sha_rotr32(a, 13) ^ sha_rotr32(a, 22);
            var maj = (a & b) ^ (a & c) ^ (b & c);
            var temp2 = (S0 + maj) & 0xFFFFFFFF;

            h = g;
            g = f;
            f = e;
            e = (d + temp1) & 0xFFFFFFFF;
            d = c;
            c = b;
            b = a;
            a = (temp1 + temp2) & 0xFFFFFFFF;
            j += 1;
        }

        h0 = (h0 + a) & 0xFFFFFFFF;
        h1 = (h1 + b) & 0xFFFFFFFF;
        h2 = (h2 + c) & 0xFFFFFFFF;
        h3 = (h3 + d) & 0xFFFFFFFF;
        h4 = (h4 + e) & 0xFFFFFFFF;
        h5 = (h5 + f) & 0xFFFFFFFF;
        h6 = (h6 + g) & 0xFFFFFFFF;
        h7 = (h7 + h) & 0xFFFFFFFF;
        off += 64;
    }

    __ak_free(w);
    __ak_free(padded);

    var digest = __ak_alloc(32);
    var hs = [h0, h1, h2, h3, h4, h5, h6, h7];
    var k = 0;
    while (k < 8) {
        var hv = hs[k];
        __ak_mem_write8(digest, k * 4, (hv >> 24) & 255);
        __ak_mem_write8(digest, k * 4 + 1, (hv >> 16) & 255);
        __ak_mem_write8(digest, k * 4 + 2, (hv >> 8) & 255);
        __ak_mem_write8(digest, k * 4 + 3, hv & 255);
        k += 1;
    }
    var hex = hex_encode(digest, 32);
    __ak_free(digest);
    return hex;
}

func sha256_hex(s: str): str {
    return sha256_bytes_hex(__ak_str_ptr(s), __ak_str_byte_len(s));
}
