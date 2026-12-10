/// AKSUM Standard Library: collections
/// Dynamic vectors, open-addressed string hash maps, and integer sets.

import "std/str";

/// Dynamic vector layout: [0]=data_ptr, [8]=len, [16]=cap
func vec_new(): int {
    var v = __ak_alloc(24);
    var cap = 8;
    var data = __ak_alloc(cap * 8);
    __ak_mem_write64(v, 0, data);
    __ak_mem_write64(v, 8, 0);
    __ak_mem_write64(v, 16, cap);
    return v;
}

func vec_len(v: int): int {
    if (v == 0) { return 0; }
    return __ak_mem_read64(v, 8);
}

func vec_push(v: int, item: int): void {
    var n = __ak_mem_read64(v, 8);
    var cap = __ak_mem_read64(v, 16);
    var data = __ak_mem_read64(v, 0);
    if (n >= cap) {
        var new_cap = cap * 2;
        var new_data = __ak_alloc(new_cap * 8);
        var i = 0;
        while (i < n) {
            __ak_mem_write64(new_data, i * 8, __ak_mem_read64(data, i * 8));
            i += 1;
        }
        __ak_free(data);
        data = new_data;
        __ak_mem_write64(v, 0, data);
        __ak_mem_write64(v, 16, new_cap);
    }
    __ak_mem_write64(data, n * 8, item);
    __ak_mem_write64(v, 8, n + 1);
}

func vec_get(v: int, idx: int): int {
    var n = __ak_mem_read64(v, 8);
    if (idx < 0 || idx >= n) { return 0; }
    var data = __ak_mem_read64(v, 0);
    return __ak_mem_read64(data, idx * 8);
}

func vec_set(v: int, idx: int, val: int): void {
    var n = __ak_mem_read64(v, 8);
    if (idx < 0 || idx >= n) { return; }
    var data = __ak_mem_read64(v, 0);
    __ak_mem_write64(data, idx * 8, val);
}

func vec_pop(v: int): int {
    var n = __ak_mem_read64(v, 8);
    if (n <= 0) { return 0; }
    var data = __ak_mem_read64(v, 0);
    var val = __ak_mem_read64(data, (n - 1) * 8);
    __ak_mem_write64(v, 8, n - 1);
    return val;
}

func vec_clear(v: int): void {
    if (v != 0) { __ak_mem_write64(v, 8, 0); }
}

func vec_free(v: int): void {
    if (v == 0) { return; }
    var data = __ak_mem_read64(v, 0);
    if (data != 0) { __ak_free(data); }
    __ak_free(v);
}

func svec_push(v: int, s: str): void {
    vec_push(v, __ak_str_ptr(s));
}

func svec_get(v: int, idx: int): str {
    var p = vec_get(v, idx);
    if (p == 0) { return ""; }
    return __ak_ptr_to_str(p);
}

/// FNV-1a 64-bit hash over string bytes
func col_hash_str(s: str): int {
    var p = __ak_str_ptr(s);
    var n = __ak_str_byte_len(s);
    var h = 2166136261;
    var i = 0;
    while (i < n) {
        h = h ^ __ak_mem_read8(p, i);
        h = (h * 16777619) & 0x7FFFFFFFFFFFFFFF;
        i += 1;
    }
    return h;
}

/// String-keyed open-addressed hash map:
/// Header (32 bytes): [0]=buckets_ptr, [8]=cap, [16]=count, [24]=tombstones
/// Slot (24 bytes):   [0]=state (0=empty, 1=used, 2=tombstone), [8]=key_str_ptr, [16]=val_i64
func smap_alloc_buckets(cap: int): int {
    var sz = cap * 24;
    var b = __ak_alloc(sz);
    var i = 0;
    while (i < cap) {
        __ak_mem_write64(b, i * 24, 0);
        __ak_mem_write64(b, i * 24 + 8, 0);
        __ak_mem_write64(b, i * 24 + 16, 0);
        i += 1;
    }
    return b;
}

func smap_new(): int {
    var m = __ak_alloc(32);
    var cap = 16;
    __ak_mem_write64(m, 0, smap_alloc_buckets(cap));
    __ak_mem_write64(m, 8, cap);
    __ak_mem_write64(m, 16, 0);
    __ak_mem_write64(m, 24, 0);
    return m;
}

func smap_len(m: int): int {
    if (m == 0) { return 0; }
    return __ak_mem_read64(m, 16);
}

func smap_rehash(m: int, new_cap: int): void {
    var old_b = __ak_mem_read64(m, 0);
    var old_cap = __ak_mem_read64(m, 8);
    var new_b = smap_alloc_buckets(new_cap);
    var cnt = 0;
    var i = 0;
    while (i < old_cap) {
        var off = i * 24;
        if (__ak_mem_read64(old_b, off) == 1) {
            var kp = __ak_mem_read64(old_b, off + 8);
            var val = __ak_mem_read64(old_b, off + 16);
            var kstr = __ak_ptr_to_str(kp);
            var idx = col_hash_str(kstr) % new_cap;
            while (__ak_mem_read64(new_b, idx * 24) == 1) {
                idx = (idx + 1) % new_cap;
            }
            var noff = idx * 24;
            __ak_mem_write64(new_b, noff, 1);
            __ak_mem_write64(new_b, noff + 8, kp);
            __ak_mem_write64(new_b, noff + 16, val);
            cnt += 1;
        }
        i += 1;
    }
    __ak_free(old_b);
    __ak_mem_write64(m, 0, new_b);
    __ak_mem_write64(m, 8, new_cap);
    __ak_mem_write64(m, 16, cnt);
    __ak_mem_write64(m, 24, 0);
}

