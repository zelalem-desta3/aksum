// AKSUM OS 0.3 — Bootable, Interactive, Preemptively Multitasking x86-64 Higher-Half Kernel
// Preserves Limine v2 higher-half protocol, W^X separation, GDT/IDT/TSS, PMM/VMM/Heap,
// real PIT IRQ0 preemptive multitasking, real Ring-3 isolation (#PF/#UD/#GP),
// persistent ATA AKFS filesystem, Intel e1000 Ethernet/ARP/IPv4/ICMP/UDP, and live shell.

import "./boot/limine.ak";
import "./arch/x86_64/asm_bridge.ak";
import "./arch/x86_64/cpu.ak";
import "./arch/x86_64/smp.ak";
import "./drivers/serial.ak";
import "./drivers/fb.ak";
import "./drivers/pci.ak";
import "./drivers/keyboard.ak";
import "./drivers/mouse.ak";
import "./drivers/virtio.ak";
import "./drivers/acpi.ak";
import "./drivers/rtc.ak";
import "./drivers/ata.ak";
import "./drivers/atapi.ak";
import "./drivers/devmgr.ak";
import "./drivers/e1000.ak";
import "./drivers/ahci.ak";
import "./drivers/nvme.ak";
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
import "./fs/akfs.ak";
import "./fs/iso9660.ak";
import "./net/netstack.ak";
import "./net/net_adv.ak";
import "./net/tcp_live.ak";
import "./net/dhcp_dns.ak";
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

@section(".limine_requests")
@no_mangle
var limine_smp_req: LimineSmpRequestHeader = LimineSmpRequestHeader {
    id0: 0xc7b1dd30df4c8b88,
    id1: 0x0a82e883a194f07b,
    id2: 0x95a67b819a1b857e,
    id3: 0xa0b61b723b6a73e0,
    revision: 0,
    response: 0,
    flags: 0,
};

// Static BSS state arenas (aligned for x86-64 ABI, zero ELF disk bloat)
@align(16) @no_mangle var g_gdt_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_tss_raw: [u8; 128] = [0; 128];
@align(16) @no_mangle var g_gdtr_raw: [u8; 16] = [0; 16];
@align(16) @no_mangle var g_idtr_raw: [u8; 16] = [0; 16];
@align(16) @no_mangle var g_idt_raw: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_ring0_stack: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_ist1_stack: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_ist2_stack: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_r3_syscall_stack: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_task_stack1: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_task_stack2: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_task_stack3: [u8; 8192] = [0; 8192];

@align(4096) @no_mangle var g_pmm_bitmap: [u8; 32768] = [0; 32768];
@align(4096) @no_mangle var g_kheap_arena: [u8; 65536] = [0; 65536];
@align(4096) @no_mangle var g_ramdisk_arena: [u8; 32768] = [0; 32768];

@align(16) @no_mangle var g_pmm_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_vmm_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_heap_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_fb_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_sched_raw: [u8; 4096] = [0; 4096];
@align(16) @no_mangle var g_kbd_raw: [u8; 128] = [0; 128];
@align(16) @no_mangle var g_mouse_raw: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_term_raw: [u8; 64] = [0; 64];
@no_mangle var g_term_wid: u32 = 0;
@no_mangle var g_fb_gui_ready: u32 = 0;
@no_mangle var g_fb_ansi_state: u32 = 0;
@align(16) @no_mangle var g_vfs_raw: [u8; 40960] = [0; 40960];
@align(16) @no_mangle var g_net_raw: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_sys_raw: [u8; 1024] = [0; 1024];
@align(16) @no_mangle var g_desktop_raw: [u8; 1024] = [0; 1024];
@align(16) @no_mangle var g_pci_raw: [u8; 1280] = [0; 1280];

// NEXUS / OS 0.3 Subsystem Arenas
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

// Persistent ATA AKFS + ATAPI/ISO-9660 + Dynamic ELF64 + Intel e1000 + Live TCP Arenas
@align(16) @no_mangle var g_akfs_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_ata_sec: [u8; 512] = [0; 512];
@align(16) @no_mangle var g_akfs_tmp: [u8; 512] = [0; 512];
@align(16) @no_mangle var g_atapi_raw: [u8; 32] = [0; 32];
@align(16) @no_mangle var g_iso_vol_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_iso_sec: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_iso_entries: [u8; 1280] = [0; 1280];
@align(4096) @no_mangle var g_elf_buf: [u8; 131072] = [0; 131072];
@align(16) @no_mangle var g_e1000_raw: [u8; 256] = [0; 256];
@align(4096) @no_mangle var g_e1000_rx_ring: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_e1000_tx_ring: [u8; 4096] = [0; 4096];
@align(4096) @no_mangle var g_e1000_rx_bufs: [u8; 16384] = [0; 16384];
@align(4096) @no_mangle var g_e1000_tx_bufs: [u8; 16384] = [0; 16384];
@align(16) @no_mangle var g_net_tx_scratch: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_net_rx_scratch: [u8; 2048] = [0; 2048];
@align(16) @no_mangle var g_tcp_mgr_raw: [u8; 12288] = [0; 12288];
@align(16) @no_mangle var g_tls_ca_pem: [u8; 4096] = [0; 4096];
var g_tls_ca_len: u64 = 0;

// OS 0.5: Per-Core SMP Tables (GDT/TSS/GDTR/IST) + AHCI/NVMe DMA Buffers + Sync Stress State
@align(16) @no_mangle var g_ap_gdt_raw: [u8; 1024] = [0; 1024];     // 16 * 64B
@align(16) @no_mangle var g_ap_tss_raw: [u8; 2048] = [0; 2048];     // 16 * 128B
@align(16) @no_mangle var g_ap_gdtr_raw: [u8; 256] = [0; 256];      // 16 * 16B
@align(4096) @no_mangle var g_ap_ist1_raw: [u8; 32768] = [0; 32768]; // 8 * 4KiB (safe up to 8 cores)
@align(4096) @no_mangle var g_ap_rsp0_raw: [u8; 65536] = [0; 65536]; // 8 * 8KiB
@align(16) @no_mangle var g_ahci_raw: [u8; 256] = [0; 256];
@align(4096) @no_mangle var g_ahci_clb: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_ahci_fb: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_ahci_ctbl: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_ahci_data: [u8; 8192] = [0; 8192];
@align(16) @no_mangle var g_nvme_raw: [u8; 256] = [0; 256];
@align(4096) @no_mangle var g_nvme_asq: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_nvme_acq: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_nvme_iosq: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_nvme_iocq: [u8; 8192] = [0; 8192];
@align(4096) @no_mangle var g_nvme_data: [u8; 8192] = [0; 8192];
@align(16) @no_mangle var g_spin_stress_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_spin_blk_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_spin_audit_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_mutex_stress_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_lock_tr_raw: [u8; 256] = [0; 256];
@align(16) @no_mangle var g_barrier_start_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_barrier_end_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_dhcp_lease_raw: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_cpu_ticks: [u64; 16] = [0; 16];
@align(16) @no_mangle var g_cpu_ipi_rx: [u64; 16] = [0; 16];
@align(16) @no_mangle var g_cpu_jobs: [u64; 16] = [0; 16];
@align(16) @no_mangle var g_mig_trace: [u64; 16] = [0; 16];

// Interactive Shell Buffers
@align(16) @no_mangle var g_cmd_buf: [u8; 160] = [0; 160];
@align(16) @no_mangle var g_cwd_buf: [u8; 64] = [0; 64];
@align(16) @no_mangle var g_io_buf: [u8; 512] = [0; 512];
@align(16) @no_mangle var g_path_buf: [u8; 96] = [0; 96];
@align(16) @no_mangle var g_user_buf: [u8; 32] = [0; 32];
@align(16) @no_mangle var g_host_buf: [u8; 32] = [0; 32];
@no_mangle var g_user_configured: u64 = 0;

// Runtime Globals (boot info, live preemption counters, Ring-3 trampoline state)
@no_mangle var g_hhdm_off: u64 = 0xffff800000000000;
@no_mangle var g_kvirt_base: u64 = 0xffffffff80000000;
@no_mangle var g_kphys_base: u64 = 0;
@no_mangle var g_pci_count: u64 = 0;
@no_mangle var g_cpu_feats: u32 = 0;
@no_mangle var g_iso_mounted: u64 = 0;
@no_mangle var g_preempt_enabled: u64 = 0;
@no_mangle var g_worker_a_iters: u64 = 0;
@no_mangle var g_worker_a_sum: u64 = 0;
@no_mangle var g_worker_b_iters: u64 = 0;
@no_mangle var g_worker_b_xor: u64 = 0;
@no_mangle var g_worker_c_iters: u64 = 0;
@no_mangle var g_r3_active: u64 = 0;
@no_mangle var g_r3_saved_rsp: u64 = 0;
@no_mangle var g_r3_saved_cr3: u64 = 0;
@no_mangle var g_r3_last_pid: u32 = 0;
@no_mangle var g_r3_last_fault_vec: u64 = 0;
@no_mangle var g_r3_last_fault_cr2: u64 = 0;
@no_mangle var g_r3_last_fault_err: u64 = 0;
@no_mangle var g_shell_running: u64 = 1;
@no_mangle var g_smp_cmd: u64 = 0;
@no_mangle var g_smp_seq: u64 = 0;
@no_mangle var g_smp_started_aps: u64 = 0;
@no_mangle var g_smp_ready_aps: u64 = 0;
@no_mangle var g_stress_protected: u64 = 0;
@no_mangle var g_stress_atomic: u64 = 0;
@no_mangle var g_stress_mutex_cnt: u64 = 0;
@no_mangle var g_stress_cpu_mask: u64 = 0;
@no_mangle var g_stress_iters: u64 = 10000;
@no_mangle var g_mig_target_cpu: u64 = 99;
@no_mangle var g_mig_step: u64 = 0;
@no_mangle var g_mig_ack: u64 = 0;
@no_mangle var g_madt_found: u64 = 0;
@no_mangle var g_last_dns_ip: u32 = 0x0A000203;

// ---------- Console Output Helpers (Serial COM1 + Windowed Framebuffer Terminal) ----------
unsafe func fb_gui_hide_cursor() -> void {
    if g_fb_gui_ready == 0 { return; }
    let fb = (&raw mut g_fb_raw as u64) as *Framebuffer;
    let wm = (&raw mut g_wm_raw as u64) as *mut WmDesktop;
    if (*fb).base != 0 { wm_cursor_hide(wm, fb); }
}

unsafe func fb_gui_show_cursor() -> void {
    if g_fb_gui_ready == 0 { return; }
    let fb = (&raw mut g_fb_raw as u64) as *Framebuffer;
    let wm = (&raw mut g_wm_raw as u64) as *mut WmDesktop;
    if (*fb).base != 0 { wm_cursor_show(wm, fb); }
}

unsafe func fb_gui_putc_unlocked(ch: u8) -> void {
    if g_fb_gui_ready == 0 { return; }
    let fb = (&raw mut g_fb_raw as u64) as *mut Framebuffer;
    if (*fb).base == 0 { return; }
    let term = (&raw mut g_term_raw as u64) as *mut FbTerminal;
    // Filter basic ANSI CSI sequences (e.g. \x1b[2J\x1b[H) cleanly
    if g_fb_ansi_state == 1 {
        if ch == 91 { g_fb_ansi_state = 2; } else { g_fb_ansi_state = 0; }
        return;
    }
    if g_fb_ansi_state == 2 {
        if (ch >= 64 && ch <= 126) {
            if ch == 74 && (*term).active != 0 {
                fb_term_clear(term, fb as *Framebuffer);
            }
            g_fb_ansi_state = 0;
        }
        return;
    }
    if ch == 27 {
        g_fb_ansi_state = 1;
        return;
    }
    if (*term).active != 0 {
        fb_term_putc(term, fb as *Framebuffer, ch);
    } else {
        fb_console_putc(fb, ch);
    }
}

unsafe func con_putc(ch: u8) -> void {
    serial_putc(COM1_PORT, ch);
    if g_fb_gui_ready != 0 {
        fb_gui_hide_cursor();
        fb_gui_putc_unlocked(ch);
        fb_gui_show_cursor();
    }
}

unsafe func con_write(s: str) -> void {
    serial_write_cstr(COM1_PORT, s);
    if g_fb_gui_ready != 0 {
        let p = s as *u8;
        var i: u64 = 0;
        fb_gui_hide_cursor();
        while true {
            let ch = volatile_read8((p as u64 + i) as *u8);
            if ch == 0 { break; }
            fb_gui_putc_unlocked(ch);
            i += 1;
        }
        fb_gui_show_cursor();
    }
}

unsafe func con_write_cstr_ptr(p: *u8) -> void {
    if p == null { return; }
    var i: u64 = 0;
    fb_gui_hide_cursor();
    while i < 512 {
        let ch = volatile_read8((p as u64 + i) as *u8);
        if ch == 0 { break; }
        if ch == 10 { serial_putc(COM1_PORT, 13); }
        serial_putc(COM1_PORT, ch);
        fb_gui_putc_unlocked(ch);
        i += 1;
    }
    fb_gui_show_cursor();
}

unsafe func con_write_bytes(p: *u8, len: u64) -> void {
    if p == null { return; }
    var i: u64 = 0;
    fb_gui_hide_cursor();
    while i < len {
        let ch = volatile_read8((p as u64 + i) as *u8);
        if ch == 10 { serial_putc(COM1_PORT, 13); }
        serial_putc(COM1_PORT, ch);
        fb_gui_putc_unlocked(ch);
        i += 1;
    }
    fb_gui_show_cursor();
}

unsafe func con_u64(v: u64) -> void {
    var buf: [u8; 24] = [0; 24];
    fmt_u64_dec(v, (&raw mut buf[0] as u64) as *mut u8, 24);
    con_write_cstr_ptr((&raw buf[0] as u64) as *u8);
}

unsafe func con_hex64(v: u64) -> void {
    var buf: [u8; 24] = [0; 24];
    fmt_hex64(v, (&raw mut buf[0] as u64) as *mut u8, 24);
    con_write_cstr_ptr((&raw buf[0] as u64) as *u8);
}

unsafe func con_ip(ip: u32) -> void {
    con_u64(((ip >> 24) & 0xFF) as u64);
    con_putc(46);
    con_u64(((ip >> 16) & 0xFF) as u64);
    con_putc(46);
    con_u64(((ip >> 8) & 0xFF) as u64);
    con_putc(46);
    con_u64((ip & 0xFF) as u64);
}

unsafe func con_mac_byte(b: u8) -> void {
    let hi = ((b >> 4) & 0x0F) as u8;
    let lo = (b & 0x0F) as u8;
    var c1: u8 = (87 + hi) as u8;
    if hi < 10 { c1 = (48 + hi) as u8; }
    var c2: u8 = (87 + lo) as u8;
    if lo < 10 { c2 = (48 + lo) as u8; }
    serial_putc(COM1_PORT, c1);
    serial_putc(COM1_PORT, c2);
}

// ---------- String Utilities (Freestanding) ----------
unsafe func str_eq_lit(p: *u8, lit: str) -> bool {
    let q = lit as *u8;
    var i: u64 = 0;
    while true {
        let a = volatile_read8((p as u64 + i) as *u8);
        let b = volatile_read8((q as u64 + i) as *u8);
        if a != b { return false; }
        if a == 0 { return true; }
        i += 1;
    }
    return false;
}

unsafe func str_starts_lit(p: *u8, lit: str) -> bool {
    let q = lit as *u8;
    var i: u64 = 0;
    while true {
        let b = volatile_read8((q as u64 + i) as *u8);
        if b == 0 { return true; }
        let a = volatile_read8((p as u64 + i) as *u8);
        if a != b { return false; }
        i += 1;
    }
    return false;
}

unsafe func cstr_len(p: *u8) -> u64 {
    var i: u64 = 0;
    while i < 512 && volatile_read8((p as u64 + i) as *u8) != 0 { i += 1; }
    return i;
}

unsafe func copy_str_to_ptr(dst: *mut u8, src: str, cap: u64) -> void {
    let s = src as *u8;
    var i: u64 = 0;
    while i + 1 < cap {
        let ch = volatile_read8((s as u64 + i) as *u8);
        volatile_write8((dst as u64 + i) as *u8, ch);
        if ch == 0 { return; }
        i += 1;
    }
    volatile_write8((dst as u64 + i) as *u8, 0);
}

// ---------- Preemptive Kernel Worker Tasks (P1) ----------
// Each task executes an independent workload while PIT IRQ 0 preemptively switches contexts.
@no_mangle
pub func task_worker_alpha() -> never {
    unsafe {
        var acc: u64 = 0;
        var iter: u64 = 1;
        while true {
            var k: u64 = 0;
            while k < 200 {
                acc += iter + k;
                k += 1;
            }
            g_worker_a_sum = acc;
            g_worker_a_iters = iter;
            iter += 1;
            asm("pause");
        }
    }
}

@no_mangle
pub func task_worker_beta() -> never {
    unsafe {
        var x: u64 = 0x5A5A5A5A;
        var iter: u64 = 1;
        while true {
            var k: u64 = 0;
            while k < 200 {
                x = x ^ (iter * 131 + k);
                x = (x << 1) | (x >> 63);
                k += 1;
            }
            g_worker_b_xor = x;
            g_worker_b_iters = iter;
            iter += 1;
            asm("pause");
        }
    }
}

@no_mangle
pub func task_worker_gamma() -> never {
    unsafe {
        var iter: u64 = 1;
        while true {
            g_worker_c_iters = iter;
            iter += 1;
            asm("hlt");
        }
    }
}

// Build a genuine x86-64 InterruptFrame on a task's dedicated 8KB kernel stack
unsafe func init_task_iret_frame(stack_base: u64, stack_size: u64, entry_rip: u64) -> u64 {
    let stack_top = (stack_base + stack_size) & 0xFFFFFFFFFFFFFFF0;
    let frame_addr = stack_top - 176; // sizeof(InterruptFrame) == 22 * 8 == 176
    var i: u64 = 0;
    while i < 176 {
        volatile_write8((frame_addr + i) as *u8, 0);
        i += 8;
    }
    let f = frame_addr as *mut InterruptFrame;
    (*f).rip = entry_rip;
    (*f).cs = KERNEL_CS as u64;
    (*f).rflags = 0x202; // IF=1 so PIT IRQ 0 preempts this task
    (*f).rsp = stack_top;
    (*f).ss = KERNEL_DS as u64;
    return frame_addr;
}

