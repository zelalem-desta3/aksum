/// AKSUM Standard Library: arena
/// Bump-pointer arena allocator and fixed-size block pool allocator.

/// Arena header (32 bytes):
/// [0]=head_slab, [8]=current_slab, [16]=default_cap, [24]=total_used
/// Slab header (24 bytes):
/// [0]=next_slab, [8]=cap, [16]=used, [24..]=payload

func arena_slab_new(cap: int): int {
    var real_cap = cap;
    if (real_cap < 64) { real_cap = 64; }
    var slab = __ak_alloc(24 + real_cap);
    __ak_mem_write64(slab, 0, 0);
    __ak_mem_write64(slab, 8, real_cap);
    __ak_mem_write64(slab, 16, 0);
    return slab;
}

/// Create a new bump-pointer arena with initial slab capacity in bytes.
func arena_new(cap: int): int {
    var init_cap = cap;
    if (init_cap < 64) { init_cap = 64; }
    var ar = __ak_alloc(32);
    var slab = arena_slab_new(init_cap);
    __ak_mem_write64(ar, 0, slab);
    __ak_mem_write64(ar, 8, slab);
    __ak_mem_write64(ar, 16, init_cap);
    __ak_mem_write64(ar, 24, 0);
    return ar;
}

/// Allocate `size` bytes with custom power-of-two `align` from the arena.
func arena_alloc_aligned(ar: int, size: int, align: int): int {
    if (ar == 0 || size <= 0) { return 0; }
    var a = align;
    if (a < 1) { a = 1; }
    var cur = __ak_mem_read64(ar, 8);
    var cap = __ak_mem_read64(cur, 8);
    var used = __ak_mem_read64(cur, 16);
    var base = cur + 24 + used;
    var rem = ((base % a) + a) % a;
    var pad = 0;
    if (rem != 0) { pad = a - rem; }
    var start = used + pad;
    if (start + size > cap) {
        var def_cap = __ak_mem_read64(ar, 16);
        var next_cap = def_cap * 2;
        if (next_cap < size + a) { next_cap = size + a + 64; }
        var ns = arena_slab_new(next_cap);
        __ak_mem_write64(cur, 0, ns);
        __ak_mem_write64(ar, 8, ns);
        __ak_mem_write64(ar, 16, next_cap);
        cur = ns;
        var nbase = cur + 24;
        var nrem = ((nbase % a) + a) % a;
        if (nrem != 0) { start = a - nrem; } else { start = 0; }
    }
    __ak_mem_write64(cur, 16, start + size);
    __ak_mem_write64(ar, 24, __ak_mem_read64(ar, 24) + size);
    return cur + 24 + start;
}

/// Allocate `size` bytes (8-byte aligned) from the arena.
func arena_alloc(ar: int, size: int): int {
    return arena_alloc_aligned(ar, size, 8);
}

/// Duplicate a string into the arena and return the arena-backed string.
func arena_strdup(ar: int, s: str): str {
    var n = __ak_str_byte_len(s);
    var dst = arena_alloc_aligned(ar, n + 1, 1);
    if (dst == 0) { return ""; }
    var src = __ak_str_ptr(s);
    var i = 0;
    while (i < n) {
        __ak_mem_write8(dst, i, __ak_mem_read8(src, i));
        i += 1;
    }
    __ak_mem_write8(dst, n, 0);
    return __ak_ptr_to_str(dst);
}

/// Return total bytes allocated from the arena since creation or last reset.
func arena_used(ar: int): int {
    if (ar == 0) { return 0; }
    return __ak_mem_read64(ar, 24);
}

/// Reset all slabs in the arena for reuse without freeing backing memory.
func arena_reset(ar: int): void {
    if (ar == 0) { return; }
    var head = __ak_mem_read64(ar, 0);
    var cur = head;
    while (cur != 0) {
        __ak_mem_write64(cur, 16, 0);
        cur = __ak_mem_read64(cur, 0);
    }
    __ak_mem_write64(ar, 8, head);
    __ak_mem_write64(ar, 24, 0);
}

/// Free the arena and all backing slabs.
func arena_free(ar: int): void {
    if (ar == 0) { return; }
    var cur = __ak_mem_read64(ar, 0);
    while (cur != 0) {
        var nxt = __ak_mem_read64(cur, 0);
        __ak_free(cur);
        cur = nxt;
    }
    __ak_free(ar);
}

/// Fixed-block memory pool:
/// Header (32 bytes): [0]=slab, [8]=free_head, [16]=block_size, [24]=block_count
func pool_alloc_new(block_size: int, block_count: int): int {
    var bsz = block_size;
    if (bsz < 8) { bsz = 8; }
    var rem = bsz % 8;
    if (rem != 0) { bsz += 8 - rem; }
    var cnt = block_count;
    if (cnt < 1) { cnt = 1; }
    var p = __ak_alloc(32);
    var slab = __ak_alloc(bsz * cnt);
    var i = 0;
    while (i < cnt) {
        var blk = slab + i * bsz;
        var nxt = 0;
        if (i + 1 < cnt) { nxt = slab + (i + 1) * bsz; }
        __ak_mem_write64(blk, 0, nxt);
        i += 1;
    }
    __ak_mem_write64(p, 0, slab);
    __ak_mem_write64(p, 8, slab);
    __ak_mem_write64(p, 16, bsz);
    __ak_mem_write64(p, 24, cnt);
    return p;
}

/// Acquire one fixed block from the pool (returns 0 if exhausted).
func pool_alloc_get(p: int): int {
    if (p == 0) { return 0; }
    var head = __ak_mem_read64(p, 8);
    if (head == 0) { return 0; }
    var nxt = __ak_mem_read64(head, 0);
    __ak_mem_write64(p, 8, nxt);
    return head;
}

/// Return a block back to the pool free list.
func pool_alloc_put(p: int, blk: int): void {
    if (p == 0 || blk == 0) { return; }
    var head = __ak_mem_read64(p, 8);
    __ak_mem_write64(blk, 0, head);
    __ak_mem_write64(p, 8, blk);
}

/// Free the entire fixed-block pool.
func pool_alloc_free(p: int): void {
    if (p == 0) { return; }
    var slab = __ak_mem_read64(p, 0);
    if (slab != 0) { __ak_free(slab); }
    __ak_free(p);
}
