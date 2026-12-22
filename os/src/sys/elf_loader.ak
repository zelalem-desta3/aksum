// Userland ELF64 Loader, Strict Validator, R_X86_64_RELATIVE Relocation, W^X VMM Mapper & Cleanup

import "../mm/pmm.ak";
import "../mm/vmm.ak";
import "./syscall.ak";

pub const ELF_PT_LOAD: u32    = 1;
pub const ELF_PT_DYNAMIC: u32 = 2;
pub const ELF_PT_INTERP: u32  = 3;
pub const ELF_PF_X: u32       = 1;
pub const ELF_PF_W: u32       = 2;
pub const ELF_PF_R: u32       = 4;

pub const ELF_ET_EXEC: u16    = 2;
pub const ELF_ET_DYN: u16     = 3;
pub const ELF_EM_X86_64: u16  = 62;

pub const ELF_ERR_OK: u32           = 0;
pub const ELF_ERR_MAGIC: u32        = 1;
pub const ELF_ERR_CLASS: u32        = 2;
pub const ELF_ERR_TYPE_ARCH: u32    = 3;
pub const ELF_ERR_PHDR_BOUNDS: u32  = 4;
pub const ELF_ERR_NO_LOAD: u32      = 5;
pub const ELF_ERR_WX_VIOLATION: u32 = 6;
pub const ELF_ERR_SEG_BOUNDS: u32   = 7;
pub const ELF_ERR_ENTRY_RANGE: u32  = 8;
pub const ELF_ERR_INTERP: u32       = 9;
pub const ELF_ERR_OVERFLOW: u32     = 10;
pub const ELF_ERR_NOMEM: u32        = 11;

pub const DT_NULL: i64    = 0;
pub const DT_RELA: i64    = 7;
pub const DT_RELASZ: i64  = 8;
pub const DT_RELAENT: i64 = 9;
pub const R_X86_64_RELATIVE: u64 = 8;

@packed
pub struct Elf64Header {
    pub magic0: u8,
    pub magic1: u8,
    pub magic2: u8,
    pub magic3: u8,
    pub elf_class: u8,
    pub endian: u8,
    pub ident_ver: u8,
    pub osabi: u8,
    pub pad: u64,
    pub e_type: u16,
    pub e_machine: u16,
    pub e_version: u32,
    pub e_entry: u64,
    pub e_phoff: u64,
    pub e_shoff: u64,
    pub e_flags: u32,
    pub e_ehsize: u16,
    pub e_phentsize: u16,
    pub e_phnum: u16,
    pub e_shentsize: u16,
    pub e_shnum: u16,
    pub e_shstrndx: u16,
}

@packed
pub struct Elf64Phdr {
    pub p_type: u32,
    pub p_flags: u32,
    pub p_offset: u64,
    pub p_vaddr: u64,
    pub p_paddr: u64,
    pub p_filesz: u64,
    pub p_memsz: u64,
    pub p_align: u64,
}

@packed
pub struct Elf64Dyn {
    pub d_tag: i64,
    pub d_val: u64,
}

@packed
pub struct Elf64Rela {
    pub r_offset: u64,
    pub r_info: u64,
    pub r_addend: i64,
}

@repr(C)
pub struct LoadedElfInfo {
    pub entry_rip: u64,
    pub user_stack_top: u64,
    pub segments_mapped: u64,
    pub pages_mapped: u64,
    pub relocs_applied: u64,
    pub last_error: u32,
    pub pad: u32,
    pub load_base: u64,
}