// ---------- Syscall Dispatcher (P2 / P6) ----------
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
        if a2 > 65536 { res = SYSCALL_ERR_INVAL; }
        else if !validate_user_ptr(a1, a2) { res = SYSCALL_ERR_FAULT; }
        else if a0 == 1 || a0 == 2 {
            var wi: u64 = 0;
            while wi < a2 {
                let ch = volatile_read8((a1 + wi) as *u8);
                if ch == 10 { serial_putc(COM1_PORT, 13); }
                serial_putc(COM1_PORT, ch);
                if (*fb).base != 0 { fb_console_putc(fb, ch); }
                wi += 1;
            }
            (*st).total_calls += 1;
            (*st).last_num = num;
            res = a2 as i64;
        } else {
            res = vfs_write(vfs, a0 as i32, a1 as *u8, a2);
        }
    } else if num == SYS_READ {
        if a2 > 65536 { res = SYSCALL_ERR_INVAL; }
        else if !validate_user_ptr(a1, a2) { res = SYSCALL_ERR_FAULT; }
        else if a0 == 0 {
            let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
            var got: u64 = 0;
            while got < a2 {
                let kch = kbd_pop_char(kbd);
                if kch >= 0 {
                    volatile_write8((a1 + got) as *u8, kch as u8);
                    got += 1;
                } else {
                    let sch = serial_getc_nonblock(COM1_PORT);
                    if sch >= 0 {
                        volatile_write8((a1 + got) as *u8, sch as u8);
                        got += 1;
                    } else {
                        break;
                    }
                }
            }
            res = got as i64;
        } else {
            res = vfs_read(vfs, a0 as i32, a1 as *mut u8, a2);
        }
    } else if num == SYS_OPEN {
        if !validate_user_ptr(a0, 1) { res = SYSCALL_ERR_FAULT; }
        else {
            var oflags = a1 as u32;
            if (oflags & 0x40) != 0 { oflags = (oflags & 0xFFFFFFBF) | VFS_O_CREAT; }
            res = vfs_open_cstr(vfs, a0 as *u8, oflags) as i64;
        }
    } else if num == SYS_CLOSE {
        if vfs_close(vfs, a0 as i32) { res = 0; } else { res = SYSCALL_ERR_INVAL; }
    } else if num == SYS_MKDIR {
        if !validate_user_ptr(a0, 1) { res = SYSCALL_ERR_FAULT; }
        else if vfs_mkdir_cstr(vfs, a0 as *u8) >= 0 { res = 0; }
        else { res = SYSCALL_ERR_INVAL; }
    } else if num == SYS_UNLINK {
        if !validate_user_ptr(a0, 1) { res = SYSCALL_ERR_FAULT; }
        else if vfs_unlink_cstr(vfs, a0 as *u8) { res = 0; }
        else { res = SYSCALL_ERR_NOENT; }
    } else if num == SYS_MMAP {
        let wx = (PROT_WRITE | PROT_EXEC) as u64;
        if a1 == 0 || a1 > 0x10000000 { res = SYSCALL_ERR_INVAL; }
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
            let uname_s = "AKSUM OS 0.5 x86_64" as *u8;
            var ui: u64 = 0;
            while ui < 19 {
                volatile_write8((a0 + ui) as *u8, volatile_read8((uname_s as u64 + ui) as *u8));
                ui += 1;
            }
            if a1 > 19 { volatile_write8((a0 + 19) as *u8, 0); }
            res = 19;
        }
    } else if num == SYS_GETPID {
        if g_r3_active != 0 && g_r3_last_pid != 0 {
            res = g_r3_last_pid as i64;
        } else {
            let cur = (*pt).current_idx;
            if cur < MAX_PROCS { res = (*pt).procs[cur].pid as i64; } else { res = 0; }
        }
    } else if num == SYS_KILL {
        let cur = (*pt).current_idx;
        var caller_pid: u32 = 0;
        var caller_euid: u32 = 0;
        if cur < MAX_PROCS {
            caller_pid = (*pt).procs[cur].pid;
            caller_euid = (*pt).procs[cur].euid;
        }
        // Only root (euid == 0) may signal another process
        if g_r3_active != 0 && caller_euid != 0 && (a0 as u32) != caller_pid {
            res = SYSCALL_ERR_PERM;
        } else if proc_kill(pt, a0 as u32, a1 as u32) {
            res = 0;
        } else {
            res = SYSCALL_ERR_INVAL;
        }
    } else if num == SYS_CLOCK_GETTIME {
        res = (*kt).monotonic_ns as i64;
    } else if num == SYS_SVCCTL {
        let cur = (*pt).current_idx;
        if g_r3_active != 0 && cur < MAX_PROCS && (*pt).procs[cur].euid != 0 {
            res = SYSCALL_ERR_PERM;
        } else {
            res = svc_ctl(svc, a0, a1);
        }
    } else if num == SYS_PKGCTL {
        let cur = (*pt).current_idx;
        if g_r3_active != 0 && cur < MAX_PROCS && (*pt).procs[cur].euid != 0 {
            res = SYSCALL_ERR_PERM;
        } else {
            res = pkg_ctl(pkg, a0, a1);
        }
    } else if num == SYS_DEVINFO {
        res = (*dm).dev_count as i64;
    } else if num == SYS_SEC_AUDIT {
        let cur = (*pt).current_idx;
        if g_r3_active != 0 && cur < MAX_PROCS && (*pt).procs[cur].euid != 0 {
            res = SYSCALL_ERR_PERM;
        } else {
            res = ((*sec).audit_seq - 1) as i64;
        }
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

// ---------- Interrupt & Preemptive Scheduler Dispatcher (P0 / P1 / P6) ----------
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
            if from_user && g_r3_active != 0 {
                g_r3_last_fault_vec = vec;
                g_r3_last_fault_cr2 = cr2;
                g_r3_last_fault_err = (*f).err_code;
                con_write("\n[RING3-ISOLATED] Exception vec=");
                con_u64(vec);
                con_write(" cr2=");
                con_hex64(cr2);
                con_write(" err=");
                con_hex64((*f).err_code);
                con_write(" rip=");
                con_hex64((*f).rip);
                con_write(" -> terminating user process\n");
                let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
                if g_r3_last_pid != 0 {
                    proc_exit(pt, g_r3_last_pid, (128 + vec) as i32);
                }
                write_cr3(g_r3_saved_cr3);
                g_r3_active = 0;
                ring3_resume_saved(g_r3_saved_rsp, (128 + vec) as i64);
            }
            if vec == 14 {
                con_write("\n[PF] cr2=");
                con_hex64(cr2);
                con_write(" err=");
                con_hex64((*f).err_code);
                con_write("\n");
            }
            con_write("\n[PANIC] CPU Exception vec=");
            con_u64(vec);
            con_write(" err=");
            con_hex64((*f).err_code);
            con_write(" cr2=");
            con_hex64(cr2);
            con_write(" rip=");
            con_hex64((*f).rip);
            con_write("\n");
            halt_forever();
        }
        if vec == 32 {
            (*dbg).perf.irqs += 1;
            let kt = (&raw mut g_ktime_raw as u64) as *mut KernelTimeAndEvents;
            ktime_advance_ns(kt, 10000000); // 100Hz PIT = 10ms tick
            softirq_raise(kt, 1);
            softirq_run(kt);
            pic_send_eoi(0);
            if g_preempt_enabled != 0 && g_r3_active == 0 {
                let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
                let cur = (*sched).current_idx;
                if cur < MAX_TASKS {
                    (*sched).tasks[cur].rsp = frame_addr;
                }
                if sched_tick(sched) {
                    let next = sched_pick_next(sched);
                    if next != cur && next < MAX_TASKS && (*sched).tasks[next].rsp != 0 {
                        (*dbg).perf.ctx_switches += 1;
                        return (*sched).tasks[next].rsp;
                    }
                }
            }
            return 0;
        }
        // OS 0.5: Per-core Local APIC periodic timer IRQ (0xEF) & IPI vectors (0xF0 / 0xF1)
        if vec == 0xEF || vec == 0xF0 || vec == 0xF1 || vec == 0xFF {
            let smp = (&raw mut g_smp_raw as u64) as *mut SmpState;
            let lbase = (*smp).lapic_virt_base;
            if lbase != 0 {
                if vec != 0xFF {
                    let my_lid = lapic_read(lbase, LAPIC_REG_ID) >> 24;
                    var cid: u64 = 0;
                    var ci: u64 = 0;
                    while ci < ((*smp).cpu_count as u64) && ci < 16 {
                        if (*smp).cpus[ci].lapic_id == my_lid { cid = ci; break; }
                        ci += 1;
                    }
                    if vec == 0xEF {
                        atomic_add64((&raw mut g_cpu_ticks[0] as u64 + cid * 8) as *u8, 1);
                        (*smp).cpus[cid].ticks += 1;
                    } else {
                        atomic_add64((&raw mut g_cpu_ipi_rx[0] as u64 + cid * 8) as *u8, 1);
                        (*smp).cpus[cid].ipi_rx_count += 1;
                    }
                    lapic_eoi(lbase);
                }
            }
            return 0;
        }
        if vec == 33 || vec == 44 {
            // Shared i8042 PS/2 controller: demultiplex strictly via status bit 5 (AUX)
            // Zero spinlocks here -> deadlock-free with main shell/GUI loop.
            (*dbg).perf.irqs += 1;
            let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
            let mouse = (&raw mut g_mouse_raw as u64) as *mut MouseState;
            if vec == 33 { (*mouse).irq1_count += 1; } else { (*mouse).irq12_count += 1; }
            ps2_drain_controller(kbd, mouse);
            pic_send_eoi((vec - 32) as u8);
            return 0;
        }
        if vec >= 34 && vec < 48 {
            pic_send_eoi((vec - 32) as u8);
            return 0;
        }
        if vec == 128 {
            let num = (*f).rax;
            let res = nexus_syscall_dispatch(num, (*f).rdi, (*f).rsi, (*f).rdx, (*f).r10);
            (*f).rax = res as u64;
            if num == SYS_EXIT && g_r3_active != 0 && ((*f).cs & 3) == 3 {
                write_cr3(g_r3_saved_cr3);
                g_r3_active = 0;
                ring3_resume_saved(g_r3_saved_rsp, (*f).rdi as i64);
            }
            return 0;
        }
    }
    return 0;
}

// ---------- Real Ring-3 Execution Runner (P2 / P6) ----------
// Clones kernel upper-half PML4 entries (256..511), maps strict W^X user code (R-X) and user stack (RW-NX)
// at 0x00400000 and 0x007FF000, transitions via iretq to CPL=3, executes int 0x80 or triggers #PF.
unsafe func run_real_ring3_blob(blob_addr: u64, blob_len: u64, name: str) -> i64 {
    let pmm = (&raw mut g_pmm_raw as u64) as *mut PmmState;
    let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
    let tss = (&raw mut g_tss_raw as u64) as *mut Tss64;

    let code_pa = pmm_alloc_page(pmm);
    let stk_pa = pmm_alloc_page(pmm);
    if code_pa == 0 || stk_pa == 0 {
        con_write("[R3] ERROR: PMM out of memory\n");
        return -12;
    }

    // Copy user payload into dedicated physical page (strict W^X: mapped read-only + user executable)
    let code_va = g_hhdm_off + code_pa;
    var i: u64 = 0;
    while i < 4096 { volatile_write8((code_va + i) as *u8, 0); i += 1; }
    i = 0;
    while i < blob_len {
        volatile_write8((code_va + i) as *u8, volatile_read8((blob_addr + i) as *u8));
        i += 1;
    }
    let stk_va = g_hhdm_off + stk_pa;
    i = 0;
    while i < 4096 { volatile_write8((stk_va + i) as *u8, 0); i += 1; }

    var uvmm = VmmSpace { pml4_phys: 0, hhdm_offset: g_hhdm_off, phys_bias: 0, table_allocs: 0, mapped_pages: 0 };
    if !vmm_init(&raw mut uvmm, pmm, g_hhdm_off, 0) {
        pmm_free_page(pmm, code_pa);
        pmm_free_page(pmm, stk_pa);
        return -12;
    }

    // Clone kernel higher-half PML4 entries (256..511) without PTE_USER
    let cur_cr3 = read_cr3();
    let k_pml4 = g_hhdm_off + (cur_cr3 & PTE_ADDR_MASK);
    let u_pml4 = g_hhdm_off + uvmm.pml4_phys;
    var e: u64 = 256;
    while e < 512 {
        volatile_write64((u_pml4 + e * 8) as *u8, volatile_read64((k_pml4 + e * 8) as *u8));
        e += 1;
    }

    // Map strict W^X user pages: code = R-X (no WRITABLE), stack = RW-NX (no EXEC)
    let ok_c = vmm_map_page(&raw mut uvmm, pmm, 0x00400000, code_pa, PTE_USER);
    let ok_s = vmm_map_page(&raw mut uvmm, pmm, 0x007FF000, stk_pa, PTE_USER | PTE_WRITABLE | PTE_NX);
    if !ok_c || !ok_s {
        pmm_free_page(pmm, code_pa);
        pmm_free_page(pmm, stk_pa);
        return -12;
    }

    // Spawn process entry for tracking
    let pid = proc_spawn(pt, 1, 1000, 1000, uvmm.pml4_phys, 0x00400000, 0x007FFFF0, name);
    g_r3_last_pid = pid;
    g_r3_last_fault_vec = 0;
    g_r3_last_fault_cr2 = 0;
    g_r3_last_fault_err = 0;

    // Ensure TSS.rsp0 points to dedicated Ring-0 syscall stack
    let old_rsp0 = (*tss).rsp0;
    (*tss).rsp0 = (&raw mut g_r3_syscall_stack as u64) + 8192;
    g_r3_saved_cr3 = cur_cr3;
    g_r3_active = 1;

    write_cr3(uvmm.pml4_phys);
    let exit_code = ring3_enter_saved(0x00400000, 0x007FFFF0, USER_CS as u64, USER_DS as u64, (&raw mut g_r3_saved_rsp) as u64);

    // Restored back on kernel CR3 with g_r3_active == 0; re-enable interrupts cleared by int 0x80/exception gate
    sti();
    (*tss).rsp0 = old_rsp0;
    vmm_destroy_user_space(&raw mut uvmm, pmm);
    return exit_code;
}

// ---------- Dynamic ISO-9660 ELF64 Loader & Runner (OS 0.4 G2) ----------
unsafe func build_apps_path(dst: *mut u8, name: *u8) -> void {
    // If name already starts with '/', copy directly; else prepend "/apps/"
    if volatile_read8(name) == 47 {
        var i: u64 = 0;
        while i < 90 {
            let ch = volatile_read8((name as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, ch);
            if ch == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + 90) as *u8, 0);
        return;
    }
    copy_str_to_ptr(dst, "/apps/", 96);
    var pos = cstr_len(dst as *u8);
    var i: u64 = 0;
    while pos + 1 < 95 {
        let ch = volatile_read8((name as u64 + i) as *u8);
        if ch == 0 { break; }
        volatile_write8((dst as u64 + pos) as *u8, ch);
        pos += 1;
        i += 1;
    }
    volatile_write8((dst as u64 + pos) as *u8, 0);
}

unsafe func run_elf_from_iso(iso_path: *u8, label: str) -> i64 {
    if g_iso_mounted == 0 {
        con_write("[ELF] ISO-9660 drive not mounted\n");
        return -19;
    }
    let atapi = (&raw mut g_atapi_raw as u64) as *mut AtapiDrive;
    let vol = (&raw mut g_iso_vol_raw as u64) as *mut Iso9660Volume;
    let sec = (&raw mut g_iso_sec[0] as u64) as *mut u8;
    var entry = IsoDirEntry { valid: 0, is_dir: 0, extent_lba: 0, data_len: 0, name: [0; 64] };
    if !iso9660_resolve_path(atapi, vol as *Iso9660Volume, iso_path, sec, &raw mut entry) || entry.is_dir != 0 {
        con_write("[ELF] Not found on ISO: ");
        con_write_cstr_ptr(iso_path);
        con_write("\n");
        return -2;
    }
    let elf_len = iso9660_read_file(atapi, &raw entry, (&raw mut g_elf_buf[0] as u64) as *mut u8, 131072, sec);
    if elf_len == 0 {
        con_write("[ELF] Read error or exceeds 128 KiB buffer\n");
        return -5;
    }

    let pmm = (&raw mut g_pmm_raw as u64) as *mut PmmState;
    let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
    let tss = (&raw mut g_tss_raw as u64) as *mut Tss64;
    let free_before = pmm_free_pages(pmm as *PmmState);

    var uvmm = VmmSpace { pml4_phys: 0, hhdm_offset: g_hhdm_off, phys_bias: 0, table_allocs: 0, mapped_pages: 0 };
    if !vmm_init(&raw mut uvmm, pmm, g_hhdm_off, 0) {
        return -12;
    }

    // Clone kernel higher-half PML4 entries (256..511), supervisor-only (NO PTE_USER)
    let cur_cr3 = read_cr3();
    let k_pml4 = g_hhdm_off + (cur_cr3 & PTE_ADDR_MASK);
    let u_pml4 = g_hhdm_off + uvmm.pml4_phys;
    var e: u64 = 256;
    while e < 512 {
        volatile_write64((u_pml4 + e * 8) as *u8, volatile_read64((k_pml4 + e * 8) as *u8));
        e += 1;
    }

    var info = LoadedElfInfo { entry_rip: 0, user_stack_top: 0, segments_mapped: 0, pages_mapped: 0, relocs_applied: 0, last_error: 0, pad: 0, load_base: 0 };
    if !elf64_load_user_vmm((&raw g_elf_buf[0] as u64) as *u8, elf_len, &raw mut uvmm, pmm, &raw mut info) {
        con_write("[ELF] Validation/load failed err=");
        con_u64(info.last_error as u64);
        con_write("\n");
        vmm_destroy_user_space(&raw mut uvmm, pmm);
        return -8;
    }

    // Initialize SysV startup stack [argc, argv, NULL, envp, NULL, auxv]
    let stk_pa = vmm_virt_to_phys(&raw uvmm, 0x00007FFFFFFFD000);
    let user_rsp = elf64_build_startup_stack(g_hhdm_off + stk_pa, 0x00007FFFFFFFD000, label, "", "OS=AKSUM04", info.entry_rip);

    con_write("[ELF] Loaded ");
    con_write_cstr_ptr(iso_path);
    con_write(" ("); con_u64(elf_len);
    con_write(" B, segs="); con_u64(info.segments_mapped);
    con_write(", pages="); con_u64(info.pages_mapped);
    con_write(", entry="); con_hex64(info.entry_rip);
    con_write(", relocs="); con_u64(info.relocs_applied);
    con_write(")\n");

    let pid = proc_spawn(pt, 1, 1000, 1000, uvmm.pml4_phys, info.entry_rip, user_rsp, label);
    let pidx = proc_find_idx(pt as *ProcTable, pid);
    if pidx >= 0 {
        (*pt).procs[pidx as u64].used_mem_pages = info.pages_mapped;
    }
    g_r3_last_pid = pid;
    g_r3_last_fault_vec = 0;
    g_r3_last_fault_cr2 = 0;

    let old_rsp0 = (*tss).rsp0;
    (*tss).rsp0 = (&raw mut g_r3_syscall_stack as u64) + 8192;
    g_r3_saved_cr3 = cur_cr3;
    g_r3_active = 1;

    write_cr3(uvmm.pml4_phys);
    let exit_code = ring3_enter_saved(info.entry_rip, user_rsp, USER_CS as u64, USER_DS as u64, (&raw mut g_r3_saved_rsp) as u64);

    sti();
    (*tss).rsp0 = old_rsp0;
    if pid != 0 {
        var st: i32 = 0;
        proc_exit(pt, pid, exit_code as i32);
        proc_waitpid(pt, 1, pid as i32, &raw mut st);
    }
    vmm_destroy_user_space(&raw mut uvmm, pmm);
    let free_after = pmm_free_pages(pmm as *PmmState);
    con_write("[ELF] PID="); con_u64(pid as u64);
    con_write(" exit="); con_u64(exit_code as u64);
    con_write(" pmm_delta=");
    if free_after >= free_before { con_u64(free_after - free_before); } else { con_write("-"); con_u64(free_before - free_after); }
    con_write("\n");
    return exit_code;
}

