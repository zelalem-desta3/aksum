// Freestanding Coalescing Kernel Heap Allocator (Zero OS dependencies)

pub const HEAP_MAGIC: u64 = 0x414B4850424C4B31; // "AKHPBLK1"
pub const HEAP_FREED_MAGIC: u64 = 0x414B485046524545; // "AKHPFREE" (coalesced block)
pub const HEAP_HDR_SIZE: u64 = 32;

@repr(C)
pub struct HeapBlock {
    pub magic: u64,
    pub size: u64,     // payload bytes after header
    pub is_free: u64,
    pub next: u64,     // address of next HeapBlock or 0
}

@repr(C)
pub struct HeapState {
    pub base: u64,
    pub total_size: u64,
    pub used_bytes: u64,
    pub alloc_count: u64,
    pub free_count: u64,
    pub double_free_hits: u64,
}

func align_up_pow2(v: u64, align: u64) -> u64 {
    var a: u64 = 16;
    while a < align && a < 0x8000000000000000 {
        a = a << 1;
    }
    return (v + a - 1) & (0 - a);
}

pub func kheap_init(h: *mut HeapState, base: u64, size: u64) -> bool {
    if h == null || base == 0 || size < HEAP_HDR_SIZE + 32 { return false; }
    let aligned_base = align_up_pow2(base, 16);
    let lost = aligned_base - base;
    if size <= lost + HEAP_HDR_SIZE + 16 { return false; }
    let eff_size = size - lost;
    unsafe {
        (*h).base = aligned_base;
        (*h).total_size = eff_size;
        (*h).used_bytes = 0;
        (*h).alloc_count = 0;
        (*h).free_count = 0;
        (*h).double_free_hits = 0;

        let blk = aligned_base as *mut HeapBlock;
        (*blk).magic = HEAP_MAGIC;
        (*blk).size = eff_size - HEAP_HDR_SIZE;
        (*blk).is_free = 1;
        (*blk).next = 0;
    }
    return true;
}

pub func kmalloc(h: *mut HeapState, req_size: u64, align: u64) -> u64 {
    if h == null || req_size == 0 { return 0; }
    // Guard against integer wraparound in align_up_pow2(req_size, 16) + HEAP_HDR_SIZE
    if req_size > 0xFFFFFFFFFFFFFFFF - (HEAP_HDR_SIZE + 32) { return 0; }
    var eff_align: u64 = 16;
    while eff_align < align && eff_align < 0x8000000000000000 {
        eff_align = eff_align << 1;
    }
    if align > 0x8000000000000000 { return 0; }
    let need = align_up_pow2(req_size, 16);
    if need == 0 { return 0; }

    unsafe {
        var cur_addr = (*h).base;
        while cur_addr != 0 {
            let blk = cur_addr as *mut HeapBlock;
            if (*blk).magic != HEAP_MAGIC { return 0; }
            if (*blk).is_free == 1 && (*blk).size >= need {
                let payload = cur_addr + HEAP_HDR_SIZE;
                let rem_align = payload % eff_align;
                if rem_align == 0 {
                    // Split tail if large enough for another block header + 16B payload
                    if (*blk).size >= need + HEAP_HDR_SIZE + 16 {
                        let tail_addr = payload + need;
                        let tail = tail_addr as *mut HeapBlock;
                        (*tail).magic = HEAP_MAGIC;
                        (*tail).size = (*blk).size - need - HEAP_HDR_SIZE;
                        (*tail).is_free = 1;
                        (*tail).next = (*blk).next;
                        (*blk).size = need;
                        (*blk).next = tail_addr;
                    }
                    (*blk).is_free = 0;
                    (*h).used_bytes += (*blk).size;
                    (*h).alloc_count += 1;
                    return payload;
                } else {
                    // Need prefix padding block to satisfy >16B alignment
                    let aligned_payload = align_up_pow2(payload + HEAP_HDR_SIZE, eff_align);
                    let front_payload_sz = aligned_payload - HEAP_HDR_SIZE - payload;
                    let total_needed = front_payload_sz + HEAP_HDR_SIZE + need;
                    if (*blk).size >= total_needed {
                        let aligned_hdr_addr = aligned_payload - HEAP_HDR_SIZE;
                        let ablk = aligned_hdr_addr as *mut HeapBlock;
                        (*ablk).magic = HEAP_MAGIC;
                        (*ablk).size = (*blk).size - front_payload_sz - HEAP_HDR_SIZE;
                        (*ablk).is_free = 1;
                        (*ablk).next = (*blk).next;

                        (*blk).size = front_payload_sz;
                        (*blk).next = aligned_hdr_addr;

                        // Now split tail of aligned block if large enough
                        if (*ablk).size >= need + HEAP_HDR_SIZE + 16 {
                            let tail_addr = aligned_payload + need;
                            let tail = tail_addr as *mut HeapBlock;
                            (*tail).magic = HEAP_MAGIC;
                            (*tail).size = (*ablk).size - need - HEAP_HDR_SIZE;
                            (*tail).is_free = 1;
                            (*tail).next = (*ablk).next;
                            (*ablk).size = need;
                            (*ablk).next = tail_addr;
                        }
                        (*ablk).is_free = 0;
                        (*h).used_bytes += (*ablk).size;
                        (*h).alloc_count += 1;
                        return aligned_payload;
                    }
                }
            }
            cur_addr = (*blk).next;
        }
    }
    return 0;
}