// Strict validation returning exact error code (ELF_ERR_OK on success)
pub func elf64_validate_user_ex(img: *u8, img_len: u64, pie_base: u64) -> u32 {
    if img == null || img_len < 64 { return ELF_ERR_MAGIC; }
    let hdr = img as *Elf64Header;
    unsafe {
        if (*hdr).magic0 != 0x7F || (*hdr).magic1 != 69 || (*hdr).magic2 != 76 || (*hdr).magic3 != 70 {
            return ELF_ERR_MAGIC;
        }
        if (*hdr).elf_class != 2 || (*hdr).endian != 1 || (*hdr).ident_ver != 1 {
            return ELF_ERR_CLASS;
        }
        if ((*hdr).e_type != ELF_ET_EXEC && (*hdr).e_type != ELF_ET_DYN) || (*hdr).e_machine != ELF_EM_X86_64 {
            return ELF_ERR_TYPE_ARCH;
        }
        if (*hdr).e_ehsize < 64 || (*hdr).e_phnum == 0 || (*hdr).e_phnum > 64 || (*hdr).e_phentsize < 56 {
            return ELF_ERR_PHDR_BOUNDS;
        }
        let phnum = (*hdr).e_phnum as u64;
        let phent = (*hdr).e_phentsize as u64;
        if phnum > img_len / phent { return ELF_ERR_OVERFLOW; }
        let ph_bytes = phnum * phent;
        if (*hdr).e_phoff > img_len || ph_bytes > img_len - (*hdr).e_phoff {
            return ELF_ERR_PHDR_BOUNDS;
        }

        var eff_base: u64 = 0;
        if (*hdr).e_type == ELF_ET_DYN { eff_base = pie_base; }
        if (*hdr).e_entry > 0xFFFFFFFFFFFFFFFF - eff_base { return ELF_ERR_OVERFLOW; }
        let eff_entry = (*hdr).e_entry + eff_base;
        if !validate_user_ptr(eff_entry, 1) { return ELF_ERR_ENTRY_RANGE; }

        var load_cnt: u64 = 0;
        var entry_in_exec = false;
        var i: u64 = 0;
        while i < phnum {
            let ph_addr = (img as u64) + (*hdr).e_phoff + i * phent;
            let ph = ph_addr as *Elf64Phdr;
            if (*ph).p_type == ELF_PT_INTERP {
                return ELF_ERR_INTERP;
            }
            if (*ph).p_type == ELF_PT_LOAD && (*ph).p_memsz > 0 {
                load_cnt += 1;
                if (*ph).p_vaddr > 0xFFFFFFFFFFFFFFFF - eff_base { return ELF_ERR_OVERFLOW; }
                let seg_va = (*ph).p_vaddr + eff_base;
                if !validate_user_ptr(seg_va, (*ph).p_memsz) { return ELF_ERR_SEG_BOUNDS; }
                if (*ph).p_filesz > (*ph).p_memsz { return ELF_ERR_SEG_BOUNDS; }
                if (*ph).p_offset > img_len || (*ph).p_filesz > img_len - (*ph).p_offset {
                    return ELF_ERR_SEG_BOUNDS;
                }
                // Strict W^X enforcement
                if ((*ph).p_flags & (ELF_PF_W | ELF_PF_X)) == (ELF_PF_W | ELF_PF_X) {
                    return ELF_ERR_WX_VIOLATION;
                }
                // Reject overlap with user stack or stack guard page (0x7FFFFFFFC000..0x7FFFFFFFE000)
                let seg_end_va = seg_va + (*ph).p_memsz;
                if seg_va < 0x00007FFFFFFFE000 && seg_end_va > 0x00007FFFFFFFC000 {
                    return ELF_ERR_SEG_BOUNDS;
                }
                // Reject overlapping PT_LOAD segments (page-granular check)
                let seg_pg_s = align_down_4k(seg_va);
                if seg_end_va > 0xFFFFFFFFFFFFFFFF - 4095 { return ELF_ERR_OVERFLOW; }
                let seg_pg_e = align_up_4k(seg_end_va);
                var j: u64 = 0;
                while j < i {
                    let prev = ((img as u64) + (*hdr).e_phoff + j * phent) as *Elf64Phdr;
                    if (*prev).p_type == ELF_PT_LOAD && (*prev).p_memsz > 0 {
                        let p_va = (*prev).p_vaddr + eff_base;
                        let p_s = align_down_4k(p_va);
                        let p_e = align_up_4k(p_va + (*prev).p_memsz);
                        if seg_pg_s < p_e && seg_pg_e > p_s {
                            return ELF_ERR_SEG_BOUNDS;
                        }
                    }
                    j += 1;
                }
                // Check entry point lies inside an executable PT_LOAD segment
                if ((*ph).p_flags & ELF_PF_X) != 0 &&
                   eff_entry >= seg_va &&
                   (eff_entry - seg_va) < (*ph).p_memsz {
                    entry_in_exec = true;
                }
            }
            i += 1;
        }
        if load_cnt == 0 { return ELF_ERR_NO_LOAD; }
        if !entry_in_exec { return ELF_ERR_ENTRY_RANGE; }
    }
    return ELF_ERR_OK;
}

pub func elf64_validate_user(img: *u8, img_len: u64) -> bool {
    return elf64_validate_user_ex(img, img_len, 0x00400000) == ELF_ERR_OK;
}

