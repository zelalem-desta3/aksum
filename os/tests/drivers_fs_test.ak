// Host-executed unit tests for PCI, Keyboard, VirtIO, VFS/RAMFS, and FAT32

import "../src/drivers/pci.ak";
import "../src/drivers/keyboard.ak";
import "../src/drivers/virtio.ak";
import "../src/fs/vfs.ak";
import "../src/fs/fat32.ak";

func test_drivers() -> i32 {
    unsafe {
        if pci_cfg_addr(1, 2, 3, 0x10) != 0x80011310 { return 1; }
        if pci_ecam_addr(0xE0000000, 1, 2, 3, 0x10) != 0xE0113010 { return 2; }

        var dev: PciDevice = PciDevice {
            bus: 0, dev: 0, fn_num: 0, irq_line: 0, vendor_id: 0, device_id: 0,
            class_code: 0, subclass: 0, prog_if: 0, header_type: 0, bar0: 0, bar1: 0
        };
        if !pci_decode_header(0, 3, 0, 0x10001AF4, 0x02000000, 0x00000000, 0xC001, 0xFEBC0000, 0x0000010B, &raw mut dev) {
            return 3;
        }
        if dev.vendor_id != 0x1AF4 || dev.device_id != 0x1000 || dev.class_code != 2 || dev.irq_line != 11 {
            return 4;
        }
        if pci_decode_header(0, 4, 0, 0xFFFFFFFF, 0, 0, 0, 0, 0, &raw mut dev) { return 5; }

        let kbd = __ak_alloc(128) as *mut KeyboardState;
        kbd_init(kbd);
        kbd_process_scancode(kbd, 0x1E);
        kbd_process_scancode(kbd, 0x9E);
        kbd_process_scancode(kbd, 0x2A);
        kbd_process_scancode(kbd, 0x1E);
        kbd_process_scancode(kbd, 0x02);
        kbd_process_scancode(kbd, 0xAA);
        kbd_process_scancode(kbd, 0x1D);
        kbd_process_scancode(kbd, 0x2E);
        if kbd_pop_char(kbd) != 97 { return 6; }
        if kbd_pop_char(kbd) != 65 { return 7; }
        if kbd_pop_char(kbd) != 33 { return 8; }
        if kbd_pop_char(kbd) != 3 { return 9; }
        if kbd_pop_char(kbd) != -1 { return 10; }

        let desc_mem = __ak_alloc(256) as u64;
        let avail_mem = __ak_alloc(64) as u64;
        let used_mem = __ak_alloc(128) as u64;
        var vq: VirtQueue = VirtQueue {
            size: 0, last_used_idx: 0, avail_idx: 0, desc_addr: 0, avail_addr: 0, used_addr: 0
        };
        if !virtq_init(&raw mut vq, 8, desc_mem, avail_mem, used_mem) { return 11; }
        if !virtq_set_desc(&raw vq, 0, 0x100000, 16, VIRTQ_DESC_F_NEXT, 1) { return 12; }
        if !virtq_set_desc(&raw vq, 1, 0x101000, 512, VIRTQ_DESC_F_WRITE, 0) { return 13; }
        if !virtq_submit(&raw mut vq, 0) { return 14; }
        if volatile_read16((vq.avail_addr + 2) as *u8) != 1 { return 15; }
        volatile_write32((vq.used_addr + 4) as *u8, 0);
        volatile_write32((vq.used_addr + 8) as *u8, 512);
        volatile_write16((vq.used_addr + 2) as *u8, 1);

        var ue: VirtqUsedElem = VirtqUsedElem { id: 0, len: 0 };
        if !virtq_poll_used(&raw mut vq, &raw mut ue) { return 16; }
        if ue.id != 0 || ue.len != 512 { return 17; }
    }
    return 0;
}

func test_vfs_and_fat32() -> i32 {
    unsafe {
        let v = __ak_alloc(40960) as *mut VfsState;
        vfs_init(v);
        let fd = vfs_open(v, "/boot_log", VFS_O_CREAT | VFS_O_RDWR);
        if fd < 0 { return 20; }
        let msg = "AKSUM-VFS";
        if vfs_write(v, fd, msg as *u8, 9) != 9 { return 21; }
        if !vfs_close(v, fd) { return 22; }

        let fd2 = vfs_open(v, "/boot_log", VFS_O_RDONLY);
        if fd2 < 0 { return 23; }
        let rbuf = __ak_alloc(16);
        if vfs_read(v, fd2, rbuf as *mut u8, 16) != 9 { return 24; }
        if volatile_read8(rbuf) != 65 || volatile_read8((rbuf as u64 + 5) as *u8) != 45 || volatile_read8((rbuf as u64 + 8) as *u8) != 83 { return 25; }
        vfs_close(v, fd2);
        if !vfs_unlink(v, "/boot_log") { return 26; }
        if vfs_find_ino(v as *VfsState, "/boot_log") >= 0 { return 27; }

        let p = __ak_alloc(512) as u64;
        volatile_write16((p + 11) as *u8, 512);
        volatile_write8((p + 13) as *u8, 8);
        volatile_write16((p + 14) as *u8, 32);
        volatile_write8((p + 16) as *u8, 2);
        volatile_write32((p + 32) as *u8, 131072);
        volatile_write32((p + 36) as *u8, 512);
        volatile_write32((p + 44) as *u8, 2);
        volatile_write16((p + 510) as *u8, 0xAA55);

        var vol: Fat32Volume = Fat32Volume {
            bytes_per_sector: 0, sectors_per_cluster: 0, num_fats: 0, reserved_sectors: 0,
            fat_size_sectors: 0, total_sectors: 0, root_cluster: 0, fat_start_lba: 0, data_start_lba: 0, valid: 0
        };
        if !fat32_parse_bpb(p as *u8, &raw mut vol) { return 28; }
        if fat32_cluster_to_lba(&raw vol, 3) != 1064 { return 29; }

        let fat_sec = __ak_alloc(64) as u64;
        volatile_write32((fat_sec + 8) as *u8, 0x00000005);
        if fat32_next_cluster(fat_sec as *u8, 64, 2) != 5 { return 30; }

        let dp = __ak_alloc(32) as u64;
        volatile_write8(dp as *u8, 75);
        volatile_write8((dp + 11) as *u8, 0x20);
        volatile_write16((dp + 26) as *u8, 7);
        volatile_write32((dp + 28) as *u8, 4096);
        var de: Fat32DirEntry = Fat32DirEntry { name: [0; 11], attr: 0, first_cluster: 0, file_size: 0 };
        if !fat32_parse_dirent(dp as *u8, &raw mut de) { return 31; }
        if de.first_cluster != 7 || de.file_size != 4096 { return 32; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_drivers();
    if r1 != 0 { return r1; }
    let r2 = test_vfs_and_fat32();
    if r2 != 0 { return r2; }
    return 0;
}
