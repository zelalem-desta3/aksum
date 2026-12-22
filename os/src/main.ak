// AKSUM NEXUS 0.3.0 — Higher-Half x86-64 Kernel Entry Point, 14-Stage Boot, & Interrupt/Syscall Dispatcher

import "./boot/limine.ak";
import "./arch/x86_64/asm_bridge.ak";
import "./arch/x86_64/cpu.ak";
import "./arch/x86_64/smp.ak";
import "./drivers/serial.ak";
import "./drivers/fb.ak";
import "./drivers/pci.ak";
import "./drivers/keyboard.ak";
import "./drivers/virtio.ak";
import "./drivers/acpi.ak";
import "./drivers/rtc.ak";
import "./drivers/ata.ak";
import "./drivers/devmgr.ak";
import "./mm/pmm.ak";
import "./mm/vmm.ak";
import "./mm/heap.ak";
import "./mm/vm_adv.ak";
import "./sched/sched.ak";
import "./sched/sync.ak";
import "./sched/proc.ak";
import "./fs/vfs.ak";
import "./fs/fat32.ak";
import "./fs/blk.ak";
import "./fs/vfs2.ak";
import "./net/netstack.ak";
import "./net/net_adv.ak";
import "./sys/syscall.ak";
import "./sys/ipc.ak";
import "./sys/elf_loader.ak";
import "./sys/security.ak";
import "./sys/services.ak";
import "./sys/pkgmgr.ak";
import "./sys/debug.ak";
import "./sys/studio_ide.ak";
import "./gui/desktop.ak";
import "./gui/wm_adv.ak";

@section(".limine_requests")
@no_mangle
var limine_base_revision: LimineBaseRevision = LimineBaseRevision {
    id0: 0xf9562b2d5c95a6c8,
    id1: 0x6a7b384944536bdc,
    revision: 2,
};

@section(".limine_requests")
@no_mangle
var limine_hhdm_req: LimineRequestHeader = LimineRequestHeader {
    id0: 0xc7b1dd30df4c8b88,
    id1: 0x0a82e883a194f07b,
    id2: 0x48dcf1cb8ad2b852,
    id3: 0x63984e959a98244b,
    revision: 0,
    response: 0,
};

@section(".limine_requests")
@no_mangle
var limine_memmap_req: LimineRequestHeader = LimineRequestHeader {
    id0: 0xc7b1dd30df4c8b88,
    id1: 0x0a82e883a194f07b,
    id2: 0x67cf3d9d378a806f,
    id3: 0xe304acdfc50c3c62,
    revision: 0,
    response: 0,
};

@section(".limine_requests")
@no_mangle
var limine_fb_req: LimineRequestHeader = LimineRequestHeader {
    id0: 0xc7b1dd30df4c8b88,
    id1: 0x0a82e883a194f07b,
    id2: 0x9d5827dcd881dd75,
    id3: 0xa3148604f6fab11b,
    revision: 0,
    response: 0,
};

@section(".limine_requests")
@no_mangle
var limine_kaddr_req: LimineRequestHeader = LimineRequestHeader {
    id0: 0xc7b1dd30df4c8b88,
    id1: 0x0a82e883a194f07b,
    id2: 0x71ba76863cc55f63,
    id3: 0xb2644a48c516a487,
    revision: 0,
    response: 0,
};

@section(".limine_requests")
@no_mangle
var limine_rsdp_req: LimineRequestHeader = LimineRequestHeader {
    id0: 0xc7b1dd30df4c8b88,
    id1: 0x0a82e883a194f07b,
    id2: 0xc5e77b6b397e7b43,
    id3: 0x27637845accdcf3c,
    revision: 0,
    response: 0,
};

// Static BSS state arenas (zero disk footprint in ELF, aligned for C ABI)
@align(16) @no_mangle var g_gdt_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_tss_raw: [u8; 128] = [0; 128];
@align(16) @no_mangle var g_gdtr_raw: [u8; 16] = [0; 16];
@align(16) @no_mangle var g_idtr_raw: [u8; 16] = [0; 16];
@align(16) @no_mangle var g_idt_raw: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_ring0_stack: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_ist1_stack: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_ist2_stack: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_pmm_bitmap: [u8; 32768] = [0; 32768];
@align(4096) @no_mangle var g_kheap_arena: [u8; 65536] = [0; 65536];
@align(4096) @no_mangle var g_ramdisk_arena: [u8; 32768] = [0; 32768];

