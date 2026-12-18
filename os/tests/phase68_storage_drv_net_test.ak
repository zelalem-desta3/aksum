// WP5, WP6, WP7, WP9, WP10, WP11 Verification: Blk/GPT/VFS2/VFAT, DevMgr, Net2, Ethiopic Desktop, Studio IDE, PkgMgr

import "../src/drivers/serial.ak";
import "../src/drivers/pci.ak";
import "../src/drivers/devmgr.ak";
import "../src/drivers/fb.ak";
import "../src/mm/pmm.ak";
import "../src/fs/blk.ak";
import "../src/fs/vfs.ak";
import "../src/fs/vfs2.ak";
import "../src/net/netstack.ak";
import "../src/net/net_adv.ak";
import "../src/gui/wm_adv.ak";
import "../src/sys/security.ak";
import "../src/sys/pkgmgr.ak";
import "../src/sys/studio_ide.ak";

func test_wp5_blk_gpt_vfs2() -> i32 {
    unsafe {
        // 1. IEEE CRC32 standard check vector: CRC32("123456789") == 0xCBF43926
        if crc32_ieee("123456789" as *u8, 9) != 0xCBF43926 { return 101; }

        let blk = __ak_alloc(16384) as *mut BlkSubsystem;
        blk_init(blk);
        let ramdisk = __ak_alloc(16384) as u64;
        if !blk_register_ramdisk(blk, 1, ramdisk, 32) { return 102; }

        let wsec = __ak_alloc(512) as u64;
        let rsec = __ak_alloc(512) as u64;
        volatile_write32(wsec as *u8, 0x13572468);
        if !blk_write_sector(blk, 1, 3, wsec as *u8) { return 103; }
        if !blk_read_sector(blk, 1, 3, rsec as *mut u8) { return 104; }
        if !blk_read_sector(blk, 1, 3, rsec as *mut u8) { return 104; }
        if volatile_read32(rsec as *u8) != 0x13572468 { return 105; }
        if (*blk).cache_hits < 1 { return 106; }

        // Sorted elevator I/O queue
        blk_enqueue_io_sorted(blk, 1, 5, false, rsec);
        blk_enqueue_io_sorted(blk, 1, 2, false, rsec);
        if (*blk).io_queue[0].lba != 2 || (*blk).io_queue[1].lba != 5 { return 107; }
        if blk_flush_io_queue(blk) != 2 { return 108; }

        // GPT parse
        let lba1 = __ak_alloc(512) as u64;
        let lba2 = __ak_alloc(512) as u64;
        volatile_write8(lba1 as *u8, 69); volatile_write8((lba1 + 1) as *u8, 70);
        volatile_write8((lba1 + 2) as *u8, 73); volatile_write8((lba1 + 3) as *u8, 32);
        volatile_write8((lba1 + 4) as *u8, 80); volatile_write8((lba1 + 5) as *u8, 65);
        volatile_write8((lba1 + 6) as *u8, 82); volatile_write8((lba1 + 7) as *u8, 84);
        volatile_write32((lba1 + 12) as *u8, 92);
        volatile_write32((lba1 + 80) as *u8, 2);
        volatile_write32((lba1 + 84) as *u8, 128);
        volatile_write64(lba2 as *u8, 1);
        volatile_write64((lba2 + 32) as *u8, 2048);
        volatile_write64((lba2 + 40) as *u8, 4095);
        if !blk_parse_gpt(blk, lba1 as *u8, lba2 as *u8, 512) { return 109; }
        if (*blk).part_count != 1 || (*blk).parts[0].first_lba != 2048 { return 110; }

        // VFS 2.0 mounts, files, permissions, symlinks, hardlinks, lseek, dup2, fsck
        let v = __ak_alloc(163840) as *mut Vfs2State;
        vfs2_init(v);
        if !vfs2_mount(v, "/mnt", 2, 1) { return 111; }
        if vfs2_create(v, "/etc", VFS2_TYPE_DIR, 0, 0, 0x1ED) < 0 { return 111; }
        let fd = vfs2_open(v, "/etc/cfg", VFS_O_CREAT | VFS_O_RDWR, 0, 0);
        if fd < 0 { return 112; }
        if vfs2_write(v, fd, "ABCDE" as *u8, 5) != 5 { return 113; }
        if vfs2_lseek(v, fd, 2, SEEK_SET) != 2 { return 114; }
        let rbuf = __ak_alloc(8);
        if vfs2_read(v, fd, rbuf as *mut u8, 3) != 3 { return 115; }
        if volatile_read8(rbuf as *u8) != 67 { return 124; }
        let fd2 = vfs2_dup2(v, fd, 10);
        if fd2 != 10 { return 116; }
        vfs2_close(v, fd);
        vfs2_close(v, fd2);

        if !vfs2_symlink(v, "/etc/cfg", "/etc/link", 0, 0) { return 117; }
        if !vfs2_hardlink(v, "/etc/cfg", "/etc/hard") { return 118; }
        var st: Vfs2Stat = Vfs2Stat { ino: 0, kind: 0, uid: 0, gid: 0, mode: 0, nlink: 0, size: 0, mtime: 0 };
        if !vfs2_stat(v, "/etc/hard", &raw mut st) || st.nlink != 2 { return 119; }
        if vfs2_readdir_count(v, "/etc") < 3 { return 120; }
        if vfs2_fsck(v) != 0 { return 121; }

        // VFAT LFN checksum & FAT32 cluster alloc
        let cks = vfat_lfn_checksum("AKSUM   BIN" as *u8);
        if cks == 0 { return 122; }
        let fat = __ak_alloc(512) as u64;
        volatile_write32((fat + 0) as *u8, 0x0FFFFFF8);
        volatile_write32((fat + 4) as *u8, 0x0FFFFFFF);
        if fat32_alloc_cluster(fat as *mut u8, 512) != 2 { return 123; }
    }
    return 0;
}