func kheap_coalesce(h: *mut HeapState) -> void {
    unsafe {
        var cur_addr = (*h).base;
        while cur_addr != 0 {
            let blk = cur_addr as *mut HeapBlock;
            if (*blk).magic != HEAP_MAGIC { return; }
            let nxt_addr = (*blk).next;
            if nxt_addr != 0 && (*blk).is_free == 1 {
                let nxt = nxt_addr as *mut HeapBlock;
                if (*nxt).magic == HEAP_MAGIC && (*nxt).is_free == 1 &&
                   cur_addr + HEAP_HDR_SIZE + (*blk).size == nxt_addr {
                    (*blk).size += HEAP_HDR_SIZE + (*nxt).size;
                    (*blk).next = (*nxt).next;
                    (*nxt).magic = HEAP_FREED_MAGIC;
                    continue;
                }
            }
            cur_addr = nxt_addr;
        }
    }
}

pub func kfree(h: *mut HeapState, ptr: u64) -> bool {
    if h == null || ptr == 0 { return false; }
    unsafe {
        if ptr < (*h).base + HEAP_HDR_SIZE || ptr >= (*h).base + (*h).total_size {
            return false;
        }
        let blk_addr = ptr - HEAP_HDR_SIZE;
        let blk = blk_addr as *mut HeapBlock;
        if (*blk).magic == HEAP_FREED_MAGIC {
            (*h).double_free_hits += 1;
            return false;
        }
        if (*blk).magic != HEAP_MAGIC { return false; }
        if (*blk).is_free == 1 {
            (*h).double_free_hits += 1;
            return false;
        }
        (*blk).is_free = 1;
        if (*h).used_bytes >= (*blk).size {
            (*h).used_bytes -= (*blk).size;
        }
        (*h).free_count += 1;
        kheap_coalesce(h);
    }
    return true;
}

pub func kcalloc(h: *mut HeapState, count: u64, elem_sz: u64) -> u64 {
    if count == 0 || elem_sz == 0 { return 0; }
    if count > 0xFFFFFFFF / elem_sz { return 0; }
    let total = count * elem_sz;
    let p = kmalloc(h, total, 16);
    if p == 0 { return 0; }
    var i: u64 = 0;
    unsafe {
        while i < total {
            volatile_write8((p + i) as *u8, 0);
            i += 1;
        }
    }
    return p;
}

pub func kheap_verify_integrity(h: *HeapState) -> bool {
    if h == null { return false; }
    unsafe {
        if (*h).base == 0 || (*h).total_size < HEAP_HDR_SIZE { return false; }
        let heap_end = (*h).base + (*h).total_size;
        if heap_end < (*h).base { return false; }
        var cur = (*h).base;
        var steps: u64 = 0;
        var used_sum: u64 = 0;
        while cur != 0 {
            if cur < (*h).base || cur > heap_end - HEAP_HDR_SIZE { return false; }
            if steps > 65536 { return false; } // Cycle protection
            let blk = cur as *HeapBlock;
            if (*blk).magic != HEAP_MAGIC { return false; }
            let blk_span = HEAP_HDR_SIZE + (*blk).size;
            if blk_span < HEAP_HDR_SIZE || cur > heap_end - blk_span { return false; }
            if (*blk).is_free == 0 {
                used_sum += (*blk).size;
            } else if (*blk).is_free != 1 {
                return false;
            }
            let nxt = (*blk).next;
            if nxt != 0 && nxt < cur + blk_span { return false; }
            cur = nxt;
            steps += 1;
        }
        if used_sum != (*h).used_bytes { return false; }
    }
    return true;
}
