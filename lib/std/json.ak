/// AKSUM Standard Library: json
/// Recursive-descent JSON parser and escaped JSON serializer.

import "std/str";
import "std/collections";

/// JSON value kinds:
/// 0 = null, 1 = bool, 2 = int, 3 = float (raw text), 4 = string, 5 = array, 6 = object
/// Heap node layout (16 bytes): [0]=kind, [8]=payload (int/bool/str_ptr/vec/smap)
func json_kind(v: int): int {
    if (v == 0) { return 0; }
    return __ak_mem_read64(v, 0);
}

func json_null(): int {
    var n = __ak_alloc(16);
    __ak_mem_write64(n, 0, 0);
    __ak_mem_write64(n, 8, 0);
    return n;
}

func json_bool(b: bool): int {
    var n = __ak_alloc(16);
    __ak_mem_write64(n, 0, 1);
    var iv = 0;
    if (b) { iv = 1; }
    __ak_mem_write64(n, 8, iv);
    return n;
}

func json_int(val: int): int {
    var n = __ak_alloc(16);
    __ak_mem_write64(n, 0, 2);
    __ak_mem_write64(n, 8, val);
    return n;
}

func json_float_raw(raw: str): int {
    var n = __ak_alloc(16);
    var copy = str_from_bytes(__ak_str_ptr(raw), __ak_str_byte_len(raw));
    __ak_mem_write64(n, 0, 3);
    __ak_mem_write64(n, 8, __ak_str_ptr(copy));
    return n;
}

func json_float(val: float): int {
    return json_float_raw(__ak_f_to_str(val));
}

func json_str(s: str): int {
    var n = __ak_alloc(16);
    var copy = str_from_bytes(__ak_str_ptr(s), __ak_str_byte_len(s));
    __ak_mem_write64(n, 0, 4);
    __ak_mem_write64(n, 8, __ak_str_ptr(copy));
    return n;
}

func json_array(): int {
    var n = __ak_alloc(16);
    __ak_mem_write64(n, 0, 5);
    __ak_mem_write64(n, 8, vec_new());
    return n;
}

func json_object(): int {
    var n = __ak_alloc(16);
    __ak_mem_write64(n, 0, 6);
    __ak_mem_write64(n, 8, smap_new());
    return n;
}

func json_as_bool(v: int): bool {
    if (v == 0) { return false; }
    return __ak_mem_read64(v, 8) != 0;
}

func json_as_int(v: int): int {
    if (v == 0) { return 0; }
    var k = json_kind(v);
    if (k == 2 || k == 1) { return __ak_mem_read64(v, 8); }
    if (k == 3 || k == 4) { return str_parse_int(__ak_ptr_to_str(__ak_mem_read64(v, 8))); }
    return 0;
}

func json_as_str(v: int): str {
    if (v == 0) { return ""; }
    var k = json_kind(v);
    if (k == 4 || k == 3) { return __ak_ptr_to_str(__ak_mem_read64(v, 8)); }
    if (k == 2) { return __ak_i_to_str(__ak_mem_read64(v, 8)); }
    if (k == 1) {
        if (__ak_mem_read64(v, 8) != 0) { return "true"; }
        return "false";
    }
    if (k == 0) { return "null"; }
    return "";
}

func json_arr_push(arr: int, val: int): void {
    if (json_kind(arr) == 5) {
        vec_push(__ak_mem_read64(arr, 8), val);
    }
}

func json_arr_len(arr: int): int {
    if (json_kind(arr) != 5) { return 0; }
    return vec_len(__ak_mem_read64(arr, 8));
}

func json_arr_get(arr: int, idx: int): int {
    if (json_kind(arr) != 5) { return 0; }
    return vec_get(__ak_mem_read64(arr, 8), idx);
}

func json_obj_set(obj: int, key: str, val: int): void {
    if (json_kind(obj) == 6) {
        smap_set(__ak_mem_read64(obj, 8), key, val);
    }
}

func json_obj_has(obj: int, key: str): bool {
    if (json_kind(obj) != 6) { return false; }
    return smap_has(__ak_mem_read64(obj, 8), key);
}

func json_obj_get(obj: int, key: str): int {
    if (json_kind(obj) != 6) { return 0; }
    return smap_get(__ak_mem_read64(obj, 8), key, 0);
}

func json_obj_keys(obj: int): int {
    if (json_kind(obj) != 6) { return vec_new(); }
    return smap_keys(__ak_mem_read64(obj, 8));
}

func json_free(v: int): void {
    if (v == 0) { return; }
    var k = json_kind(v);
    var p = __ak_mem_read64(v, 8);
    if (k == 5 && p != 0) {
        var n = vec_len(p);
        var i = 0;
        while (i < n) {
            json_free(vec_get(p, i));
            i += 1;
        }
        vec_free(p);
    } else if (k == 6 && p != 0) {
        var keys = smap_keys(p);
        var n = vec_len(keys);
        var i = 0;
        while (i < n) {
            var ks = svec_get(keys, i);
            json_free(smap_get(p, ks, 0));
            i += 1;
        }
        vec_free(keys);
        smap_free(p);
    } else if ((k == 3 || k == 4) && p != 0) {
        __ak_free(p);
    }
    __ak_free(v);
}