func smap_set(m: int, key: str, val: int): void {
    var cap = __ak_mem_read64(m, 8);
    var cnt = __ak_mem_read64(m, 16);
    var tomb = __ak_mem_read64(m, 24);
    if ((cnt + tomb + 1) * 10 >= cap * 7) {
        smap_rehash(m, cap * 2);
        cap = __ak_mem_read64(m, 8);
    }
    var b = __ak_mem_read64(m, 0);
    var idx = col_hash_str(key) % cap;
    var first_tomb = -1;
    while (true) {
        var off = idx * 24;
        var st = __ak_mem_read64(b, off);
        if (st == 0) {
            var put = idx;
            if (first_tomb >= 0) {
                put = first_tomb;
                __ak_mem_write64(m, 24, __ak_mem_read64(m, 24) - 1);
            }
            var poff = put * 24;
            var kcopy = str_from_bytes(__ak_str_ptr(key), __ak_str_byte_len(key));
            __ak_mem_write64(b, poff, 1);
            __ak_mem_write64(b, poff + 8, __ak_str_ptr(kcopy));
            __ak_mem_write64(b, poff + 16, val);
            __ak_mem_write64(m, 16, __ak_mem_read64(m, 16) + 1);
            return;
        }
        if (st == 2) {
            if (first_tomb < 0) { first_tomb = idx; }
        } else {
            var ek = __ak_ptr_to_str(__ak_mem_read64(b, off + 8));
            if (ek == key) {
                __ak_mem_write64(b, off + 16, val);
                return;
            }
        }
        idx = (idx + 1) % cap;
    }
}

func smap_find_slot(m: int, key: str): int {
    if (m == 0) { return -1; }
    var cap = __ak_mem_read64(m, 8);
    var b = __ak_mem_read64(m, 0);
    var idx = col_hash_str(key) % cap;
    var probed = 0;
    while (probed < cap) {
        var off = idx * 24;
        var st = __ak_mem_read64(b, off);
        if (st == 0) { return -1; }
        if (st == 1) {
            var ek = __ak_ptr_to_str(__ak_mem_read64(b, off + 8));
            if (ek == key) { return idx; }
        }
        idx = (idx + 1) % cap;
        probed += 1;
    }
    return -1;
}

func smap_has(m: int, key: str): bool {
    return smap_find_slot(m, key) >= 0;
}

func smap_get(m: int, key: str, def_val: int): int {
    var slot = smap_find_slot(m, key);
    if (slot < 0) { return def_val; }
    var b = __ak_mem_read64(m, 0);
    return __ak_mem_read64(b, slot * 24 + 16);
}

func smap_remove(m: int, key: str): bool {
    var slot = smap_find_slot(m, key);
    if (slot < 0) { return false; }
    var b = __ak_mem_read64(m, 0);
    __ak_mem_write64(b, slot * 24, 2);
    __ak_mem_write64(m, 16, __ak_mem_read64(m, 16) - 1);
    __ak_mem_write64(m, 24, __ak_mem_read64(m, 24) + 1);
    return true;
}

func smap_keys(m: int): int {
    var out = vec_new();
    if (m == 0) { return out; }
    var cap = __ak_mem_read64(m, 8);
    var b = __ak_mem_read64(m, 0);
    var i = 0;
    while (i < cap) {
        var off = i * 24;
        if (__ak_mem_read64(b, off) == 1) {
            vec_push(out, __ak_mem_read64(b, off + 8));
        }
        i += 1;
    }
    return out;
}

func smap_set_str(m: int, key: str, val: str): void {
    var vcopy = str_from_bytes(__ak_str_ptr(val), __ak_str_byte_len(val));
    smap_set(m, key, __ak_str_ptr(vcopy));
}

func smap_get_str(m: int, key: str, def_val: str): str {
    var slot = smap_find_slot(m, key);
    if (slot < 0) { return def_val; }
    var b = __ak_mem_read64(m, 0);
    var vp = __ak_mem_read64(b, slot * 24 + 16);
    if (vp == 0) { return def_val; }
    return __ak_ptr_to_str(vp);
}

func smap_free(m: int): void {
    if (m == 0) { return; }
    var b = __ak_mem_read64(m, 0);
    if (b != 0) { __ak_free(b); }
    __ak_free(m);
}

/// Integer Set backed by sorted/linear vector (clean & fast for moderate sizes, O(n))
func iset_new(): int {
    return vec_new();
}

func iset_has(s: int, val: int): bool {
    var n = vec_len(s);
    var i = 0;
    while (i < n) {
        if (vec_get(s, i) == val) { return true; }
        i += 1;
    }
    return false;
}

func iset_add(s: int, val: int): void {
    if (!iset_has(s, val)) {
        vec_push(s, val);
    }
}

func iset_remove(s: int, val: int): bool {
    var n = vec_len(s);
    var i = 0;
    while (i < n) {
        if (vec_get(s, i) == val) {
            var last = vec_pop(s);
            if (i < n - 1) {
                vec_set(s, i, last);
            }
            return true;
        }
        i += 1;
    }
    return false;
}

func iset_len(s: int): int {
    return vec_len(s);
}

func iset_free(s: int): void {
    vec_free(s);
}