// Helper: walk page table to read/write user virtual address via HHDM during kernel loading
unsafe func elf_write_user_u64(space: *VmmSpace, va: u64, val: u64) -> bool {
    if !validate_user_ptr(va, 8) { return false; }
    // Require destination lies within a single page or both pages are mapped RW-NX
    let pte0 = vmm_get_pte(space, va);
    if (pte0 & PTE_PRESENT) == 0 || (pte0 & PTE_WRITABLE) == 0 { return false; }
    if (va & 0xFFF) > 4088 { return false; } // Reject unaligned cross-page relocation write
    let pa = vmm_virt_to_phys(space, va);
    if pa == 0 { return false; }
    var bias = (*space).hhdm_offset;
    if (*space).phys_bias != 0 { bias = (*space).phys_bias; }
    volatile_write64((pa + bias) as *u8, val);
    return true;
}

// Free all user-half (PML4 index 0..255) leaf data pages and page-table pages owned by a user VmmSpace
pub unsafe func vmm_destroy_user_space(space: *mut VmmSpace, pmm: *mut PmmState) -> u64 {
    if space == null || pmm == null || (*space).pml4_phys == 0 { return 0; }
    var freed: u64 = 0;
    var bias = (*space).hhdm_offset;
    if (*space).phys_bias != 0 { bias = (*space).phys_bias; }
    let pml4_va = (*space).pml4_phys + bias;
    var i4: u64 = 0;
    while i4 < 256 { // Lower half ONLY — never touch kernel entries 256..511!
        let e4 = volatile_read64((pml4_va + i4 * 8) as *u8);
        if (e4 & PTE_PRESENT) != 0 {
            let pdpt_pa = e4 & PTE_ADDR_MASK;
            let pdpt_va = pdpt_pa + bias;
            var i3: u64 = 0;
            while i3 < 512 {
                let e3 = volatile_read64((pdpt_va + i3 * 8) as *u8);
                if (e3 & PTE_PRESENT) != 0 && (e3 & PTE_HUGE) == 0 {
                    let pd_pa = e3 & PTE_ADDR_MASK;
                    let pd_va = pd_pa + bias;
                    var i2: u64 = 0;
                    while i2 < 512 {
                        let e2 = volatile_read64((pd_va + i2 * 8) as *u8);
                        if (e2 & PTE_PRESENT) != 0 && (e2 & PTE_HUGE) == 0 {
                            let pt_pa = e2 & PTE_ADDR_MASK;
                            let pt_va = pt_pa + bias;
                            var i1: u64 = 0;
                            while i1 < 512 {
                                let e1 = volatile_read64((pt_va + i1 * 8) as *u8);
                                if (e1 & PTE_PRESENT) != 0 {
                                    let leaf_pa = e1 & PTE_ADDR_MASK;
                                    if leaf_pa != 0 {
                                        pmm_free_page(pmm, leaf_pa);
                                        freed += 1;
                                    }
                                }
                                i1 += 1;
                            }
                            pmm_free_page(pmm, pt_pa);
                            freed += 1;
                        }
                        i2 += 1;
                    }
                    pmm_free_page(pmm, pd_pa);
                    freed += 1;
                }
                i3 += 1;
            }
            pmm_free_page(pmm, pdpt_pa);
            freed += 1;
            volatile_write64((pml4_va + i4 * 8) as *u8, 0);
        }
        i4 += 1;
    }
    pmm_free_page(pmm, (*space).pml4_phys);
    freed += 1;
    (*space).pml4_phys = 0;
    (*space).mapped_pages = 0;
    return freed;
}

// Convert file offset for an ET_DYN PT_DYNAMIC/DT_RELA virtual address inside image
unsafe func elf_va_to_img_off(img: *u8, img_len: u64, hdr: *Elf64Header, vaddr: u64) -> i64 {
    var i: u64 = 0;
    while i < ((*hdr).e_phnum as u64) {
        let ph = ((img as u64) + (*hdr).e_phoff + i * ((*hdr).e_phentsize as u64)) as *Elf64Phdr;
        if (*ph).p_type == ELF_PT_LOAD && (*ph).p_filesz > 0 {
            if vaddr >= (*ph).p_vaddr && (vaddr - (*ph).p_vaddr) < (*ph).p_filesz {
                let off = (*ph).p_offset + (vaddr - (*ph).p_vaddr);
                if off < img_len { return off as i64; }
            }
        }
        i += 1;
    }
    return -1;
}

