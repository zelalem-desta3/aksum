// WP3 — Advanced Virtual Memory: Physical Page Refcounting, VMAs, Demand Paging,
// Copy-on-Write (CoW), Shared Memory, Guard Pages, W^X MMap/MProtect, & Page Reclaim

import "./pmm.ak";
import "./vmm.ak";

// Custom PTE available bit 9 (0x200) marks Copy-on-Write pages
pub const PTE_COW: u64 = 0x200;

pub const VMA_KIND_ANON: u32   = 1;
pub const VMA_KIND_FILE: u32   = 2;
pub const VMA_KIND_SHARED: u32 = 3;
pub const VMA_KIND_GUARD: u32  = 4;

pub const PROT_READ: u32  = 1;
pub const PROT_WRITE: u32 = 2;
pub const PROT_EXEC: u32  = 4;

pub const MAP_PRIVATE: u32 = 1;
pub const MAP_SHARED: u32  = 2;
pub const MAP_ANON: u32    = 4;

pub const MAX_REF_PAGES: u64 = 4096;
pub const MAX_VMAS: u64      = 32;
pub const MAX_SHM_SEGS: u64  = 16;

@repr(C)
pub struct PageRefTable {
    pub refs: [u16; 4096],
    pub total_cow_faults: u64,
    pub total_demand_faults: u64,
    pub guard_faults: u64,
    pub reclaimed_pages: u64,
}

@repr(C)
pub struct VmArea {
    pub active: u32,
    pub kind: u32,
    pub prot: u32,
    pub flags: u32,
    pub start: u64,
    pub end: u64,
    pub file_ino: u32,
    pub shm_id: u32,
    pub file_off: u64,
}

@repr(C)
pub struct VmAddressSpace {
    pub areas: [VmArea; 32],
    pub area_count: u32,
    pub pad: u32,
    pub allocated_bytes: u64,
    pub limit_bytes: u64,
}

@repr(C)
pub struct ShmSegment {
    pub in_use: u32,
    pub id: u32,
    pub key: u32,
    pub page_count: u32,
    pub phys_pages: [u64; 16],
    pub ref_count: u32,
    pub pad: u32,
}

@repr(C)
pub struct ShmTable {
    pub segs: [ShmSegment; 16],
    pub next_id: u32,
    pub pad: u32,
}

pub func page_refs_init(rt: *mut PageRefTable) -> void {
    if rt == null { return; }
    unsafe {
        (*rt).total_cow_faults = 0;
        (*rt).total_demand_faults = 0;
        (*rt).guard_faults = 0;
        (*rt).reclaimed_pages = 0;
        var i: u64 = 0;
        while i < MAX_REF_PAGES {
            (*rt).refs[i] = 0;
            i += 1;
        }
    }
}

pub func page_ref_inc(rt: *mut PageRefTable, phys_addr: u64) -> u16 {
    if rt == null { return 0; }
    let pg = phys_addr / PAGE_SIZE;
    if pg >= MAX_REF_PAGES { return 1; }
    unsafe {
        (*rt).refs[pg] += 1;
        return (*rt).refs[pg];
    }
}

pub func page_ref_dec(rt: *mut PageRefTable, pmm: *mut PmmState, phys_addr: u64) -> u16 {
    if rt == null { return 0; }
    let pg = phys_addr / PAGE_SIZE;
    if pg >= MAX_REF_PAGES { return 0; }
    unsafe {
        if (*rt).refs[pg] > 0 {
            (*rt).refs[pg] -= 1;
        }
        let rem = (*rt).refs[pg];
        if rem == 0 && pmm != null {
            pmm_free_page(pmm, phys_addr);
        }
        return rem;
    }
}

pub func page_ref_get(rt: *PageRefTable, phys_addr: u64) -> u16 {
    if rt == null { return 0; }
    let pg = phys_addr / PAGE_SIZE;
    if pg >= MAX_REF_PAGES { return 0; }
    unsafe { return (*rt).refs[pg]; }
}

