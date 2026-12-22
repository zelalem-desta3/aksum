// AKSUM OS 0.6 Verification Suite — UEFI/OVMF NVMe 64-bit BAR & DMA checks,
// Kernel Heap Overflow/Integrity, VMA Overflow, Malformed ELF64 (ehsize, overlap, guard),
// TCP RST window & in-order sequence validation, and RTC Unix Epoch accuracy.

import "../src/drivers/pci.ak";
import "../src/drivers/nvme.ak";
import "../src/drivers/rtc.ak";
import "../src/mm/pmm.ak";
import "../src/mm/vmm.ak";
import "../src/mm/heap.ak";
import "../src/mm/vm_adv.ak";
import "../src/sys/elf_loader.ak";
import "../src/net/tcp_live.ak";

func test_pci_and_nvme_uefi() -> i32 {
    unsafe {
        // 1. 32-bit BAR0 MUST ignore BAR1 (prevents MMIO corruption on 32-bit BAR controllers)
        let b32 = pci_decode_bar64(0xFEBD0000, 0xDEADBEEF);
        if b32 != 0x00000000FEBD0000 { return 1; }

        // 2. 64-bit BAR0 > 4 GiB (OVMF commonly assigns bar0=0x00000004, bar1=0x00000001)
        let b64_hi = pci_decode_bar64(0x00000004, 0x00000001);
        if b64_hi != 0x0000000100000000 { return 2; }

        // 3. 64-bit BAR0 with prefetchable bit (0x0C)
        let b64_pf = pci_decode_bar64(0xF000000C, 0x00000003);
        if b64_pf != 0x00000003F0000000 { return 3; }

        // 4. I/O space BAR (bit 0 == 1) MUST be rejected for NVMe MMIO
        if pci_decode_bar64(0x0000C001, 0) != 0 { return 4; }

        // 5. Reserved BAR type (bits 2:1 == 0x03) MUST be rejected
        if pci_decode_bar64(0xF0000006, 0) != 0 { return 5; }

        // 6. DMA alignment validation (must be non-zero & 4 KiB aligned)
        if nvme_validate_dma_pa(0) { return 6; }
        if nvme_validate_dma_pa(0x1008) { return 7; }
        if !nvme_validate_dma_pa(0x200000) { return 8; }

        // 7. NVMe PCI discovery beyond slot 16 (simulated secondary bus behind bridge)
        var devs_buf: [u8; 480] = [0; 480];
        let devs_ptr = (&raw mut devs_buf[0] as u64) as *mut PciDevice;
        let pd19 = ((devs_ptr as u64) + 19 * 20) as *mut PciDevice;
        (*pd19).bus = 1;
        (*pd19).dev = 0;
        (*pd19).fn_num = 0;
        (*pd19).vendor_id = 0x1B36;
        (*pd19).device_id = 0x0010;
        (*pd19).class_code = 0x01;
        (*pd19).subclass = 0x08;
        (*pd19).prog_if = 0x02;
        (*pd19).bar0 = 0x00000004;
        (*pd19).bar1 = 0x00000001;
        var idx: u64 = 0;
        if !nvme_find_controller_pci(devs_ptr as *PciDevice, 24, &raw mut idx) { return 9; }
        if idx != 19 { return 10; }

        // 8. Unaligned DMA MUST fail cleanly with NVME_STAGE_DMA_UNALIGNED (8)
        let ctrl = __ak_alloc(256) as *mut NvmeController;
        let ok = nvme_init(
            ctrl, devs_ptr as *PciDevice, 24, 0,
            0x10000, 0x10001, 0x11000, 0x11000,
            0x12000, 0x12000, 0x13000, 0x13000,
            0x14000, 0x14000
        );
        if ok || (*ctrl).pad1 != NVME_STAGE_DMA_UNALIGNED { return 11; }

        // 9. Missing controller reports NVME_STAGE_NODEV_OR_BAR (1)
        let ok2 = nvme_init(
            ctrl, devs_ptr as *PciDevice, 10, 0,
            0x10000, 0x10000, 0x11000, 0x11000,
            0x12000, 0x12000, 0x13000, 0x13000,
            0x14000, 0x14000
        );
        if ok2 || (*ctrl).pad1 != NVME_STAGE_NODEV_OR_BAR { return 12; }
    }
    return 0;
}

