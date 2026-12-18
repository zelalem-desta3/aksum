// WP1, WP3, WP6, WP8 Verification: SMP/LAPIC/IOAPIC/Timers/Crash, CoW/Guard/W^X/Shm, ACPI/RTC/ATA, Crypto/DAC/Caps

import "../src/drivers/serial.ak";
import "../src/drivers/acpi.ak";
import "../src/drivers/rtc.ak";
import "../src/drivers/ata.ak";
import "../src/arch/x86_64/smp.ak";
import "../src/mm/pmm.ak";
import "../src/mm/vmm.ak";
import "../src/mm/vm_adv.ak";
import "../src/sys/security.ak";

func test_wp1_smp_timers_crash() -> i32 {
    unsafe {
        let smp = __ak_alloc(4096) as *mut SmpState;
        let lapic_mmio = __ak_alloc(4096) as u64;
        let ioapic_mmio = __ak_alloc(256) as u64;
        smp_init(smp, lapic_mmio, ioapic_mmio, 0);
        if (*smp).online_count != 1 { return 101; }

        let ap1 = smp_register_ap(smp, 1);
        if ap1 != 1 { return 102; }
        if !smp_bring_ap_online(smp, 1, 0xFFFF800000200000, 0xFFFF800000201000, 0, 0) { return 103; }
        if (*smp).online_count != 2 { return 104; }

        // TLB shootdown begin -> ack -> complete
        let seq = smp_tlb_shootdown_begin(smp, 0x1000, 0x400000);
        if seq == 0 { return 105; }
        if smp_tlb_shootdown_complete(smp as *SmpState) { return 106; }
        if !smp_tlb_shootdown_ack(smp, 1) { return 107; }
        if !smp_tlb_shootdown_complete(smp as *SmpState) { return 108; }

        // Timers, softirqs, and kernel event queue
        let kt = __ak_alloc(4096) as *mut KernelTimeAndEvents;
        ktime_init(kt, 1, 2400000, 0);
        let tid = ktimer_schedule(kt, 5000, 5000, 0xAA);
        if tid == 0 { return 109; }
        if ktime_advance_ns(kt, 3000) != 0 { return 110; }
        if ktime_advance_ns(kt, 3000) != 1 { return 111; }
        if !ktimer_cancel(kt, tid) { return 112; }

        if softirq_run(kt) != 1 { return 113; }
        softirq_raise(kt, 2);
        if softirq_run(kt) != 1 { return 113; }
        if !kevent_push(kt, 7, 1, 0x111, 0x222) { return 114; }
        var ev: KernelEvent = KernelEvent { kind: 0, src_cpu: 0, arg0: 0, arg1: 0, timestamp_ns: 0 };
        if !kevent_pop(kt, &raw mut ev) { return 115; }
        if ev.kind != 1 { return 116; }
        if !kevent_pop(kt, &raw mut ev) { return 115; }
        if ev.kind != 7 || ev.arg0 != 0x111 || ev.arg1 != 0x222 { return 116; }

        let cr = __ak_alloc(512) as *mut CrashReport;
        crash_record(cr, 0, 14, 2, 0xffffffff80001234, 0xffffffff80010000, 0, 0x404040, 0x1000, "PF");
        if (*cr).active != 1 || (*cr).vector != 14 || (*cr).cr2 != 0x404040 { return 117; }
    }
    return 0;
}

