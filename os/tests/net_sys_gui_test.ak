// Host-executed unit tests for TCP/IP Netstack, Syscall ABI, ELF64 Loader, and GUI Shell

import "../src/drivers/serial.ak";
import "../src/drivers/fb.ak";
import "../src/mm/pmm.ak";
import "../src/mm/vmm.ak";
import "../src/fs/vfs.ak";
import "../src/net/netstack.ak";
import "../src/sys/syscall.ak";
import "../src/sys/elf_loader.ak";
import "../src/gui/desktop.ak";

func test_netstack() -> i32 {
    unsafe {
        if htons(0x1234) != 0x3412 { return 1; }
        if htonl(0x12345678) != 0x78563412 { return 2; }

        let ns = __ak_alloc(2048) as *mut NetStack;
        netstack_init(ns, ipv4_u32(10, 0, 2, 15), ipv4_u32(255, 255, 255, 0), ipv4_u32(10, 0, 2, 2), ipv4_u32(10, 0, 2, 3));

        let gw_mac = __ak_alloc(6) as u64;
        volatile_write8(gw_mac as *u8, 0xAA);
        volatile_write8((gw_mac + 1) as *u8, 0xBB);
        volatile_write8((gw_mac + 2) as *u8, 0xCC);
        volatile_write8((gw_mac + 3) as *u8, 0xDD);
        volatile_write8((gw_mac + 4) as *u8, 0xEE);
        volatile_write8((gw_mac + 5) as *u8, 0xFF);
        let out_mac = __ak_alloc(6) as u64;
        net_arp_put(ns, ipv4_u32(10, 0, 2, 2), gw_mac as *u8);
        if !net_arp_lookup(ns as *NetStack, ipv4_u32(10, 0, 2, 2), out_mac as *mut u8) { return 3; }
        if volatile_read8(out_mac as *u8) != 0xAA || volatile_read8((out_mac + 5) as *u8) != 0xFF { return 4; }

        let pkt = __ak_alloc(128) as u64;
        let icmp = __ak_alloc(16) as u64;
        let ilen = net_build_icmp_echo(icmp as *mut u8, false, 1, 1, null, 0);
        if ilen != 8 { return 5; }
        let tot = net_build_ipv4(pkt as *mut u8, ipv4_u32(10, 0, 2, 15), ipv4_u32(10, 0, 2, 2), IP_PROTO_ICMP, 42, icmp as *u8, 8);
        if tot != 28 { return 6; }
        if !net_verify_ipv4_checksum(pkt as *u8, tot) { return 7; }

        volatile_write8((pkt + 8) as *u8, 1);
        if net_verify_ipv4_checksum(pkt as *u8, tot) { return 8; }

        var st = TCP_STATE_LISTEN;
        st = net_tcp_step(st, TCP_SYN);
        if st != TCP_STATE_SYN_RCVD { return 9; }
        st = net_tcp_step(st, TCP_ACK);
        if st != TCP_STATE_ESTABLISHED { return 10; }
        st = net_tcp_step(st, TCP_FIN);
        if st != TCP_STATE_FIN_WAIT { return 11; }

        let dns_buf = __ak_alloc(64) as u64;
        let dlen = net_build_dns_query(dns_buf as *mut u8, 0xCAFE, "aksum.org");
        if dlen != 27 { return 12; }
        if volatile_read8((dns_buf + 12) as *u8) != 5 || volatile_read8((dns_buf + 18) as *u8) != 3 || volatile_read8((dns_buf + 22) as *u8) != 0 { return 13; }

        net_fw_add_rule(ns, 0, FW_ACTION_DROP, IP_PROTO_TCP, ipv4_u32(192, 168, 1, 0), ipv4_u32(255, 255, 255, 0), 22);
        if net_fw_eval(ns as *NetStack, IP_PROTO_TCP, ipv4_u32(192, 168, 1, 50), 22) != FW_ACTION_DROP { return 14; }
        if net_fw_eval(ns as *NetStack, IP_PROTO_TCP, ipv4_u32(192, 168, 1, 50), 80) != FW_ACTION_ALLOW { return 15; }
    }
    return 0;
}