pub func vm_as_init(as_ptr: *mut VmAddressSpace, limit_bytes: u64) -> void {
    if as_ptr == null { return; }
    unsafe {
        (*as_ptr).area_count = 0;
        (*as_ptr).allocated_bytes = 0;
        if limit_bytes == 0 { (*as_ptr).limit_bytes = 64 * 1024 * 1024; }
        else { (*as_ptr).limit_bytes = limit_bytes; }
        var i: u64 = 0;
        while i < MAX_VMAS {
            (*as_ptr).areas[i].active = 0;
            i += 1;
        }
    }
}

pub func prot_to_pte_flags(prot: u32, user: bool) -> u64 {
    var fl: u64 = 0;
    if user { fl = fl | PTE_USER; }
    if (prot & PROT_WRITE) != 0 { fl = fl | PTE_WRITABLE; }
    if (prot & PROT_EXEC) == 0 { fl = fl | PTE_NX; }
    return fl;
}

// Strict W^X: reject PROT_WRITE | PROT_EXEC simultaneously
pub func vm_prot_wx_valid(prot: u32) -> bool {
    return (prot & (PROT_WRITE | PROT_EXEC)) != (PROT_WRITE | PROT_EXEC);
}

pub func vm_add_vma(
    as_ptr: *mut VmAddressSpace,
    start: u64,
    len: u64,
    prot: u32,
    kind: u32,
    flags: u32,
    file_ino: u32,
    file_off: u64,
    shm_id: u32
) -> bool {
    if as_ptr == null || len == 0 { return false; }
    if !vm_prot_wx_valid(prot) { return false; }
    if len > 0xFFFFFFFFFFFFFFFF - start { return false; }
    let s = align_down_4k(start);
    let end_raw = start + len;
    if end_raw > 0xFFFFFFFFFFFFFFFF - 4095 { return false; }
    let e = align_up_4k(end_raw);
    if e <= s { return false; }
    let sz = e - s;
    unsafe {
        if sz > (*as_ptr).limit_bytes || (*as_ptr).allocated_bytes > (*as_ptr).limit_bytes - sz { return false; }
        var slot: i64 = -1;
        var i: u64 = 0;
        while i < MAX_VMAS {
            if (*as_ptr).areas[i].active != 0 {
                // Overlap check
                if s < (*as_ptr).areas[i].end && e > (*as_ptr).areas[i].start {
                    return false;
                }
            } else if slot < 0 {
                slot = i as i64;
            }
            i += 1;
        }
        if slot < 0 { return false; }
        let idx = slot as u64;
        (*as_ptr).areas[idx].active = 1;
        (*as_ptr).areas[idx].kind = kind;
        (*as_ptr).areas[idx].prot = prot;
        (*as_ptr).areas[idx].flags = flags;
        (*as_ptr).areas[idx].start = s;
        (*as_ptr).areas[idx].end = e;
        (*as_ptr).areas[idx].file_ino = file_ino;
        (*as_ptr).areas[idx].file_off = file_off;
        (*as_ptr).areas[idx].shm_id = shm_id;
        (*as_ptr).area_count += 1;
        (*as_ptr).allocated_bytes += sz;
        return true;
    }
}

pub func vm_find_vma(as_ptr: *VmAddressSpace, va: u64) -> i64 {
    if as_ptr == null { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_VMAS {
            if (*as_ptr).areas[i].active != 0 &&
               va >= (*as_ptr).areas[i].start &&
               va < (*as_ptr).areas[i].end {
                return i as i64;
            }
            i += 1;
        }
    }
    return -1;
}