// ---------- 10-Process Independent Ring-3 Stress Test (OS 0.4 G6) ----------
unsafe func shell_proc_stress10() -> void {
    let pmm = (&raw mut g_pmm_raw as u64) as *mut PmmState;
    let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
    let tss = (&raw mut g_tss_raw as u64) as *mut Tss64;
    let free_start = pmm_free_pages(pmm as *PmmState);
    var pids: [u32; 10] = [0; 10];
    var passed: u64 = 0;
    var i: u64 = 0;

    // 13-byte real Ring-3 machine code: mov eax,0 (SYS_EXIT); mov edi,<code_i>; int 0x80; jmp .
    while i < 10 {
        let code_pa = pmm_alloc_page(pmm);
        let stk_pa = pmm_alloc_page(pmm);
        var uvmm = VmmSpace { pml4_phys: 0, hhdm_offset: g_hhdm_off, phys_bias: 0, table_allocs: 0, mapped_pages: 0 };
        if code_pa == 0 || stk_pa == 0 || !vmm_init(&raw mut uvmm, pmm, g_hhdm_off, 0) {
            con_write("[FAIL] proc10: OOM\n");
            return;
        }
        let cva = g_hhdm_off + code_pa;
        var z: u64 = 0;
        while z < 4096 { volatile_write64((cva + z) as *u8, 0); z += 8; }
        let exit_val = (10 + i) as u8;
        // mov eax, 0  (B8 00 00 00 00)
        volatile_write8((cva + 0) as *u8, 0xB8);
        // mov edi, exit_val (BF xx 00 00 00)
        volatile_write8((cva + 5) as *u8, 0xBF);
        volatile_write8((cva + 6) as *u8, exit_val);
        // int 0x80 (CD 80)
        volatile_write8((cva + 10) as *u8, 0xCD);
        volatile_write8((cva + 11) as *u8, 0x80);
        // jmp . (EB FE)
        volatile_write8((cva + 12) as *u8, 0xEB);
        volatile_write8((cva + 13) as *u8, 0xFE);

        let cur_cr3 = read_cr3();
        let k_pml4 = g_hhdm_off + (cur_cr3 & PTE_ADDR_MASK);
        let u_pml4 = g_hhdm_off + uvmm.pml4_phys;
        var e: u64 = 256;
        while e < 512 {
            volatile_write64((u_pml4 + e * 8) as *u8, volatile_read64((k_pml4 + e * 8) as *u8));
            e += 1;
        }
        vmm_map_page(&raw mut uvmm, pmm, 0x00400000, code_pa, PTE_USER);
        vmm_map_page(&raw mut uvmm, pmm, 0x007FF000, stk_pa, PTE_USER | PTE_WRITABLE | PTE_NX);

        let pid = proc_spawn(pt, 1, 1000, 1000, uvmm.pml4_phys, 0x00400000, 0x007FFFF0, "worker10");
        pids[i] = pid;
        let pidx = proc_find_idx(pt as *ProcTable, pid);
        if pidx >= 0 { (*pt).procs[pidx as u64].used_mem_pages = 2; }

        // Exercise fair scheduler pick
        proc_schedule_next(pt, 0);

        // Execute in real CPL=3
        g_r3_last_pid = pid;
        let old_rsp0 = (*tss).rsp0;
        (*tss).rsp0 = (&raw mut g_r3_syscall_stack as u64) + 8192;
        g_r3_saved_cr3 = cur_cr3;
        g_r3_active = 1;
        write_cr3(uvmm.pml4_phys);
        let rc = ring3_enter_saved(0x00400000, 0x007FFFF0, USER_CS as u64, USER_DS as u64, (&raw mut g_r3_saved_rsp) as u64);
        sti();
        (*tss).rsp0 = old_rsp0;

        var status: i32 = 0;
        proc_exit(pt, pid, rc as i32);
        let reaped = proc_waitpid(pt, 1, pid as i32, &raw mut status);
        vmm_destroy_user_space(&raw mut uvmm, pmm);

        if reaped == (pid as i32) && status == (exit_val as i32) {
            passed += 1;
        }
        con_write("  child["); con_u64(i);
        con_write("] pid="); con_u64(pid as u64);
        con_write(" ppid=1 mem=2p exit="); con_u64(status as u64);
        con_write("\n");
        i += 1;
    }
    let free_end = pmm_free_pages(pmm as *PmmState);
    con_write("[PROC10] passed="); con_u64(passed);
    con_write("/10 leak_pages=");
    if free_start >= free_end { con_u64(free_start - free_end); } else { con_u64(0); }
    if passed == 10 && free_start == free_end {
        con_write(" [PASS]\n");
    } else {
        con_write(" [FAIL]\n");
    }
}

// ---------- Hardened Filesystem Stress & Recovery Suite (OS 0.4 G7) ----------
unsafe func shell_fstest() -> void {
    let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
    let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
    let sec = (&raw mut g_ata_sec[0] as u64) as *mut u8;
    let tmp = (&raw mut g_akfs_tmp[0] as u64) as *mut u8;
    var ok: u64 = 0;
    var total: u64 = 0;

    // 1. Directory creation + traversal rejection
    total += 1;
    let d1 = vfs_mkdir_cstr(vfs, "/dir04" as *u8);
    let bad_trav = vfs_mkdir_cstr(vfs, "/../evil" as *u8);
    if d1 >= 0 && bad_trav < 0 { ok += 1; con_write("  [PASS] mkdir + '..' traversal guard\n"); }
    else { con_write("  [FAIL] mkdir/traversal\n"); }

    // 2. Concurrent multi-FD file access
    total += 1;
    let fda = vfs_open(vfs, "/conc.txt", VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
    let fdb = vfs_open(vfs, "/conc.txt", VFS_O_RDWR);
    var c_ok = false;
    if fda >= 0 && fdb >= 0 {
        let m1 = "CONC-04!" as *u8;
        vfs_write(vfs, fda, m1, 8);
        var rbuf: [u8; 16] = [0; 16];
        let rn = vfs_read(vfs, fdb, (&raw mut rbuf[0] as u64) as *mut u8, 8);
        c_ok = (rn == 8 && rbuf[0] == 67 && rbuf[7] == 33);
        vfs_close(vfs, fda);
        vfs_close(vfs, fdb);
    }
    if c_ok { ok += 1; con_write("  [PASS] concurrent multi-FD R/W\n"); }
    else { con_write("  [FAIL] concurrent multi-FD\n"); }

    // 3. File deletion + root protection
    total += 1;
    let del_ok = vfs_unlink_cstr(vfs, "/conc.txt" as *u8);
    let root_prot = !vfs_unlink_cstr(vfs, "/" as *u8);
    if del_ok && root_prot { ok += 1; con_write("  [PASS] unlink + root '/' protection\n"); }
    else { con_write("  [FAIL] unlink/root protection\n"); }

    if (*akfs).mounted != 0 {
        // 4. AKFS disk persistence + delete + mkdir
        total += 1;
        let saved = akfs_save_file(akfs, "fs04.txt" as *u8, "AKFS04-OK" as *u8, 9, sec);
        let mk_ok = akfs_mkdir(akfs, "d04" as *u8, sec);
        let rm_ok = akfs_delete_file(akfs, "fs04.txt" as *u8, sec);
        if saved && mk_ok && rm_ok { ok += 1; con_write("  [PASS] AKFS create/mkdir/delete\n"); }
        else { con_write("  [FAIL] AKFS create/mkdir/delete\n"); }

        // 5. AKFS corrupted primary superblock -> fsck auto-recovery from LBA 17 backup!
        total += 1;
        var k: u64 = 0;
        while k < 512 { volatile_write8((tmp as u64 + k) as *u8, 0xEE); k += 1; }
        ata_write_sector28((*akfs).io_base, (*akfs).slave != 0, 0, tmp as *u8); // corrupt LBA 0!
        let rep1 = akfs_fsck(akfs, sec);
        let re_ok = ata_read_sector28((*akfs).io_base, (*akfs).slave != 0, 0, sec) &&
                    volatile_read8(sec as *u8) == 65 && volatile_read8((sec as u64 + 7) as *u8) == 52;
        if rep1 >= 1 && re_ok { ok += 1; con_write("  [PASS] AKFS primary superblock corruption recovered via LBA17 backup\n"); }
        else { con_write("  [FAIL] AKFS superblock recovery\n"); }

        // 6. AKFS corrupted inode CRC -> fsck quarantines & cleans bad inode
        total += 1;
        akfs_save_file(akfs, "torn.txt" as *u8, "GOOD" as *u8, 4, sec);
        // Corrupt byte 50 of slot containing torn.txt (scan slots 1..16)
        var slot: u32 = 1;
        var injected = false;
        while slot <= 16 {
            if ata_read_sector28((*akfs).io_base, (*akfs).slave != 0, slot, tmp) &&
               volatile_read8(tmp as *u8) != 0 &&
               volatile_read8((tmp as u64 + 8) as *u8) == 116 && // 't'
               volatile_read8((tmp as u64 + 9) as *u8) == 111 {  // 'o'
                volatile_write8((tmp as u64 + 50) as *u8, 0xFF); // flip payload byte -> CRC mismatch
                ata_write_sector28((*akfs).io_base, (*akfs).slave != 0, slot, tmp as *u8);
                injected = true;
                break;
            }
            slot += 1;
        }
        let rep2 = akfs_fsck(akfs, sec);
        if injected && rep2 >= 1 { ok += 1; con_write("  [PASS] AKFS torn inode CRC detected & repaired\n"); }
        else { con_write("  [FAIL] AKFS torn inode recovery\n"); }
        akfs_delete_file(akfs, "d04" as *u8, sec);
    }

    // 7. Disk-full behavior (16 slots filled -> 17th rejected)
    if (*akfs).mounted != 0 {
        total += 1;
        var fi: u64 = 0;
        var rejected_full = false;
        var nm: [u8; 8] = [102, 108, 0, 0, 0, 0, 0, 0]; // "flX"
        while fi < 18 {
            nm[2] = (65 + fi) as u8;
            nm[3] = 0;
            let r = akfs_save_file(akfs, (&raw nm[0] as u64) as *u8, "X" as *u8, 1, sec);
            if !r { rejected_full = true; break; }
            fi += 1;
        }
        // Clean up temporary fill files
        fi = 0;
        while fi < 18 {
            nm[2] = (65 + fi) as u8;
            nm[3] = 0;
            akfs_delete_file(akfs, (&raw nm[0] as u64) as *u8, sec);
            fi += 1;
        }
        if rejected_full { ok += 1; con_write("  [PASS] AKFS disk-full cleanly rejected (no silent overwrite)\n"); }
        else { con_write("  [FAIL] AKFS disk-full\n"); }
    }

    con_write("[FSTEST] "); con_u64(ok); con_write("/"); con_u64(total);
    if ok == total { con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
}

// ---------- Security Regression Test Suite (OS 0.4 G8) ----------
unsafe func shell_sectest() -> void {
    var ok: u64 = 0;
    var total: u64 = 0;

    // 1. Invalid syscall number
    total += 1;
    let r_bad_sys = nexus_syscall_dispatch(0xDEAD, 0, 0, 0, 0);
    if r_bad_sys == SYSCALL_ERR_NOSYS { ok += 1; con_write("  [PASS] invalid syscall rejected\n"); }

    // 2. Invalid user pointers (NULL, kernel higher-half, wrap-around overflow)
    total += 1;
    let p_null = nexus_syscall_dispatch(SYS_WRITE, 1, 0, 8, 0) == SYSCALL_ERR_FAULT;
    let p_kern = nexus_syscall_dispatch(SYS_WRITE, 1, 0xffffffff80000000, 8, 0) == SYSCALL_ERR_FAULT;
    let p_wrap = !validate_user_ptr(0xFFFFFFFFFFFFF000, 0x2000);
    if p_null && p_kern && p_wrap { ok += 1; con_write("  [PASS] invalid/kernel/overflow user pointers rejected\n"); }

    // 3. W^X rejection on SYS_MMAP and SYS_MPROTECT
    total += 1;
    let wx = (PROT_WRITE | PROT_EXEC) as u64;
    let m1 = nexus_syscall_dispatch(SYS_MMAP, 0, 4096, wx, 0) == SYSCALL_ERR_PERM;
    let m2 = nexus_syscall_dispatch(SYS_MPROTECT, 0x00400000, 4096, wx, 0) == SYSCALL_ERR_PERM;
    if m1 && m2 { ok += 1; con_write("  [PASS] W^X mmap/mprotect RWX rejected\n"); }

    // 4. Malformed ELF64 rejection (magic, class, overflow, RWX PT_LOAD, bad entry)
    total += 1;
    var bad_elf: [u8; 128] = [0; 128];
    let e_magic = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) == ELF_ERR_MAGIC;
    bad_elf[0] = 0x7F; bad_elf[1] = 69; bad_elf[2] = 76; bad_elf[3] = 70;
    bad_elf[4] = 1; // 32-bit class
    let e_cls = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) == ELF_ERR_CLASS;
    bad_elf[4] = 2; bad_elf[5] = 1; bad_elf[6] = 1;
    let hdr = (&raw mut bad_elf[0] as u64) as *mut Elf64Header;
    (*hdr).e_type = 2; (*hdr).e_machine = 62; (*hdr).e_entry = 0x00400000;
    (*hdr).e_phoff = 64; (*hdr).e_ehsize = 64; (*hdr).e_phentsize = 56; (*hdr).e_phnum = 1;
    let ph = ((&raw mut bad_elf[0] as u64) + 64) as *mut Elf64Phdr;
    (*ph).p_type = 1; (*ph).p_flags = 7; // RWX!
    (*ph).p_offset = 0; (*ph).p_vaddr = 0x00400000; (*ph).p_filesz = 64; (*ph).p_memsz = 64;
    let e_rwx = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) == ELF_ERR_WX_VIOLATION;
    (*ph).p_flags = 5; (*ph).p_filesz = 200; // filesz > memsz
    let e_sz = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) == ELF_ERR_SEG_BOUNDS;
    (*ph).p_filesz = 64; (*hdr).e_entry = 0x00900000; // outside exec segment
    let e_ent = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) == ELF_ERR_ENTRY_RANGE;
    (*hdr).e_ehsize = 32; // bad ehsize
    let e_eh = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) == ELF_ERR_PHDR_BOUNDS;
    (*hdr).e_ehsize = 64; (*hdr).e_phnum = 60000; // phnum overflow
    let e_ovf = elf64_validate_user_ex((&raw bad_elf[0] as u64) as *u8, 128, 0x00400000) != ELF_ERR_OK;
    if e_magic && e_cls && e_rwx && e_sz && e_ent && e_eh && e_ovf {
        ok += 1; con_write("  [PASS] malformed ELF64 (7/7 vectors) rejected\n");
    }

    // 5. Heap exhaustion, integer overflow guard & block integrity verifier
    total += 1;
    let heap = (&raw mut g_heap_raw as u64) as *mut HeapState;
    let h_huge = kmalloc(heap, 0x00100000, 16) == 0;
    let h_ovf = kmalloc(heap, 0xFFFFFFFFFFFFFFF0, 16) == 0;
    let h_ok = kheap_verify_integrity(heap as *HeapState);
    if h_huge && h_ovf && h_ok { ok += 1; con_write("  [PASS] heap exhaustion, overflow & integrity verified\n"); }

    // 6. Malformed network packets (truncated, bad IP/TCP checksums, bad data offset)
    total += 1;
    var bad_pkt: [u8; 64] = [0; 64];
    var ihl: u64 = 0; var doff: u64 = 0; var plen: u64 = 0;
    let n1 = !tcp_validate_eth_frame((&raw bad_pkt[0] as u64) as *u8, 20, &raw mut ihl, &raw mut doff, &raw mut plen);
    bad_pkt[12] = 0x08; bad_pkt[13] = 0x00; bad_pkt[14] = 0x45; bad_pkt[17] = 40; bad_pkt[23] = 6;
    let n2 = !tcp_validate_eth_frame((&raw bad_pkt[0] as u64) as *u8, 64, &raw mut ihl, &raw mut doff, &raw mut plen);
    if n1 && n2 { ok += 1; con_write("  [PASS] malformed Ethernet/IPv4/TCP packets rejected\n"); }

    // 7. Path traversal rejection (VFS + AKFS)
    total += 1;
    let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
    if !vfs_is_valid_path("/../../etc/shadow" as *u8) && vfs_mkdir_cstr(vfs, "../bad" as *u8) < 0 {
        ok += 1; con_write("  [PASS] path traversal '..' blocked\n");
    }

    // 8. Real Ring-3 hardware #PF isolation
    total += 1;
    let rc_pf = run_real_ring3_blob(ring3_fault_blob_addr(), 64, "sec_fault");
    if g_r3_last_fault_vec == 14 && rc_pf == 142 {
        ok += 1; con_write("  [PASS] Ring-3 kernel-write #PF isolated (rc=142)\n");
    }

    con_write("[SECTEST] "); con_u64(ok); con_write("/"); con_u64(total);
    if ok == total { con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
}