/// Parser cursor (16 bytes): [0]=src_ptr, [8]=pos, [16]=len, [24]=ok (24->32 bytes)
func jp_skip_ws(cur: int): void {
    var ptr = __ak_mem_read64(cur, 0);
    var pos = __ak_mem_read64(cur, 8);
    var slen = __ak_mem_read64(cur, 16);
    while (pos < slen) {
        var b = __ak_mem_read8(ptr, pos);
        if (b == 32 || b == 9 || b == 10 || b == 13) {
            pos += 1;
        } else {
            break;
        }
    }
    __ak_mem_write64(cur, 8, pos);
}

func jp_peek(cur: int): int {
    var pos = __ak_mem_read64(cur, 8);
    var slen = __ak_mem_read64(cur, 16);
    if (pos >= slen) { return -1; }
    return __ak_mem_read8(__ak_mem_read64(cur, 0), pos);
}

func jp_match_lit(cur: int, lit: str): bool {
    var pos = __ak_mem_read64(cur, 8);
    var slen = __ak_mem_read64(cur, 16);
    var llen = __ak_str_byte_len(lit);
    if (pos + llen > slen) { return false; }
    var ptr = __ak_mem_read64(cur, 0);
    var lp = __ak_str_ptr(lit);
    var i = 0;
    while (i < llen) {
        if (__ak_mem_read8(ptr, pos + i) != __ak_mem_read8(lp, i)) {
            return false;
        }
        i += 1;
    }
    __ak_mem_write64(cur, 8, pos + llen);
    return true;
}

func jp_parse_string_raw(cur: int): str {
    var ptr = __ak_mem_read64(cur, 0);
    var pos = __ak_mem_read64(cur, 8);
    var slen = __ak_mem_read64(cur, 16);
    if (pos >= slen || __ak_mem_read8(ptr, pos) != 34) {
        __ak_mem_write64(cur, 24, 0);
        return "";
    }
    pos += 1;
    var sb = sb_new();
    while (pos < slen) {
        var b = __ak_mem_read8(ptr, pos);
        if (b == 34) {
            pos += 1;
            __ak_mem_write64(cur, 8, pos);
            return sb_finish(sb);
        }
        if (b == 92) {
            pos += 1;
            if (pos >= slen) {
                __ak_mem_write64(cur, 24, 0);
                sb_free(sb);
                return "";
            }
            var esc = __ak_mem_read8(ptr, pos);
            if (esc == 110) { sb_append_byte(sb, 10); }
            else if (esc == 114) { sb_append_byte(sb, 13); }
            else if (esc == 116) { sb_append_byte(sb, 9); }
            else if (esc == 98) { sb_append_byte(sb, 8); }
            else if (esc == 102) { sb_append_byte(sb, 12); }
            else { sb_append_byte(sb, esc); }
            pos += 1;
        } else {
            sb_append_byte(sb, b);
            pos += 1;
        }
    }
    __ak_mem_write64(cur, 24, 0);
    sb_free(sb);
    return "";
}

func jp_parse_number(cur: int): int {
    var ptr = __ak_mem_read64(cur, 0);
    var start = __ak_mem_read64(cur, 8);
    var slen = __ak_mem_read64(cur, 16);
    var pos = start;
    var is_float = false;
    if (pos < slen && __ak_mem_read8(ptr, pos) == 45) {
        pos += 1;
    }
    var digits = 0;
    while (pos < slen) {
        var b = __ak_mem_read8(ptr, pos);
        if (b >= 48 && b <= 57) {
            digits += 1;
            pos += 1;
        } else if (b == 46 || b == 101 || b == 69 || b == 43 || b == 45) {
            if (b == 46 || b == 101 || b == 69) { is_float = true; }
            pos += 1;
        } else {
            break;
        }
    }
    if (digits == 0) {
        __ak_mem_write64(cur, 24, 0);
        return 0;
    }
    __ak_mem_write64(cur, 8, pos);
    var raw = str_from_bytes(ptr + start, pos - start);
    if (is_float) {
        return json_float_raw(raw);
    }
    return json_int(str_parse_int(raw));
}