@align(16) @no_mangle var g_pmm_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_vmm_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_heap_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_fb_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_sched_raw: [u8; 4096] = [0; 4096];
@align(16) @no_mangle var g_kbd_raw: [u8; 128] = [0; 128];
@align(16) @no_mangle var g_vfs_raw: [u8; 40960] = [0; 40960];
@align(16) @no_mangle var g_net_raw: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_sys_raw: [u8; 1024] = [0; 1024];
@align(16) @no_mangle var g_desktop_raw: [u8; 1024] = [0; 1024];
@align(16) @no_mangle var g_pci_raw: [u8; 512] = [0; 512];

// NEXUS 0.3.0 Subsystem Arenas
@align(16) @no_mangle var g_smp_raw: [u8; 4096] = [0; 4096];
@align(16) @no_mangle var g_ktime_raw: [u8; 4096] = [0; 4096];
@align(16) @no_mangle var g_crash_raw: [u8; 512] = [0; 512];
@align(16) @no_mangle var g_acpi_raw: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_devmgr_raw: [u8; 16384] = [0; 16384];
@align(16) @no_mangle var g_proc_raw: [u8; 32768] = [0; 32768];
@align(16) @no_mangle var g_blk_raw: [u8; 16384] = [0; 16384];
@align(16) @no_mangle var g_vfs2_raw: [u8; 163840] = [0; 163840];
@align(16) @no_mangle var g_net2_raw: [u8; 40960] = [0; 40960];
@align(16) @no_mangle var g_pipe_raw: [u8; 24576] = [0; 24576];
@align(16) @no_mangle var g_chan_raw: [u8; 1024] = [0; 1024];
@align(16) @no_mangle var g_sec_raw: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_svc_raw: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_pkg_raw: [u8; 4096] = [0; 4096];
@align(16) @no_mangle var g_dbg_raw: [u8; 4096] = [0; 4096];
@align(16) @no_mangle var g_wm_raw: [u8; 8192] = [0; 8192];

