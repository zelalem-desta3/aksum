/// AKSUM Standard Library: str
/// UTF-8 and byte-level string operations, parsing, formatting, and string builder.

func str_byte_len(s: str): int {
    return __ak_str_byte_len(s);
}

func str_char_len(s: str): int {
    return len(s);
}

func str_byte_at(s: str, idx: int): int {
    var n = __ak_str_byte_len(s);
    if (idx < 0 || idx >= n) {
        return -1;
    }
    return __ak_mem_read8(__ak_str_ptr(s), idx);
}

func str_from_bytes(ptr: int, blen: int): str {
    if (blen <= 0) {
        return "";
    }
    var out = __ak_alloc(blen + 1);
    var i = 0;
    while (i < blen) {
        __ak_mem_write8(out, i, __ak_mem_read8(ptr, i));
        i += 1;
    }
    __ak_mem_write8(out, blen, 0);
    return __ak_ptr_to_str(out);
}

func str_from_byte(b: int): str {
    var out = __ak_alloc(2);
    __ak_mem_write8(out, 0, b & 255);
    __ak_mem_write8(out, 1, 0);
    return __ak_ptr_to_str(out);
}

func str_eq(a: str, b: str): bool {
    return a == b;
}

func str_concat(a: str, b: str): str {
    return a + b;
}

func str_slice_bytes(s: str, start: int, end_idx: int): str {
    var n = __ak_str_byte_len(s);
    var st = start;
    var en = end_idx;
    if (st < 0) { st = 0; }
    if (en > n) { en = n; }
    if (st >= en) { return ""; }
    var slen = en - st;
    var src_p = __ak_str_ptr(s);
    return str_from_bytes(src_p + st, slen);
}

func str_find_from(hay: str, needle: str, start_idx: int): int {
    var hlen = __ak_str_byte_len(hay);
    var nlen = __ak_str_byte_len(needle);
    if (nlen == 0) {
        if (start_idx < 0) { return 0; }
        if (start_idx > hlen) { return hlen; }
        return start_idx;
    }
    if (start_idx < 0 || start_idx + nlen > hlen) {
        return -1;
    }
    var hp = __ak_str_ptr(hay);
    var np = __ak_str_ptr(needle);
    var i = start_idx;
    var limit = hlen - nlen;
    while (i <= limit) {
        var ok = true;
        var j = 0;
        while (j < nlen) {
            if (__ak_mem_read8(hp, i + j) != __ak_mem_read8(np, j)) {
                ok = false;
                break;
            }
            j += 1;
        }
        if (ok) {
            return i;
        }
        i += 1;
    }
    return -1;
}

func str_find(hay: str, needle: str): int {
    return str_find_from(hay, needle, 0);
}

func str_contains(hay: str, needle: str): bool {
    return str_find_from(hay, needle, 0) >= 0;
}

func str_starts_with(s: str, prefix: str): bool {
    var slen = __ak_str_byte_len(s);
    var plen = __ak_str_byte_len(prefix);
    if (plen > slen) { return false; }
    var sp = __ak_str_ptr(s);
    var pp = __ak_str_ptr(prefix);
    var i = 0;
    while (i < plen) {
        if (__ak_mem_read8(sp, i) != __ak_mem_read8(pp, i)) {
            return false;
        }
        i += 1;
    }
    return true;
}

func str_ends_with(s: str, suffix: str): bool {
    var slen = __ak_str_byte_len(s);
    var xlen = __ak_str_byte_len(suffix);
    if (xlen > slen) { return false; }
    var sp = __ak_str_ptr(s);
    var xp = __ak_str_ptr(suffix);
    var off = slen - xlen;
    var i = 0;
    while (i < xlen) {
        if (__ak_mem_read8(sp, off + i) != __ak_mem_read8(xp, i)) {
            return false;
        }
        i += 1;
    }
    return true;
}

func str_is_ascii_space(b: int): bool {
    return b == 32 || b == 9 || b == 10 || b == 13;
}

func str_trim(s: str): str {
    var n = __ak_str_byte_len(s);
    var sp = __ak_str_ptr(s);
    var lo = 0;
    while (lo < n && str_is_ascii_space(__ak_mem_read8(sp, lo))) {
        lo += 1;
    }
    var hi = n;
    while (hi > lo && str_is_ascii_space(__ak_mem_read8(sp, hi - 1))) {
        hi -= 1;
    }
    return str_slice_bytes(s, lo, hi);
}

func str_to_upper(s: str): str {
    var n = __ak_str_byte_len(s);
    var sp = __ak_str_ptr(s);
    var out = __ak_alloc(n + 1);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(sp, i);
        if (b >= 97 && b <= 122) {
            b -= 32;
        }
        __ak_mem_write8(out, i, b);
        i += 1;
    }
    __ak_mem_write8(out, n, 0);
    return __ak_ptr_to_str(out);
}

func str_to_lower(s: str): str {
    var n = __ak_str_byte_len(s);
    var sp = __ak_str_ptr(s);
    var out = __ak_alloc(n + 1);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(sp, i);
        if (b >= 65 && b <= 90) {
            b += 32;
        }
        __ak_mem_write8(out, i, b);
        i += 1;
    }
    __ak_mem_write8(out, n, 0);
    return __ak_ptr_to_str(out);
}

/// String builder layout in heap: [0]=data_ptr, [8]=len, [16]=cap
func sb_new(): int {
    var sb = __ak_alloc(24);
    var cap = 64;
    var buf = __ak_alloc(cap);
    __ak_mem_write8(buf, 0, 0);
    __ak_mem_write64(sb, 0, buf);
    __ak_mem_write64(sb, 8, 0);
    __ak_mem_write64(sb, 16, cap);
    return sb;
}

