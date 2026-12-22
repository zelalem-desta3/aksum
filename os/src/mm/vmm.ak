// x86-64 4-Level Virtual Memory Manager (PML4 -> PDPT -> PD -> PT)

import "./pmm.ak";

pub const PTE_PRESENT: u64  = 1;
pub const PTE_WRITABLE: u64 = 2;
pub const PTE_USER: u64     = 4;
pub const PTE_PWT: u64      = 8;
pub const PTE_PCD: u64      = 16;
pub const PTE_ACCESSED: u64 = 32;
pub const PTE_DIRTY: u64    = 64;
pub const PTE_HUGE: u64     = 128;
pub const PTE_GLOBAL: u64   = 256;
pub const PTE_NX: u64       = 0x8000000000000000;
pub const PTE_ADDR_MASK: u64 = 0x000FFFFFFFFFF000;

@repr(C)
pub struct VmmSpace {
    pub pml4_phys: u64,
    pub hhdm_offset: u64,
    pub phys_bias: u64,
    pub table_allocs: u64,
    pub mapped_pages: u64,
}

pub func vmm_pml4_index(va: u64) -> u64 { return (va >> 39) & 0x1FF; }
pub func vmm_pdpt_index(va: u64) -> u64 { return (va >> 30) & 0x1FF; }
pub func vmm_pd_index(va: u64) -> u64   { return (va >> 21) & 0x1FF; }
pub func vmm_pt_index(va: u64) -> u64   { return (va >> 12) & 0x1FF; }

func vmm_phys_to_virt(space: *VmmSpace, phys: u64) -> u64 {
    unsafe {
        if (*space).phys_bias != 0 {
            return phys + (*space).phys_bias;
        }
        return phys + (*space).hhdm_offset;
    }
}

func vmm_zero_page(space: *VmmSpace, phys: u64) -> void {
    let va = vmm_phys_to_virt(space, phys);
    var i: u64 = 0;
    unsafe {
        while i < 4096 {
            volatile_write64((va + i) as *u8, 0);
            i += 8;
        }
    }
}

func vmm_alloc_zero_table(space: *mut VmmSpace, pmm: *mut PmmState) -> u64 {
    let p = pmm_alloc_page(pmm);
    if p == 0 { return 0; }
    vmm_zero_page(space as *VmmSpace, p);
    unsafe { (*space).table_allocs += 1; }
    return p;
}

pub func vmm_init(space: *mut VmmSpace, pmm: *mut PmmState, hhdm_offset: u64, phys_bias: u64) -> bool {
    if space == null || pmm == null { return false; }
    unsafe {
        (*space).hhdm_offset = hhdm_offset;
        (*space).phys_bias = phys_bias;
        (*space).table_allocs = 0;
        (*space).mapped_pages = 0;
        let root = vmm_alloc_zero_table(space, pmm);
        if root == 0 {
            (*space).pml4_phys = 0;
            return false;
        }
        (*space).pml4_phys = root;
    }
    return true;
}

func vmm_next_table_or_alloc(
    space: *mut VmmSpace,
    pmm: *mut PmmState,
    table_phys: u64,
    idx: u64,
    user_flag: u64
) -> u64 {
    let tbl_va = vmm_phys_to_virt(space as *VmmSpace, table_phys);
    let entry_va = tbl_va + idx * 8;
    unsafe {
        let pte = volatile_read64(entry_va as *u8);
        if (pte & PTE_PRESENT) != 0 {
            if user_flag != 0 && (pte & PTE_USER) == 0 {
                volatile_write64(entry_va as *u8, pte | PTE_USER);
            }
            return pte & PTE_ADDR_MASK;
        }
        let next_phys = vmm_alloc_zero_table(space, pmm);
        if next_phys == 0 { return 0; }
        let new_pte = (next_phys & PTE_ADDR_MASK) | PTE_PRESENT | PTE_WRITABLE | user_flag;
        volatile_write64(entry_va as *u8, new_pte);
        return next_phys;
    }
}