unsafe func nexus_syscall_dispatch(num: u64, a0: u64, a1: u64, a2: u64, a3: u64) -> i64 {
    let st = (&raw mut g_sys_raw as u64) as *mut SyscallState;
    let dbg = (&raw mut g_dbg_raw as u64) as *mut DebugState;
    let kt = (&raw mut g_ktime_raw as u64) as *mut KernelTimeAndEvents;
    let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
    let dm = (&raw mut g_devmgr_raw as u64) as *mut DeviceManager;
    let svc = (&raw mut g_svc_raw as u64) as *mut ServiceManager;
    let pkg = (&raw mut g_pkg_raw as u64) as *mut PkgManager;
    let sec = (&raw mut g_sec_raw as u64) as *mut SecurityFramework;
    let n2 = (&raw mut g_net2_raw as u64) as *mut Net2Stack;
    let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
    let fb = (&raw mut g_fb_raw as u64) as *mut Framebuffer;

    var res: i64 = SYSCALL_ERR_NOSYS;
    if num == SYS_EXIT {
        (*st).total_calls += 1;
        (*st).last_num = num;
        (*st).last_exit_code = a0 as i64;
        let cur = (*pt).current_idx;
        if cur < MAX_PROCS && (*pt).procs[cur].pid != 0 {
            proc_exit(pt, (*pt).procs[cur].pid, a0 as i32);
        }
        res = 0;
    } else if num == SYS_WRITE {
        if !validate_user_ptr(a1, a2) { res = SYSCALL_ERR_FAULT; }
        else if a0 == 1 || a0 == 2 {
            var wi: u64 = 0;
            while wi < a2 {
                let ch = volatile_read8((a1 + wi) as *u8);
                serial_putc(COM1_PORT, ch);
                fb_console_putc(fb, ch);
                wi += 1;
            }
            (*st).total_calls += 1;
            (*st).last_num = num;
            res = a2 as i64;
        } else {
            res = vfs_write(vfs, a0 as i32, a1 as *u8, a2);
        }
    } else if num == SYS_READ {
        if !validate_user_ptr(a1, a2) { res = SYSCALL_ERR_FAULT; }
        else { res = vfs_read(vfs, a0 as i32, a1 as *mut u8, a2); }
    } else if num == SYS_OPEN {
        if !validate_user_ptr(a0, 1) { res = SYSCALL_ERR_FAULT; }
        else { res = vfs_open_cstr(vfs, a0 as *u8, a1 as u32) as i64; }
    } else if num == SYS_CLOSE {
        if vfs_close(vfs, a0 as i32) { res = 0; } else { res = SYSCALL_ERR_INVAL; }
    } else if num == SYS_MMAP {
        let wx = (PROT_WRITE | PROT_EXEC) as u64;
        if a1 == 0 { res = SYSCALL_ERR_INVAL; }
        else if (a2 & wx) == wx { res = SYSCALL_ERR_PERM; }
        else if a0 != 0 && !validate_user_ptr(a0, a1) { res = SYSCALL_ERR_FAULT; }
        else if a0 != 0 { res = a0 as i64; }
        else { res = 0x0000000020000000; }
    } else if num == SYS_MPROTECT {
        let wx = (PROT_WRITE | PROT_EXEC) as u64;
        if !validate_user_ptr(a0, a1) { res = SYSCALL_ERR_FAULT; }
        else if (a2 & wx) == wx { res = SYSCALL_ERR_PERM; }
        else { res = 0; }
    } else if num == SYS_UNAME {
        if !validate_user_ptr(a0, 19) { res = SYSCALL_ERR_FAULT; }
        else {
            let uname_s = "AKSUM OS 0.2 x86_64" as *u8;
            var ui: u64 = 0;
            while ui < 19 {
                volatile_write8((a0 + ui) as *u8, volatile_read8((uname_s as u64 + ui) as *u8));
                ui += 1;
            }
            if a1 > 19 { volatile_write8((a0 + 19) as *u8, 0); }
            res = 19;
        }
    } else if num == SYS_GETPID {
        let cur = (*pt).current_idx;
        if cur < MAX_PROCS { res = (*pt).procs[cur].pid as i64; } else { res = 0; }
    } else if num == SYS_KILL {
        if proc_kill(pt, a0 as u32, a1 as u32) { res = 0; } else { res = SYSCALL_ERR_INVAL; }
    } else if num == SYS_CLOCK_GETTIME {
        res = (*kt).monotonic_ns as i64;
    } else if num == SYS_SVCCTL {
        res = svc_ctl(svc, a0, a1);
    } else if num == SYS_PKGCTL {
        res = pkg_ctl(pkg, a0, a1);
    } else if num == SYS_DEVINFO {
        res = (*dm).dev_count as i64;
    } else if num == SYS_SEC_AUDIT {
        res = ((*sec).audit_seq - 1) as i64;
    } else if num == SYS_SOCKET {
        res = net2_socket(n2, a0 as u32) as i64;
    } else if num == SYS_CONNECT {
        if net2_connect(n2, a0 as i32, a1 as u32, a2 as u16) { res = 0; } else { res = SYSCALL_ERR_INVAL; }
    } else if num == SYS_SEND {
        if !validate_user_ptr(a1, a2) { res = SYSCALL_ERR_FAULT; }
        else { res = net2_send(n2, a0 as i32, a1 as *u8, a2); }
    } else if num == SYS_RECV {
        if !validate_user_ptr(a1, a2) { res = SYSCALL_ERR_FAULT; }
        else { res = net2_recv(n2, a0 as i32, a1 as *mut u8, a2); }
    } else {
        res = syscall_dispatch(st, num, a0, a1, a2, a3);
    }
    debug_strace_record(dbg, 1, num as u32, a0, a1, res);
    return res;
}