func jp_parse_value(cur: int, depth: int): int {
    if (depth > 128) {
        __ak_mem_write64(cur, 24, 0);
        return 0;
    }
    jp_skip_ws(cur);
    var c = jp_peek(cur);
    if (c < 0) {
        __ak_mem_write64(cur, 24, 0);
        return 0;
    }
    if (c == 110 && jp_match_lit(cur, "null")) {
        return json_null();
    }
    if (c == 116 && jp_match_lit(cur, "true")) {
        return json_bool(true);
    }
    if (c == 102 && jp_match_lit(cur, "false")) {
        return json_bool(false);
    }
    if (c == 34) {
        var s = jp_parse_string_raw(cur);
        if (__ak_mem_read64(cur, 24) == 0) { return 0; }
        return json_str(s);
    }
    if (c == 91) {
        __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
        var arr = json_array();
        jp_skip_ws(cur);
        if (jp_peek(cur) == 93) {
            __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
            return arr;
        }
        while (true) {
            var item = jp_parse_value(cur, depth + 1);
            if (__ak_mem_read64(cur, 24) == 0 || item == 0) {
                json_free(arr);
                return 0;
            }
            json_arr_push(arr, item);
            jp_skip_ws(cur);
            var sep = jp_peek(cur);
            if (sep == 44) {
                __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
            } else if (sep == 93) {
                __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
                break;
            } else {
                __ak_mem_write64(cur, 24, 0);
                json_free(arr);
                return 0;
            }
        }
        return arr;
    }
    if (c == 123) {
        __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
        var obj = json_object();
        jp_skip_ws(cur);
        if (jp_peek(cur) == 125) {
            __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
            return obj;
        }
        while (true) {
            jp_skip_ws(cur);
            var key = jp_parse_string_raw(cur);
            if (__ak_mem_read64(cur, 24) == 0) {
                json_free(obj);
                return 0;
            }
            jp_skip_ws(cur);
            if (jp_peek(cur) != 58) {
                __ak_mem_write64(cur, 24, 0);
                json_free(obj);
                return 0;
            }
            __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
            var val = jp_parse_value(cur, depth + 1);
            if (__ak_mem_read64(cur, 24) == 0 || val == 0) {
                json_free(obj);
                return 0;
            }
            json_obj_set(obj, key, val);
            jp_skip_ws(cur);
            var sep = jp_peek(cur);
            if (sep == 44) {
                __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
            } else if (sep == 125) {
                __ak_mem_write64(cur, 8, __ak_mem_read64(cur, 8) + 1);
                break;
            } else {
                __ak_mem_write64(cur, 24, 0);
                json_free(obj);
                return 0;
            }
        }
        return obj;
    }
    if (c == 45 || (c >= 48 && c <= 57)) {
        return jp_parse_number(cur);
    }
    __ak_mem_write64(cur, 24, 0);
    return 0;
}

func json_parse(src: str): int {
    var cur = __ak_alloc(32);
    __ak_mem_write64(cur, 0, __ak_str_ptr(src));
    __ak_mem_write64(cur, 8, 0);
    __ak_mem_write64(cur, 16, __ak_str_byte_len(src));
    __ak_mem_write64(cur, 24, 1);
    var val = jp_parse_value(cur, 0);
    jp_skip_ws(cur);
    var ok = __ak_mem_read64(cur, 24) != 0 && __ak_mem_read64(cur, 8) == __ak_mem_read64(cur, 16);
    __ak_free(cur);
    if (!ok) {
        if (val != 0) { json_free(val); }
        return 0;
    }
    return val;
}

func json_write_escaped(sb: int, s: str): void {
    sb_append_byte(sb, 34);
    var p = __ak_str_ptr(s);
    var n = __ak_str_byte_len(s);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b == 34) { sb_append(sb, "\\\""); }
        else if (b == 92) { sb_append(sb, "\\\\"); }
        else if (b == 10) { sb_append(sb, "\\n"); }
        else if (b == 13) { sb_append(sb, "\\r"); }
        else if (b == 9) { sb_append(sb, "\\t"); }
        else { sb_append_byte(sb, b); }
        i += 1;
    }
    sb_append_byte(sb, 34);
}

func json_stringify_into(sb: int, v: int): void {
    var k = json_kind(v);
    if (k == 0) { sb_append(sb, "null"); return; }
    if (k == 1) {
        if (__ak_mem_read64(v, 8) != 0) { sb_append(sb, "true"); }
        else { sb_append(sb, "false"); }
        return;
    }
    if (k == 2) {
        sb_append(sb, __ak_i_to_str(__ak_mem_read64(v, 8)));
        return;
    }
    if (k == 3) {
        sb_append(sb, __ak_ptr_to_str(__ak_mem_read64(v, 8)));
        return;
    }
    if (k == 4) {
        json_write_escaped(sb, __ak_ptr_to_str(__ak_mem_read64(v, 8)));
        return;
    }
    if (k == 5) {
        var vec = __ak_mem_read64(v, 8);
        sb_append_byte(sb, 91);
        var n = vec_len(vec);
        var i = 0;
        while (i < n) {
            if (i > 0) { sb_append_byte(sb, 44); }
            json_stringify_into(sb, vec_get(vec, i));
            i += 1;
        }
        sb_append_byte(sb, 93);
        return;
    }
    if (k == 6) {
        var m = __ak_mem_read64(v, 8);
        var keys = smap_keys(m);
        sb_append_byte(sb, 123);
        var n = vec_len(keys);
        var i = 0;
        while (i < n) {
            if (i > 0) { sb_append_byte(sb, 44); }
            var ks = svec_get(keys, i);
            json_write_escaped(sb, ks);
            sb_append_byte(sb, 58);
            json_stringify_into(sb, smap_get(m, ks, 0));
            i += 1;
        }
        vec_free(keys);
        sb_append_byte(sb, 125);
    }
}

func json_stringify(v: int): str {
    var sb = sb_new();
    json_stringify_into(sb, v);
    return sb_finish(sb);
}
