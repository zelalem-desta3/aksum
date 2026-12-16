// AKSUM OS — Higher-Half x86-64 Kernel Entry Point & Interrupt Dispatcher

import "./boot/limine.ak";
import "./arch/x86_64/asm_bridge.ak";
import "./arch/x86_64/cpu.ak";
import "./drivers/serial.ak";
import "./drivers/fb.ak";
import "./drivers/pci.ak";
import "./drivers/keyboard.ak";
import "./drivers/virtio.ak";
import "./mm/pmm.ak";
import "./mm/vmm.ak";
import "./mm/heap.ak";
import "./sched/sched.ak";
import "./fs/vfs.ak";
import "./fs/fat32.ak";
import "./net/netstack.ak";
import "./sys/syscall.ak";
import "./sys/elf_loader.ak";
import "./gui/desktop.ak";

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

// Static BSS state arenas
@align(16) @no_mangle var g_gdt_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_tss_raw: [u8; 128] = [0; 128];
@align(16) @no_mangle var g_gdtr_raw: [u8; 16] = [0; 16];
@align(16) @no_mangle var g_idtr_raw: [u8; 16] = [0; 16];
@align(16) @no_mangle var g_idt_raw: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_ring0_stack: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_pmm_bitmap: [u8; 32768] = [0; 32768];
@align(4096) @no_mangle var g_kheap_arena: [u8; 65536] = [0; 65536];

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