pub func vm_munmap(as_ptr: *mut VmAddressSpace, space: *mut VmmSpace, pmm: *mut PmmState, rt: *mut PageRefTable, va: u64) -> bool {
    let idx = vm_find_vma(as_ptr as *VmAddressSpace, va);
    if idx < 0 { return false; }
    unsafe {
        let i = idx as u64;
        var cur = (*as_ptr).areas[i].start;
        let end = (*as_ptr).areas[i].end;
        while cur < end {
            let pte = vmm_get_pte(space as *VmmSpace, cur);
            if (pte & PTE_PRESENT) != 0 {
                let phys = pte & PTE_ADDR_MASK;
                vmm_unmap_page(space, cur);
                page_ref_dec(rt, pmm, phys);
            }
            cur += PAGE_SIZE;
        }
        let sz = end - (*as_ptr).areas[i].start;
        (*as_ptr).areas[i].active = 0;
        if (*as_ptr).area_count > 0 { (*as_ptr).area_count -= 1; }
        if (*as_ptr).allocated_bytes >= sz { (*as_ptr).allocated_bytes -= sz; }
    }
    return true;
}

pub func vm_mprotect(as_ptr: *mut VmAddressSpace, space: *mut VmmSpace, va: u64, new_prot: u32) -> bool {
    if !vm_prot_wx_valid(new_prot) { return false; }
    let idx = vm_find_vma(as_ptr as *VmAddressSpace, va);
    if idx < 0 { return false; }
    unsafe {
        let i = idx as u64;
        if (*as_ptr).areas[i].kind == VMA_KIND_GUARD { return false; }
        (*as_ptr).areas[i].prot = new_prot;
        // Update already-mapped PTEs in this VMA (unless CoW-pending)
        var cur = (*as_ptr).areas[i].start;
        let end = (*as_ptr).areas[i].end;
        while cur < end {
            let pte = vmm_get_pte(space as *VmmSpace, cur);
            if (pte & PTE_PRESENT) != 0 {
                let phys = pte & PTE_ADDR_MASK;
                var fl = prot_to_pte_flags(new_prot, true);
                if (pte & PTE_COW) != 0 {
                    fl = (fl & (PTE_WRITABLE ^ 0xFFFFFFFFFFFFFFFF)) | PTE_COW;
                }
                var bias: u64 = (*space).hhdm_offset;
                if (*space).phys_bias != 0 { bias = (*space).phys_bias; }
                let e4 = volatile_read64(((*space).pml4_phys + bias + vmm_pml4_index(cur) * 8) as *u8);
                if (e4 & PTE_PRESENT) == 0 { cur += PAGE_SIZE; continue; }
                let e3 = volatile_read64(((e4 & PTE_ADDR_MASK) + bias + vmm_pdpt_index(cur) * 8) as *u8);
                if (e3 & PTE_PRESENT) == 0 || (e3 & PTE_HUGE) != 0 { cur += PAGE_SIZE; continue; }
                let e2 = volatile_read64(((e3 & PTE_ADDR_MASK) + bias + vmm_pd_index(cur) * 8) as *u8);
                if (e2 & PTE_PRESENT) == 0 || (e2 & PTE_HUGE) != 0 { cur += PAGE_SIZE; continue; }
                let pt_entry = (e2 & PTE_ADDR_MASK) + bias + vmm_pt_index(cur) * 8;
                volatile_write64(pt_entry as *u8, phys | PTE_PRESENT | fl);
            }
            cur += PAGE_SIZE;
        }
    }
    return true;
}