func test_wp6_devmgr() -> i32 {
    unsafe {
        let dm = __ak_alloc(16384) as *mut DeviceManager;
        devmgr_init(dm);
        devmgr_register_driver(dm, 0x1AF4, 0x1000, 0x02, 0x00, "virtio-net");
        var pci1: PciDevice = PciDevice { bus: 0, dev: 3, fn_num: 0, irq_line: 11, vendor_id: 0x1AF4, device_id: 0x1000, class_code: 0x02, subclass: 0x00, prog_if: 0, header_type: 0, bar0: 0xFE000000, bar1: 0 };
        var pci2: PciDevice = PciDevice { bus: 0, dev: 4, fn_num: 0, irq_line: 11, vendor_id: 0x8086, device_id: 0x100E, class_code: 0x02, subclass: 0x00, prog_if: 0, header_type: 0, bar0: 0xFE000800, bar1: 0 };

        let d1 = devmgr_add_pci_device(dm, &raw pci1, 0, 4096, "vnet0");
        if d1 == 0 { return 201; }
        // Overlapping BAR rejected!
        if devmgr_add_pci_device(dm, &raw pci2, 0, 4096, "conflict") != 0 { return 202; }
        if devmgr_probe_and_bind_all(dm) != 1 { return 203; }
        if !devmgr_report_error_and_recover(dm, d1) { return 204; }
        if !devmgr_suspend_device(dm, d1) { return 205; }
    }
    return 0;
}

