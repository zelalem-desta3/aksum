// Physical Memory Manager (4KB Page Bitmap Allocator)

import "../boot/limine.ak";

pub const PAGE_SIZE: u64 = 4096;

@repr(C)
pub struct PmmState {
    pub bitmap_addr: u64,
    pub bitmap_bytes: u64,
    pub total_pages: u64,
    pub used_pages: u64,
    pub highest_addr: u64,
    pub next_hint: u64,
}

pub func align_down_4k(addr: u64) -> u64 {
    return addr & 0xFFFFFFFFFFFFF000;
}

pub func align_up_4k(addr: u64) -> u64 {
    return (addr + 4095) & 0xFFFFFFFFFFFFF000;
}

func pmm_set_bit(bitmap_addr: u64, page_idx: u64) -> void {
    let byte_off = page_idx >> 3;
    let bit_mask = (1 as u8) << ((page_idx & 7) as u8);
    unsafe {
        let p = (bitmap_addr + byte_off) as *u8;
        let cur = volatile_read8(p);
        volatile_write8(p, cur | bit_mask);
    }
}

func pmm_clear_bit(bitmap_addr: u64, page_idx: u64) -> void {
    let byte_off = page_idx >> 3;
    let bit_mask = (1 as u8) << ((page_idx & 7) as u8);
    unsafe {
        let p = (bitmap_addr + byte_off) as *u8;
        let cur = volatile_read8(p);
        volatile_write8(p, cur & (bit_mask ^ 0xFF));
    }
}

func pmm_test_bit(bitmap_addr: u64, page_idx: u64) -> bool {
    let byte_off = page_idx >> 3;
    let bit_mask = (1 as u8) << ((page_idx & 7) as u8);
    unsafe {
        let cur = volatile_read8((bitmap_addr + byte_off) as *u8);
        return (cur & bit_mask) != 0;
    }
}

pub func pmm_init(pmm: *mut PmmState, bitmap_addr: u64, bitmap_cap_bytes: u64, highest_phys: u64) -> bool {
    if pmm == null || bitmap_addr == 0 || bitmap_cap_bytes == 0 { return false; }
    var max_pages = align_down_4k(highest_phys) / PAGE_SIZE;
    let max_by_buf = bitmap_cap_bytes * 8;
    if max_pages > max_by_buf { max_pages = max_by_buf; }
    let req_bytes = (max_pages + 7) / 8;
    unsafe {
        (*pmm).bitmap_addr = bitmap_addr;
        (*pmm).bitmap_bytes = req_bytes;
        (*pmm).total_pages = max_pages;
        (*pmm).used_pages = max_pages;
        (*pmm).highest_addr = max_pages * PAGE_SIZE;
        (*pmm).next_hint = 1;
        // Default all pages to USED (0xFF) until usable regions are marked free
        var i: u64 = 0;
        while i < req_bytes {
            volatile_write8((bitmap_addr + i) as *u8, 0xFF);
            i += 1;
        }
    }
    return true;
}

pub func pmm_mark_free_range(pmm: *mut PmmState, base: u64, length: u64) -> void {
    if pmm == null || length < PAGE_SIZE { return; }
    if length > 0xFFFFFFFFFFFFFFFF - base { return; }
    let start_addr = align_up_4k(base);
    let end_addr = align_down_4k(base + length);
    if end_addr <= start_addr { return; }
    unsafe {
        var page = start_addr / PAGE_SIZE;
        let end_page = end_addr / PAGE_SIZE;
        while page < end_page && page < (*pmm).total_pages {
            if page != 0 && pmm_test_bit((*pmm).bitmap_addr, page) {
                pmm_clear_bit((*pmm).bitmap_addr, page);
                if (*pmm).used_pages > 0 { (*pmm).used_pages -= 1; }
            }
            page += 1;
        }
    }
}

pub func pmm_mark_used_range(pmm: *mut PmmState, base: u64, length: u64) -> void {
    if pmm == null || length == 0 { return; }
    let start_addr = align_down_4k(base);
    var end_raw: u64 = 0xFFFFFFFFFFFFFFFF;
    if length <= 0xFFFFFFFFFFFFFFFF - base {
        end_raw = base + length;
    }
    let end_addr = align_up_4k(end_raw);
    unsafe {
        var page = start_addr / PAGE_SIZE;
        let end_page = end_addr / PAGE_SIZE;
        while page < end_page && page < (*pmm).total_pages {
            if !pmm_test_bit((*pmm).bitmap_addr, page) {
                pmm_set_bit((*pmm).bitmap_addr, page);
                (*pmm).used_pages += 1;
            }
            page += 1;
        }
    }
}