func test_heap_and_vma_hardening() -> i32 {
    unsafe {
        let arena = __ak_alloc(65536) as u64;
        var h: HeapState = HeapState {
            base: 0, total_size: 0, used_bytes: 0,
            alloc_count: 0, free_count: 0, double_free_hits: 0
        };
        if !kheap_init(&raw mut h, arena, 65536) { return 20; }
        if !kheap_verify_integrity(&raw h) { return 21; }

        // Wraparound / overflow allocations MUST return 0
        if kmalloc(&raw mut h, 0xFFFFFFFFFFFFFFF8, 16) != 0 { return 22; }
        if kmalloc(&raw mut h, 0xFFFFFFFFFFFFFFFF, 16) != 0 { return 23; }
        if kmalloc(&raw mut h, 128, 0xFFFFFFFFFFFFFFFF) != 0 { return 24; }

        // Normal alloc + double-free + integrity check
        let p1 = kmalloc(&raw mut h, 100, 16);
        let p2 = kmalloc(&raw mut h, 256, 32);
        if p1 == 0 || p2 == 0 || (p2 % 32) != 0 { return 25; }
        if !kheap_verify_integrity(&raw h) { return 26; }
        if !kfree(&raw mut h, p1) { return 27; }
        if kfree(&raw mut h, p1) { return 28; } // double free MUST fail
        if h.double_free_hits != 1 { return 29; }
        if !kheap_verify_integrity(&raw h) { return 30; }

        // Corrupt magic header -> integrity verifier MUST detect it
        let hdr = (p2 - HEAP_HDR_SIZE) as *mut HeapBlock;
        let saved_magic = (*hdr).magic;
        (*hdr).magic = 0xBAD0BAD0BAD0BAD0;
        if kheap_verify_integrity(&raw h) { return 31; }
        (*hdr).magic = saved_magic;
        if !kheap_verify_integrity(&raw h) { return 32; }

        // VMA wraparound overflow rejection
        let vm = __ak_alloc(4096) as *mut VmAddressSpace;
        vm_as_init(vm, 1024 * 1024);
        if vm_add_vma(vm, 0xFFFFFFFFFFFFF000, 0x4000, PROT_READ, VMA_KIND_ANON, 0, 0, 0, 0) {
            return 33;
        }
        if vm_add_vma(vm, 0x0000000000500000, 0xFFFFFFFFFFFFFF00, PROT_READ, VMA_KIND_ANON, 0, 0, 0, 0) {
            return 34;
        }
        if !vm_add_vma(vm, 0x0000000000500000, 8192, PROT_READ | PROT_WRITE, VMA_KIND_ANON, 0, 0, 0, 0) {
            return 35;
        }
        // Overlapping VMA rejected
        if vm_add_vma(vm, 0x0000000000501000, 4096, PROT_READ, VMA_KIND_ANON, 0, 0, 0, 0) {
            return 36;
        }
        // W^X rejected
        if vm_add_vma(vm, 0x0000000000600000, 4096, PROT_WRITE | PROT_EXEC, VMA_KIND_ANON, 0, 0, 0, 0) {
            return 37;
        }
    }
    return 0;
}