pub func elf64_load_user_vmm(
    img: *u8,
    img_len: u64,
    space: *mut VmmSpace,
    pmm: *mut PmmState,
    out_info: *mut LoadedElfInfo
) -> bool {
    if space == null || pmm == null || out_info == null { return false; }
    let pie_base: u64 = 0x00400000;
    let err = elf64_validate_user_ex(img, img_len, pie_base);
    unsafe {
        (*out_info).last_error = err;
        (*out_info).segments_mapped = 0;
        (*out_info).pages_mapped = 0;
        (*out_info).relocs_applied = 0;
        (*out_info).load_base = 0;
    }
    if err != ELF_ERR_OK { return false; }

    let hdr = img as *Elf64Header;
    unsafe {
        var eff_base: u64 = 0;
        if (*hdr).e_type == ELF_ET_DYN { eff_base = pie_base; }
        (*out_info).load_base = eff_base;
        (*out_info).entry_rip = (*hdr).e_entry + eff_base;
        (*out_info).user_stack_top = 0x00007FFFFFFFE000;

        var dyn_off: u64 = 0;
        var dyn_sz: u64 = 0;
        var i: u64 = 0;
        while i < ((*hdr).e_phnum as u64) {
            let ph_addr = (img as u64) + (*hdr).e_phoff + i * ((*hdr).e_phentsize as u64);
            let ph = ph_addr as *Elf64Phdr;
            if (*ph).p_type == ELF_PT_DYNAMIC {
                dyn_off = (*ph).p_offset;
                dyn_sz = (*ph).p_filesz;
            }
            if (*ph).p_type == ELF_PT_LOAD && (*ph).p_memsz > 0 {
                let seg_vaddr = (*ph).p_vaddr + eff_base;
                var flags = PTE_USER;
                if ((*ph).p_flags & ELF_PF_W) != 0 { flags = flags | PTE_WRITABLE; }
                if ((*ph).p_flags & ELF_PF_X) == 0 { flags = flags | PTE_NX; }

                let v_start = align_down_4k(seg_vaddr);
                let v_end = align_up_4k(seg_vaddr + (*ph).p_memsz);
                var va = v_start;
                while va < v_end {
                    let phys = pmm_alloc_page(pmm);
                    if phys == 0 {
                        (*out_info).last_error = ELF_ERR_NOMEM;
                        return false;
                    }
                    var bias = (*space).hhdm_offset;
                    if (*space).phys_bias != 0 { bias = (*space).phys_bias; }
                    let host_va = phys + bias;
                    var z: u64 = 0;
                    while z < 4096 {
                        volatile_write64((host_va + z) as *u8, 0);
                        z += 8;
                    }
                    var p_off: u64 = 0;
                    while p_off < 4096 {
                        let cur_va = va + p_off;
                        if cur_va >= seg_vaddr && cur_va < seg_vaddr + (*ph).p_filesz {
                            let foff = (*ph).p_offset + (cur_va - seg_vaddr);
                            let b = volatile_read8(((img as u64) + foff) as *u8);
                            volatile_write8((host_va + p_off) as *u8, b);
                        }
                        p_off += 1;
                    }
                    if !vmm_map_page(space, pmm, va, phys, flags) {
                        pmm_free_page(pmm, phys);
                        (*out_info).last_error = ELF_ERR_NOMEM;
                        return false;
                    }
                    (*out_info).pages_mapped += 1;
                    va += 4096;
                }
                (*out_info).segments_mapped += 1;
            }
            i += 1;
        }

        // Apply R_X86_64_RELATIVE relocations for ET_DYN/PIE images
        if (*hdr).e_type == ELF_ET_DYN && dyn_sz >= 16 && dyn_off <= img_len && dyn_sz <= img_len - dyn_off {
            var rela_va: u64 = 0;
            var rela_sz: u64 = 0;
            var rela_ent: u64 = 24;
            var dp: u64 = 0;
            while dp + 16 <= dyn_sz {
                let d = ((img as u64) + dyn_off + dp) as *Elf64Dyn;
                if (*d).d_tag == DT_NULL { break; }
                if (*d).d_tag == DT_RELA { rela_va = (*d).d_val; }
                else if (*d).d_tag == DT_RELASZ { rela_sz = (*d).d_val; }
                else if (*d).d_tag == DT_RELAENT && (*d).d_val >= 24 { rela_ent = (*d).d_val; }
                dp += 16;
            }
            if rela_va != 0 && rela_sz >= rela_ent {
                let roff = elf_va_to_img_off(img, img_len, hdr, rela_va);
                if roff >= 0 && (roff as u64) <= img_len && rela_sz <= img_len - (roff as u64) {
                    var rp: u64 = 0;
                    while rp <= rela_sz - rela_ent {
                        let r = ((img as u64) + (roff as u64) + rp) as *Elf64Rela;
                        let rtype = (*r).r_info & 0xFFFFFFFF;
                        if rtype == R_X86_64_RELATIVE {
                            if (*r).r_offset <= 0xFFFFFFFFFFFFFFFF - eff_base {
                                let target_va = eff_base + (*r).r_offset;
                                let patched = (eff_base as i64 + (*r).r_addend) as u64;
                                if !elf_write_user_u64(space as *VmmSpace, target_va, patched) {
                                    (*out_info).last_error = ELF_ERR_SEG_BOUNDS;
                                    return false;
                                }
                                (*out_info).relocs_applied += 1;
                            } else {
                                (*out_info).last_error = ELF_ERR_OVERFLOW;
                                return false;
                            }
                        }
                        rp += rela_ent;
                    }
                }
            }
        }

        // Map 1 non-executable Ring-3 user stack page (RW-NX)
        let stk_phys = pmm_alloc_page(pmm);
        if stk_phys == 0 {
            (*out_info).last_error = ELF_ERR_NOMEM;
            return false;
        }
        if !vmm_map_page(space, pmm, 0x00007FFFFFFFD000, stk_phys, PTE_USER | PTE_WRITABLE | PTE_NX) {
            pmm_free_page(pmm, stk_phys);
            (*out_info).last_error = ELF_ERR_NOMEM;
            return false;
        }
        (*out_info).pages_mapped += 1;
    }
    return true;
}