func sb_ensure(sb: int, extra: int): void {
    var cur_len = __ak_mem_read64(sb, 8);
    var cap = __ak_mem_read64(sb, 16);
    var need = cur_len + extra + 1;
    if (need <= cap) {
        return;
    }
    var new_cap = cap * 2;
    while (new_cap < need) {
        new_cap *= 2;
    }
    var old_buf = __ak_mem_read64(sb, 0);
    var new_buf = __ak_alloc(new_cap);
    var i = 0;
    while (i < cur_len) {
        __ak_mem_write8(new_buf, i, __ak_mem_read8(old_buf, i));
        i += 1;
    }
    __ak_mem_write8(new_buf, cur_len, 0);
    __ak_free(old_buf);
    __ak_mem_write64(sb, 0, new_buf);
    __ak_mem_write64(sb, 16, new_cap);
}

func sb_append_byte(sb: int, b: int): void {
    sb_ensure(sb, 1);
    var cur_len = __ak_mem_read64(sb, 8);
    var buf = __ak_mem_read64(sb, 0);
    __ak_mem_write8(buf, cur_len, b & 255);
    __ak_mem_write8(buf, cur_len + 1, 0);
    __ak_mem_write64(sb, 8, cur_len + 1);
}

func sb_append_bytes(sb: int, ptr: int, blen: int): void {
    if (blen <= 0) { return; }
    sb_ensure(sb, blen);
    var cur_len = __ak_mem_read64(sb, 8);
    var buf = __ak_mem_read64(sb, 0);
    var i = 0;
    while (i < blen) {
        __ak_mem_write8(buf, cur_len + i, __ak_mem_read8(ptr, i));
        i += 1;
    }
    __ak_mem_write8(buf, cur_len + blen, 0);
    __ak_mem_write64(sb, 8, cur_len + blen);
}

func sb_append(sb: int, s: str): void {
    sb_append_bytes(sb, __ak_str_ptr(s), __ak_str_byte_len(s));
}

func sb_append_int(sb: int, v: int): void {
    sb_append(sb, __ak_i_to_str(v));
}

func sb_len(sb: int): int {
    return __ak_mem_read64(sb, 8);
}

func sb_to_str(sb: int): str {
    var cur_len = __ak_mem_read64(sb, 8);
    var buf = __ak_mem_read64(sb, 0);
    return str_from_bytes(buf, cur_len);
}

func sb_free(sb: int): void {
    if (sb == 0) { return; }
    var buf = __ak_mem_read64(sb, 0);
    if (buf != 0) { __ak_free(buf); }
    __ak_free(sb);
}

func sb_finish(sb: int): str {
    var out = sb_to_str(sb);
    sb_free(sb);
    return out;
}

func str_replace(s: str, old_sub: str, new_sub: str): str {
    var olen = __ak_str_byte_len(old_sub);
    if (olen == 0) { return s; }
    var hlen = __ak_str_byte_len(s);
    var sb = sb_new();
    var pos = 0;
    while (pos <= hlen) {
        var idx = str_find_from(s, old_sub, pos);
        if (idx < 0) {
            sb_append(sb, str_slice_bytes(s, pos, hlen));
            break;
        }
        sb_append(sb, str_slice_bytes(s, pos, idx));
        sb_append(sb, new_sub);
        pos = idx + olen;
    }
    return sb_finish(sb);
}

func str_split(s: str, delim: str): [] {
    var res = [];
    var dlen = __ak_str_byte_len(delim);
    var slen = __ak_str_byte_len(s);
    if (dlen == 0) {
        push(res, __ak_str_ptr(s));
        return res;
    }
    var pos = 0;
    while (true) {
        var idx = str_find_from(s, delim, pos);
        if (idx < 0) {
            var tail = str_slice_bytes(s, pos, slen);
            push(res, __ak_str_ptr(tail));
            break;
        }
        var part = str_slice_bytes(s, pos, idx);
        push(res, __ak_str_ptr(part));
        pos = idx + dlen;
    }
    return res;
}

func str_split_get(arr: [], idx: int): str {
    return __ak_ptr_to_str(arr[idx]);
}

func str_join(arr: [], sep: str): str {
    var sb = sb_new();
    var n = len(arr);
    var i = 0;
    while (i < n) {
        if (i > 0) {
            sb_append(sb, sep);
        }
        sb_append(sb, __ak_ptr_to_str(arr[i]));
        i += 1;
    }
    return sb_finish(sb);
}

func str_parse_int_ok(s: str): bool {
    var t = str_trim(s);
    var n = __ak_str_byte_len(t);
    if (n == 0) { return false; }
    var tp = __ak_str_ptr(t);
    var i = 0;
    var b0 = __ak_mem_read8(tp, 0);
    if (b0 == 45 || b0 == 43) {
        i = 1;
        if (n == 1) { return false; }
    }
    while (i < n) {
        var b = __ak_mem_read8(tp, i);
        if (b < 48 || b > 57) { return false; }
        i += 1;
    }
    return true;
}

func str_parse_int(s: str): int {
    var t = str_trim(s);
    var n = __ak_str_byte_len(t);
    if (n == 0) { return 0; }
    var tp = __ak_str_ptr(t);
    var i = 0;
    var sign = 1;
    var b0 = __ak_mem_read8(tp, 0);
    if (b0 == 45) {
        sign = -1;
        i = 1;
    } else if (b0 == 43) {
        i = 1;
    }
    var acc = 0;
    while (i < n) {
        var b = __ak_mem_read8(tp, i);
        if (b < 48 || b > 57) { break; }
        acc = acc * 10 + (b - 48);
        i += 1;
    }
    return acc * sign;
}

func int_to_str(v: int): str {
    return __ak_i_to_str(v);
}

func float_to_str(v: float): str {
    return __ak_f_to_str(v);
}