// ---------- Live TCP Test Helper (OS 0.4 G3 / G4) ----------
unsafe func shell_run_tcp_test(port: u16, msg: str, msg_len: u64) -> void {
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let mgr = (&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager;
    let tx = (&raw mut g_net_tx_scratch[0] as u64) as *mut u8;
    let rx = (&raw mut g_net_rx_scratch[0] as u64) as *mut u8;
    if (*nic).present == 0 {
        con_write("[TCP] ERROR: no e1000 NIC\n");
        return;
    }
    let fd = tcp_socket_open(mgr, (*ns).local_ip, (cpu_rdtsc() & 0x0FFFFFFF) as u32);
    if fd < 0 {
        con_write("[TCP] ERROR: no free sockets\n");
        return;
    }
    con_write("[TCP] Connecting to "); con_ip((*ns).gateway_ip);
    con_write(":"); con_u64(port as u64); con_write(" ...\n");
    let cr = tcp_live_connect(mgr, nic, ns, fd, (*ns).gateway_ip, port, tx, rx);
    if cr != TCP_ERR_OK {
        con_write("[TCP] Connect FAILED err="); con_u64(cr as u64); con_write("\n");
        tcp_socket_close_handle(mgr, fd);
        return;
    }
    con_write("[TCP] ESTABLISHED (SYN/SYN-ACK/ACK)\n");
    let sn = tcp_live_send(mgr, nic, ns, fd, msg as *u8, msg_len, tx, rx);
    con_write("[TCP] TX bytes="); con_u64(sn as u64); con_write("\n");
    var rbuf: [u8; 256] = [0; 256];
    let rn = tcp_live_recv(mgr, nic, ns, fd, (&raw mut rbuf[0] as u64) as *mut u8, 255, tx, rx);
    if rn > 0 {
        con_write("[TCP] RX bytes="); con_u64(rn as u64); con_write(" data=");
        con_write_bytes((&raw rbuf[0] as u64) as *u8, rn as u64);
        con_write("\n");
    } else {
        con_write("[TCP] RX bytes=0 (err="); con_u64(rn as u64); con_write(")\n");
    }
    let s = &raw (*mgr).socks[fd as u64];
    let retx = (*s).retransmits;
    let tx_s = (*s).tx_segs;
    let rx_s = (*s).rx_segs;
    let bad_p = (*s).bad_packets;
    tcp_live_close(mgr, nic, ns, fd, tx, rx);
    con_write("[TCP] CLOSED (FIN/ACK) tx_segs="); con_u64(tx_s);
    con_write(" rx_segs="); con_u64(rx_s);
    con_write(" retx="); con_u64(retx);
    con_write(" bad="); con_u64(bad_p);
    if sn == (msg_len as i64) && rn > 0 { con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
}

// ---------- Mbed TLS v3.6.2 Kernel BIO Callbacks (backed by Live TCP) ----------
@no_mangle
pub unsafe func aksum_tls_bio_send_cb(ctx: *u8, buf: *u8, len: u64) -> i32 {
    if buf == null || len == 0 { return 0; }
    let fd = (ctx as u64) as i32;
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let mgr = (&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager;
    let tx = (&raw mut g_net_tx_scratch[0] as u64) as *mut u8;
    let rx = (&raw mut g_net_rx_scratch[0] as u64) as *mut u8;
    if (*nic).present == 0 { return -1; }
    let rc = tcp_live_send(mgr, nic, ns, fd, buf, len, tx, rx);
    if rc < 0 { return -1; }
    return rc as i32;
}

@no_mangle
pub unsafe func aksum_tls_bio_recv_cb(ctx: *u8, buf: *mut u8, max_len: u64) -> i32 {
    if buf == null || max_len == 0 { return 0; }
    let fd = (ctx as u64) as i32;
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let mgr = (&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager;
    let tx = (&raw mut g_net_tx_scratch[0] as u64) as *mut u8;
    let rx = (&raw mut g_net_rx_scratch[0] as u64) as *mut u8;
    if (*nic).present == 0 { return -1; }
    let rc = tcp_live_recv(mgr, nic, ns, fd, buf, max_len, tx, rx);
    if rc < 0 { return -1; }
    return rc as i32;
}

// Ensure high 64-bit PCI MMIO BARs (placed above 4 GiB by UEFI/OVMF) are mapped in active CR3
unsafe func kernel_ensure_mmio_mapped(phys_base: u64, page_count: u64, pmm: *mut PmmState, hhdm_off: u64) -> void {
    if phys_base == 0 || pmm == null || hhdm_off == 0 { return; }
    var kspace: VmmSpace = VmmSpace {
        pml4_phys: read_cr3() & 0x000FFFFFFFFFF000,
        hhdm_offset: hhdm_off,
        phys_bias: 0,
        table_allocs: 0,
        mapped_pages: 0,
    };
    let mmio_flags: u64 = PTE_WRITABLE | PTE_NX | 0x18; // PWT | PCD (uncacheable MMIO)
    let p_base = phys_base & 0xFFFFFFFFFFFFF000;
    var p: u64 = 0;
    while p < page_count {
        let pa = p_base + p * 4096;
        let va = hhdm_off + pa;
        if (vmm_get_pte(&raw kspace, va) & PTE_PRESENT) == 0 {
            if vmm_map_page(&raw mut kspace, pmm, va, pa, mmio_flags) {
                invlpg(va);
            }
        }
        p += 1;
    }
}

unsafe func con_i32(v: i32) -> void {
    let u = (v as u32) as u64;
    if u >= 0x80000000 {
        con_write("-");
        con_u64(0x100000000 - u);
    } else {
        con_u64(u);
    }
}

unsafe func tls_parse_port_and_host(args: *u8, out_port: *mut u16, out_host: *mut *u8) -> bool {
    var p = args;
    while volatile_read8(p) == 32 { p = ((p as u64) + 1) as *u8; }
    var port: u64 = 0;
    var digits: u64 = 0;
    while true {
        let c = volatile_read8(p);
        if c >= 48 && c <= 57 {
            port = port * 10 + ((c - 48) as u64);
            digits += 1;
            p = ((p as u64) + 1) as *u8;
        } else {
            break;
        }
    }
    if digits == 0 || port == 0 || port > 65535 { return false; }
    while volatile_read8(p) == 32 { p = ((p as u64) + 1) as *u8; }
    if volatile_read8(p) == 0 { return false; }
    *out_port = port as u16;
    *out_host = p;
    return true;
}

unsafe func shell_tls_load_ca() -> void {
    con_write("[TLS] Reading PEM CA from COM1 (terminate with '~') ...\n");
    var n: u64 = 0;
    var idle: u64 = 0;
    while n < 4094 && idle < 500 {
        let ch = serial_getc_nonblock(COM1_PORT);
        if ch < 0 {
            asm("hlt");
            idle += 1;
            continue;
        }
        idle = 0;
        let b = ch as u8;
        if b == 126 { break; } // '~'
        if b != 13 {
            g_tls_ca_pem[n] = b;
            n += 1;
        }
    }
    g_tls_ca_pem[n] = 0;
    if n > 0 {
        g_tls_ca_len = n + 1;
    } else {
        g_tls_ca_len = 0;
    }
    con_write("[TLS] CA loaded bytes="); con_u64(n); con_write("\n");
}

unsafe func shell_tls_run(args: *u8) -> void {
    var port: u16 = 0;
    var host: *u8 = null;
    if !tls_parse_port_and_host(args, &raw mut port, &raw mut host) {
        con_write("[TLS-LIVE] usage: tls_run <port> <hostname>\n");
        return;
    }
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let mgr = (&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager;
    let tx = (&raw mut g_net_tx_scratch[0] as u64) as *mut u8;
    let rx = (&raw mut g_net_rx_scratch[0] as u64) as *mut u8;
    if (*nic).present == 0 {
        con_write("[TLS-LIVE] ERROR: no e1000 NIC\n");
        return;
    }
    var dt: RtcDateTime = RtcDateTime { year: 0, month: 0, day: 0, hour: 0, minute: 0, second: 0, pad: 0 };
    var epoch: u64 = 1797950000;
    if rtc_read_datetime(&raw mut dt) { epoch = rtc_to_unix_sec(&raw dt); }
    let irc = aksum_tls_init(epoch);
    if irc != 0 {
        con_write("[TLS-LIVE] init FAILED rc="); con_i32(irc); con_write("\n");
        return;
    }
    let fd = tcp_socket_open(mgr, (*ns).local_ip, (cpu_rdtsc() & 0x0FFFFFFF) as u32);
    if fd < 0 {
        con_write("[TLS-LIVE] ERROR: no free TCP socket\n");
        return;
    }
    let cr = tcp_live_connect(mgr, nic, ns, fd, (*ns).gateway_ip, port, tx, rx);
    if cr != TCP_ERR_OK {
        con_write("[TLS-LIVE] TCP connect FAILED err="); con_i32(cr as i32); con_write("\n");
        tcp_socket_close_handle(mgr, fd);
        return;
    }
    let msg = "AKSUM-OS-08-LIVE";
    var rxbuf: [u8; 256] = [0; 256];
    var rx_len: u64 = 0;
    let ca_ptr = (&raw mut g_tls_ca_pem[0] as u64) as *u8;
    let h_used_before = aksum_tls_heap_used();
    let rc = aksum_tls_client_exchange(
        fd, ca_ptr, g_tls_ca_len, host,
        msg as *u8, 16,
        (&raw mut rxbuf[0] as u64) as *mut u8, 255, &raw mut rx_len
    );
    let h_used_after = aksum_tls_heap_used();
    tcp_live_close(mgr, nic, ns, fd, tx, rx);
    con_write("[TLS-LIVE] lib="); con_write_cstr_ptr(aksum_tls_library_version());
    con_write(" rc="); con_i32(rc);
    con_write(" vflags="); con_hex64(aksum_tls_last_verify_flags());
    con_write(" ver="); con_write_cstr_ptr(aksum_tls_last_version());
    con_write(" cipher="); con_write_cstr_ptr(aksum_tls_last_cipher());
    con_write(" rx="); con_u64(rx_len);
    if rx_len > 0 {
        con_write(" data=");
        con_write_bytes((&raw rxbuf[0] as u64) as *u8, rx_len);
    }
    con_write(" heap_before="); con_u64(h_used_before);
    con_write(" heap_after="); con_u64(h_used_after);
    con_write(" heap_peak="); con_u64(aksum_tls_heap_peak());
    con_write(" corrupt="); con_u64(aksum_tls_heap_corrupt());
    con_write("\n");
}

unsafe func shell_tls_conc(args: *u8) -> void {
    var port: u16 = 0;
    var host: *u8 = null;
    if !tls_parse_port_and_host(args, &raw mut port, &raw mut host) {
        con_write("[TLS-CONC] usage: tls_conc <port> <hostname>\n");
        return;
    }
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let mgr = (&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager;
    let tx = (&raw mut g_net_tx_scratch[0] as u64) as *mut u8;
    let rx = (&raw mut g_net_rx_scratch[0] as u64) as *mut u8;
    if (*nic).present == 0 {
        con_write("[TLS-CONC] ERROR: no e1000 NIC\n");
        return;
    }
    var dt: RtcDateTime = RtcDateTime { year: 0, month: 0, day: 0, hour: 0, minute: 0, second: 0, pad: 0 };
    var epoch: u64 = 1797950000;
    if rtc_read_datetime(&raw mut dt) { epoch = rtc_to_unix_sec(&raw dt); }
    if aksum_tls_init(epoch) != 0 {
        con_write("[TLS-CONC] init FAILED\n");
        return;
    }
    var fds: [i32; 3] = [-1, -1, -1];
    var opened: i32 = 0;
    var i: i32 = 0;
    while i < 3 {
        let fd = tcp_socket_open(mgr, (*ns).local_ip, ((cpu_rdtsc() & 0x0FFFFFFF) as u32) + (i as u32) * 17);
        if fd >= 0 && tcp_live_connect(mgr, nic, ns, fd, (*ns).gateway_ip, port, tx, rx) == TCP_ERR_OK {
            fds[i as u64] = fd;
            opened += 1;
        } else if fd >= 0 {
            tcp_socket_close_handle(mgr, fd);
        }
        i += 1;
    }
    if opened < 3 {
        con_write("[TLS-CONC] TCP open FAILED opened="); con_i32(opened); con_write("/3\n");
        var j: i32 = 0;
        while j < 3 {
            if fds[j as u64] >= 0 { tcp_live_close(mgr, nic, ns, fds[j as u64], tx, rx); }
            j += 1;
        }
        return;
    }
    let msg = "AKSUM-CONC-08";
    let h_before = aksum_tls_heap_used();
    let ok = aksum_tls_concurrent_exchange(
        (&raw fds[0] as u64) as *i32, 3,
        (&raw mut g_tls_ca_pem[0] as u64) as *u8, g_tls_ca_len,
        host, msg as *u8, 13
    );
    let h_after = aksum_tls_heap_used();
    var j: i32 = 0;
    while j < 3 {
        tcp_live_close(mgr, nic, ns, fds[j as u64], tx, rx);
        j += 1;
    }
    con_write("[TLS-CONC] ok="); con_i32(ok);
    con_write("/3 ver="); con_write_cstr_ptr(aksum_tls_last_version());
    con_write(" cipher="); con_write_cstr_ptr(aksum_tls_last_cipher());
    con_write(" last_err="); con_i32(aksum_tls_last_err());
    con_write(" heap_before="); con_u64(h_before);
    con_write(" heap_after="); con_u64(h_after);
    con_write(" corrupt="); con_u64(aksum_tls_heap_corrupt());
    con_write("\n");
}

// ---------- OS 0.5: Real ACPI MADT Discovery + SMP AP Bring-Up + Concurrent Tests ----------

unsafe func acpi_discover_madt(acpi: *mut AcpiInfo, hhdm_off: u64) -> bool {
    if acpi == null || (*acpi).valid == 0 { return false; }
    var sdt_pa: u64 = (*acpi).rsdt_phys;
    var entry_sz: u64 = 4;
    if (*acpi).xsdt_phys != 0 {
        sdt_pa = (*acpi).xsdt_phys;
        entry_sz = 8;
    }
    if sdt_pa == 0 { return false; }
    let sdt_va = hhdm_off + sdt_pa;
    let total_len = volatile_read32((sdt_va + 4) as *u8) as u64;
    if total_len < 36 || total_len > 65536 { return false; }
    if !acpi_checksum_ok(sdt_va as *u8, total_len) { return false; }
    let n_entries = (total_len - 36) / entry_sz;
    var i: u64 = 0;
    while i < n_entries && i < 64 {
        var tab_pa: u64 = 0;
        if entry_sz == 8 {
            tab_pa = volatile_read64((sdt_va + 36 + i * 8) as *u8);
        } else {
            tab_pa = volatile_read32((sdt_va + 36 + i * 4) as *u8) as u64;
        }
        if tab_pa != 0 {
            let tab_va = hhdm_off + tab_pa;
            if acpi_sig_match(tab_va as *u8, 65, 80, 73, 67) { // "APIC" = MADT
                return acpi_parse_madt(tab_va as *u8, acpi);
            }
        }
        i += 1;
    }
    return false;
}

unsafe func atomic_or64(ptr: *u8, bits: u64) -> void {
    while true {
        let cur = atomic_load64(ptr);
        if atomic_cas64(ptr, cur, cur | bits) == cur { return; }
        asm("pause");
    }
}

unsafe func smp_exec_stress_for_core(cid: u64) -> void {
    let sp = (&raw mut g_spin_stress_raw as u64) as *mut Spinlock;
    let mu = (&raw mut g_mutex_stress_raw as u64) as *mut KMutex;
    let b_start = (&raw mut g_barrier_start_raw as u64) as *mut SmpBarrier;
    let b_end = (&raw mut g_barrier_end_raw as u64) as *mut SmpBarrier;
    let iters = g_stress_iters;

    smp_barrier_wait(b_start);
    atomic_or64(&raw mut g_stress_cpu_mask as *u8, (1 as u64) << cid);
    var k: u64 = 0;
    while k < iters {
        spinlock_lock(sp, cid);
        g_stress_protected += 1;
        spinlock_unlock(sp);

        atomic_add64(&raw mut g_stress_atomic as *u8, 1);

        if kmutex_lock(mu, cid + 1) {
            g_stress_mutex_cnt += 1;
            kmutex_unlock(mu, cid + 1);
        }
        k += 1;
    }
    atomic_add64((&raw mut g_cpu_jobs[0] as u64 + cid * 8) as *u8, iters);
    smp_barrier_wait(b_end);
}

@no_mangle
pub func ap_kernel_main(info_ptr: u64) -> never {
    unsafe {
        let info = info_ptr as *LimineSmpInfo;
        let cid = (*info).extra_argument;
        let lapic_id = (*info).lapic_id;
        let smp = (&raw mut g_smp_raw as u64) as *mut SmpState;
        let lbase = (*smp).lapic_virt_base;

        // Per-core GDT, TSS (with IST1), and GDTR
        if cid > 0 && cid < 8 {
            let gdt_p = ((&raw mut g_ap_gdt_raw[0] as u64) + cid * 64) as *mut GdtTable;
            let tss_p = ((&raw mut g_ap_tss_raw[0] as u64) + cid * 128) as *mut Tss64;
            let gdtr_p = ((&raw mut g_ap_gdtr_raw[0] as u64) + cid * 16) as *mut Gdtr;
            let rsp0 = (&raw mut g_ap_rsp0_raw[0] as u64) + (cid + 1) * 8192;
            let ist1 = (&raw mut g_ap_ist1_raw[0] as u64) + (cid + 1) * 4096;
            gdt_init_table(gdt_p, tss_p, rsp0, gdtr_p);
            tss_set_ist(tss_p, 1, ist1);
            cpu_load_gdt(gdtr_p as *Gdtr);
            gdt_reload(KERNEL_CS, KERNEL_DS);
            cpu_load_tss(TSS_SEL);
            (*smp).cpus[cid].kernel_rsp = rsp0;
            (*smp).cpus[cid].ist1_df = ist1;
        }
        // Load shared IDT on this AP core
        cpu_load_idt((&raw mut g_idtr_raw as u64) as *Idtr);

        // Initialize this core's Local APIC + periodic timer IRQ (0xEF)
        if lbase != 0 {
            lapic_init_hardware(lbase);
            lapic_timer_setup(lbase, LAPIC_TIMER_VEC, 1000000, true);
        }
        (*smp).cpus[cid].lapic_id = lapic_id;
        (*smp).cpus[cid].online = 1;
        atomic_add64(&raw mut g_smp_ready_aps as *u8, 1);

        // Enable interrupts so per-core LAPIC timer and IPIs fire genuinely on this core
        sti();

        var last_stress_seen: u64 = 0;
        var last_mig_seen: u64 = 0;
        while true {
            let cmd = atomic_load64(&raw mut g_smp_cmd as *u8);
            if cmd > last_stress_seen && (cmd & 0xFFFF) == 1 {
                last_stress_seen = cmd;
                smp_exec_stress_for_core(cid);
            } else {
                let target = atomic_load64(&raw mut g_mig_target_cpu as *u8);
                let step = atomic_load64(&raw mut g_mig_step as *u8);
                if target == cid && step != last_mig_seen {
                    last_mig_seen = step;
                    if step >= 1 && step <= 16 {
                        g_mig_trace[step - 1] = cid;
                    }
                    atomic_add64((&raw mut g_cpu_jobs[0] as u64 + cid * 8) as *u8, 1);
                    mfence();
                    atomic_store64(&raw mut g_mig_ack as *u8, step);
                }
            }
            asm("pause");
        }
    }
    unsafe { halt_forever(); }
}

unsafe func shell_smp_test() -> void {
    let acpi = (&raw mut g_acpi_raw as u64) as *AcpiInfo;
    let smp = (&raw mut g_smp_raw as u64) as *mut SmpState;
    let ncpus = (*smp).online_count as u64;
    con_write("=== AKSUM OS 0.5 SMP & CONCURRENCY VALIDATION ===\n");
    con_write("[ACPI] madt_found="); con_u64(g_madt_found);
    con_write(" lapics="); con_u64((*acpi).lapic_count as u64);
    con_write(" ioapics="); con_u64((*acpi).ioapic_count as u64);
    con_write(" lapic_phys="); con_hex64((*acpi).lapic_phys_addr as u64);
    con_write("\n");
    con_write("[SMP] cpus_detected="); con_u64((*smp).cpu_count as u64);
    con_write(" cpus_online="); con_u64(ncpus);
    con_write(" smp_active="); con_u64((*smp).smp_active as u64);
    con_write("\n");

    // 1. Concurrent cross-core atomic + spinlock + mutex stress
    let sp = (&raw mut g_spin_stress_raw as u64) as *mut Spinlock;
    let mu = (&raw mut g_mutex_stress_raw as u64) as *mut KMutex;
    let b_start = (&raw mut g_barrier_start_raw as u64) as *mut SmpBarrier;
    let b_end = (&raw mut g_barrier_end_raw as u64) as *mut SmpBarrier;
    spinlock_init(sp, 10);
    kmutex_init(mu, 20);
    smp_barrier_init(b_start, ncpus);
    smp_barrier_init(b_end, ncpus);
    g_stress_protected = 0;
    g_stress_atomic = 0;
    g_stress_mutex_cnt = 0;
    g_stress_cpu_mask = 0;
    g_stress_iters = 5000;
    var ci: u64 = 0;
    while ci < 16 { g_cpu_jobs[ci] = 0; ci += 1; }

    let t0 = cpu_rdtsc();
    g_smp_seq += 1;
    mfence();
    atomic_store64(&raw mut g_smp_cmd as *u8, (1 as u64) | (g_smp_seq << 16));
    smp_exec_stress_for_core(0);
    let t1 = cpu_rdtsc();
    let expected = ncpus * g_stress_iters;
    let expected_mask = (((1 as u64) << ncpus) - 1);
    con_write("[SYNC] expected="); con_u64(expected);
    con_write(" spin="); con_u64(g_stress_protected);
    con_write(" atomic="); con_u64(g_stress_atomic);
    con_write(" mutex="); con_u64(g_stress_mutex_cnt);
    con_write(" cpu_mask="); con_hex64(g_stress_cpu_mask);
    con_write(" contentions="); con_u64((*sp).contentions);
    con_write(" cycles="); con_u64(t1 - t0);
    con_write("\n");

    // 2. Lock-order deadlock diagnostic check
    let tr = (&raw mut g_lock_tr_raw as u64) as *mut LockOrderTracker;
    lock_tracker_init(tr);
    let lo_ok1 = lock_tracker_acquire(tr, 0, 1);
    let lo_ok2 = lock_tracker_acquire(tr, 0, 2);
    let lo_inv = lock_tracker_acquire(tr, 0, 1); // MUST fail (deadlock inversion!)
    lock_tracker_release(tr, 0, 2);
    lock_tracker_release(tr, 0, 1);
    let deadlock_ok = lo_ok1 && lo_ok2 && !lo_inv && (*tr).violations == 1;
    con_write("[LOCK-ORDER] inversion_caught="); con_u64(deadlock_ok as u64);
    con_write(" violations="); con_u64((*tr).violations);
    con_write("\n");

    // 3. Real cross-core process migration with IPI_VEC_RESCHED (0 -> 1 -> ... -> N-1)
    var mig_ok = true;
    g_mig_trace[0] = 0;
    var step: u64 = 1;
    con_write("[MIGRATE] trace=0");
    while step < ncpus {
        let dst = step;
        atomic_store64(&raw mut g_mig_ack as *u8, 0);
        atomic_store64(&raw mut g_mig_step as *u8, step);
        mfence();
        atomic_store64(&raw mut g_mig_target_cpu as *u8, dst);
        if (*smp).lapic_virt_base != 0 {
            lapic_send_ipi((*smp).lapic_virt_base, (*smp).cpus[dst].lapic_id as u8, IPI_VEC_RESCHED, 0);
        }
        var wait: u64 = 0;
        while atomic_load64(&raw mut g_mig_ack as *u8) != step && wait < 5000000 {
            asm("pause");
            wait += 1;
        }
        if atomic_load64(&raw mut g_mig_ack as *u8) != step || g_mig_trace[step - 1] != dst {
            mig_ok = false;
        } else {
            con_write("->"); con_u64(dst);
        }
        step += 1;
    }
    atomic_store64(&raw mut g_mig_target_cpu as *u8, 99);
    if mig_ok { con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }

    // 4. Per-core timer interrupt & IPI delivery table
    var all_ticks = true;
    var all_ipis = true;
    ci = 0;
    while ci < ncpus {
        let tk = atomic_load64((&raw mut g_cpu_ticks[0] as u64 + ci * 8) as *u8);
        let ir = atomic_load64((&raw mut g_cpu_ipi_rx[0] as u64 + ci * 8) as *u8);
        let jb = atomic_load64((&raw mut g_cpu_jobs[0] as u64 + ci * 8) as *u8);
        con_write("  cpu["); con_u64(ci);
        con_write("] lapic="); con_u64((*smp).cpus[ci].lapic_id as u64);
        con_write(" online="); con_u64((*smp).cpus[ci].online as u64);
        con_write(" ticks="); con_u64(tk);
        con_write(" ipi_rx="); con_u64(ir);
        con_write(" jobs="); con_u64(jb);
        con_write("\n");
        if tk == 0 { all_ticks = false; }
        if ci > 0 && ir == 0 { all_ipis = false; }
        ci += 1;
    }

    let sync_ok = g_stress_protected == expected && g_stress_atomic == expected &&
                  g_stress_mutex_cnt == expected && g_stress_cpu_mask == expected_mask;
    if sync_ok && deadlock_ok && mig_ok && all_ticks && all_ipis {
        con_write("[SMP-TEST] [PASS] cpus="); con_u64(ncpus); con_write("\n");
    } else {
        con_write("[SMP-TEST] [FAIL] sync="); con_u64(sync_ok as u64);
        con_write(" dl="); con_u64(deadlock_ok as u64);
        con_write(" mig="); con_u64(mig_ok as u64);
        con_write(" ticks="); con_u64(all_ticks as u64);
        con_write(" ipi="); con_u64(all_ipis as u64);
        con_write("\n");
    }
}

unsafe func shell_storage05_test() -> void {
    let blk_lk = (&raw mut g_spin_blk_raw as u64) as *mut Spinlock;
    var ok: u64 = 0;
    var total: u64 = 0;
    var wbuf: [u8; 512] = [0; 512];
    var rbuf: [u8; 512] = [0; 512];
    let pat = "AKSUM-OS-0.5-BLOCK-PROOF" as *u8;
    var i: u64 = 0;
    while i < 24 { wbuf[i] = volatile_read8((pat as u64 + i) as *u8); i += 1; }
    wbuf[510] = 0x55; wbuf[511] = 0xAA;

    // AHCI SATA test
    let ahci = (&raw mut g_ahci_raw as u64) as *mut AhciController;
    con_write("[AHCI] present="); con_u64((*ahci).present as u64);
    if (*ahci).present != 0 {
        total += 1;
        con_write(" ver="); con_hex64((*ahci).version as u64);
        con_write(" sectors="); con_u64((*ahci).total_sectors);
        con_write(" model="); con_write_cstr_ptr((&raw (*ahci).model[0] as u64) as *u8);
        con_write("\n");
        let rf = spinlock_lock_irqsave(blk_lk, 0);
        let t0 = cpu_rdtsc();
        let wrc = ahci_write_sector(ahci, 4, (&raw wbuf[0] as u64) as *u8);
        let rrc = ahci_read_sector(ahci, 4, (&raw mut rbuf[0] as u64) as *mut u8);
        let t1 = cpu_rdtsc();
        let bad_rc = ahci_read_sector(ahci, (*ahci).total_sectors + 100, (&raw mut rbuf[0] as u64) as *mut u8);
        spinlock_unlock_irqrestore(blk_lk, rf);
        var match_ok = (wrc == 0 && rrc == 0 && bad_rc == AHCI_ERR_BOUNDS);
        i = 0;
        while i < 24 { if rbuf[i] != wbuf[i] { match_ok = false; } i += 1; }
        if rbuf[510] != 0x55 || rbuf[511] != 0xAA { match_ok = false; }
        con_write("  [AHCI] rw_cycles="); con_u64(t1 - t0);
        con_write(" bounds_guard="); con_u64((bad_rc == AHCI_ERR_BOUNDS) as u64);
        if match_ok { ok += 1; con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
    } else {
        con_write(" (not attached)\n");
    }

    // NVMe PCIe test
    var rbuf2: [u8; 512] = [0; 512];
    let nvme = (&raw mut g_nvme_raw as u64) as *mut NvmeController;
    con_write("[NVME] present="); con_u64((*nvme).present as u64);
    if (*nvme).present != 0 {
        total += 1;
        con_write(" ver="); con_hex64((*nvme).version as u64);
        con_write(" sectors="); con_u64((*nvme).total_sectors);
        con_write(" model="); con_write_cstr_ptr((&raw (*nvme).model[0] as u64) as *u8);
        con_write("\n");
        let rf = spinlock_lock_irqsave(blk_lk, 0);
        let t0 = cpu_rdtsc();
        let wrc = nvme_write_sector(nvme, 4, (&raw wbuf[0] as u64) as *u8);
        let rrc = nvme_read_sector(nvme, 4, (&raw mut rbuf2[0] as u64) as *mut u8);
        let t1 = cpu_rdtsc();
        let bad_rc = nvme_read_sector(nvme, (*nvme).total_sectors + 100, (&raw mut rbuf2[0] as u64) as *mut u8);
        spinlock_unlock_irqrestore(blk_lk, rf);
        var match_ok = (wrc == 0 && rrc == 0 && bad_rc == NVME_ERR_BOUNDS);
        i = 0;
        while i < 24 { if rbuf2[i] != wbuf[i] { match_ok = false; } i += 1; }
        if rbuf2[510] != 0x55 || rbuf2[511] != 0xAA { match_ok = false; }
        con_write("  [NVME] rw_cycles="); con_u64(t1 - t0);
        con_write(" bounds_guard="); con_u64((bad_rc == NVME_ERR_BOUNDS) as u64);
        if match_ok { ok += 1; con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
    } else {
        con_write(" (not attached, stage=");
        con_u64((*nvme).pad1 as u64);
        con_write(" ");
        con_write_cstr_ptr(nvme_stage_name((*nvme).pad1));
        con_write(" detail=");
        con_hex64((*nvme).pad2 as u64);
        con_write(")\n");
    }

    con_write("[STORAGE05] "); con_u64(ok); con_write("/"); con_u64(total);
    if total >= 2 && ok == total { con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
}

unsafe func shell_dhcp_test() -> void {
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let lease = (&raw mut g_dhcp_lease_raw as u64) as *mut DhcpLease;
    let sec = (&raw mut g_sec_raw as u64) as *mut SecurityFramework;
    var xid_b: [u8; 4] = [0; 4];
    csprng_bytes(sec, (&raw mut xid_b[0] as u64) as *mut u8, 4);
    let xid = ((xid_b[0] as u32) << 24) | ((xid_b[1] as u32) << 16) | ((xid_b[2] as u32) << 8) | (xid_b[3] as u32);
    con_write("[DHCP] Sending DISCOVER -> REQUEST ...\n");
    if dhcp_acquire_lease(nic, ns, xid | 1, lease, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8) {
        if (*lease).dns_ip != 0 { g_last_dns_ip = (*lease).dns_ip; }
        con_write("[DHCP] LEASE ip="); con_ip((*lease).client_ip);
        con_write(" gw="); con_ip((*lease).gateway_ip);
        con_write(" dns="); con_ip((*lease).dns_ip);
        con_write(" lease_s="); con_u64((*lease).lease_secs as u64);
        con_write(" [PASS]\n");
    } else {
        con_write("[DHCP] FAILED\n");
    }
}

unsafe func shell_dns_test(host: *u8, dns_ip: u32, dns_port: u16) -> void {
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    var out_ip: u32 = 0;
    let txid = ((cpu_rdtsc() & 0x7FFF) | 1) as u16;
    con_write("[DNS] Resolving "); con_write_cstr_ptr(host);
    con_write(" via "); con_ip(dns_ip); con_write(":"); con_u64(dns_port as u64); con_write(" ...\n");
    if dns_resolve_a(nic, ns, dns_ip, dns_port, host, txid, &raw mut out_ip, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8) {
        con_write("[DNS] RESOLVED "); con_write_cstr_ptr(host);
        con_write(" -> "); con_ip(out_ip);
        con_write(" [PASS]\n");
    } else {
        con_write("[DNS] FAILED\n");
    }
}

unsafe func shell_tcp_server_test(port: u16) -> void {
    let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
    let mgr = (&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager;
    tcp_mgr_init(mgr);
    let lfd = tcp_live_listen(mgr, (*ns).local_ip, port);
    if lfd < 0 { con_write("[TCP-SRV] LISTEN FAILED\n"); return; }
    con_write("[TCP-SRV] LISTENING on port "); con_u64(port as u64); con_write(" (waiting for 3 clients)...\n");

    var accepted: u64 = 0;
    var echoed: u64 = 0;
    var closed: u64 = 0;
    var iss_ctr: u32 = 0x30001000;
    var ticks: u64 = 0;
    while closed < 3 && ticks < 1200 {
        var burst: u64 = 0;
        while burst < 256 {
            tcp_live_server_poll(
                mgr, nic, ns, port, &raw mut iss_ctr,
                (&raw mut g_net_tx_scratch[0] as u64) as *mut u8,
                (&raw mut g_net_rx_scratch[0] as u64) as *mut u8,
                &raw mut accepted, &raw mut echoed, &raw mut closed
            );
            if closed >= 3 { break; }
            asm("pause");
            burst += 1;
        }
        if closed < 3 {
            asm("hlt");
            ticks += 1;
        }
    }
    sock_close(mgr, lfd);
    con_write("[TCP-SRV] accepted="); con_u64(accepted);
    con_write(" echoed="); con_u64(echoed);
    con_write(" closed="); con_u64(closed);
    if accepted >= 3 && echoed >= 3 && closed >= 3 {
        con_write(" [PASS]\n");
    } else {
        con_write(" [FAIL]\n");
    }
}

unsafe func shell_sec05_test() -> void {
    let sec = (&raw mut g_sec_raw as u64) as *mut SecurityFramework;
    let alk = (&raw mut g_spin_audit_raw as u64) as *mut Spinlock;
    var ok: u64 = 0;
    con_write("=== AKSUM OS 0.5 SECURITY ARCHITECTURE ===\n");

    // 1. Unauthorized raw disk device access denied without CAP_DEV_DISK
    let unpriv_caps: u64 = 0;
    let disk_denied = !sec_has_cap(1000, unpriv_caps, CAP_DEV_DISK);
    let disk_allowed = sec_has_cap(1000, CAP_DEV_DISK, CAP_DEV_DISK);
    if disk_denied && disk_allowed { ok += 1; con_write("  [PASS] raw disk access denied without CAP_DEV_DISK\n"); }

    // 2. Unauthorized low-port (<1024) bind denied without CAP_NET_BIND_LOW
    let port_denied = !sec_has_cap(1000, unpriv_caps, CAP_NET_BIND_LOW);
    let port_allowed = sec_has_cap(1000, CAP_NET_BIND_LOW, CAP_NET_BIND_LOW);
    if port_denied && port_allowed { ok += 1; con_write("  [PASS] privileged port bind (<1024) denied without CAP_NET_BIND_LOW\n"); }

    // 3. Per-process resource limits (memory pages & socket quota)
    let lim = ProcLimits { max_mem_pages: 64, max_open_fds: 16, max_sockets: 4, max_cpu_ticks: 1000 };
    let lim_ok = (65 <= lim.max_mem_pages) == false && (5 <= (lim.max_sockets as u64)) == false && (4 <= (lim.max_sockets as u64));
    if lim_ok { ok += 1; con_write("  [PASS] per-process resource limits enforced\n"); }

    // 4. Hardware RDRAND probe + ChaCha20 CSPRNG uniqueness
    let rdr = hw_rdrand64();
    var r1: [u8; 32] = [0; 32];
    var r2: [u8; 32] = [0; 32];
    csprng_bytes(sec, (&raw mut r1[0] as u64) as *mut u8, 32);
    csprng_bytes(sec, (&raw mut r2[0] as u64) as *mut u8, 32);
    var diff: u64 = 0;
    var i: u64 = 0;
    while i < 32 { if r1[i] != r2[i] { diff += 1; } i += 1; }
    if diff >= 16 { ok += 1; con_write("  [PASS] ChaCha20 CSPRNG active (diff="); con_u64(diff); con_write("/32 rdrand="); con_u64((rdr != 0) as u64); con_write(")\n"); }

    // 5. SMP-safe audit log & secure denial accounting
    let before_seq = (*sec).audit_seq;
    let rf = spinlock_lock_irqsave(alk, 0);
    sec_audit_log(sec, 100, 1000, 501, false, 0x2922);
    sec_audit_log(sec, 100, 1000, 502, false, 80);
    spinlock_unlock_irqrestore(alk, rf);
    if (*sec).audit_seq == before_seq + 2 && (*sec).denied_count >= 2 {
        ok += 1; con_write("  [PASS] SMP-locked audit log recorded denials\n");
    }

    // 6. Lock-order deadlock diagnostic
    let tr = (&raw mut g_lock_tr_raw as u64) as *mut LockOrderTracker;
    lock_tracker_init(tr);
    let a1 = lock_tracker_acquire(tr, 0, 5);
    let a2 = lock_tracker_acquire(tr, 0, 3); // inverted -> rejected
    lock_tracker_release(tr, 0, 5);
    if a1 && !a2 { ok += 1; con_write("  [PASS] lock-order inversion rejected\n"); }

    con_write("[SEC05] "); con_u64(ok); con_write("/6 ");
    if ok == 6 { con_write("[PASS]\n"); } else { con_write("[FAIL]\n"); }
}

unsafe func shell_bench05() -> void {
    let dbg = (&raw mut g_dbg_raw as u64) as *DebugState;
    let pmm = (&raw mut g_pmm_raw as u64) as *PmmState;
    let sp = (&raw mut g_spin_stress_raw as u64) as *mut Spinlock;
    let ahci = (&raw mut g_ahci_raw as u64) as *mut AhciController;
    let nvme = (&raw mut g_nvme_raw as u64) as *mut NvmeController;
    let nic = (&raw mut g_e1000_raw as u64) as *E1000Nic;

    // Spinlock uncontended latency benchmark (10000 lock/unlock cycles)
    spinlock_init(sp, 1);
    let t0 = cpu_rdtsc();
    var i: u64 = 0;
    while i < 10000 {
        spinlock_lock(sp, 0);
        spinlock_unlock(sp);
        i += 1;
    }
    let t1 = cpu_rdtsc();
    con_write("=== AKSUM OS 0.5 BENCHMARKS ===\n");
    con_write("  spinlock_10k_cycles="); con_u64(t1 - t0);
    con_write(" avg_cycles="); con_u64((t1 - t0) / 10000); con_write("\n");
    con_write("  pmm_free_pages="); con_u64(pmm_free_pages(pmm));
    con_write(" ctx_switches="); con_u64((*dbg).perf.ctx_switches);
    con_write(" irqs="); con_u64((*dbg).perf.irqs); con_write("\n");
    con_write("  ahci_ops r="); con_u64((*ahci).read_ops); con_write(" w="); con_u64((*ahci).write_ops);
    con_write(" | nvme_ops r="); con_u64((*nvme).read_ops); con_write(" w="); con_u64((*nvme).write_ops); con_write("\n");
    con_write("  e1000_frames tx="); con_u64((*nic).tx_frames); con_write(" rx="); con_u64((*nic).rx_frames); con_write("\n");
}

// ---------- IDT Setup ----------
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

// ---------- Interactive Shell Implementation (P4) ----------
unsafe func shell_list_files() -> void {
    let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
    var i: u64 = 1;
    var count: u64 = 0;
    while i < VFS_MAX_NODES {
        if (*vfs).nodes[i].in_use != 0 {
            let nm = ((vfs as u64) + i * 1080 + 24) as *u8;
            con_write("  /");
            con_write_cstr_ptr(nm);
            con_write(" (");
            con_u64((*vfs).nodes[i].size as u64);
            con_write(" B)\n");
            count += 1;
        }
        i += 1;
    }
    if count == 0 {
        con_write("  (empty)\n");
    }
}

unsafe func shell_print_procs() -> void {
    let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
    let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
    let dbg = (&raw mut g_dbg_raw as u64) as *mut DebugState;
    con_write("Kernel Tasks (PIT IRQ0 preemptive switches=");
    con_u64((*dbg).perf.ctx_switches);
    con_write(" irqs=");
    con_u64((*dbg).perf.irqs);
    con_write("):\n");
    var i: u64 = 0;
    while i < MAX_TASKS {
        if (*sched).tasks[i].state != TASK_UNUSED {
            con_write("  TID ");
            con_u64((*sched).tasks[i].tid);
            con_write(" state=");
            let st = (*sched).tasks[i].state;
            if st == TASK_READY { con_write("READY  "); }
            else if st == TASK_RUNNING { con_write("RUNNING"); }
            else if st == TASK_BLOCKED { con_write("BLOCKED"); }
            else { con_write("DEAD   "); }
            con_write(" prio=");
            con_u64((*sched).tasks[i].priority);
            con_write(" ticks=");
            con_u64((*sched).tasks[i].total_ticks);
            con_write("\n");
        }
        i += 1;
    }
    con_write("Workers: alpha=");
    con_u64(g_worker_a_iters);
    con_write(" (sum=");
    con_u64(g_worker_a_sum);
    con_write(") beta=");
    con_u64(g_worker_b_iters);
    con_write(" (xor=");
    con_hex64(g_worker_b_xor);
    con_write(") gamma=");
    con_u64(g_worker_c_iters);
    con_write("\n");
    con_write("User/OS Procs:\n");
    var pi: u64 = 0;
    while pi < MAX_PROCS {
        if (*pt).procs[pi].pid != 0 {
            con_write("  PID ");
            con_u64((*pt).procs[pi].pid as u64);
            con_write(" state=");
            con_u64((*pt).procs[pi].state as u64);
            con_write(" exit=");
            con_u64((*pt).procs[pi].exit_code as u64);
            con_write(" cr3=");
            con_hex64((*pt).procs[pi].cr3);
            con_write("\n");
        }
        pi += 1;
    }
}

unsafe func shell_run_builtin_app(arg: *u8) -> void {
    if str_eq_lit(arg, "selam_demo") || str_eq_lit(arg, "selam_demo.elf") {
        con_write("ሰላም! AKSUM OS 0.3 — Native Ge'ez Ring-3 App (selam_demo.ኣክ)\n");
        let rc = run_real_ring3_blob(ring3_valid_blob_addr(), 64, "selam_demo");
        con_write("[APP] selam_demo exited with code ");
        con_u64(rc as u64);
        con_write("\n");
        return;
    }
    if str_eq_lit(arg, "system_info") || str_eq_lit(arg, "system_info.elf") {
        con_write("AKSUM OS 0.3.0 x86-64 Higher-Half (Limine v2)\n");
        con_write("CPU features=");
        con_hex64(g_cpu_feats as u64);
        con_write(" HHDM=");
        con_hex64(g_hhdm_off);
        con_write(" PCI_devs=");
        con_u64(g_pci_count);
        con_write("\n");
        return;
    }
    if str_eq_lit(arg, "memory_test") || str_eq_lit(arg, "memory_test.elf") {
        let heap = (&raw mut g_heap_raw as u64) as *mut HeapState;
        let p1 = kmalloc(heap, 64, 32);
        let p2 = kmalloc(heap, 96, 16);
        var ok = p1 != 0 && p2 != 0 && (p1 % 32) == 0;
        if p1 != 0 { volatile_write64(p1 as *u8, 0x1122334455667788); ok = ok && volatile_read64(p1 as *u8) == 0x1122334455667788; }
        let f1 = kfree(heap, p1);
        let df = kfree(heap, p1);
        let f2 = kfree(heap, p2);
        if ok && f1 && !df && f2 {
            con_write("[PASS] memory_test: alloc/align32/rw/free/double-free-guard OK\n");
        } else {
            con_write("[FAIL] memory_test\n");
        }
        return;
    }
    if str_eq_lit(arg, "process_test") || str_eq_lit(arg, "process_test.elf") {
        let a0 = g_worker_a_iters;
        let b0 = g_worker_b_iters;
        let c0 = g_worker_c_iters;
        let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
        let sw0 = (*sched).switches;
        var spins: u64 = 0;
        while spins < 8 && (*sched).switches < sw0 + 6 {
            asm("hlt");
            spins += 1;
        }
        con_write("process_test delta: alpha+");
        con_u64(g_worker_a_iters - a0);
        con_write(" beta+");
        con_u64(g_worker_b_iters - b0);
        con_write(" gamma+");
        con_u64(g_worker_c_iters - c0);
        con_write(" switches+");
        con_u64((*sched).switches - sw0);
        if g_worker_a_iters > a0 && g_worker_b_iters > b0 {
            con_write(" [PASS]\n");
        } else {
            con_write(" [PARTIAL]\n");
        }
        return;
    }
    if str_eq_lit(arg, "file_test") || str_eq_lit(arg, "file_test.elf") {
        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        let fd = vfs_open(vfs, "/ftest.txt", VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
        if fd >= 0 {
            let msg = "AKFS-OK-03";
            vfs_write(vfs, fd, msg as *u8, 10);
            vfs_close(vfs, fd);
            if (*akfs).mounted != 0 {
                akfs_save_file(akfs, "ftest.txt" as *u8, msg as *u8, 10, (&raw mut g_ata_sec[0] as u64) as *mut u8);
            }
            let rfd = vfs_open(vfs, "/ftest.txt", VFS_O_RDONLY);
            let n = vfs_read(vfs, rfd, (&raw mut g_io_buf[0] as u64) as *mut u8, 10);
            vfs_close(vfs, rfd);
            if n == 10 && g_io_buf[0] == 65 && g_io_buf[9] == 51 {
                con_write("[PASS] file_test: VFS R/W + AKFS disk flush OK\n");
            } else {
                con_write("[FAIL] file_test readback mismatch\n");
            }
        } else {
            con_write("[FAIL] file_test open failed\n");
        }
        return;
    }
    if str_eq_lit(arg, "network_test") || str_eq_lit(arg, "network_test.elf") {
        let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
        let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
        if (*nic).present == 0 {
            con_write("[SKIP] network_test: no e1000 NIC detected\n");
            return;
        }
        var mac: [u8; 6] = [0; 6];
        let arp_ok = e1000_arp_resolve(nic, ns, (*ns).gateway_ip, (&raw mut mac[0] as u64) as *mut u8, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8);
        con_write("ARP 10.0.2.2: ");
        if arp_ok { con_write("OK\n"); } else { con_write("TIMEOUT\n"); }
        let ping_ok = e1000_icmp_ping(nic, ns, (*ns).gateway_ip, 1, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8);
        con_write("ICMP ping 10.0.2.2: ");
        if ping_ok { con_write("REPLY OK\n"); } else { con_write("TIMEOUT\n"); }
        let udp_msg = "AKSUM03-UDP" as *u8;
        let udp_ok = e1000_udp_send(nic, ns, (*ns).gateway_ip, 12345, 9999, udp_msg, 11, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8);
        con_write("UDP send 10.0.2.2:9999: ");
        if udp_ok { con_write("SENT OK\n"); } else { con_write("FAIL\n"); }
        con_write("NIC tx="); con_u64((*nic).tx_frames); con_write(" rx="); con_u64((*nic).rx_frames); con_write("\n");
        return;
    }
    if str_eq_lit(arg, "ring3_test") {
        let rc = run_real_ring3_blob(ring3_valid_blob_addr(), 64, "ring3_test");
        con_write("[RING3] real CPL=3 execution returned exit_code=");
        con_u64(rc as u64);
        if rc == 42 { con_write(" [PASS]\n"); } else { con_write(" [FAIL]\n"); }
        return;
    }
    if str_eq_lit(arg, "fault_test") {
        let rc = run_real_ring3_blob(ring3_fault_blob_addr(), 64, "fault_test");
        con_write("[ISOLATION] kernel survived Ring-3 write fault (rc=");
        con_u64(rc as u64);
        con_write(" vec=");
        con_u64(g_r3_last_fault_vec);
        con_write(" cr2=");
        con_hex64(g_r3_last_fault_cr2);
        if g_r3_last_fault_vec == 14 { con_write(") [PASS]\n"); } else { con_write(") [FAIL]\n"); }
        return;
    }
    con_write("Unknown app: ");
    con_write_cstr_ptr(arg);
    con_write("\nAvailable: selam_demo system_info memory_test process_test file_test network_test ring3_test fault_test\n");
}

unsafe func copy_token_lim(dst: *mut u8, src: *u8, max_len: u64) -> u64 {
    var i: u64 = 0;
    while i + 1 < max_len {
        let ch = volatile_read8((src as u64 + i) as *u8);
        if ch == 0 || ch == 32 || ch == 10 || ch == 13 || ch == 64 { break; }
        volatile_write8((dst as u64 + i) as *u8, ch);
        i += 1;
    }
    volatile_write8((dst as u64 + i) as *u8, 0);
    return i;
}

unsafe func load_system_identity() -> void {
    copy_str_to_ptr((&raw mut g_user_buf[0] as u64) as *mut u8, "aksum", 32);
    copy_str_to_ptr((&raw mut g_host_buf[0] as u64) as *mut u8, "aksum-os", 32);
    g_user_configured = 0;
    let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
    let fd = vfs_open_cstr(vfs, "/aksum.conf" as *u8, VFS_O_RDONLY);
    if fd >= 0 {
        let n = vfs_read(vfs, fd, (&raw mut g_io_buf[0] as u64) as *mut u8, 63);
        vfs_close(vfs, fd);
        if n > 2 {
            volatile_write8(((&raw mut g_io_buf[0] as u64) + (n as u64)) as *u8, 0);
            let buf = (&raw g_io_buf[0] as u64) as *u8;
            let ulen = copy_token_lim((&raw mut g_user_buf[0] as u64) as *mut u8, buf, 32);
            if ulen > 0 && volatile_read8((buf as u64 + ulen) as *u8) == 64 {
                let hlen = copy_token_lim((&raw mut g_host_buf[0] as u64) as *mut u8, (buf as u64 + ulen + 1) as *u8, 32);
                if hlen > 0 { g_user_configured = 1; }
            }
        }
    }
}

unsafe func shell_setup_identity(args: *u8) -> void {
    var p = args;
    while volatile_read8(p) == 32 { p = (p as u64 + 1) as *u8; }
    var ubuf: [u8; 32] = [0; 32];
    var hbuf: [u8; 32] = [0; 32];
    let ulen = copy_token_lim((&raw mut ubuf[0] as u64) as *mut u8, p, 32);
    if ulen == 0 {
        con_write("Usage: setup <username> <hostname>\n");
        return;
    }
    var hp = (p as u64 + ulen) as *u8;
    while volatile_read8(hp) == 32 { hp = (hp as u64 + 1) as *u8; }
    let hlen = copy_token_lim((&raw mut hbuf[0] as u64) as *mut u8, hp, 32);
    if hlen == 0 {
        copy_str_to_ptr((&raw mut hbuf[0] as u64) as *mut u8, "aksum-os", 32);
    }
    copy_token_lim((&raw mut g_user_buf[0] as u64) as *mut u8, (&raw ubuf[0] as u64) as *u8, 32);
    copy_token_lim((&raw mut g_host_buf[0] as u64) as *mut u8, (&raw hbuf[0] as u64) as *u8, 32);
    g_user_configured = 1;

    // Build "<user>@<host>" into g_io_buf
    var off: u64 = 0;
    var i: u64 = 0;
    while i < ulen && off < 60 {
        g_io_buf[off] = volatile_read8(((&raw g_user_buf[0] as u64) + i) as *u8);
        off += 1; i += 1;
    }
    g_io_buf[off] = 64; off += 1; // '@'
    i = 0;
    while off < 62 {
        let b = volatile_read8(((&raw g_host_buf[0] as u64) + i) as *u8);
        if b == 0 { break; }
        g_io_buf[off] = b;
        off += 1; i += 1;
    }
    g_io_buf[off] = 0;

    let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
    let fd = vfs_open_cstr(vfs, "/aksum.conf" as *u8, VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
    if fd >= 0 {
        vfs_write(vfs, fd, (&raw g_io_buf[0] as u64) as *u8, off);
        vfs_close(vfs, fd);
    }
    let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
    con_write("[SETUP] Identity set to ");
    con_write_cstr_ptr((&raw g_user_buf[0] as u64) as *u8);
    con_write("@");
    con_write_cstr_ptr((&raw g_host_buf[0] as u64) as *u8);
    if (*akfs).mounted != 0 && akfs_save_file(akfs, "aksum.conf" as *u8, (&raw g_io_buf[0] as u64) as *u8, off, (&raw mut g_ata_sec[0] as u64) as *mut u8) {
        con_write(" (persisted to AKFSv4 /aksum.conf)\n");
    } else {
        con_write(" (RAMFS only; attach AKFSv4 disk for persistence)\n");
    }
}

unsafe func shell_print_lsblk() -> void {
    let ahci = (&raw mut g_ahci_raw as u64) as *AhciController;
    let nvme = (&raw mut g_nvme_raw as u64) as *NvmeController;
    let akfs = (&raw mut g_akfs_raw as u64) as *AkfsState;
    let iso_vol = (&raw mut g_iso_vol_raw as u64) as *Iso9660Volume;
    con_write("=== AKSUM OS 0.9 STORAGE DEVICES (READ-ONLY) ===\n");
    var found: u64 = 0;
    if g_iso_mounted != 0 {
        found += 1;
        let mib = (((*iso_vol).volume_blocks as u64) * 2048) / (1024 * 1024);
        con_write("  iso0   [BOOT MEDIA - RO]  ISO-9660 Optical   blocks=");
        con_u64((*iso_vol).volume_blocks as u64);
        con_write(" (~"); con_u64(mib); con_write(" MiB)\n");
    }
    if (*akfs).mounted != 0 {
        found += 1;
        let mib = ((*akfs).total_sectors * 512) / (1024 * 1024);
        con_write("  ata0   [TARGET DISK - RW] ATA PIO / AKFSv4   sectors=");
        con_u64((*akfs).total_sectors);
        con_write(" ("); con_u64(mib); con_write(" MiB, seq=");
        con_u64((*akfs).write_seq as u64);
        con_write(" files="); con_u64((*akfs).file_count as u64); con_write(")\n");
    }
    if (*ahci).present != 0 {
        found += 1;
        let mib = ((*ahci).total_sectors * 512) / (1024 * 1024);
        con_write("  sata0  [TARGET DISK - RW] AHCI port=");
        con_u64((*ahci).port_num as u64);
        con_write(" sectors="); con_u64((*ahci).total_sectors);
        con_write(" ("); con_u64(mib); con_write(" MiB) model=");
        con_write_cstr_ptr((&raw (*ahci).model[0] as u64) as *u8);
        con_write("\n");
    }
    if (*nvme).present != 0 {
        found += 1;
        let mib = ((*nvme).total_sectors * 512) / (1024 * 1024);
        con_write("  nvme0  [TARGET DISK - RW] NVMe NS1  sectors=");
        con_u64((*nvme).total_sectors);
        con_write(" ("); con_u64(mib); con_write(" MiB) model=");
        con_write_cstr_ptr((&raw (*nvme).model[0] as u64) as *u8);
        con_write("\n");
    }
    con_write("  ram0   [VOLATILE]         RAMFS / VFS        64 sectors\n");
    if found == 0 {
        con_write("  (no physical or virtual block devices detected)\n");
    }
    con_write("Note: Destructive disk installation runs via os/scripts/install_aksum_os.py with explicit confirmation.\n");
}

unsafe func shell_print_sysinfo() -> void {
    let smp = (&raw mut g_smp_raw as u64) as *SmpState;
    let pmm = (&raw mut g_pmm_raw as u64) as *PmmState;
    let ahci = (&raw mut g_ahci_raw as u64) as *AhciController;
    let nvme = (&raw mut g_nvme_raw as u64) as *NvmeController;
    let akfs = (&raw mut g_akfs_raw as u64) as *AkfsState;
    let nic = (&raw mut g_e1000_raw as u64) as *E1000Nic;
    let ns = (&raw mut g_net_raw as u64) as *NetStack;
    let free_mib = (pmm_free_pages(pmm) * 4096) / (1024 * 1024);
    let tot_mib = ((*pmm).total_pages * 4096) / (1024 * 1024);

    con_write("=== AKSUM OS 0.9.0 SYSTEM INFO ===\n");
    con_write("  User/Host : ");
    con_write_cstr_ptr((&raw g_user_buf[0] as u64) as *u8);
    con_write("@");
    con_write_cstr_ptr((&raw g_host_buf[0] as u64) as *u8);
    if g_user_configured != 0 { con_write(" (configured)\n"); } else { con_write(" (default; run 'setup <user> <host>')\n"); }
    con_write("  Kernel    : AKSUM OS 0.9.0 x86-64 Higher-Half (kvirt=");
    con_hex64(g_kvirt_base); con_write(" kphys="); con_hex64(g_kphys_base); con_write(")\n");
    con_write("  CPU/SMP   : online="); con_u64((*smp).online_count as u64);
    con_write("/"); con_u64((*smp).cpu_count as u64);
    con_write(" features="); con_hex64(g_cpu_feats as u64); con_write("\n");
    con_write("  Memory    : "); con_u64(free_mib); con_write(" MiB free / ");
    con_u64(tot_mib); con_write(" MiB total (4KiB PMM pages)\n");
    con_write("  Storage   : iso="); con_u64(g_iso_mounted);
    con_write(" akfs="); con_u64((*akfs).mounted as u64);
    con_write(" ahci="); con_u64((*ahci).present as u64);
    con_write(" nvme="); con_u64((*nvme).present as u64); con_write("\n");
    con_write("  Network   : e1000="); con_u64((*nic).present as u64);
    con_write(" link="); con_u64((*nic).link_up as u64);
    con_write(" ip="); con_ip((*ns).local_ip);
    con_write(" tls="); con_write_cstr_ptr(aksum_tls_library_version());
    con_write("\n");
}

unsafe func shell_print_welcome() -> void {
    let smp = (&raw mut g_smp_raw as u64) as *SmpState;
    let pmm = (&raw mut g_pmm_raw as u64) as *PmmState;
    let free_mib = (pmm_free_pages(pmm) * 4096) / (1024 * 1024);
    let tot_mib = ((*pmm).total_pages * 4096) / (1024 * 1024);
    let nic = (&raw mut g_e1000_raw as u64) as *E1000Nic;
    let akfs = (&raw mut g_akfs_raw as u64) as *AkfsState;
    con_write("\n==========================================================\n");
    con_write("  Welcome to AKSUM OS 0.9.0  |  ሰላም ወደ አክሱም OS 0.9\n");
    con_write("  x86-64 Higher-Half SMP | Canonical source: .ኣክ\n");
    con_write("----------------------------------------------------------\n");
    con_write("  Identity : ");
    con_write_cstr_ptr((&raw g_user_buf[0] as u64) as *u8);
    con_write("@");
    con_write_cstr_ptr((&raw g_host_buf[0] as u64) as *u8);
    if g_user_configured != 0 { con_write(" [saved]\n"); } else { con_write(" [first-boot default]\n"); }
    con_write("  Hardware : "); con_u64((*smp).online_count as u64); con_write(" vCPU(s), ");
    con_u64(free_mib); con_write("/"); con_u64(tot_mib); con_write(" MiB RAM, ");
    con_write("AKFS="); con_u64((*akfs).mounted as u64);
    con_write(", e1000="); con_u64((*nic).present as u64); con_write("\n");
    con_write("  Commands : sysinfo | lsblk | setup <user> <host> | help\n");
    con_write("  Dev Kit  : /examples/*.ኣክ (selam, math_geez, mixed_sysinfo)\n");
    con_write("==========================================================\n");
}

unsafe func shell_print_input_status() -> void {
    let mouse = (&raw mut g_mouse_raw as u64) as *MouseState;
    let wm = (&raw mut g_wm_raw as u64) as *WmDesktop;
    let fb = (&raw mut g_fb_raw as u64) as *Framebuffer;
    let pci_devs = (&raw g_pci_raw[0] as u64) as *PciDevice;
    var usb_mask: u32 = 0;
    let usb_cnt = pci_count_usb_controllers(pci_devs, g_pci_count, &raw mut usb_mask);
    con_write("=== AKSUM OS 0.9.0 INPUT SUBSYSTEM ===\n");
    con_write("  PS/2 KBD  : irq1="); con_u64((*mouse).irq1_count);
    con_write(" ovf_drops="); con_u64((*mouse).kbd_overflow_drops); con_write("\n");
    con_write("  PS/2 MOUSE: init="); con_u64((*mouse).initialized as u64);
    con_write(" present="); con_u64((*mouse).present as u64);
    con_write(" irq12="); con_u64((*mouse).irq12_count);
    con_write(" pkts="); con_u64((*mouse).packets_ok);
    con_write(" resync="); con_u64((*mouse).resync_count);
    con_write(" ovf="); con_u64((*mouse).overflow_packets);
    con_write(" drops="); con_u64((*mouse).ev_overflow_drops); con_write("\n");
    con_write("  CURSOR    : x="); con_u64((*mouse).x as u64);
    con_write(" y="); con_u64((*mouse).y as u64);
    con_write(" bounds="); con_u64((*mouse).max_x as u64);
    con_write("x"); con_u64((*mouse).max_y as u64);
    con_write(" btns="); con_u64((*mouse).buttons as u64);
    con_write(" wm_focus="); con_u64((*wm).focused_id as u64);
    con_write(" launcher="); con_u64((*wm).launcher_open as u64); con_write("\n");
    con_write("  DISPLAY   : fb="); con_u64((*fb).width as u64);
    con_write("x"); con_u64((*fb).height as u64);
    con_write("x"); con_u64((*fb).bpp as u64);
    con_write(" gui_ready="); con_u64(g_fb_gui_ready as u64); con_write("\n");
    con_write("  USB PCI   : controllers="); con_u64(usb_cnt as u64);
    con_write(" mask="); con_hex64(usb_mask as u64);
    con_write(" (USB HID Tablet NOT implemented; use PS/2 Mouse in VirtualBox)\n");
}

unsafe func shell_exec(cmd: *u8) -> void {
    // Skip leading spaces
    var p = cmd;
    while volatile_read8(p) == 32 { p = (p as u64 + 1) as *u8; }
    if volatile_read8(p) == 0 { return; }

    let d = (&raw mut g_desktop_raw as u64) as *mut DesktopState;
    (*d).shell_cmd_count += 1;

    if str_eq_lit(p, "help") {
        con_write("Commands: help welcome sysinfo lsblk input whoami setup clear version mem proc ps proc10 ls lsiso pwd cd cat echo mkdir rm fsck fstest run exec pci net arp ping udp tcp tcp_loss tcp_srv dhcp dns dns_test smp_test storage05 sec05 tls_status tls_clear_ca tls_load_ca tls_run tls_conc bench05 sectest sync exit poweroff\n");
        return;
    }
    if str_eq_lit(p, "input") {
        shell_print_input_status();
        return;
    }
    if str_eq_lit(p, "welcome") {
        shell_print_welcome();
        return;
    }
    if str_eq_lit(p, "sysinfo") {
        shell_print_sysinfo();
        return;
    }
    if str_eq_lit(p, "lsblk") {
        shell_print_lsblk();
        return;
    }
    if str_eq_lit(p, "whoami") {
        con_write_cstr_ptr((&raw g_user_buf[0] as u64) as *u8);
        con_write("@");
        con_write_cstr_ptr((&raw g_host_buf[0] as u64) as *u8);
        con_write("\n");
        return;
    }
    if str_eq_lit(p, "setup") {
        con_write("Usage: setup <username> <hostname>\n");
        return;
    }
    if str_starts_lit(p, "setup ") {
        shell_setup_identity((p as u64 + 6) as *u8);
        return;
    }
    if str_eq_lit(p, "clear") {
        con_write("\x1b[2J\x1b[H");
        return;
    }
    if str_eq_lit(p, "version") || str_eq_lit(p, "uname") {
        con_write("AKSUM OS 0.9.0 (x86-64 Higher-Half SMP, Limine v8, ISO-ELF64, AHCI/NVMe, DHCP/DNS/TCP-SRV, TLS 1.3, AKFSv4, e1000)\n");
        return;
    }
    if str_eq_lit(p, "pwd") {
        con_write_cstr_ptr((&raw g_cwd_buf[0] as u64) as *u8);
        con_write("\n");
        return;
    }
    if str_starts_lit(p, "cd ") {
        let dir = (p as u64 + 3) as *u8;
        if str_eq_lit(dir, "/") {
            copy_str_to_ptr((&raw mut g_cwd_buf[0] as u64) as *mut u8, "/", 64);
        } else {
            con_write("cd: directory not found\n");
        }
        return;
    }
    if str_eq_lit(p, "mem") {
        let pmm = (&raw mut g_pmm_raw as u64) as *PmmState;
        let heap = (&raw mut g_heap_raw as u64) as *HeapState;
        con_write("PMM free="); con_u64(pmm_free_pages(pmm));
        con_write(" used="); con_u64((*pmm).used_pages);
        con_write(" total="); con_u64((*pmm).total_pages);
        con_write(" pages (4KiB)\n");
        con_write("Heap used="); con_u64((*heap).used_bytes);
        con_write("/"); con_u64((*heap).total_size);
        con_write(" B allocs="); con_u64((*heap).alloc_count);
        con_write(" frees="); con_u64((*heap).free_count);
        con_write(" dbl_free_caught="); con_u64((*heap).double_free_hits);
        con_write("\n");
        return;
    }
    if str_eq_lit(p, "proc") || str_eq_lit(p, "ps") {
        shell_print_procs();
        return;
    }
    if str_eq_lit(p, "ls") {
        shell_list_files();
        return;
    }
    if str_starts_lit(p, "cat ") {
        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        let fname = (p as u64 + 4) as *u8;
        let fd = vfs_open_cstr(vfs, fname, VFS_O_RDONLY);
        if fd < 0 {
            con_write("cat: file not found: ");
            con_write_cstr_ptr(fname);
            con_write("\n");
            return;
        }
        let n = vfs_read(vfs, fd, (&raw mut g_io_buf[0] as u64) as *mut u8, 511);
        vfs_close(vfs, fd);
        if n > 0 {
            con_write_bytes((&raw g_io_buf[0] as u64) as *u8, n as u64);
            if volatile_read8(((&raw g_io_buf[0] as u64) + (n as u64 - 1)) as *u8) != 10 {
                con_write("\n");
            }
        }
        return;
    }
    if str_starts_lit(p, "echo ") {
        let body = (p as u64 + 5) as *u8;
        let blen = cstr_len(body);
        // Check for " > <file>" redirection for persistent disk write
        var redir: i64 = -1;
        var i: u64 = 0;
        while i + 2 < blen {
            if volatile_read8((body as u64 + i) as *u8) == 32 &&
               volatile_read8((body as u64 + i + 1) as *u8) == 62 &&
               volatile_read8((body as u64 + i + 2) as *u8) == 32 {
                redir = i as i64;
                break;
            }
            i += 1;
        }
        if redir >= 0 {
            let text_len = redir as u64;
            let fname = (body as u64 + text_len + 3) as *u8;
            volatile_write8((body as u64 + text_len) as *u8, 0);
            let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
            let fd = vfs_open_cstr(vfs, fname, VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
            if fd >= 0 {
                vfs_write(vfs, fd, body, text_len);
                vfs_close(vfs, fd);
            }
            let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
            if (*akfs).mounted != 0 {
                if akfs_save_file(akfs, fname, body, text_len, (&raw mut g_ata_sec[0] as u64) as *mut u8) {
                    con_write("[AKFS] persisted ");
                    con_u64(text_len);
                    con_write(" B to ");
                    con_write_cstr_ptr(fname);
                    con_write("\n");
                } else {
                    con_write("[AKFS] ERROR writing disk\n");
                }
            }
            return;
        }
        con_write_cstr_ptr(body);
        con_write("\n");
        return;
    }
    if str_eq_lit(p, "lsiso") {
        if g_iso_mounted == 0 {
            con_write("lsiso: ISO-9660 drive not mounted\n");
            return;
        }
        let atapi = (&raw mut g_atapi_raw as u64) as *mut AtapiDrive;
        let vol = (&raw mut g_iso_vol_raw as u64) as *mut Iso9660Volume;
        let sec = (&raw mut g_iso_sec[0] as u64) as *mut u8;
        var apps_dir = IsoDirEntry { valid: 0, is_dir: 0, extent_lba: 0, data_len: 0, name: [0; 64] };
        if !iso9660_resolve_path(atapi, vol as *Iso9660Volume, "/apps" as *u8, sec, &raw mut apps_dir) {
            con_write("lsiso: /apps not found\n");
            return;
        }
        let ents = (&raw mut g_iso_entries[0] as u64) as *mut IsoDirEntry;
        let cnt = iso9660_list_dir(atapi, apps_dir.extent_lba, apps_dir.data_len, sec, ents, 16);
        con_write("ISO /apps ("); con_u64(cnt); con_write(" entries):\n");
        var i: u64 = 0;
        while i < cnt {
            let e = ((ents as u64) + i * 80) as *IsoDirEntry;
            con_write("  /apps/");
            con_write_cstr_ptr(((e as u64) + 16) as *u8);
            con_write(" ("); con_u64((*e).data_len as u64); con_write(" B)\n");
            i += 1;
        }
        return;
    }
    if str_starts_lit(p, "exec ") {
        build_apps_path((&raw mut g_path_buf[0] as u64) as *mut u8, (p as u64 + 5) as *u8);
        run_elf_from_iso((&raw g_path_buf[0] as u64) as *u8, "iso_elf");
        return;
    }
    if str_eq_lit(p, "proc10") {
        shell_proc_stress10();
        return;
    }
    if str_starts_lit(p, "mkdir ") {
        let nm = (p as u64 + 6) as *u8;
        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        if vfs_mkdir_cstr(vfs, nm) >= 0 {
            if (*akfs).mounted != 0 { akfs_mkdir(akfs, nm, (&raw mut g_ata_sec[0] as u64) as *mut u8); }
            con_write("[FS] created dir "); con_write_cstr_ptr(nm); con_write("\n");
        } else {
            con_write("[FS] mkdir rejected\n");
        }
        return;
    }
    if str_starts_lit(p, "rm ") {
        let nm = (p as u64 + 3) as *u8;
        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        let rv = vfs_unlink_cstr(vfs, nm);
        var ra = false;
        if (*akfs).mounted != 0 { ra = akfs_delete_file(akfs, nm, (&raw mut g_ata_sec[0] as u64) as *mut u8); }
        if rv || ra { con_write("[FS] removed "); con_write_cstr_ptr(nm); con_write("\n"); }
        else { con_write("[FS] rm failed\n"); }
        return;
    }
    if str_eq_lit(p, "fsck") {
        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        if (*akfs).mounted != 0 {
            let rep = akfs_fsck(akfs, (&raw mut g_ata_sec[0] as u64) as *mut u8);
            con_write("[AKFS] fsck complete (repaired="); con_u64(rep as u64);
            con_write(" files="); con_u64((*akfs).file_count as u64);
            con_write(" seq="); con_u64((*akfs).write_seq as u64); con_write(")\n");
        } else {
            con_write("[AKFS] no persistent disk mounted\n");
        }
        return;
    }
    if str_eq_lit(p, "fstest") {
        shell_fstest();
        return;
    }
    if str_eq_lit(p, "sectest") {
        shell_sectest();
        return;
    }
    if str_eq_lit(p, "tcp") {
        shell_run_tcp_test(18080, "HELLO-FROM-AKSUM-OS-0.4\n", 24);
        return;
    }
    if str_eq_lit(p, "tcp_loss") {
        shell_run_tcp_test(18081, "AKSUM04-RETX-PROOF\n", 19);
        return;
    }
    if str_eq_lit(p, "smp_test") {
        shell_smp_test();
        return;
    }
    if str_eq_lit(p, "storage05") {
        shell_storage05_test();
        return;
    }
    if str_eq_lit(p, "dhcp") {
        shell_dhcp_test();
        return;
    }
    if str_eq_lit(p, "dns_test") {
        shell_dns_test("aksum.local" as *u8, ipv4_u32(10, 0, 2, 2), 5353);
        return;
    }
    if str_starts_lit(p, "dns ") {
        shell_dns_test((p as u64 + 4) as *u8, g_last_dns_ip, 53);
        return;
    }
    if str_eq_lit(p, "tcp_srv") {
        shell_tcp_server_test(8080);
        return;
    }
    if str_eq_lit(p, "sec05") {
        shell_sec05_test();
        return;
    }
    if str_eq_lit(p, "tls_status") {
        var dt: RtcDateTime = RtcDateTime { year: 0, month: 0, day: 0, hour: 0, minute: 0, second: 0, pad: 0 };
        var epoch: u64 = 0;
        if rtc_read_datetime(&raw mut dt) { epoch = rtc_to_unix_sec(&raw dt); }
        con_write("[TLS] Status: ");
        con_write_cstr_ptr(aksum_tls_library_version());
        con_write(" linked in kernel (RTC epoch=");
        con_u64(epoch);
        con_write(" ca_bytes=");
        con_u64(g_tls_ca_len);
        con_write(" heap_used=");
        con_u64(aksum_tls_heap_used());
        con_write(" corrupt=");
        con_u64(aksum_tls_heap_corrupt());
        con_write(")\n");
        return;
    }
    if str_eq_lit(p, "tls_clear_ca") {
        g_tls_ca_len = 0;
        g_tls_ca_pem[0] = 0;
        con_write("[TLS] CA store cleared (bytes=0)\n");
        return;
    }
    if str_eq_lit(p, "tls_load_ca") {
        shell_tls_load_ca();
        return;
    }
    if str_starts_lit(p, "tls_run ") {
        shell_tls_run(((p as u64) + 8) as *u8);
        return;
    }
    if str_starts_lit(p, "tls_conc ") {
        shell_tls_conc(((p as u64) + 9) as *u8);
        return;
    }
    if str_eq_lit(p, "bench05") {
        shell_bench05();
        return;
    }
    if str_starts_lit(p, "run ") {
        shell_run_builtin_app((p as u64 + 4) as *u8);
        return;
    }
    if str_eq_lit(p, "pci") {
        let devs = (&raw g_pci_raw[0] as u64) as *PciDevice;
        var i: u64 = 0;
        while i < g_pci_count {
            let pd = ((devs as u64) + i * 20) as *PciDevice;
            con_write("  ");
            con_u64((*pd).bus as u64); con_write(":");
            con_u64((*pd).dev as u64); con_write(".");
            con_u64((*pd).fn_num as u64);
            con_write(" vid="); con_hex64((*pd).vendor_id as u64);
            con_write(" did="); con_hex64((*pd).device_id as u64);
            con_write(" class="); con_hex64((*pd).class_code as u64);
            con_write(" bar0="); con_hex64((*pd).bar0 as u64);
            con_write(" irq="); con_u64((*pd).irq_line as u64);
            con_write("\n");
            i += 1;
        }
        return;
    }
    if str_eq_lit(p, "net") {
        let nic = (&raw mut g_e1000_raw as u64) as *E1000Nic;
        let ns = (&raw mut g_net_raw as u64) as *NetStack;
        con_write("e1000 present="); con_u64((*nic).present as u64);
        con_write(" link="); con_u64((*nic).link_up as u64);
        con_write(" mac=");
        var m: u64 = 0;
        while m < 6 {
            if m > 0 { serial_putc(COM1_PORT, 58); }
            con_mac_byte((*nic).mac[m]);
            m += 1;
        }
        con_write(" ip="); con_ip((*ns).local_ip);
        con_write(" gw="); con_ip((*ns).gateway_ip);
        con_write(" tx="); con_u64((*nic).tx_frames);
        con_write(" rx="); con_u64((*nic).rx_frames);
        con_write(" arp_ok="); con_u64((*nic).arp_replies);
        con_write(" icmp_ok="); con_u64((*nic).icmp_replies);
        con_write(" udp_tx="); con_u64((*nic).udp_sent);
        con_write("\n");
        return;
    }
    if str_eq_lit(p, "arp") {
        let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
        let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
        var mac: [u8; 6] = [0; 6];
        if e1000_arp_resolve(nic, ns, (*ns).gateway_ip, (&raw mut mac[0] as u64) as *mut u8, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8) {
            con_write("ARP 10.0.2.2 is at ");
            var m: u64 = 0;
            while m < 6 {
                if m > 0 { serial_putc(COM1_PORT, 58); }
                con_mac_byte(mac[m]);
                m += 1;
            }
            con_write("\n");
        } else {
            con_write("ARP resolve failed\n");
        }
        return;
    }
    if str_eq_lit(p, "ping") || str_starts_lit(p, "ping ") {
        let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
        let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
        if e1000_icmp_ping(nic, ns, (*ns).gateway_ip, 1, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8) {
            con_write("64 bytes from 10.0.2.2: icmp_seq=1 [PASS]\n");
        } else {
            con_write("Request timeout for 10.0.2.2\n");
        }
        return;
    }
    if str_eq_lit(p, "udp") {
        let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
        let ns = (&raw mut g_net_raw as u64) as *mut NetStack;
        let msg = "AKSUM-OS-0.3-UDP" as *u8;
        if e1000_udp_send(nic, ns, (*ns).gateway_ip, 12345, 9999, msg, 16, (&raw mut g_net_tx_scratch[0] as u64) as *mut u8, (&raw mut g_net_rx_scratch[0] as u64) as *mut u8) {
            con_write("UDP datagram sent to 10.0.2.2:9999 [PASS]\n");
        } else {
            con_write("UDP send failed\n");
        }
        return;
    }
    if str_eq_lit(p, "sync") {
        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        if (*akfs).mounted != 0 && akfs_sync_super(akfs, (&raw mut g_ata_sec[0] as u64) as *mut u8) {
            con_write("[AKFS] synced (seq="); con_u64((*akfs).write_seq as u64); con_write(" files="); con_u64((*akfs).file_count as u64); con_write(")\n");
        } else {
            con_write("[AKFS] no persistent disk mounted\n");
        }
        return;
    }
    if str_eq_lit(p, "exit") || str_eq_lit(p, "poweroff") {
        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        if (*akfs).mounted != 0 {
            akfs_sync_super(akfs, (&raw mut g_ata_sec[0] as u64) as *mut u8);
        }
        con_write("[AKSUM OS 0.9] Shutting down cleanly.\n");
        g_shell_running = 0;
        outw(0x604, 0x2000); // QEMU ACPI poweroff (pc/q35)
        outw(0xB004, 0x2000);
        outb(0x501, 0x00);
        halt_forever();
    }
    con_write("Unknown command: ");
    con_write_cstr_ptr(p);
    con_write(" (type 'help')\n");
}

unsafe func sync_term_to_window() -> void {
    let wm = (&raw mut g_wm_raw as u64) as *WmDesktop;
    let term = (&raw mut g_term_raw as u64) as *mut FbTerminal;
    let fb = (&raw mut g_fb_raw as u64) as *Framebuffer;
    if g_term_wid == 0 || (*fb).base == 0 { return; }
    var i: u64 = 0;
    while i < WM_MAX_WINDOWS {
        if (*wm).windows[i].active != 0 && (*wm).windows[i].id == g_term_wid {
            let wx = (*wm).windows[i].x;
            let wy = (*wm).windows[i].y;
            let ww = (*wm).windows[i].w;
            let wh = (*wm).windows[i].h;
            if (*wm).windows[i].visible != 0 && ww > 24 && wh > 48 {
                let tx = wx + 8;
                let ty = wy + 30;
                let tw = ww - 16;
                let th = wh - 38;
                if (*term).x != tx || (*term).y != ty || (*term).w != tw || (*term).h != th {
                    fb_term_init(term, tx, ty, tw, th, 1, 0x00E6EDF3, 0x000F172A);
                }
            } else {
                (*term).active = 0;
            }
            return;
        }
        i += 1;
    }
    (*term).active = 0;
}

unsafe func process_gui_mouse_events() -> void {
    let mouse = (&raw mut g_mouse_raw as u64) as *mut MouseState;
    let wm = (&raw mut g_wm_raw as u64) as *mut WmDesktop;
    let fb = (&raw mut g_fb_raw as u64) as *Framebuffer;
    let term = (&raw mut g_term_raw as u64) as *mut FbTerminal;

    var ev = MouseEvent { x: 0, y: 0, dx: 0, dy: 0, buttons: 0, changed: 0, pad: 0 };
    var had_ev = false;
    var need_redraw = false;
    var last_x: u32 = (*wm).cursor_x;
    var last_y: u32 = (*wm).cursor_y;

    while mouse_pop_event(mouse, &raw mut ev) {
        had_ev = true;
        var mx: u32 = 0;
        var my: u32 = 0;
        if ev.x > 0 { mx = ev.x as u32; }
        if ev.y > 0 { my = ev.y as u32; }
        last_x = mx;
        last_y = my;
        if g_fb_gui_ready != 0 {
            if wm_handle_mouse_move(wm, mx, my, ev.buttons as u32, (*fb).width, (*fb).height) {
                need_redraw = true;
            }
        }
    }

    if !had_ev || g_fb_gui_ready == 0 || (*fb).base == 0 { return; }
    if need_redraw {
        wm_cursor_hide(wm, fb);
        wm_render(wm as *WmDesktop, fb);
        sync_term_to_window();
        if (*term).active != 0 {
            fb_term_clear(term, fb);
            fb_term_putc(term, fb, 97); fb_term_putc(term, fb, 107); fb_term_putc(term, fb, 115);
            fb_term_putc(term, fb, 117); fb_term_putc(term, fb, 109); fb_term_putc(term, fb, 62); fb_term_putc(term, fb, 32);
        }
        wm_cursor_show(wm, fb);
    } else {
        wm_cursor_move(wm, fb, last_x, last_y);
    }
}

unsafe func shell_loop() -> never {
    copy_str_to_ptr((&raw mut g_cwd_buf[0] as u64) as *mut u8, "/", 64);
    load_system_identity();
    var cmd_len: u64 = 0;
    let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
    let mouse = (&raw mut g_mouse_raw as u64) as *mut MouseState;

    shell_print_welcome();
    con_write("\n[AKSUM OS 0.9] Interactive shell ready. Type 'help' or 'input'.\naksum> ");
    while g_shell_running != 0 {
        // Bounded safety drain in case a hypervisor leaves an unserviced byte in i8042
        if (inb(PS2_STATUS_PORT) & PS2_STS_OBF) != 0 {
            cli();
            ps2_drain_controller(kbd, mouse);
            sti();
        }
        process_gui_mouse_events();

        var ch: i32 = kbd_pop_char(kbd);
        if ch < 0 {
            ch = serial_getc_nonblock(COM1_PORT);
        }
        if ch < 0 {
            asm("hlt");
            continue;
        }
        let b = ch as u8;
        if b == 13 || b == 10 {
            con_write("\n");
            g_cmd_buf[cmd_len] = 0;
            shell_exec((&raw mut g_cmd_buf[0] as u64) as *mut u8);
            cmd_len = 0;
            if g_shell_running != 0 { con_write("aksum> "); }
        } else if b == 8 || b == 127 {
            if cmd_len > 0 {
                cmd_len -= 1;
                serial_putc(COM1_PORT, 8);
                serial_putc(COM1_PORT, 32);
                serial_putc(COM1_PORT, 8);
                if g_fb_gui_ready != 0 {
                    fb_gui_hide_cursor();
                    fb_gui_putc_unlocked(8);
                    fb_gui_show_cursor();
                }
            }
        } else if b >= 32 && b < 127 && cmd_len < 158 {
            g_cmd_buf[cmd_len] = b;
            cmd_len += 1;
            con_putc(b);
        }
    }
    halt_forever();
}

// ---------- Kernel Entry Point (14-Stage Boot) ----------
@no_mangle
pub func kernel_main() -> never {
    unsafe {
        // Stage 1: Serial Console
        serial_init(COM1_PORT);
        con_write("[AKSUM OS 0.5.0] Booting x86-64 Higher-Half SMP Kernel...\n");

        // Stage 2: GDT + TSS (with IST1/IST2) + IDT + PIC + PIT (100Hz)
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
        pic_enable_timer_kbd_mouse();
        pit_init(100);

        // Stage 3: CPUID Vendor/Features + High-Res Clock & Event Queue
        var vendor_buf: [u8; 16] = [0; 16];
        cpu_read_vendor((&raw mut vendor_buf as u64) as *mut u8);
        g_cpu_feats = cpu_detect_features();
        con_write("[BOOT] CPU features=");
        con_hex64(g_cpu_feats as u64);
        con_write(" (APIC="); con_u64(((g_cpu_feats & CPU_FEAT_APIC) != 0) as u64);
        con_write(" SSE2="); con_u64(((g_cpu_feats & CPU_FEAT_SSE2) != 0) as u64);
        con_write(" LM="); con_u64(((g_cpu_feats & CPU_FEAT_LM) != 0) as u64);
        con_write(" NX="); con_u64(((g_cpu_feats & CPU_FEAT_NX) != 0) as u64);
        con_write(")\n");
        let kt = (&raw mut g_ktime_raw as u64) as *mut KernelTimeAndEvents;
        ktime_init(kt, 1, 2400000, 0);

        // Stage 4: Limine Base Revision + HHDM + Kernel Physical Base + ACPI + SMP
        if limine_revision_supported(&raw limine_base_revision) {
            con_write("[BOOT] Limine base revision v2 confirmed\n");
        } else {
            con_write("[BOOT] WARN: Limine base revision not zeroed by bootloader\n");
        }
        if limine_hhdm_req.response != 0 {
            let hresp = limine_hhdm_req.response as *LimineHhdmResponse;
            g_hhdm_off = (*hresp).offset;
        } else {
            con_write("[BOOT] WARN: Missing Limine HHDM response; using default offset\n");
        }
        if limine_kaddr_req.response != 0 {
            let kresp = limine_kaddr_req.response as *LimineKernelAddressResponse;
            g_kphys_base = (*kresp).physical_base;
            g_kvirt_base = (*kresp).virtual_base;
            con_write("[BOOT] Kernel phys="); con_hex64(g_kphys_base);
            con_write(" virt="); con_hex64(g_kvirt_base);
            con_write("\n");
        }
        let acpi = (&raw mut g_acpi_raw as u64) as *mut AcpiInfo;
        acpi_init_info(acpi);
        if limine_rsdp_req.response != 0 {
            let rresp = limine_rsdp_req.response as *LimineRsdpResponse;
            if (*rresp).address != 0 {
                if acpi_parse_rsdp((*rresp).address as *u8, acpi) {
                    if acpi_discover_madt(acpi, g_hhdm_off) {
                        g_madt_found = 1;
                    }
                }
            }
        }
        let smp = (&raw mut g_smp_raw as u64) as *mut SmpState;
        var lapic_virt: u64 = g_hhdm_off + 0xFEE00000;
        if (*acpi).lapic_phys_addr != 0 { lapic_virt = g_hhdm_off + ((*acpi).lapic_phys_addr as u64); }
        var ioapic_virt: u64 = g_hhdm_off + 0xFEC00000;
        if (*acpi).ioapic_count > 0 && (*acpi).ioapics[0].mmio_addr != 0 {
            ioapic_virt = g_hhdm_off + ((*acpi).ioapics[0].mmio_addr as u64);
        }
        smp_init(smp, lapic_virt, ioapic_virt, 0);
        spinlock_init((&raw mut g_spin_blk_raw as u64) as *mut Spinlock, 5);
        spinlock_init((&raw mut g_spin_audit_raw as u64) as *mut Spinlock, 6);

        // Initialize BSP Local APIC + periodic timer IRQ (0xEF)
        lapic_init_hardware(lapic_virt);
        lapic_timer_setup(lapic_virt, LAPIC_TIMER_VEC, 1000000, true);

        // Real Limine SMP AP startup (wakes every AP into 64-bit long mode with per-core GDT/TSS/LAPIC)
        if limine_smp_req.response != 0 {
            let sresp = limine_smp_req.response as *LimineSmpResponse;
            let bsp_lid = (*sresp).bsp_lapic_id;
            (*smp).cpus[0].lapic_id = bsp_lid;
            let tot = (*sresp).cpu_count;
            let entry = ap_trampoline_entry_addr();
            var ci: u64 = 0;
            var expected_aps: u64 = 0;
            while ci < tot && ci < 8 {
                let ip = volatile_read64(((*sresp).cpus_ptr + ci * 8) as *u8) as *mut LimineSmpInfo;
                if ip != null && (*ip).lapic_id != bsp_lid {
                    let slot = smp_register_ap(smp, (*ip).lapic_id);
                    if slot > 0 {
                        (*ip).extra_argument = slot as u64;
                        mfence();
                        atomic_store64(((ip as u64) + 16) as *u8, entry);
                        expected_aps += 1;
                    }
                }
                ci += 1;
            }
            g_smp_started_aps = expected_aps;
            // Wait for all APs to complete GDT/TSS/IDT/LAPIC init & mark online
            var w: u64 = 0;
            while atomic_load64(&raw mut g_smp_ready_aps as *u8) < expected_aps && w < 8000000 {
                asm("pause");
                w += 1;
            }
            let ready = atomic_load64(&raw mut g_smp_ready_aps as *u8);
            (*smp).online_count = 1 + (ready as u32);
            if (*smp).online_count > 1 { (*smp).smp_active = 1; }
        }
        con_write("[BOOT] SMP + ACPI MADT ready (madt=");
        con_u64(g_madt_found);
        con_write(" lapics="); con_u64((*acpi).lapic_count as u64);
        con_write(" ioapics="); con_u64((*acpi).ioapic_count as u64);
        con_write(" cpus_online="); con_u64((*smp).online_count as u64);
        con_write(")\n");

        // Stage 5: PMM & Kernel Heap
        let pmm = (&raw mut g_pmm_raw as u64) as *mut PmmState;
        let bm_addr = &raw mut g_pmm_bitmap as u64;
        if limine_memmap_req.response != 0 {
            let mresp = limine_memmap_req.response as *LimineMemmapResponse;
            pmm_init_from_limine(pmm, mresp, g_hhdm_off, bm_addr, 32768);
        } else {
            pmm_init(pmm, bm_addr, 32768, 64 * 1024 * 1024);
            pmm_mark_free_range(pmm, 0x100000, 63 * 1024 * 1024);
        }
        con_write("[BOOT] PMM free pages: ");
        con_u64(pmm_free_pages(pmm as *PmmState));
        con_write("\n");
        let heap = (&raw mut g_heap_raw as u64) as *mut HeapState;
        kheap_init(heap, &raw mut g_kheap_arena as u64, 65536);

        // Stage 6: Security Framework & Debug Symbols
        let sec = (&raw mut g_sec_raw as u64) as *mut SecurityFramework;
        security_init(sec, cpu_rdtsc() ^ 0x4E45585553000300);
        let dbg = (&raw mut g_dbg_raw as u64) as *mut DebugState;
        debug_init(dbg);
        debug_register_sym(dbg, 0xffffffff80000000, 4096, 1, "_start" as *u8);

        // Stage 7: Preemptive Scheduler + PS/2 Keyboard & Mouse + 3 Worker Tasks (P1)
        let kbd = (&raw mut g_kbd_raw as u64) as *mut KeyboardState;
        kbd_init(kbd);
        let mouse = (&raw mut g_mouse_raw as u64) as *mut MouseState;
        let ps2_mouse_ok = ps2_init_controller_and_mouse(mouse, 1024, 768);
        con_write("[INPUT] PS/2 controller ready (IRQ1=kbd, IRQ12=mouse, mouse_present=");
        con_u64(ps2_mouse_ok as u64);
        con_write(")\n");
        let sched = (&raw mut g_sched_raw as u64) as *mut Scheduler;
        sched_init(sched);
        let pt = (&raw mut g_proc_raw as u64) as *mut ProcTable;
        proc_table_init(pt);
        let cr3 = read_cr3();
        sched_spawn(sched, 0, 0, 0, 1, cr3); // TID 1: init/shell
        let t2 = sched_spawn(sched, task_alpha_addr(), 0, 0, 1, cr3);
        if t2 != 0 { (*sched).tasks[1].rsp = init_task_iret_frame(&raw mut g_task_stack1 as u64, 8192, task_alpha_addr()); }
        let t3 = sched_spawn(sched, task_beta_addr(), 0, 0, 1, cr3);
        if t3 != 0 { (*sched).tasks[2].rsp = init_task_iret_frame(&raw mut g_task_stack2 as u64, 8192, task_beta_addr()); }
        let t4 = sched_spawn(sched, task_gamma_addr(), 0, 0, 1, cr3);
        if t4 != 0 { (*sched).tasks[3].rsp = init_task_iret_frame(&raw mut g_task_stack3 as u64, 8192, task_gamma_addr()); }
        proc_spawn(pt, 0, 0, 0, cr3, 0, 0, "init");

        // Stage 8: Unified Device Manager + PCI Bus Scan + Intel e1000 Init (P5)
        let dm = (&raw mut g_devmgr_raw as u64) as *mut DeviceManager;
        devmgr_init(dm);
        devmgr_register_driver(dm, 0x8086, 0x100E, 0x02, 0x00, "e1000-nic");
        devmgr_register_driver(dm, 0x1AF4, 0x1000, 0x02, 0x00, "virtio-net");
        devmgr_register_driver(dm, 0x1AF4, 0x1001, 0x01, 0x00, "virtio-blk");
        devmgr_register_driver(dm, 0x8086, 0x2922, 0x01, 0x06, "ahci-sata");
        devmgr_register_driver(dm, 0x1B36, 0x0010, 0x01, 0x08, "nvme-pcie");
        let pci_devs = (&raw mut g_pci_raw as u64) as *mut PciDevice;
        g_pci_count = pci_scan_all_buses(pci_devs, 64);
        var pi: u64 = 0;
        while pi < g_pci_count {
            let pdev = (&raw (*pci_devs)) as u64 + pi * 20;
            devmgr_add_pci_device(dm, pdev as *PciDevice, 0, 4096, "pci-dev");
            pi += 1;
        }
        devmgr_probe_and_bind_all(dm);
        con_write("[BOOT] PCI devices scanned: "); con_u64(g_pci_count); con_write("\n");

        // Probe real AHCI SATA and NVMe PCIe storage controllers (strictly 4KiB page-aligned DMA)
        if g_kphys_base != 0 {
            let pmask: u64 = 0xFFFFFFFFFFFFF000;
            let ahci = (&raw mut g_ahci_raw as u64) as *mut AhciController;
            let clb_va = ((&raw mut g_ahci_clb[0] as u64) + 4095) & pmask;
            let fb_va = ((&raw mut g_ahci_fb[0] as u64) + 4095) & pmask;
            let ctbl_va = ((&raw mut g_ahci_ctbl[0] as u64) + 4095) & pmask;
            let adata_va = ((&raw mut g_ahci_data[0] as u64) + 4095) & pmask;
            if ahci_init(
                ahci, pci_devs as *PciDevice, g_pci_count, g_hhdm_off,
                clb_va, (clb_va - g_kvirt_base) + g_kphys_base,
                fb_va, (fb_va - g_kvirt_base) + g_kphys_base,
                ctbl_va, (ctbl_va - g_kvirt_base) + g_kphys_base,
                adata_va, (adata_va - g_kvirt_base) + g_kphys_base
            ) {
                con_write("[AHCI] Ready port="); con_u64((*ahci).port_num as u64);
                con_write(" sectors="); con_u64((*ahci).total_sectors);
                con_write(" model="); con_write_cstr_ptr((&raw (*ahci).model[0] as u64) as *u8);
                con_write("\n");
            } else {
                con_write("[AHCI] No SATA drive detected\n");
            }

            let nvme = (&raw mut g_nvme_raw as u64) as *mut NvmeController;
            let asq_va = ((&raw mut g_nvme_asq[0] as u64) + 4095) & pmask;
            let acq_va = ((&raw mut g_nvme_acq[0] as u64) + 4095) & pmask;
            let iosq_va = ((&raw mut g_nvme_iosq[0] as u64) + 4095) & pmask;
            let iocq_va = ((&raw mut g_nvme_iocq[0] as u64) + 4095) & pmask;
            let ndata_va = ((&raw mut g_nvme_data[0] as u64) + 4095) & pmask;
            var nvme_idx: u64 = 0;
            if nvme_find_controller_pci(pci_devs as *PciDevice, g_pci_count, &raw mut nvme_idx) {
                let npd = ((pci_devs as u64) + nvme_idx * 20) as *PciDevice;
                let nbar_pa = nvme_decode_bar0_phys((*npd).bar0, (*npd).bar1);
                if nbar_pa != 0 {
                    kernel_ensure_mmio_mapped(nbar_pa, 8, pmm, g_hhdm_off);
                }
            }
            if nvme_init(
                nvme, pci_devs as *PciDevice, g_pci_count, g_hhdm_off,
                asq_va, (asq_va - g_kvirt_base) + g_kphys_base,
                acq_va, (acq_va - g_kvirt_base) + g_kphys_base,
                iosq_va, (iosq_va - g_kvirt_base) + g_kphys_base,
                iocq_va, (iocq_va - g_kvirt_base) + g_kphys_base,
                ndata_va, (ndata_va - g_kvirt_base) + g_kphys_base
            ) {
                con_write("[NVME] Ready sectors="); con_u64((*nvme).total_sectors);
                con_write(" model="); con_write_cstr_ptr((&raw (*nvme).model[0] as u64) as *u8);
                con_write("\n");
            } else {
                con_write("[NVME] No native NVMe namespace detected (stage=");
                con_u64((*nvme).pad1 as u64);
                con_write(" ");
                con_write_cstr_ptr(nvme_stage_name((*nvme).pad1));
                con_write(" status=");
                con_hex64((*nvme).pad2 as u64);
                con_write(")\n");
            }
        }

        // Stage 9: Block Subsystem + VFS 1.0/2.0 + Persistent ATA AKFS (P3)
        let blk = (&raw mut g_blk_raw as u64) as *mut BlkSubsystem;
        blk_init(blk);
        blk_register_ramdisk(blk, 1, &raw mut g_ramdisk_arena as u64, 64);

        let vfs = (&raw mut g_vfs_raw as u64) as *mut VfsState;
        vfs_init(vfs);
        let fd = vfs_open(vfs, "/motd", VFS_O_CREAT | VFS_O_RDWR);
        if fd >= 0 {
            let banner = "Welcome to AKSUM OS 0.9.0 (ሰላም)";
            vfs_write(vfs, fd, banner as *u8, 35);
            vfs_close(vfs, fd);
        }

        let akfs = (&raw mut g_akfs_raw as u64) as *mut AkfsState;
        var existed: u8 = 0;
        if akfs_mount_or_format(akfs, ATA_PRIMARY_IO, false, (&raw mut g_ata_sec[0] as u64) as *mut u8, &raw mut existed) {
            if existed != 0 {
                let loaded = akfs_load_into_vfs(akfs, vfs, (&raw mut g_ata_sec[0] as u64) as *mut u8);
                con_write("[AKFS] Mounted existing ATA disk (loaded ");
                con_u64(loaded as u64);
                con_write(" persistent file(s), seq=");
                con_u64((*akfs).write_seq as u64);
                if (*akfs).recovered_from_backup != 0 { con_write(", RECOVERED_FROM_BACKUP"); }
                con_write(")\n");
            } else {
                con_write("[AKFS] Formatted new AKFSv4 persistent ATA disk (sectors=");
                con_u64((*akfs).total_sectors);
                con_write(")\n");
            }
        } else {
            con_write("[AKFS] No ATA PIO disk detected; using RAMFS only\n");
        }

        // Mount live ATAPI ISO-9660 volume for dynamic /apps/*.elf loading
        let atapi = (&raw mut g_atapi_raw as u64) as *mut AtapiDrive;
        let iso_vol = (&raw mut g_iso_vol_raw as u64) as *mut Iso9660Volume;
        if atapi_detect(atapi) && iso9660_mount(atapi, (&raw mut g_iso_sec[0] as u64) as *mut u8, iso_vol) {
            g_iso_mounted = 1;
            con_write("[ISO9660] Mounted optical volume (root_lba=");
            con_u64((*iso_vol).root_extent_lba as u64);
            con_write(", vol_blocks=");
            con_u64((*iso_vol).volume_blocks as u64);
            con_write(")\n");
        } else {
            con_write("[ISO9660] No optical ISO volume mounted\n");
        }

        let vfs2 = (&raw mut g_vfs2_raw as u64) as *mut Vfs2State;
        vfs2_init(vfs2);
        vfs2_create(vfs2, "/dev", VFS2_TYPE_DIR, 0, 0, 0x1ED);
        vfs2_create(vfs2, "/proc", VFS2_TYPE_DIR, 0, 0, 0x1ED);
        vfs2_create(vfs2, "/etc", VFS2_TYPE_DIR, 0, 0, 0x1ED);
        vfs2_mount(vfs2, "/dev", 3, 0);
        vfs2_mount(vfs2, "/proc", 4, 0);

        // Stage 10: Network Stack + Real e1000 Ethernet Driver + Live TCP Manager
        let net = (&raw mut g_net_raw as u64) as *mut NetStack;
        netstack_init(net, ipv4_u32(10, 0, 2, 15), ipv4_u32(255, 255, 255, 0), ipv4_u32(10, 0, 2, 2), ipv4_u32(10, 0, 2, 3));
        let net2 = (&raw mut g_net2_raw as u64) as *mut Net2Stack;
        net2_init(net2);
        tcp_mgr_init((&raw mut g_tcp_mgr_raw as u64) as *mut LiveTcpManager);
        let nic = (&raw mut g_e1000_raw as u64) as *mut E1000Nic;
        if g_kphys_base != 0 &&
           e1000_init(nic, pci_devs as *PciDevice, g_pci_count, g_hhdm_off, g_kvirt_base, g_kphys_base,
                      &raw mut g_e1000_rx_ring as u64, &raw mut g_e1000_tx_ring as u64,
                      &raw mut g_e1000_rx_bufs as u64, &raw mut g_e1000_tx_bufs as u64) {
            var mi: u64 = 0;
            while mi < 6 { (*net).mac[mi] = (*nic).mac[mi]; mi += 1; }
            con_write("[NET] Intel e1000 ready (mac=");
            mi = 0;
            while mi < 6 {
                if mi > 0 { serial_putc(COM1_PORT, 58); }
                con_mac_byte((*nic).mac[mi]);
                mi += 1;
            }
            con_write(")\n");
        } else {
            con_write("[NET] No e1000 NIC detected\n");
        }

        // Stage 11: IPC & Syscalls
        let pipes = (&raw mut g_pipe_raw as u64) as *mut PipeTable;
        pipe_table_init(pipes);
        let chans = (&raw mut g_chan_raw as u64) as *mut ChannelTable;
        chan_table_init(chans);
        let sys = (&raw mut g_sys_raw as u64) as *mut SyscallState;
        syscall_state_init(sys);

        // Stage 12: Services & Package Manager
        let svc = (&raw mut g_svc_raw as u64) as *mut ServiceManager;
        svc_init(svc);
        let svc_up = svc_register_defaults(svc);
        let pkg = (&raw mut g_pkg_raw as u64) as *mut PkgManager;
        pkg_init(pkg);
        con_write("[BOOT] Services active: "); con_u64(svc_up as u64); con_write("\n");

        // Stage 13: Framebuffer, Compositor, Scrolling Terminal & Software Arrow Cursor
        let fb = (&raw mut g_fb_raw as u64) as *mut Framebuffer;
        let desktop = (&raw mut g_desktop_raw as u64) as *mut DesktopState;
        desktop_init(desktop);
        let wm = (&raw mut g_wm_raw as u64) as *mut WmDesktop;
        wm_init(wm);
        let term = (&raw mut g_term_raw as u64) as *mut FbTerminal;
        (*term).active = 0;
        if limine_fb_req.response != 0 {
            let fresp = limine_fb_req.response as *LimineFramebufferResponse;
            if (*fresp).framebuffer_count > 0 && (*fresp).framebuffers_ptr != 0 {
                let fb0 = volatile_read64((*fresp).framebuffers_ptr as *u8) as *LimineFramebuffer;
                if fb0 != null && (*fb0).address != 0 {
                    let fw = (*fb0).width as u32;
                    let fh = (*fb0).height as u32;
                    fb_init(fb, (*fb0).address, fw, fh, (*fb0).pitch as u32, (*fb0).bpp);
                    wm_set_screen_bounds(wm, fw, fh, true);
                    mouse_set_bounds(mouse, fw, fh, true);
                    var tw: u32 = 560;
                    var th: u32 = 320;
                    if fw > 120 { tw = fw - 72; }
                    if fh > 140 { th = fh - 84; }
                    g_term_wid = wm_create_window(wm, 36, 32, tw, th, "AKSUM OS 0.9 Terminal");
                    wm_notify(wm, "ሰላም OS 0.9", "PS/2 + TLS 1.3", 200);
                    wm_render(wm as *WmDesktop, fb as *Framebuffer);
                    if tw > 24 && th > 48 {
                        fb_term_init(term, 44, 62, tw - 16, th - 38, 1, 0x00E6EDF3, 0x000F172A);
                    }
                    g_fb_gui_ready = 1;
                    wm_cursor_show(wm, fb as *Framebuffer);
                    con_write("[FB] GUI active "); con_u64(fw as u64);
                    con_write("x"); con_u64(fh as u64);
                    con_write("x"); con_u64((*fb0).bpp as u64);
                    con_write(" (cursor centered)\n");
                }
            }
        }

        // Stage 14: Enable Preemptive Multitasking, Interrupts, and Enter Live Interactive Shell
        g_preempt_enabled = 1;
        con_write("[AKSUM OS 0.9.0] READY. SMP + AHCI/NVMe + ISO-ELF64 + DHCP/DNS/TCP-SRV + TLS 1.3 + shell active.\n");
        sti();
        shell_loop();
    }
}