@no_mangle
pub func isr_dispatch(frame_addr: u64) -> u64 {
    let f = frame_addr as *mut InterruptFrame;
    if f == null { return 0; }
    unsafe {
        let vec = (*f).vector;
        let dbg = (&raw mut g_dbg_raw as u64) as *mut DebugState;
        if vec < 32 {
            let cr2 = read_cr2();
            let cr = (&raw mut g_crash_raw as u64) as *mut CrashReport;
            let from_user = ((*f).cs & 3) == 3;
            crash_record(cr, 0, vec, (*f).err_code, (*f).rip, (*f).rsp, (*f).rbp, cr2, read_cr3(), "CPU Exception");
            if vec == 14 {
                serial_write_cstr(COM1_PORT, "\n[PF] cr2=");
                serial_write_hex64(COM1_PORT, cr2);
                serial_write_cstr(COM1_PORT, " err=");
                serial_write_hex64(COM1_PORT, (*f).err_code);
                if from_user {
                    serial_write_cstr(COM1_PORT, " (Ring-3 SIGSEGV - isolating user process)\n");
                    let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
                    let cur = (*pt).current_idx;
                    if cur < MAX_PROCS && (*pt).procs[cur].pid > 1 {
                        proc_exit(pt, (*pt).procs[cur].pid, 139);
                        (*f).rip = kernel_idle_addr();
                        (*f).cs = KERNEL_CS as u64;
                        (*f).ss = KERNEL_DS as u64;
                        (*f).rsp = (&raw mut g_ring0_stack as u64) + 8192;
                        return 0;
                    }
                }
            }
            serial_write_cstr(COM1_PORT, "\n[PANIC] CPU Exception vec=");
            serial_write_u64(COM1_PORT, vec);
            serial_write_cstr(COM1_PORT, " err=");
            serial_write_hex64(COM1_PORT, (*f).err_code);
            serial_write_cstr(COM1_PORT, " cr2=");
            serial_write_hex64(COM1_PORT, cr2);
            serial_write_cstr(COM1_PORT, " rip=");
            serial_write_hex64(COM1_PORT, (*f).rip);
            serial_write_cstr(COM1_PORT, "\n");
            halt_forever();
        }
        if vec == 32 {
            (*dbg).perf.irqs += 1;
            let kt = (&raw mut g_ktime_raw as u64) as *mut KernelTimeAndEvents;
            ktime_advance_ns(kt, 10000000); // 100Hz PIT = 10ms tick
            softirq_raise(kt, 1);
            softirq_run(kt);
            let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
            if sched_tick(sched) {
                sched_pick_next(sched);
                (*dbg).perf.ctx_switches += 1;
            }
            pic_send_eoi(0);
            return 0;
        }
        if vec == 33 {
            (*dbg).perf.irqs += 1;
            let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
            let ch = kbd_poll_ps2(kbd);
            if ch != 0 {
                serial_putc(COM1_PORT, ch);
                let fb = (&raw mut g_fb_raw as u64) as *mut Framebuffer;
                fb_console_putc(fb, ch);
            }
            pic_send_eoi(1);
            return 0;
        }
        if vec >= 34 && vec < 48 {
            pic_send_eoi((vec - 32) as u8);
            return 0;
        }
        if vec == 128 {
            let res = nexus_syscall_dispatch((*f).rax, (*f).rdi, (*f).rsi, (*f).rdx, (*f).r10);
            (*f).rax = res as u64;
            return 0;
        }
    }
    return 0;
}

unsafe func setup_idt() -> void {
    let idt_base = &raw mut g_idt_raw as u64;
    let idtr = (&raw mut g_idtr_raw as u64) as *mut Idtr;
    var i: u64 = 0;
    while i < 256 {
        let gate = (idt_base + i * 16) as *mut IdtGate;
        let handler = isr_get_stub(i);
        var attr: u8 = IDT_ATTR_INT_GATE;
        if i == 128 { attr = IDT_ATTR_USER_INT; }
        var ist: u8 = 0;
        if i == 8 { ist = 1; }     // #DF on IST1
        else if i == 2 { ist = 2; } // NMI on IST2
        idt_encode_gate(gate, handler, KERNEL_CS, ist, attr);
        i += 1;
    }
    (*idtr).limit = 4095;
    (*idtr).base = idt_base;
    cpu_load_idt(idtr as *Idtr);
}