func test_wp3_vm_cow_guard_wx_shm() -> i32 {
    unsafe {
        let ram = __ak_alloc(262144) as u64;
        let bm = __ak_alloc(1024) as u64;
        var pmm: PmmState = PmmState {
            bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0, used_pages: 0, highest_addr: 0, next_hint: 0
        };
        pmm_init(&raw mut pmm, bm, 1024, 262144);
        pmm_mark_free_range(&raw mut pmm, 4096, 262144 - 4096);

        var parent_vmm: VmmSpace = VmmSpace { pml4_phys: 0, hhdm_offset: 0, phys_bias: 0, table_allocs: 0, mapped_pages: 0 };
        var child_vmm: VmmSpace = VmmSpace { pml4_phys: 0, hhdm_offset: 0, phys_bias: 0, table_allocs: 0, mapped_pages: 0 };
        if !vmm_init(&raw mut parent_vmm, &raw mut pmm, 0, ram) { return 201; }
        if !vmm_init(&raw mut child_vmm, &raw mut pmm, 0, ram) { return 202; }

        let rt = __ak_alloc(16384) as *mut PageRefTable;
        page_refs_init(rt);
        let pas = __ak_alloc(2048) as *mut VmAddressSpace;
        let cas = __ak_alloc(2048) as *mut VmAddressSpace;
        vm_as_init(pas, 1024 * 1024);
        vm_as_init(cas, 1024 * 1024);

        // Strict W^X rejection: PROT_WRITE | PROT_EXEC must fail!
        if vm_add_vma(pas, 0x500000, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, VMA_KIND_ANON, MAP_PRIVATE | MAP_ANON, 0, 0, 0) {
            return 203;
        }
        // Anonymous RW VMA + Guard VMA
        if !vm_add_vma(pas, 0x600000, 4096, PROT_READ | PROT_WRITE, VMA_KIND_ANON, MAP_PRIVATE | MAP_ANON, 0, 0, 0) {
            return 204;
        }
        if !vm_add_vma(pas, 0x5FF000, 4096, 0, VMA_KIND_GUARD, MAP_PRIVATE, 0, 0, 0) {
            return 205;
        }
        // Demand fault populates page at 0x600000
        if vm_handle_page_fault(pas, &raw mut parent_vmm, &raw mut pmm, rt, 0x600000, true, false) != 0 {
            return 206;
        }
        let p_phys0 = vmm_virt_to_phys(&raw parent_vmm, 0x600000);
        if p_phys0 == 0 || page_ref_get(rt as *PageRefTable, p_phys0) != 1 { return 207; }
        volatile_write32((ram + p_phys0) as *u8, 0xCAFEBABE);

        // Guard page access must trigger SIGSEGV (-1)
        if vm_handle_page_fault(pas, &raw mut parent_vmm, &raw mut pmm, rt, 0x5FF100, false, false) != -1 {
            return 208;
        }

        // CoW fork clone shares physical page with refcount 2 + PTE_COW
        if !vm_fork_clone_cow(pas, &raw mut parent_vmm, cas, &raw mut child_vmm, &raw mut pmm, rt) {
            return 209;
        }
        if page_ref_get(rt as *PageRefTable, p_phys0) != 2 { return 210; }
        // Child write triggers CoW copy to distinct physical frame preserving 0xCAFEBABE
        if vm_handle_page_fault(cas, &raw mut child_vmm, &raw mut pmm, rt, 0x600000, true, false) != 0 {
            return 211;
        }
        let c_phys = vmm_virt_to_phys(&raw child_vmm, 0x600000);
        if c_phys == 0 || c_phys == p_phys0 { return 212; }
        if volatile_read32((ram + c_phys) as *u8) != 0xCAFEBABE { return 213; }
        if page_ref_get(rt as *PageRefTable, p_phys0) != 1 || page_ref_get(rt as *PageRefTable, c_phys) != 1 {
            return 214;
        }

        // Shared memory table test
        let shmt = __ak_alloc(4096) as *mut ShmTable;
        shm_table_init(shmt);
        let sid = shm_create_or_get(shmt, &raw mut pmm, rt, 0x7777, 1);
        if sid <= 0 { return 215; }
        if !shm_attach(shmt, pas, &raw mut parent_vmm, &raw mut pmm, sid as u32, 0x700000, PROT_READ | PROT_WRITE) {
            return 216;
        }
        if !vm_munmap(pas, &raw mut parent_vmm, &raw mut pmm, rt, 0x600000) { return 217; }
    }
    return 0;
}

func test_wp6_acpi_rtc_ata() -> i32 {
    unsafe {
        // Synthetic RSDP v1 + valid checksum
        let rsdp = __ak_alloc(36) as u64;
        // "RSD PTR "
        volatile_write8(rsdp as *u8, 82); volatile_write8((rsdp + 1) as *u8, 83);
        volatile_write8((rsdp + 2) as *u8, 68); volatile_write8((rsdp + 3) as *u8, 32);
        volatile_write8((rsdp + 4) as *u8, 80); volatile_write8((rsdp + 5) as *u8, 84);
        volatile_write8((rsdp + 6) as *u8, 82); volatile_write8((rsdp + 7) as *u8, 32);
        volatile_write32((rsdp + 16) as *u8, 0x100000);
        var sum: u32 = 0;
        var k: u64 = 0;
        while k < 20 { sum += volatile_read8((rsdp + k) as *u8) as u32; k += 1; }
        volatile_write8((rsdp + 8) as *u8, ((256 - (sum & 0xFF)) & 0xFF) as u8);

        let acpi = __ak_alloc(2048) as *mut AcpiInfo;
        acpi_init_info(acpi);
        if !acpi_parse_rsdp(rsdp as *u8, acpi) { return 301; }
        if (*acpi).rsdt_phys != 0x100000 { return 302; }

        // RTC BCD + Epoch conversion (2026-01-01 00:00:00)
        if bcd_to_bin(0x26) != 26 { return 303; }
        var dt: RtcDateTime = RtcDateTime { year: 2026, month: 1, day: 1, hour: 0, minute: 0, second: 0, pad: 0 };
        if rtc_to_unix_sec(&raw dt) != 1767225600 { return 304; }

        // ATA IDENTIFY 256-word buffer parse
        let id_words = __ak_alloc(512) as u64;
        volatile_write16(id_words as *u8, 0x0040);
        volatile_write16((id_words + 60 * 2) as *u8, 0x0000);
        volatile_write16((id_words + 61 * 2) as *u8, 0x0010); // 0x00100000 = 1,048,576 sectors
        volatile_write16((id_words + 54) as *u8, 0x414B);     // model bytes
        var ata: AtaDriveInfo = AtaDriveInfo { present: 0, io_base: 0, ctrl_base: 0, slave: 0, lba48: 0, pad: 0, sectors: 0, model: [0; 44] };
        if !ata_parse_identify(id_words as *u16, &raw mut ata) { return 305; }
        if ata.present != 1 || ata.sectors != 0x00100000 { return 306; }
    }
    return 0;
}