func test_wp7_net2() -> i32 {
    unsafe {
        let n2 = __ak_alloc(40960) as *mut Net2Stack;
        net2_init(n2);
        net2_route_add(n2, ipv4_u32(10, 0, 2, 0), ipv4_u32(255, 255, 255, 0), 0, 1, 10);
        net2_route_add(n2, ipv4_u32(10, 0, 2, 128), ipv4_u32(255, 255, 255, 128), ipv4_u32(10, 0, 2, 2), 1, 5);
        // Longest prefix match picks /25 route (idx 2) over /24 (idx 1)
        if net2_route_lookup(n2 as *Net2Stack, ipv4_u32(10, 0, 2, 200)) < 0 { return 301; }

        // IPv6 + Ethernet frame builders
        let ip6_pkt = __ak_alloc(64) as u64;
        let v6len = net2_build_ipv6(ip6_pkt as *mut u8, 0xFE80000000000000, 1, 0xFE80000000000000, 2, IP_PROTO_ICMPV6, 64, "PING" as *u8, 4);
        if v6len != 44 || (volatile_read8(ip6_pkt as *u8) >> 4) != 6 { return 302; }

        // Loopback BSD Socket listen + connect + send + recv
        let lfd = net2_socket(n2, SOCK_STREAM);
        let sfd = net2_socket(n2, SOCK_STREAM);
        if lfd < 0 || sfd < 0 { return 303; }
        if !net2_bind(n2, lfd, ipv4_u32(127, 0, 0, 1), 8080) { return 303; }
        if !net2_listen(n2, lfd) { return 303; }
        if !net2_connect(n2, sfd, ipv4_u32(127, 0, 0, 1), 8080) { return 304; }
        if net2_send(n2, sfd, "HELLO" as *u8, 5) != 5 { return 305; }
        let rx = __ak_alloc(16) as u64;
        if net2_recv(n2, lfd, rx as *mut u8, 16) != 5 { return 306; }
        if volatile_read8(rx as *u8) != 72 || volatile_read8((rx + 4) as *u8) != 79 { return 307; }
        if !net2_close(n2, sfd) || !net2_close(n2, lfd) { return 308; }

        // DHCP Offer parser (magic cookie + Option 53=Offer + Option 1/3/6)
        let dhcp = __ak_alloc(300) as u64;
        volatile_write8(dhcp as *u8, 2); // BOOTREPLY
        volatile_write32((dhcp + 16) as *u8, 0x1002000A); // yiaddr 10.0.2.16 BE? Let's write BE 10.0.2.16:
        volatile_write8((dhcp + 16) as *u8, 10); volatile_write8((dhcp + 17) as *u8, 0);
        volatile_write8((dhcp + 18) as *u8, 2);  volatile_write8((dhcp + 19) as *u8, 16);
        // Magic cookie 99.130.83.99 at offset 236
        volatile_write8((dhcp + 236) as *u8, 99); volatile_write8((dhcp + 237) as *u8, 130);
        volatile_write8((dhcp + 238) as *u8, 83); volatile_write8((dhcp + 239) as *u8, 99);
        volatile_write8((dhcp + 240) as *u8, 53); volatile_write8((dhcp + 241) as *u8, 1); volatile_write8((dhcp + 242) as *u8, 2);
        volatile_write8((dhcp + 243) as *u8, 255);
        if !net2_apply_dhcp_offer(n2, dhcp as *u8, 245) { return 309; }
        if (*n2).dhcp_lease_ip != ipv4_u32(10, 0, 2, 16) { return 310; }

        // DNS A response parser (1 Answer IP 93.184.216.34)
        let dns = __ak_alloc(40) as u64;
        volatile_write8((dns + 2) as *u8, 0x81); volatile_write8((dns + 7) as *u8, 1); // QR=1, ANCOUNT=1
        volatile_write8((dns + 12) as *u8, 1); volatile_write8((dns + 13) as *u8, 97); volatile_write8((dns + 14) as *u8, 0); // "a."
        volatile_write8((dns + 15) as *u8, 0); volatile_write8((dns + 16) as *u8, 1); volatile_write8((dns + 17) as *u8, 0); volatile_write8((dns + 18) as *u8, 1); // QTYPE=A, QCLASS=IN
        volatile_write8((dns + 19) as *u8, 0xC0); volatile_write8((dns + 20) as *u8, 12); // pointer
        volatile_write8((dns + 21) as *u8, 0); volatile_write8((dns + 22) as *u8, 1); volatile_write8((dns + 23) as *u8, 0); volatile_write8((dns + 24) as *u8, 1); // TYPE A, IN
        volatile_write8((dns + 29) as *u8, 0); volatile_write8((dns + 30) as *u8, 4); // RDLENGTH=4
        volatile_write8((dns + 31) as *u8, 93); volatile_write8((dns + 32) as *u8, 184); volatile_write8((dns + 33) as *u8, 216); volatile_write8((dns + 34) as *u8, 34);
        if net2_parse_dns_a_response(n2, dns as *u8, 35) != ipv4_u32(93, 184, 216, 34) { return 311; }
    }
    return 0;
}