pub func pmm_init_from_limine(
    pmm: *mut PmmState,
    memmap: *LimineMemmapResponse,
    hhdm_offset: u64,
    bitmap_addr: u64,
    bitmap_cap_bytes: u64
) -> bool {
    if pmm == null || memmap == null || bitmap_addr == 0 { return false; }
    unsafe {
        let count = (*memmap).entry_count;
        let entries = (*memmap).entries_ptr;
        if count == 0 || entries == 0 { return false; }
        var highest: u64 = 0;
        var i: u64 = 0;
        while i < count {
            let entry_ptr = volatile_read64((entries + i * 8) as *u8) as *LimineMemmapEntry;
            if entry_ptr != null && (*entry_ptr).kind == LIMINE_MEMMAP_USABLE {
                if (*entry_ptr).length <= 0xFFFFFFFFFFFFFFFF - (*entry_ptr).base {
                    let top = (*entry_ptr).base + (*entry_ptr).length;
                    if top > highest { highest = top; }
                }
            }
            i += 1;
        }
        if !pmm_init(pmm, bitmap_addr, bitmap_cap_bytes, highest) {
            return false;
        }
        i = 0;
        while i < count {
            let entry_ptr = volatile_read64((entries + i * 8) as *u8) as *LimineMemmapEntry;
            if entry_ptr != null && (*entry_ptr).kind == LIMINE_MEMMAP_USABLE {
                pmm_mark_free_range(pmm, (*entry_ptr).base, (*entry_ptr).length);
            }
            i += 1;
        }
        // Always keep physical page 0 reserved
        pmm_mark_used_range(pmm, 0, PAGE_SIZE);
        // Reserve physical pages occupied by bitmap if bitmap lives inside HHDM
        if bitmap_addr >= hhdm_offset {
            let bm_phys = bitmap_addr - hhdm_offset;
            if bm_phys < highest {
                pmm_mark_used_range(pmm, bm_phys, (*pmm).bitmap_bytes);
            }
        }
    }
    return true;
}

pub func pmm_is_used(pmm: *PmmState, phys_addr: u64) -> bool {
    if pmm == null { return true; }
    let page = phys_addr / PAGE_SIZE;
    unsafe {
        if page >= (*pmm).total_pages { return true; }
        return pmm_test_bit((*pmm).bitmap_addr, page);
    }
}

pub func pmm_alloc_page(pmm: *mut PmmState) -> u64 {
    if pmm == null { return 0; }
    unsafe {
        let total = (*pmm).total_pages;
        if (*pmm).used_pages >= total { return 0; }
        var start = (*pmm).next_hint;
        if start >= total { start = 1; }
        var page = start;
        var checked: u64 = 0;
        while checked < total {
            if page != 0 && !pmm_test_bit((*pmm).bitmap_addr, page) {
                pmm_set_bit((*pmm).bitmap_addr, page);
                (*pmm).used_pages += 1;
                if page + 1 < total { (*pmm).next_hint = page + 1; } else { (*pmm).next_hint = 1; }
                return page * PAGE_SIZE;
            }
            page += 1;
            if page >= total { page = 1; }
            checked += 1;
        }
    }
    return 0;
}

pub func pmm_alloc_contiguous(pmm: *mut PmmState, count: u64) -> u64 {
    if pmm == null || count == 0 { return 0; }
    if count == 1 { return pmm_alloc_page(pmm); }
    unsafe {
        let total = (*pmm).total_pages;
        if count > total - (*pmm).used_pages { return 0; }
        var run_start: u64 = 1;
        var run_len: u64 = 0;
        var page: u64 = 1;
        while page < total {
            if !pmm_test_bit((*pmm).bitmap_addr, page) {
                if run_len == 0 { run_start = page; }
                run_len += 1;
                if run_len == count {
                    var k: u64 = 0;
                    while k < count {
                        pmm_set_bit((*pmm).bitmap_addr, run_start + k);
                        k += 1;
                    }
                    (*pmm).used_pages += count;
                    if run_start + count < total { (*pmm).next_hint = run_start + count; } else { (*pmm).next_hint = 1; }
                    return run_start * PAGE_SIZE;
                }
            } else {
                run_len = 0;
            }
            page += 1;
        }
    }
    return 0;
}

pub func pmm_free_page(pmm: *mut PmmState, phys_addr: u64) -> bool {
    if pmm == null || (phys_addr & 4095) != 0 || phys_addr == 0 { return false; }
    let page = phys_addr / PAGE_SIZE;
    unsafe {
        if page >= (*pmm).total_pages { return false; }
        if !pmm_test_bit((*pmm).bitmap_addr, page) {
            return false; // Double-free guard
        }
        pmm_clear_bit((*pmm).bitmap_addr, page);
        if (*pmm).used_pages > 0 { (*pmm).used_pages -= 1; }
        if page < (*pmm).next_hint { (*pmm).next_hint = page; }
    }
    return true;
}

pub func pmm_free_pages(pmm: *PmmState) -> u64 {
    if pmm == null { return 0; }
    unsafe {
        if (*pmm).total_pages <= (*pmm).used_pages { return 0; }
        return (*pmm).total_pages - (*pmm).used_pages;
    }
}