pub func vmm_map_page(
    space: *mut VmmSpace,
    pmm: *mut PmmState,
    virt: u64,
    phys: u64,
    flags: u64
) -> bool {
    if space == null || pmm == null { return false; }
    unsafe {
        if (*space).pml4_phys == 0 { return false; }
        let v_aligned = align_down_4k(virt);
        let p_aligned = align_down_4k(phys);
        let user_flag = flags & PTE_USER;

        let pdpt = vmm_next_table_or_alloc(space, pmm, (*space).pml4_phys, vmm_pml4_index(v_aligned), user_flag);
        if pdpt == 0 { return false; }
        let pd = vmm_next_table_or_alloc(space, pmm, pdpt, vmm_pdpt_index(v_aligned), user_flag);
        if pd == 0 { return false; }
        let pt = vmm_next_table_or_alloc(space, pmm, pd, vmm_pd_index(v_aligned), user_flag);
        if pt == 0 { return false; }

        let pt_va = vmm_phys_to_virt(space as *VmmSpace, pt);
        let entry_va = pt_va + vmm_pt_index(v_aligned) * 8;
        let old = volatile_read64(entry_va as *u8);
        let pte = (p_aligned & PTE_ADDR_MASK) | PTE_PRESENT | (flags & 0x8000000000000F7F);
        volatile_write64(entry_va as *u8, pte);
        if (old & PTE_PRESENT) == 0 {
            (*space).mapped_pages += 1;
        }
    }
    return true;
}

pub func vmm_get_pte(space: *VmmSpace, virt: u64) -> u64 {
    if space == null { return 0; }
    unsafe {
        if (*space).pml4_phys == 0 { return 0; }
        let pml4_va = vmm_phys_to_virt(space, (*space).pml4_phys);
        let e4 = volatile_read64((pml4_va + vmm_pml4_index(virt) * 8) as *u8);
        if (e4 & PTE_PRESENT) == 0 { return 0; }

        let pdpt_va = vmm_phys_to_virt(space, e4 & PTE_ADDR_MASK);
        let e3 = volatile_read64((pdpt_va + vmm_pdpt_index(virt) * 8) as *u8);
        if (e3 & PTE_PRESENT) == 0 { return 0; }
        if (e3 & PTE_HUGE) != 0 { return e3; }

        let pd_va = vmm_phys_to_virt(space, e3 & PTE_ADDR_MASK);
        let e2 = volatile_read64((pd_va + vmm_pd_index(virt) * 8) as *u8);
        if (e2 & PTE_PRESENT) == 0 { return 0; }
        if (e2 & PTE_HUGE) != 0 { return e2; }

        let pt_va = vmm_phys_to_virt(space, e2 & PTE_ADDR_MASK);
        return volatile_read64((pt_va + vmm_pt_index(virt) * 8) as *u8);
    }
}

pub func vmm_virt_to_phys(space: *VmmSpace, virt: u64) -> u64 {
    let pte = vmm_get_pte(space, virt);
    if (pte & PTE_PRESENT) == 0 { return 0; }
    if (pte & PTE_HUGE) != 0 {
        return (pte & 0x000FFFFFFFE00000) | (virt & 0x1FFFFF);
    }
    return (pte & PTE_ADDR_MASK) | (virt & 0xFFF);
}

pub func vmm_unmap_page(space: *mut VmmSpace, virt: u64) -> bool {
    if space == null { return false; }
    unsafe {
        if (*space).pml4_phys == 0 { return false; }
        let s = space as *VmmSpace;
        let pml4_va = vmm_phys_to_virt(s, (*space).pml4_phys);
        let e4 = volatile_read64((pml4_va + vmm_pml4_index(virt) * 8) as *u8);
        if (e4 & PTE_PRESENT) == 0 { return false; }

        let pdpt_va = vmm_phys_to_virt(s, e4 & PTE_ADDR_MASK);
        let e3 = volatile_read64((pdpt_va + vmm_pdpt_index(virt) * 8) as *u8);
        if (e3 & PTE_PRESENT) == 0 { return false; }

        let pd_va = vmm_phys_to_virt(s, e3 & PTE_ADDR_MASK);
        let e2 = volatile_read64((pd_va + vmm_pd_index(virt) * 8) as *u8);
        if (e2 & PTE_PRESENT) == 0 { return false; }

        let pt_va = vmm_phys_to_virt(s, e2 & PTE_ADDR_MASK);
        let entry_va = pt_va + vmm_pt_index(virt) * 8;
        let e1 = volatile_read64(entry_va as *u8);
        if (e1 & PTE_PRESENT) == 0 { return false; }
        volatile_write64(entry_va as *u8, 0);
        if (*space).mapped_pages > 0 { (*space).mapped_pages -= 1; }
    }
    return true;
}

pub unsafe func vmm_activate(space: *VmmSpace) -> void {
    if space != null && (*space).pml4_phys != 0 {
        write_cr3((*space).pml4_phys);
    }
}

pub unsafe func vmm_flush_tlb(virt: u64) -> void {
    invlpg(virt);
}