pub const AT_NULL: u64   = 0;
pub const AT_PHDR: u64   = 3;
pub const AT_PHNUM: u64  = 5;
pub const AT_PAGESZ: u64 = 6;
pub const AT_ENTRY: u64  = 9;
pub const AT_RANDOM: u64 = 25;

pub func elf64_build_startup_stack(
    stack_page_host_va: u64,
    stack_page_user_va: u64,
    arg0: str,
    arg1: str,
    env0: str,
    entry_rip: u64
) -> u64 {
    if stack_page_host_va == 0 || stack_page_user_va == 0 { return 0; }
    unsafe {
        var z: u64 = 0;
        while z < 4096 {
            volatile_write64((stack_page_host_va + z) as *u8, 0);
            z += 8;
        }
        var str_off: u64 = 3584;
        var ptr_arg0: u64 = 0;
        var ptr_arg1: u64 = 0;
        var ptr_env0: u64 = 0;
        var argc: u64 = 0;

        if (arg0 as *u8) != null && volatile_read8(arg0 as *u8) != 0 {
            ptr_arg0 = stack_page_user_va + str_off;
            let s = arg0 as *u8;
            var k: u64 = 0;
            while str_off < 4080 {
                let c = volatile_read8((s as u64 + k) as *u8);
                volatile_write8((stack_page_host_va + str_off) as *u8, c);
                str_off += 1;
                k += 1;
                if c == 0 { break; }
            }
            argc += 1;
        }
        if (arg1 as *u8) != null && volatile_read8(arg1 as *u8) != 0 {
            ptr_arg1 = stack_page_user_va + str_off;
            let s = arg1 as *u8;
            var k: u64 = 0;
            while str_off < 4080 {
                let c = volatile_read8((s as u64 + k) as *u8);
                volatile_write8((stack_page_host_va + str_off) as *u8, c);
                str_off += 1;
                k += 1;
                if c == 0 { break; }
            }
            argc += 1;
        }
        if (env0 as *u8) != null && volatile_read8(env0 as *u8) != 0 {
            ptr_env0 = stack_page_user_va + str_off;
            let s = env0 as *u8;
            var k: u64 = 0;
            while str_off < 4080 {
                let c = volatile_read8((s as u64 + k) as *u8);
                volatile_write8((stack_page_host_va + str_off) as *u8, c);
                str_off += 1;
                k += 1;
                if c == 0 { break; }
            }
        }

        var sp_off: u64 = 3328;
        var pos = sp_off;
        volatile_write64((stack_page_host_va + pos) as *u8, argc); pos += 8;
        if ptr_arg0 != 0 { volatile_write64((stack_page_host_va + pos) as *u8, ptr_arg0); pos += 8; }
        if ptr_arg1 != 0 { volatile_write64((stack_page_host_va + pos) as *u8, ptr_arg1); pos += 8; }
        volatile_write64((stack_page_host_va + pos) as *u8, 0); pos += 8;
        if ptr_env0 != 0 { volatile_write64((stack_page_host_va + pos) as *u8, ptr_env0); pos += 8; }
        volatile_write64((stack_page_host_va + pos) as *u8, 0); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, AT_PAGESZ); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, 4096); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, AT_ENTRY); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, entry_rip); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, AT_NULL); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, 0);

        return stack_page_user_va + sp_off;
    }
}