func test_syscall_and_elf() -> i32 {
    unsafe {
        if validate_user_ptr(0xffffffff80000000, 16) { return 20; }
        if validate_user_ptr(0, 16) { return 21; }
        if !validate_user_ptr(0x401000, 4096) { return 22; }

        let st = __ak_alloc(1024) as *mut SyscallState;
        syscall_state_init(st);
        if syscall_dispatch(st, SYS_WRITE, 1, 0xffffffff80001000, 10, 0) != SYSCALL_ERR_FAULT { return 23; }
        if syscall_dispatch(st, SYS_WRITE, 1, 0x402000, 10, 0) != 10 { return 24; }
        if syscall_dispatch(st, SYS_IPC_SEND, 1, 2, 0x99, 0x1234) != 0 { return 25; }
        var msg: IpcMsg = IpcMsg { src_tid: 0, dst_tid: 0, tag: 0, val0: 0, val1: 0 };
        if !ipc_recv(((st as u64) + 24) as *mut IpcQueue, &raw mut msg) { return 26; }
        if msg.src_tid != 1 || msg.dst_tid != 2 || msg.tag != 0x99 || msg.val0 != 0x1234 { return 27; }

        let ep = __ak_alloc(256) as u64;
        let hdr = ep as *mut Elf64Header;
        (*hdr).magic0 = 0x7F; (*hdr).magic1 = 69; (*hdr).magic2 = 76; (*hdr).magic3 = 70;
        (*hdr).elf_class = 2; (*hdr).endian = 1; (*hdr).ident_ver = 1;
        (*hdr).e_type = 2; (*hdr).e_machine = 62; (*hdr).e_version = 1;
        (*hdr).e_entry = 0x400000;
        (*hdr).e_phoff = 64;
        (*hdr).e_ehsize = 64;
        (*hdr).e_phentsize = 56;
        (*hdr).e_phnum = 1;

        let ph = (ep + 64) as *mut Elf64Phdr;
        (*ph).p_type = ELF_PT_LOAD;
        (*ph).p_flags = ELF_PF_R | ELF_PF_X;
        (*ph).p_offset = 128;
        (*ph).p_vaddr = 0x400000;
        (*ph).p_paddr = 0x400000;
        (*ph).p_filesz = 4;
        (*ph).p_memsz = 4;
        (*ph).p_align = 4096;
        volatile_write32((ep + 128) as *u8, 0x909090C3);

        let elf_ram = __ak_alloc(131072) as u64;
        let elf_bm = __ak_alloc(512) as u64;
        var pmm: PmmState = PmmState {
            bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0, used_pages: 0, highest_addr: 0, next_hint: 0
        };
        pmm_init(&raw mut pmm, elf_bm, 512, 131072);
        pmm_mark_free_range(&raw mut pmm, 4096, 131072 - 4096);
        var vmm: VmmSpace = VmmSpace {
            pml4_phys: 0, hhdm_offset: 0, phys_bias: 0, table_allocs: 0, mapped_pages: 0
        };
        if !vmm_init(&raw mut vmm, &raw mut pmm, 0, elf_ram) { return 28; }

        var info: LoadedElfInfo = LoadedElfInfo { entry_rip: 0, user_stack_top: 0, segments_mapped: 0, pages_mapped: 0 };
        if !elf64_load_user_vmm(ep as *u8, 256, &raw mut vmm, &raw mut pmm, &raw mut info) { return 29; }
        if info.entry_rip != 0x400000 || info.segments_mapped != 1 || info.pages_mapped != 2 { return 30; }
        let code_phys = vmm_virt_to_phys(&raw vmm, 0x400000);
        if code_phys == 0 { return 31; }
        if volatile_read32((elf_ram + code_phys) as *u8) != 0x909090C3 { return 32; }

        (*ph).p_flags = ELF_PF_R | ELF_PF_W | ELF_PF_X;
        if elf64_load_user_vmm(ep as *u8, 256, &raw mut vmm, &raw mut pmm, &raw mut info) { return 33; }
    }
    return 0;
}

func test_gui_and_fmt() -> i32 {
    unsafe {
        let dec = __ak_alloc(32) as u64;
        if fmt_u64_dec(12345, dec as *mut u8, 32) != 5 { return 40; }
        if volatile_read8(dec as *u8) != 49 || volatile_read8((dec + 4) as *u8) != 53 { return 41; }

        let fb_pixels = __ak_alloc(16384) as u64;
        var fb: Framebuffer = Framebuffer {
            base: 0, width: 0, height: 0, pitch: 0, bpp: 0,
            cursor_col: 0, cursor_row: 0, fg_color: 0, bg_color: 0
        };
        fb_init(&raw mut fb, fb_pixels, 64, 64, 64 * 4, 32);

        let d = __ak_alloc(1024) as *mut DesktopState;
        desktop_init(d);
        let wid = desktop_create_window(d, 4, 4, 32, 32, "TERM", 0x00112233, 0x00445566);
        if wid != 1 { return 42; }
        desktop_render(d as *DesktopState, &raw fb);
        if fb_get_pixel(&raw fb, 10, 6) != 0x00112233 { return 43; }
        if fb_get_pixel(&raw fb, 10, 30) != 0x00445566 { return 44; }
        if fb_get_pixel(&raw fb, 10, 50) != 0x001E293B { return 45; }

        let vfs = __ak_alloc(40960) as *mut VfsState;
        vfs_init(vfs);
        let bm = __ak_alloc(512) as u64;
        var pmm: PmmState = PmmState {
            bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0, used_pages: 0, highest_addr: 0, next_hint: 0
        };
        pmm_init(&raw mut pmm, bm, 512, 65536);
        pmm_mark_free_range(&raw mut pmm, 4096, 61440);

        let out = __ak_alloc(64);
        let cmd = "uname";
        if os_shell_eval(d, cmd as *u8, &raw pmm, vfs as *VfsState, out as *mut u8, 64) != 0 { return 46; }
        if volatile_read8(out) != 65 || volatile_read8((out as u64 + 6) as *u8) != 79 { return 47; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_netstack();
    if r1 != 0 { return r1; }
    let r2 = test_syscall_and_elf();
    if r2 != 0 { return r2; }
    let r3 = test_gui_and_fmt();
    if r3 != 0 { return r3; }
    return 0;
}