// Page Fault Handler (Demand Paging + CoW + Guard Page detection)
// Returns: 0 = handled, -1 = SIGSEGV (unmapped/guard/protection violation), -2 = OOM
pub func vm_handle_page_fault(
    as_ptr: *mut VmAddressSpace,
    space: *mut VmmSpace,
    pmm: *mut PmmState,
    rt: *mut PageRefTable,
    fault_va: u64,
    is_write: bool,
    is_exec: bool
) -> i32 {
    if as_ptr == null || space == null || pmm == null || rt == null { return -1; }
    let vidx = vm_find_vma(as_ptr as *VmAddressSpace, fault_va);
    if vidx < 0 { return -1; }
    let page_va = align_down_4k(fault_va);
    unsafe {
        let vma_k = (*as_ptr).areas[vidx as u64].kind;
        let vma_p = (*as_ptr).areas[vidx as u64].prot;
        if vma_k == VMA_KIND_GUARD {
            (*rt).guard_faults += 1;
            return -1;
        }
        if is_write && (vma_p & PROT_WRITE) == 0 { return -1; }
        if is_exec && (vma_p & PROT_EXEC) == 0 { return -1; }

        var bias: u64 = (*space).hhdm_offset;
        if (*space).phys_bias != 0 { bias = (*space).phys_bias; }
        let pte = vmm_get_pte(space as *VmmSpace, page_va);

        // Case 1: Copy-on-Write write fault on present page
        if (pte & PTE_PRESENT) != 0 && is_write && (pte & PTE_COW) != 0 {
            let old_phys = pte & PTE_ADDR_MASK;
            let rc = page_ref_get(rt as *PageRefTable, old_phys);
            var target_phys = old_phys;
            if rc > 1 {
                let new_phys = pmm_alloc_page(pmm);
                if new_phys == 0 { return -2; }
                let src_va = old_phys + bias;
                let dst_va = new_phys + bias;
                var z: u64 = 0;
                while z < PAGE_SIZE {
                    volatile_write64((dst_va + z) as *u8, volatile_read64((src_va + z) as *u8));
                    z += 8;
                }
                page_ref_dec(rt, pmm, old_phys);
                page_ref_inc(rt, new_phys);
                target_phys = new_phys;
            }
            let fl = prot_to_pte_flags(vma_p, true);
            if !vmm_map_page(space, pmm, page_va, target_phys, fl) { return -2; }
            (*rt).total_cow_faults += 1;
            return 0;
        }

        // Case 2: Demand paging fault on non-present VMA page
        if (pte & PTE_PRESENT) == 0 {
            let phys = pmm_alloc_page(pmm);
            if phys == 0 { return -2; }
            let dst_va = phys + bias;
            var z: u64 = 0;
            while z < PAGE_SIZE {
                volatile_write64((dst_va + z) as *u8, 0);
                z += 8;
            }
            page_ref_inc(rt, phys);
            let fl = prot_to_pte_flags(vma_p, true);
            if !vmm_map_page(space, pmm, page_va, phys, fl) {
                page_ref_dec(rt, pmm, phys);
                return -2;
            }
            (*rt).total_demand_faults += 1;
            return 0;
        }
    }
    return -1;
}

// Clone address space for fork(): mark private writable pages CoW in both parent & child
pub func vm_fork_clone_cow(
    src_as: *mut VmAddressSpace,
    src_space: *mut VmmSpace,
    dst_as: *mut VmAddressSpace,
    dst_space: *mut VmmSpace,
    pmm: *mut PmmState,
    rt: *mut PageRefTable
) -> bool {
    if src_as == null || src_space == null || dst_as == null || dst_space == null || pmm == null || rt == null {
        return false;
    }
    unsafe {
        vm_as_init(dst_as, (*src_as).limit_bytes);
        var i: u64 = 0;
        while i < MAX_VMAS {
            if (*src_as).areas[i].active != 0 {
                let s = (*src_as).areas[i].start;
                let e = (*src_as).areas[i].end;
                let pr = (*src_as).areas[i].prot;
                let kd = (*src_as).areas[i].kind;
                let flg = (*src_as).areas[i].flags;
                if !vm_add_vma(dst_as, s, e - s, pr, kd, flg, (*src_as).areas[i].file_ino, (*src_as).areas[i].file_off, (*src_as).areas[i].shm_id) {
                    return false;
                }
                var va = s;
                while va < e {
                    let pte = vmm_get_pte(src_space as *VmmSpace, va);
                    if (pte & PTE_PRESENT) != 0 {
                        let phys = pte & PTE_ADDR_MASK;
                        var new_fl = prot_to_pte_flags(pr, true);
                        if kd != VMA_KIND_SHARED && (pr & PROT_WRITE) != 0 {
                            new_fl = (new_fl & (PTE_WRITABLE ^ 0xFFFFFFFFFFFFFFFF)) | PTE_COW;
                            // Downgrade parent to read-only + CoW
                            if !vmm_map_page(src_space, pmm, va, phys, new_fl) { return false; }
                        }
                        if !vmm_map_page(dst_space, pmm, va, phys, new_fl) { return false; }
                        page_ref_inc(rt, phys);
                    }
                    va += PAGE_SIZE;
                }
            }
            i += 1;
        }
    }
    return true;
}

