// Userland ELF64 Loader & W^X VMM Segment Mapper

import "../mm/pmm.ak";
import "../mm/vmm.ak";
import "./syscall.ak";

pub const ELF_PT_LOAD: u32 = 1;
pub const ELF_PF_X: u32    = 1;
pub const ELF_PF_W: u32    = 2;
pub const ELF_PF_R: u32    = 4;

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

@repr(C)
pub struct LoadedElfInfo {
    pub entry_rip: u64,
    pub user_stack_top: u64,
    pub segments_mapped: u64,
    pub pages_mapped: u64,
}

pub func elf64_validate_user(img: *u8, img_len: u64) -> bool {
    if img == null || img_len < 64 { return false; }
    let hdr = img as *Elf64Header;
    unsafe {
        if (*hdr).magic0 != 0x7F || (*hdr).magic1 != 69 || (*hdr).magic2 != 76 || (*hdr).magic3 != 70 {
            return false;
        }
        if (*hdr).elf_class != 2 || (*hdr).endian != 1 { return false; }
        if (*hdr).e_type != 2 || (*hdr).e_machine != 62 { return false; } // ET_EXEC, EM_X86_64
        if !validate_user_ptr((*hdr).e_entry, 1) { return false; }
        if (*hdr).e_phnum == 0 || (*hdr).e_phentsize < 56 { return false; }
        let phnum = (*hdr).e_phnum as u64;
        let phent = (*hdr).e_phentsize as u64;
        if phnum > img_len / phent { return false; }
        let ph_bytes = phnum * phent;
        if (*hdr).e_phoff > img_len || ph_bytes > img_len - (*hdr).e_phoff { return false; }
    }
    return true;
}

pub func elf64_load_user_vmm(
    img: *u8,
    img_len: u64,
    space: *mut VmmSpace,
    pmm: *mut PmmState,
    out_info: *mut LoadedElfInfo
) -> bool {
    if !elf64_validate_user(img, img_len) || space == null || pmm == null || out_info == null {
        return false;
    }
    let hdr = img as *Elf64Header;
    unsafe {
        (*out_info).entry_rip = (*hdr).e_entry;
        (*out_info).segments_mapped = 0;
        (*out_info).pages_mapped = 0;
        (*out_info).user_stack_top = 0x00007FFFFFFFE000;

        var i: u64 = 0;
        while i < ((*hdr).e_phnum as u64) {
            let ph_addr = (img as u64) + (*hdr).e_phoff + i * ((*hdr).e_phentsize as u64);
            let ph = ph_addr as *Elf64Phdr;
            if (*ph).p_type == ELF_PT_LOAD && (*ph).p_memsz > 0 {
                if !validate_user_ptr((*ph).p_vaddr, (*ph).p_memsz) { return false; }
                if (*ph).p_filesz > (*ph).p_memsz { return false; }
                if (*ph).p_offset > img_len || (*ph).p_filesz > img_len - (*ph).p_offset {
                    return false;
                }
                // Enforce W^X: reject segments marked both writable and executable
                if ((*ph).p_flags & (ELF_PF_W | ELF_PF_X)) == (ELF_PF_W | ELF_PF_X) {
                    return false;
                }
                var flags = PTE_USER;
                if ((*ph).p_flags & ELF_PF_W) != 0 { flags = flags | PTE_WRITABLE; }
                if ((*ph).p_flags & ELF_PF_X) == 0 { flags = flags | PTE_NX; }

                let v_start = align_down_4k((*ph).p_vaddr);
                let v_end = align_up_4k((*ph).p_vaddr + (*ph).p_memsz);
                var va = v_start;
                while va < v_end {
                    let phys = pmm_alloc_page(pmm);
                    if phys == 0 { return false; }
                    var bias = (*space).hhdm_offset;
                    if (*space).phys_bias != 0 { bias = (*space).phys_bias; }
                    let host_va = phys + bias;
                    var z: u64 = 0;
                    while z < 4096 {
                        volatile_write64((host_va + z) as *u8, 0);
                        z += 8;
                    }
                    // Copy overlapping file bytes into this page
                    var p_off: u64 = 0;
                    while p_off < 4096 {
                        let cur_va = va + p_off;
                        if cur_va >= (*ph).p_vaddr && cur_va < (*ph).p_vaddr + (*ph).p_filesz {
                            let foff = (*ph).p_offset + (cur_va - (*ph).p_vaddr);
                            let b = volatile_read8(((img as u64) + foff) as *u8);
                            volatile_write8((host_va + p_off) as *u8, b);
                        }
                        p_off += 1;
                    }
                    if !vmm_map_page(space, pmm, va, phys, flags) { return false; }
                    (*out_info).pages_mapped += 1;
                    va += 4096;
                }
                (*out_info).segments_mapped += 1;
            }
            i += 1;
        }

        // Map 1 non-executable Ring-3 user stack page
        let stk_phys = pmm_alloc_page(pmm);
        if stk_phys == 0 { return false; }
        if !vmm_map_page(space, pmm, 0x00007FFFFFFFD000, stk_phys, PTE_USER | PTE_WRITABLE | PTE_NX) {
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

// Build initial Ring-3 SysV ABI stack inside a 4KB host-mapped stack page:
// [argc, argv0..argvN-1, 0, envp0..envpM-1, 0, AT_PAGESZ, 4096, AT_ENTRY, entry, AT_NULL, 0, <string pool>]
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
        // Write string pool at top of stack page (offset 3584..4096)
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

        // Stack frame starts at offset 3328 (16-byte aligned)
        var sp_off: u64 = 3328;
        var pos = sp_off;
        volatile_write64((stack_page_host_va + pos) as *u8, argc); pos += 8;
        if ptr_arg0 != 0 { volatile_write64((stack_page_host_va + pos) as *u8, ptr_arg0); pos += 8; }
        if ptr_arg1 != 0 { volatile_write64((stack_page_host_va + pos) as *u8, ptr_arg1); pos += 8; }
        volatile_write64((stack_page_host_va + pos) as *u8, 0); pos += 8; // argv NULL
        if ptr_env0 != 0 { volatile_write64((stack_page_host_va + pos) as *u8, ptr_env0); pos += 8; }
        volatile_write64((stack_page_host_va + pos) as *u8, 0); pos += 8; // envp NULL
        // Auxv
        volatile_write64((stack_page_host_va + pos) as *u8, AT_PAGESZ); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, 4096); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, AT_ENTRY); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, entry_rip); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, AT_NULL); pos += 8;
        volatile_write64((stack_page_host_va + pos) as *u8, 0);

        return stack_page_user_va + sp_off;
    }
}