@no_mangle
pub func kernel_main() -> never {
    unsafe {
        // Stage 1: Serial Console
        serial_init(COM1_PORT);
        serial_write_cstr(COM1_PORT, "[NEXUS 0.3.0] Booting AKSUM x86-64 Higher-Half Kernel...\n");

        // Stage 2: GDT + TSS (with IST1/IST2) + IDT + PIC + PIT
        let gdt = (&raw mut g_gdt_raw as u64) as *mut GdtTable;
        let tss = (&raw mut g_tss_raw as u64) as *mut Tss64;
        let gdtr = (&raw mut g_gdtr_raw as u64) as *mut Gdtr;
        let rsp0 = (&raw mut g_ring0_stack as u64) + 8192;
        gdt_init_table(gdt, tss, rsp0, gdtr);
        tss_set_ist(tss, 1, (&raw mut g_ist1_stack as u64) + 4096);
        tss_set_ist(tss, 2, (&raw mut g_ist2_stack as u64) + 4096);
        cpu_load_gdt(gdtr as *Gdtr);
        gdt_reload(KERNEL_CS, KERNEL_DS);
        cpu_load_tss(TSS_SEL);

        setup_idt();
        pic_remap(32, 40);
        pic_mask_all_except_timer_kbd();
        pit_init(100);

        // Stage 3: CPUID Vendor/Features + High-Res Clock & Event Queue
        var vendor_buf: [u8; 16] = [0; 16];
        cpu_read_vendor((&raw mut vendor_buf as u64) as *mut u8);
        let cpu_feats = cpu_detect_features();
        serial_write_cstr(COM1_PORT, "[BOOT] CPU features mask=");
        serial_write_hex64(COM1_PORT, cpu_feats as u64);
        serial_write_cstr(COM1_PORT, " (APIC=");
        serial_write_u64(COM1_PORT, ((cpu_feats & CPU_FEAT_APIC) != 0) as u64);
        serial_write_cstr(COM1_PORT, " SSE2=");
        serial_write_u64(COM1_PORT, ((cpu_feats & CPU_FEAT_SSE2) != 0) as u64);
        serial_write_cstr(COM1_PORT, " LM=");
        serial_write_u64(COM1_PORT, ((cpu_feats & CPU_FEAT_LM) != 0) as u64);
        serial_write_cstr(COM1_PORT, " NX=");
        serial_write_u64(COM1_PORT, ((cpu_feats & CPU_FEAT_NX) != 0) as u64);
        serial_write_cstr(COM1_PORT, ")\n");
        let kt = (&raw mut g_ktime_raw as u64) as *mut KernelTimeAndEvents;
        ktime_init(kt, 1, 2400000, 0);

        // Stage 4: Limine Base Revision + HHDM + ACPI + SMP Architecture
        if limine_revision_supported(&raw limine_base_revision) {
            serial_write_cstr(COM1_PORT, "[BOOT] Limine base revision v2 confirmed\n");
        } else {
            serial_write_cstr(COM1_PORT, "[BOOT] WARN: Limine base revision not zeroed by bootloader\n");
        }
        var hhdm_off: u64 = 0xffff800000000000;
        if limine_hhdm_req.response != 0 {
            let hresp = limine_hhdm_req.response as *LimineHhdmResponse;
            hhdm_off = (*hresp).offset;
        } else {
            serial_write_cstr(COM1_PORT, "[BOOT] WARN: Missing Limine HHDM response; using default offset\n");
        }
        let acpi = (&raw mut g_acpi_raw as u64) as *mut AcpiInfo;
        acpi_init_info(acpi);
        if limine_rsdp_req.response != 0 {
            let rresp = limine_rsdp_req.response as *LimineRsdpResponse;
            if (*rresp).address != 0 {
                acpi_parse_rsdp((*rresp).address as *u8, acpi);
            }
        } else {
            serial_write_cstr(COM1_PORT, "[BOOT] WARN: Missing Limine RSDP response; ACPI unavailable\n");
        }
        let smp = (&raw mut g_smp_raw as u64) as *mut SmpState;
        var lapic_virt: u64 = hhdm_off + 0xFEE00000;
        if (*acpi).lapic_phys_addr != 0 { lapic_virt = hhdm_off + ((*acpi).lapic_phys_addr as u64); }
        smp_init(smp, lapic_virt, hhdm_off + 0xFEC00000, 0);
        serial_write_cstr(COM1_PORT, "[NEXUS 0.3.0] SMP + ACPI ready (CPUs online: ");
        serial_write_u64(COM1_PORT, (*smp).online_count as u64);
        serial_write_cstr(COM1_PORT, ")\n");

        // Stage 5: PMM & Kernel Heap
        let pmm = (&raw mut g_pmm_raw as u64) as *mut PmmState;
        let bm_addr = &raw mut g_pmm_bitmap as u64;
        if limine_memmap_req.response != 0 {
            let mresp = limine_memmap_req.response as *LimineMemmapResponse;
            pmm_init_from_limine(pmm, mresp, hhdm_off, bm_addr, 32768);
        } else {
            pmm_init(pmm, bm_addr, 32768, 64 * 1024 * 1024);
            pmm_mark_free_range(pmm, 0x100000, 63 * 1024 * 1024);
        }
        serial_write_cstr(COM1_PORT, "[NEXUS 0.3.0] PMM free pages: ");
        serial_write_u64(COM1_PORT, pmm_free_pages(pmm as *PmmState));
        serial_write_cstr(COM1_PORT, "\n");
        let heap = (&raw mut g_heap_raw as u64) as *mut HeapState;
        kheap_init(heap, &raw mut g_kheap_arena as u64, 65536);

        // Stage 6: Security Framework & Kernel Debug Symbols
        let sec = (&raw mut g_sec_raw as u64) as *mut SecurityFramework;
        security_init(sec, cpu_rdtsc() ^ 0x4E45585553000300);
        let dbg = (&raw mut g_dbg_raw as u64) as *mut DebugState;
        debug_init(dbg);
        debug_register_sym(dbg, 0xffffffff80000000, 4096, 1, "_start" as *u8);

        // Stage 7: Scheduler & Process Management 2.0
        let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
        kbd_init(kbd);
        let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
        sched_init(sched);
        sched_spawn(sched, 0, 0, 0, 1, read_cr3());
        let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
        proc_table_init(pt);
        proc_spawn(pt, 0, 0, 0, read_cr3(), 0, 0, "init");

        // Stage 8: Unified Device Manager + PCI Bus Scan
        let dm = (&raw mut g_devmgr_raw as u64) as *mut DeviceManager;
        devmgr_init(dm);
        devmgr_register_driver(dm, 0x1AF4, 0x1000, 0x02, 0x00, "virtio-net");
        devmgr_register_driver(dm, 0x1AF4, 0x1001, 0x01, 0x00, "virtio-blk");
        devmgr_register_driver(dm, 0x8086, 0x2922, 0x01, 0x06, "ahci-sata");
        let pci_devs = (&raw mut g_pci_raw as u64) as *mut PciDevice;
        let pci_cnt = pci_scan_bus(0, pci_devs, 16);
        var pi: u64 = 0;
        while pi < pci_cnt {
            // sizeof(PciDevice) == 20 bytes (matches pci_scan_bus stride)
            let pdev = (&raw (*pci_devs)) as u64 + pi * 20;
            devmgr_add_pci_device(dm, pdev as *PciDevice, 0, 4096, "pci-dev");
            pi += 1;
        }
        devmgr_probe_and_bind_all(dm);
        serial_write_cstr(COM1_PORT, "[NEXUS 0.3.0] PCI devices scanned: ");
        serial_write_u64(COM1_PORT, pci_cnt);
        serial_write_cstr(COM1_PORT, "\n");

        // Stage 9: Block Subsystem + VFS 1.0 + VFS 2.0 Hierarchical FS
        let blk = (&raw mut g_blk_raw as u64) as *mut BlkSubsystem;
        blk_init(blk);
        blk_register_ramdisk(blk, 1, &raw mut g_ramdisk_arena as u64, 64);

        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        vfs_init(vfs);
        let fd = vfs_open(vfs, "/motd", VFS_O_CREAT | VFS_O_RDWR);
        if fd >= 0 {
            let banner = "Welcome to AKSUM NEXUS 0.3.0";
            vfs_write(vfs, fd, banner as *u8, 28);
            vfs_close(vfs, fd);
        }

        let vfs2 = (&raw mut g_vfs2_raw as u64) as *mut Vfs2State;
        vfs2_init(vfs2);
        vfs2_create(vfs2, "/dev", VFS2_TYPE_DIR, 0, 0, 0x1ED);
        vfs2_create(vfs2, "/proc", VFS2_TYPE_DIR, 0, 0, 0x1ED);
        vfs2_create(vfs2, "/etc", VFS2_TYPE_DIR, 0, 0, 0x1ED);
        vfs2_mount(vfs2, "/dev", 3, 0);
        vfs2_mount(vfs2, "/proc", 4, 0);
        let mfd = vfs2_open(vfs2, "/etc/motd", VFS_O_CREAT | VFS_O_RDWR, 0, 0);
        if mfd >= 0 {
            let m2 = "AKSUM NEXUS 0.3.0 (ሰላም)\n";
            vfs2_write(vfs2, mfd, m2 as *u8, 30);
            vfs2_close(vfs2, mfd);
        }

        // Stage 10: Network Stacks 1.0 & 2.0
        let net = (&raw mut g_net_raw as u64) as *mut NetStack;
        netstack_init(net, ipv4_u32(10, 0, 2, 15), ipv4_u32(255, 255, 255, 0), ipv4_u32(10, 0, 2, 2), ipv4_u32(10, 0, 2, 3));
        let net2 = (&raw mut g_net2_raw as u64) as *mut Net2Stack;
        net2_init(net2);

        // Stage 11: IPC Pipes/Channels & Syscall Table
        let pipes = (&raw mut g_pipe_raw as u64) as *mut PipeTable;
        pipe_table_init(pipes);
        let chans = (&raw mut g_chan_raw as u64) as *mut ChannelTable;
        chan_table_init(chans);
        let sys = (&raw mut g_sys_raw as u64) as *mut SyscallState;
        syscall_state_init(sys);

        // Stage 12: System Services & Package Manager
        let svc = (&raw mut g_svc_raw as u64) as *mut ServiceManager;
        svc_init(svc);
        let svc_up = svc_register_defaults(svc);
        let pkg = (&raw mut g_pkg_raw as u64) as *mut PkgManager;
        pkg_init(pkg);
        serial_write_cstr(COM1_PORT, "[NEXUS 0.3.0] Services active: ");
        serial_write_u64(COM1_PORT, svc_up as u64);
        serial_write_cstr(COM1_PORT, "\n");

        // Stage 13: Framebuffer & Multi-Desktop Window Compositor (with graceful headless fallback)
        let fb = (&raw mut g_fb_raw as u64) as *mut Framebuffer;
        let desktop = (&raw mut g_desktop_raw as u64) as *mut DesktopState;
        desktop_init(desktop);
        let wm = (&raw mut g_wm_raw as u64) as *mut WmDesktop;
        wm_init(wm);
        if limine_fb_req.response != 0 {
            let fresp = limine_fb_req.response as *LimineFramebufferResponse;
            if (*fresp).framebuffer_count > 0 && (*fresp).framebuffers_ptr != 0 {
                let fb0 = volatile_read64((*fresp).framebuffers_ptr as *u8) as *LimineFramebuffer;
                if fb0 != null && (*fb0).address != 0 {
                    fb_init(fb, (*fb0).address, (*fb0).width as u32, (*fb0).height as u32, (*fb0).pitch as u32, (*fb0).bpp);
                    wm_create_window(wm, 40, 40, 560, 320, "AKSUM NEXUS Terminal");
                    wm_create_window(wm, 120, 100, 520, 300, "AKSUM Studio IDE");
                    wm_notify(wm, "ሰላም NEXUS", "0.3.0 Ready", 200);
                    wm_render(wm as *WmDesktop, fb as *Framebuffer);
                }
            }
        }

        // Stage 14: Interrupts Enabled & Idle Loop
        serial_write_cstr(COM1_PORT, "[NEXUS 0.3.0] READY. Enabling interrupts.\n");
        sti();
        while true {
            asm("hlt");
        }
        halt_forever();
    }
}