func test_elf_loader_hardening() -> i32 {
    unsafe {
        let img = __ak_alloc(256) as u64;
        var z: u64 = 0;
        while z < 256 { volatile_write8((img + z) as *u8, 0); z += 1; }
        volatile_write8((img + 0) as *u8, 0x7F);
        volatile_write8((img + 1) as *u8, 69);
        volatile_write8((img + 2) as *u8, 76);
        volatile_write8((img + 3) as *u8, 70);
        volatile_write8((img + 4) as *u8, 2);
        volatile_write8((img + 5) as *u8, 1);
        volatile_write8((img + 6) as *u8, 1);
        let hdr = img as *mut Elf64Header;
        (*hdr).e_type = ELF_ET_EXEC;
        (*hdr).e_machine = ELF_EM_X86_64;
        (*hdr).e_version = 1;
        (*hdr).e_entry = 0x00400000;
        (*hdr).e_phoff = 64;
        (*hdr).e_ehsize = 32; // Invalid (< 64)
        (*hdr).e_phentsize = 56;
        (*hdr).e_phnum = 2;

        let ph0 = (img + 64) as *mut Elf64Phdr;
        (*ph0).p_type = ELF_PT_LOAD; (*ph0).p_flags = ELF_PF_R | ELF_PF_X;
        (*ph0).p_offset = 192; (*ph0).p_vaddr = 0x00400000; (*ph0).p_filesz = 16; (*ph0).p_memsz = 4096;
        let ph1 = (img + 120) as *mut Elf64Phdr;
        (*ph1).p_type = ELF_PT_LOAD; (*ph1).p_flags = ELF_PF_R | ELF_PF_W;
        (*ph1).p_offset = 208; (*ph1).p_vaddr = 0x00402000; (*ph1).p_filesz = 16; (*ph1).p_memsz = 4096;

        // 1. Bad e_ehsize rejected
        if elf64_validate_user_ex(img as *u8, 256, 0x00400000) != ELF_ERR_PHDR_BOUNDS {
            return 40;
        }
        (*hdr).e_ehsize = 64;

        // 2. Valid non-overlapping W^X image accepted
        if elf64_validate_user_ex(img as *u8, 256, 0x00400000) != ELF_ERR_OK {
            return 41;
        }

        // 3. Overlapping PT_LOAD segments rejected
        (*ph1).p_vaddr = 0x00400800; // Overlaps page 0x00400000..0x00401000
        if elf64_validate_user_ex(img as *u8, 256, 0x00400000) != ELF_ERR_SEG_BOUNDS {
            return 42;
        }

        // 4. PT_LOAD overlapping user stack/guard page rejected
        (*ph1).p_vaddr = 0x00007FFFFFFFC000;
        if elf64_validate_user_ex(img as *u8, 256, 0x00400000) != ELF_ERR_SEG_BOUNDS {
            return 43;
        }
    }
    return 0;
}

func test_tcp_and_rtc() -> i32 {
    // 1. TCP RST window validation (rejects blind off-window RST)
    if !tcp_validate_rst_seq(1000, 2048, 1000) { return 50; }
    if !tcp_validate_rst_seq(1000, 2048, 1500) { return 51; }
    if tcp_validate_rst_seq(1000, 2048, 50000) { return 52; }
    if tcp_validate_rst_seq(1000, 2048, 999) { return 53; }

    // 2. Strict in-order payload sequence validation (rejects replay/spoof)
    if !tcp_validate_payload_seq(5000, 5000) { return 54; }
    if tcp_validate_payload_seq(5000, 4999) { return 55; }
    if tcp_validate_payload_seq(5000, 5001) { return 56; }

    // 3. RTC Unix epoch accuracy (2026-12-22T00:00:00Z == 1797897600)
    var dt: RtcDateTime = RtcDateTime {
        year: 2026, month: 12, day: 22, hour: 0, minute: 0, second: 0, pad: 0
    };
    let ep = rtc_to_unix_sec(&raw dt);
    if ep != 1797897600 { return 57; }
    var dt1970: RtcDateTime = RtcDateTime {
        year: 1970, month: 1, day: 1, hour: 0, minute: 0, second: 0, pad: 0
    };
    if rtc_to_unix_sec(&raw dt1970) != 0 { return 58; }
    return 0;
}

func main() -> i32 {
    let r1 = test_pci_and_nvme_uefi();
    if r1 != 0 { return r1; }
    let r2 = test_heap_and_vma_hardening();
    if r2 != 0 { return r2; }
    let r3 = test_elf_loader_hardening();
    if r3 != 0 { return r3; }
    let r4 = test_tcp_and_rtc();
    if r4 != 0 { return r4; }
    return 0;
}