func test_wp8_crypto_and_security() -> i32 {
    unsafe {
        // 1. NIST FIPS 180-4 SHA-256("abc") = ba7816bf 8f01cfea 414140de 5dae2223 b00361a3 96177a9c b410ff61 f20015ad
        let digest = __ak_alloc(32) as u64;
        sha256_compute("abc" as *u8, 3, digest as *mut u8);
        if volatile_read8(digest as *u8) != 0xBA || volatile_read8((digest + 1) as *u8) != 0x78 || volatile_read8((digest + 2) as *u8) != 0x16 || volatile_read8((digest + 3) as *u8) != 0xBF { return 401; }
        if volatile_read8((digest + 28) as *u8) != 0xF2 || volatile_read8((digest + 29) as *u8) != 0x00 || volatile_read8((digest + 30) as *u8) != 0x15 || volatile_read8((digest + 31) as *u8) != 0xAD { return 402; }

        // 2. RFC 2104 HMAC-SHA256 determinism
        let mac1 = __ak_alloc(32) as u64;
        let mac2 = __ak_alloc(32) as u64;
        hmac_sha256("secret-key" as *u8, 10, "payload" as *u8, 7, mac1 as *mut u8);
        hmac_sha256("secret-key" as *u8, 10, "payload" as *u8, 7, mac2 as *mut u8);
        var i: u64 = 0;
        var nonzero: u8 = 0;
        while i < 32 {
            let b1 = volatile_read8((mac1 + i) as *u8);
            let b2 = volatile_read8((mac2 + i) as *u8);
            if b1 != b2 { return 403; }
            nonzero = nonzero | b1;
            i += 1;
        }
        if nonzero == 0 { return 404; }

        // 3. Ed25519 Curve25519 Edwards point check: valid basepoint y=4/5 vs invalid off-curve point
        let base_y = __ak_alloc(32) as u64;
        i = 0;
        while i < 32 { volatile_write8((base_y + i) as *u8, 0x66); i += 1; }
        volatile_write8(base_y as *u8, 0x58);
        if !ed25519_point_on_curve(base_y as *u8) { return 405; }
        let bad_y = __ak_alloc(32) as u64;
        i = 0;
        while i < 32 { volatile_write8((bad_y + i) as *u8, 0); i += 1; }
        volatile_write8(bad_y as *u8, 2); // y = 2 -> x^2 = (4-1)/(4*d + 1) is non-square on Curve25519!
        if ed25519_point_on_curve(bad_y as *u8) { return 406; }

        // 4. CSPRNG, DAC & Capabilities enforcement + Audit ring
        let sec = __ak_alloc(2048) as *mut SecurityFramework;
        security_init(sec, 0x123456789ABCDEF0);
        let rnd1 = __ak_alloc(32) as u64;
        let rnd2 = __ak_alloc(32) as u64;
        if !csprng_bytes(sec, rnd1 as *mut u8, 32) { return 407; }
        if !csprng_bytes(sec, rnd2 as *mut u8, 32) { return 408; }
        var same = true;
        i = 0;
        while i < 32 {
            if volatile_read8((rnd1 + i) as *u8) != volatile_read8((rnd2 + i) as *u8) { same = false; }
            i += 1;
        }
        if same { return 409; }

        // Unprivileged uid=1000 trying write on root-owned 0644 file MUST fail
        if sec_check_dac(sec, 42, 1000, 1000, 0, 0, 0, 0x1A4, 2) { return 410; }
        // Root (uid=0) or CAP_DAC_OVERRIDE succeeds
        if !sec_check_dac(sec, 42, 1000, 1000, CAP_DAC_OVERRIDE, 0, 0, 0x1A4, 2) { return 411; }
        if sec_has_cap(1000, 0, CAP_SYS_ADMIN) { return 412; }
        if !sec_verify_signed_artifact(sec, "abc" as *u8, 3, digest as *u8, base_y as *u8, null, null) { return 413; }
        // Tampered digest fails verification and increments audit denied_count
        volatile_write8(digest as *u8, volatile_read8(digest as *u8) ^ 0xFF);
        if sec_verify_signed_artifact(sec, "abc" as *u8, 3, digest as *u8, base_y as *u8, null, null) { return 414; }
        if (*sec).denied_count < 2 { return 415; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_wp1_smp_timers_crash();
    if r1 != 0 { return r1; }
    let r2 = test_wp3_vm_cow_guard_wx_shm();
    if r2 != 0 { return r2; }
    let r3 = test_wp6_acpi_rtc_ata();
    if r3 != 0 { return r3; }
    let r4 = test_wp8_crypto_and_security();
    if r4 != 0 { return r4; }
    return 0;
}