pub func shm_table_init(st: *mut ShmTable) -> void {
    if st == null { return; }
    unsafe {
        (*st).next_id = 1;
        var i: u64 = 0;
        while i < MAX_SHM_SEGS {
            (*st).segs[i].in_use = 0;
            (*st).segs[i].ref_count = 0;
            i += 1;
        }
    }
}

pub func shm_create_or_get(st: *mut ShmTable, pmm: *mut PmmState, rt: *mut PageRefTable, key: u32, pages: u32) -> i32 {
    if st == null || pmm == null || pages == 0 || pages > 16 { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_SHM_SEGS {
            if (*st).segs[i].in_use != 0 && (*st).segs[i].key == key {
                return (*st).segs[i].id as i32;
            }
            i += 1;
        }
        i = 0;
        while i < MAX_SHM_SEGS {
            if (*st).segs[i].in_use == 0 {
                var p: u32 = 0;
                while p < pages {
                    let phys = pmm_alloc_page(pmm);
                    if phys == 0 { return -1; }
                    (*st).segs[i].phys_pages[p as u64] = phys;
                    if rt != null { page_ref_inc(rt, phys); }
                    p += 1;
                }
                let id = (*st).next_id;
                (*st).next_id += 1;
                (*st).segs[i].in_use = 1;
                (*st).segs[i].id = id;
                (*st).segs[i].key = key;
                (*st).segs[i].page_count = pages;
                (*st).segs[i].ref_count = 0;
                return id as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func shm_attach(st: *mut ShmTable, as_ptr: *mut VmAddressSpace, space: *mut VmmSpace, pmm: *mut PmmState, shm_id: u32, va_base: u64, prot: u32) -> bool {
    if st == null || as_ptr == null || space == null || pmm == null { return false; }
    if !vm_prot_wx_valid(prot) { return false; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_SHM_SEGS {
            if (*st).segs[i].in_use != 0 && (*st).segs[i].id == shm_id {
                let n = (*st).segs[i].page_count as u64;
                if !vm_add_vma(as_ptr, va_base, n * PAGE_SIZE, prot, VMA_KIND_SHARED, MAP_SHARED, 0, 0, shm_id) {
                    return false;
                }
                let fl = prot_to_pte_flags(prot, true);
                var p: u64 = 0;
                while p < n {
                    if !vmm_map_page(space, pmm, va_base + p * PAGE_SIZE, (*st).segs[i].phys_pages[p], fl) {
                        return false;
                    }
                    p += 1;
                }
                (*st).segs[i].ref_count += 1;
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func vm_reclaim_unaccessed(as_ptr: *mut VmAddressSpace, space: *mut VmmSpace, pmm: *mut PmmState, rt: *mut PageRefTable) -> u64 {
    if as_ptr == null || space == null || pmm == null || rt == null { return 0; }
    var freed: u64 = 0;
    unsafe {
        var i: u64 = 0;
        while i < MAX_VMAS {
            if (*as_ptr).areas[i].active != 0 && (*as_ptr).areas[i].kind == VMA_KIND_ANON {
                var va = (*as_ptr).areas[i].start;
                while va < (*as_ptr).areas[i].end {
                    let pte = vmm_get_pte(space as *VmmSpace, va);
                    if (pte & PTE_PRESENT) != 0 && (pte & PTE_DIRTY) == 0 && (pte & PTE_ACCESSED) == 0 {
                        let phys = pte & PTE_ADDR_MASK;
                        if vmm_unmap_page(space, va) {
                            page_ref_dec(rt, pmm, phys);
                            (*rt).reclaimed_pages += 1;
                            freed += 1;
                        }
                    }
                    va += PAGE_SIZE;
                }
            }
            i += 1;
        }
    }
    return freed;
}
