// Host-executed persistence & block-device FAT32 test (Format -> Write -> Unmount -> Remount -> Read -> Unlink)

import "../src/drivers/blk.ak";
import "../src/fs/fat32.ak";

func test_fat32_persistence() -> i32 {
    unsafe {
        // 128 KB raw disk image buffer simulating persistent block storage
        let disk_buf = __ak_alloc(131072) as u64;
        var dev1: BlkDevice = BlkDevice {
            kind: 0, sector_size: 0, total_sectors: 0, ram_base: 0,
            io_base: 0, drive_sel: 0, ready: 0, reads: 0, writes: 0
        };
        if !blk_init_ramdisk(&raw mut dev1, disk_buf, 131072) { return 1; }

        var vol1: Fat32Volume = Fat32Volume {
            bytes_per_sector: 0, sectors_per_cluster: 0, num_fats: 0, reserved_sectors: 0,
            fat_size_sectors: 0, total_sectors: 0, root_cluster: 0, fat_start_lba: 0,
            data_start_lba: 0, valid: 0, dev: null, next_free_hint: 0
        };
        if !fat32_format(&raw mut dev1, &raw mut vol1, 1) { return 2; }
        if !fat32_mkdir(&raw mut vol1, "/docs") { return 3; }

        let msg1 = "AKSUM OS PERSISTENT FAT32 TEST PAYLOAD 0123456789";
        let wr1 = fat32_write_file(&raw mut vol1, "/docs/readme.txt", msg1 as *u8, 49);
        if wr1 != 49 { return 4; }

        let msg2 = "BOOT=AKSUM";
        let wr2 = fat32_write_file(&raw mut vol1, "/config.sys", msg2 as *u8, 10);
        if wr2 != 10 { return 5; }

        // Simulate reboot / remount from the exact same backing disk image with fresh descriptors
        var dev2: BlkDevice = BlkDevice {
            kind: 0, sector_size: 0, total_sectors: 0, ram_base: 0,
            io_base: 0, drive_sel: 0, ready: 0, reads: 0, writes: 0
        };
        if !blk_init_ramdisk(&raw mut dev2, disk_buf, 131072) { return 6; }
        var vol2: Fat32Volume = Fat32Volume {
            bytes_per_sector: 0, sectors_per_cluster: 0, num_fats: 0, reserved_sectors: 0,
            fat_size_sectors: 0, total_sectors: 0, root_cluster: 0, fat_start_lba: 0,
            data_start_lba: 0, valid: 0, dev: null, next_free_hint: 0
        };
        if !fat32_mount(&raw mut dev2, &raw mut vol2) { return 7; }

        let rbuf = __ak_alloc(128) as *mut u8;
        let rd1 = fat32_read_file(&raw vol2, "/docs/readme.txt", rbuf, 128);
        if rd1 != 49 { return 8; }
        if volatile_read8(rbuf as *u8) != 65 || volatile_read8((rbuf as u64 + 48) as *u8) != 57 { return 9; }

        let rd2 = fat32_read_file(&raw vol2, "/config.sys", rbuf, 128);
        if rd2 != 10 { return 10; }
        if volatile_read8(rbuf as *u8) != 66 || volatile_read8((rbuf as u64 + 5) as *u8) != 65 { return 11; }

        // Unlink and verify persistent deletion across another remount
        if !fat32_unlink(&raw mut vol2, "/config.sys") { return 12; }
        var vol3: Fat32Volume = Fat32Volume {
            bytes_per_sector: 0, sectors_per_cluster: 0, num_fats: 0, reserved_sectors: 0,
            fat_size_sectors: 0, total_sectors: 0, root_cluster: 0, fat_start_lba: 0,
            data_start_lba: 0, valid: 0, dev: null, next_free_hint: 0
        };
        if !fat32_mount(&raw mut dev2, &raw mut vol3) { return 13; }
        if fat32_read_file(&raw vol3, "/config.sys", rbuf, 128) >= 0 { return 14; }
        if fat32_read_file(&raw vol3, "/docs/readme.txt", rbuf, 128) != 49 { return 15; }
    }
    return 0;
}

func main() -> i32 {
    return test_fat32_persistence();
}
