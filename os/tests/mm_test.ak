// Host-executed unit tests for OS PMM, VMM (4-level paging), and Kernel Heap

import "../src/boot/limine.ak";
import "../src/mm/pmm.ak";
import "../src/mm/vmm.ak";
import "../src/mm/heap.ak";

func test_pmm() -> i32 {
    unsafe {
        var pmm: PmmState = PmmState {
            bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0,
            used_pages: 0, highest_addr: 0, next_hint: 0
        };
        let bm_addr = __ak_alloc(1024) as u64;
        if !pmm_init(&raw mut pmm, bm_addr, 1024, 262144) { return 1; }
        pmm_mark_free_range(&raw mut pmm, 0, 262144);
        if !pmm_is_used(&raw pmm, 0) { return 2; }
        if pmm_free_pages(&raw pmm) != 63 { return 3; }

        let p1 = pmm_alloc_page(&raw mut pmm);
        let p2 = pmm_alloc_page(&raw mut pmm);
        if p1 == 0 || p2 == 0 || p1 == p2 { return 4; }
        if (p1 & 4095) != 0 || (p2 & 4095) != 0 { return 5; }
        if pmm_free_pages(&raw pmm) != 61 { return 6; }

        let c4 = pmm_alloc_contiguous(&raw mut pmm, 4);
        if c4 == 0 || pmm_free_pages(&raw pmm) != 57 { return 7; }

        if !pmm_free_page(&raw mut pmm, p1) { return 8; }
        if pmm_free_page(&raw mut pmm, p1) { return 9; }
        if pmm_free_pages(&raw pmm) != 58 { return 10; }

        var count: u64 = 0;
        while pmm_alloc_page(&raw mut pmm) != 0 {
            count += 1;
        }
        if count != 58 { return 11; }
        if pmm_free_pages(&raw pmm) != 0 { return 12; }
    }
    return 0;
}

func test_vmm() -> i32 {
    unsafe {
        var pmm: PmmState = PmmState {
            bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0,
            used_pages: 0, highest_addr: 0, next_hint: 0
        };
        let bm_addr = __ak_alloc(1024) as u64;
        if !pmm_init(&raw mut pmm, bm_addr, 1024, 262144) { return 20; }
        pmm_mark_free_range(&raw mut pmm, 4096, 262144 - 4096);

        let ram_base = __ak_alloc(262144) as u64;
        var vmm: VmmSpace = VmmSpace {
            pml4_phys: 0, hhdm_offset: 0, phys_bias: 0, table_allocs: 0, mapped_pages: 0
        };
        if !vmm_init(&raw mut vmm, &raw mut pmm, 0, ram_base) { return 21; }

        let va1: u64 = 0x0000000000401000;
        let phys1 = pmm_alloc_page(&raw mut pmm);
        if phys1 == 0 { return 22; }
        if !vmm_map_page(&raw mut vmm, &raw mut pmm, va1, phys1, PTE_USER | PTE_WRITABLE) { return 23; }

        let resolved1 = vmm_virt_to_phys(&raw vmm, va1 + 0x123);
        if resolved1 != phys1 + 0x123 { return 24; }

        let pte1 = vmm_get_pte(&raw vmm, va1);
        if (pte1 & (PTE_PRESENT | PTE_USER | PTE_WRITABLE)) != (PTE_PRESENT | PTE_USER | PTE_WRITABLE) { return 25; }

        let va2: u64 = 0xffffffff80005000;
        let phys2 = pmm_alloc_page(&raw mut pmm);
        if !vmm_map_page(&raw mut vmm, &raw mut pmm, va2, phys2, PTE_NX) { return 26; }
        if vmm_virt_to_phys(&raw vmm, va2) != phys2 { return 27; }
        if (vmm_get_pte(&raw vmm, va2) & PTE_NX) == 0 { return 28; }

        if !vmm_unmap_page(&raw mut vmm, va1) { return 29; }
        if vmm_virt_to_phys(&raw vmm, va1) != 0 { return 30; }
        if vmm_virt_to_phys(&raw vmm, va2) != phys2 { return 31; }
    }
    return 0;
}

func test_heap() -> i32 {
    unsafe {
        var h: HeapState = HeapState {
            base: 0, total_size: 0, used_bytes: 0, alloc_count: 0, free_count: 0, double_free_hits: 0
        };
        let arena = __ak_alloc(8192) as u64;
        if !kheap_init(&raw mut h, arena, 8192) { return 40; }

        let a = kmalloc(&raw mut h, 100, 16);
        let b = kmalloc(&raw mut h, 256, 256);
        let c = kcalloc(&raw mut h, 16, 8);
        if a == 0 || b == 0 || c == 0 { return 41; }
        if (b & 255) != 0 { return 42; }
        if volatile_read64(c as *u8) != 0 { return 43; }

        if !kfree(&raw mut h, b) { return 44; }
        if kfree(&raw mut h, b) { return 45; }
        if h.double_free_hits != 1 { return 46; }
        if !kfree(&raw mut h, a) { return 47; }
        if !kfree(&raw mut h, c) { return 48; }
        if h.used_bytes != 0 { return 49; }

        let big = kmalloc(&raw mut h, 7000, 16);
        if big == 0 { return 50; }
        if kmalloc(&raw mut h, 4000, 16) != 0 { return 51; }
        if !kfree(&raw mut h, big) { return 52; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_pmm();
    if r1 != 0 { return r1; }
    let r2 = test_vmm();
    if r2 != 0 { return r2; }
    let r3 = test_heap();
    if r3 != 0 { return r3; }
    return 0;
}