@no_mangle
pub func isr_dispatch(frame_addr: u64) -> u64 {
    let f = frame_addr as *mut InterruptFrame;
    if f == null { return 0; }
    unsafe {
        let vec = (*f).vector;
        if vec < 32 {
            serial_write_cstr(COM1_PORT, "\n[PANIC] CPU Exception vec=");
            serial_write_u64(COM1_PORT, vec);
            serial_write_cstr(COM1_PORT, " err=");
            serial_write_hex64(COM1_PORT, (*f).err_code);
            serial_write_cstr(COM1_PORT, " rip=");
            serial_write_hex64(COM1_PORT, (*f).rip);
            serial_write_cstr(COM1_PORT, "\n");
            halt_forever();
        }
        if vec == 32 {
            let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
            if sched_tick(sched) {
                sched_pick_next(sched);
            }
            pic_send_eoi(0);
            return 0;
        }
        if vec == 33 {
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
            let st = (&raw mut g_sys_raw as u64) as *mut SyscallState;
            let res = syscall_dispatch(st, (*f).rax, (*f).rdi, (*f).rsi, (*f).rdx, (*f).r10);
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
        idt_encode_gate(gate, handler, KERNEL_CS, 0, attr);
        i += 1;
    }
    (*idtr).limit = 4095;
    (*idtr).base = idt_base;
    cpu_load_idt(idtr as *Idtr);
}

@no_mangle
pub func kernel_main() -> never {
    unsafe {
        // 1. Serial Console
        serial_init(COM1_PORT);
        serial_write_cstr(COM1_PORT, "[AKSUM OS] Booting x86-64 Higher-Half Kernel...\n");

        // 2. GDT + TSS + IDT + PIC + PIT
        let gdt = (&raw mut g_gdt_raw as u64) as *mut GdtTable;
        let tss = (&raw mut g_tss_raw as u64) as *mut Tss64;
        let gdtr = (&raw mut g_gdtr_raw as u64) as *mut Gdtr;
        let rsp0 = (&raw mut g_ring0_stack as u64) + 8192;
        gdt_init_table(gdt, tss, rsp0, gdtr);
        cpu_load_gdt(gdtr as *Gdtr);
        gdt_reload(KERNEL_CS, KERNEL_DS);
        cpu_load_tss(TSS_SEL);

        setup_idt();
        pic_remap(32, 40);
        pic_mask_all_except_timer_kbd();
        pit_init(100);

        // 3. CPUID Check
        var vendor_buf: [u8; 16] = [0; 16];
        cpu_read_vendor((&raw mut vendor_buf as u64) as *mut u8);
        serial_write_cstr(COM1_PORT, "[AKSUM OS] CPU vendor leaf OK\n");

        // 4. HHDM & PMM & Kernel Heap
        var hhdm_off: u64 = 0xffff800000000000;
        if limine_hhdm_req.response != 0 {
            let hresp = limine_hhdm_req.response as *LimineHhdmResponse;
            hhdm_off = (*hresp).offset;
        }

        let pmm = (&raw mut g_pmm_raw as u64) as *mut PmmState;
        let bm_addr = &raw mut g_pmm_bitmap as u64;
        if limine_memmap_req.response != 0 {
            let mresp = limine_memmap_req.response as *LimineMemmapResponse;
            pmm_init_from_limine(pmm, mresp, hhdm_off, bm_addr, 32768);
        } else {
            pmm_init(pmm, bm_addr, 32768, 64 * 1024 * 1024);
            pmm_mark_free_range(pmm, 0x100000, 63 * 1024 * 1024);
        }
        serial_write_cstr(COM1_PORT, "[AKSUM OS] PMM free pages: ");
        serial_write_u64(COM1_PORT, pmm_free_pages(pmm as *PmmState));
        serial_write_cstr(COM1_PORT, "\n");

        let heap = (&raw mut g_heap_raw as u64) as *mut HeapState;
        kheap_init(heap, &raw mut g_kheap_arena as u64, 65536);

        // 5. Core Kernel Subsystems
        let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
        kbd_init(kbd);

        let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
        sched_init(sched);
        sched_spawn(sched, 0, 0, 0, 1, read_cr3());

        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        vfs_init(vfs);
        let fd = vfs_open(vfs, "/motd", VFS_O_CREAT | VFS_O_RDWR);
        if fd >= 0 {
            let banner = "Welcome to AKSUM OS 0.1.0";
            vfs_write(vfs, fd, banner as *u8, 25);
            vfs_close(vfs, fd);
        }

        let net = (&raw mut g_net_raw as u64) as *mut NetStack;
        netstack_init(net, ipv4_u32(10, 0, 2, 15), ipv4_u32(255, 255, 255, 0), ipv4_u32(10, 0, 2, 2), ipv4_u32(10, 0, 2, 3));

        let sys = (&raw mut g_sys_raw as u64) as *mut SyscallState;
        syscall_state_init(sys);

        let pci_devs = (&raw mut g_pci_raw as u64) as *mut PciDevice;
        let pci_cnt = pci_scan_bus(0, pci_devs, 16);
        serial_write_cstr(COM1_PORT, "[AKSUM OS] PCI bus 0 devices: ");
        serial_write_u64(COM1_PORT, pci_cnt);
        serial_write_cstr(COM1_PORT, "\n");

        // 6. Limine Framebuffer & Desktop Compositor
        let fb = (&raw mut g_fb_raw as u64) as *mut Framebuffer;
        let desktop = (&raw mut g_desktop_raw as u64) as *mut DesktopState;
        desktop_init(desktop);
        if limine_fb_req.response != 0 {
            let fresp = limine_fb_req.response as *LimineFramebufferResponse;
            if (*fresp).framebuffer_count > 0 && (*fresp).framebuffers_ptr != 0 {
                let fb0 = volatile_read64((*fresp).framebuffers_ptr as *u8) as *LimineFramebuffer;
                if fb0 != null && (*fb0).address != 0 {
                    fb_init(fb, (*fb0).address, (*fb0).width as u32, (*fb0).height as u32, (*fb0).pitch as u32, (*fb0).bpp);
                    desktop_create_window(desktop, 48, 48, 560, 320, "AKSUM TERMINAL", 0x001D4ED8, 0x000D1117);
                    desktop_render(desktop as *DesktopState, fb as *Framebuffer);
                    (*fb).cursor_col = 5;
                    (*fb).cursor_row = 5;
                    fb_console_write(fb, "AKSUM OS X86-64 READY\n");
                }
            }
        }

        serial_write_cstr(COM1_PORT, "[AKSUM OS] READY. Enabling interrupts.\n");
        sti();
        while true {
            asm("hlt");
        }
        halt_forever();
    }
}