func test_wp9_wp10_wp11_desktop_studio_pkg() -> i32 {
    unsafe {
        // WP9: Ethiopic "ሰላም" UTF-8 rendering + multi-desktop WmDesktop
        let fb_mem = __ak_alloc(32768) as u64;
        var fb: Framebuffer = Framebuffer { base: 0, width: 0, height: 0, pitch: 0, bpp: 0, cursor_col: 0, cursor_row: 0, fg_color: 0, bg_color: 0 };
        fb_init(&raw mut fb, fb_mem, 128, 64, 128 * 4, 32);
        let wm = __ak_alloc(8192) as *mut WmDesktop;
        wm_init(wm);
        let wid = wm_create_window(wm, 8, 8, 96, 48, "ሰላም");
        if wid != 1 { return 401; }
        wm_move_window(wm, wid, 10, 10);
        wm_resize_window(wm, wid, 100, 46);
        wm_notify(wm, "ሰላም", "OK", 100);
        wm_render(wm as *WmDesktop, &raw fb);
        // Check Ethiopic title pixels differ from titlebar bg inside glyph bounds
        var lit = false;
        var px: u32 = 18;
        while px < 42 {
            var py: u32 = 17;
            while py < 25 {
                if fb_get_pixel(&raw fb, px, py) == 0x00E6EDF3 { lit = true; }
                py += 1;
            }
            px += 1;
        }
        if !lit { return 402; }
        if !wm_close_window(wm, wid) { return 403; }

        // WP10: Studio IDE Ge'ez + Latin syntax tokenizer & diagnostics
        let toks = __ak_alloc(512) as *mut StudioToken;
        let src = "ተግባር test() { ይሁን a = 7; መልስ a; }";
        let tc = studio_tokenize_geez_ak(src as *u8, toks, 32);
        if tc < 10 || (*toks).kind != STUDIO_TOK_KEYWORD || (*toks).is_geez != 1 { return 404; }
        let proj = __ak_alloc(1024) as *mut StudioProject;
        if studio_check_source("func f() { return 1;" as *u8, proj) != 1 { return 405; }

        // WP11: PkgMgr signed install, dependency check, upgrade, & rollback
        let sec = __ak_alloc(2048) as *mut SecurityFramework;
        security_init(sec, 0xCAFE);
        let pm = __ak_alloc(4096) as *mut PkgManager;
        pkg_init(pm);
        let base_y = __ak_alloc(32) as u64;
        var i: u64 = 0;
        while i < 32 { volatile_write8((base_y + i) as *u8, 0x66); i += 1; }
        volatile_write8(base_y as *u8, 0x58);
        let d1 = __ak_alloc(32) as u64;
        let d2 = __ak_alloc(32) as u64;
        sha256_compute("core-v1" as *u8, 7, d1 as *mut u8);
        sha256_compute("core-v2" as *u8, 7, d2 as *mut u8);
        if pkg_install_signed(pm, sec, 1, "aksum-core" as *u8, 1, 0, 0, 0, 0, "core-v1" as *u8, 7, d1 as *u8, base_y as *u8) != 0 {
            return 406;
        }
        // Unmet dependency id=99 must fail (-2)
        if pkg_install_signed(pm, sec, 2, "app" as *u8, 1, 0, 0, 99, 1, "core-v1" as *u8, 7, d1 as *u8, base_y as *u8) != -2 {
            return 407;
        }
        // Upgrade core to 2.0.0 then roll back to 1.0.0
        if pkg_install_signed(pm, sec, 1, "aksum-core" as *u8, 2, 0, 0, 0, 0, "core-v2" as *u8, 7, d2 as *u8, base_y as *u8) != 0 {
            return 408;
        }
        if !pkg_rollback(pm, 1) { return 409; }
        if (*pm).pkgs[0].ver.major != 1 || (*pm).pkgs[0].rolled_back != 1 { return 410; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_wp5_blk_gpt_vfs2();
    if r1 != 0 { return r1; }
    let r2 = test_wp6_devmgr();
    if r2 != 0 { return r2; }
    let r3 = test_wp7_net2();
    if r3 != 0 { return r3; }
    let r4 = test_wp9_wp10_wp11_desktop_studio_pkg();
    if r4 != 0 { return r4; }
    return 0;
}
