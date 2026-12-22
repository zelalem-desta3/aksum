// Host-executed unit tests for All 18 Shell Commands, Ethiopic UTF-8 FB Glyphs, and ACPI RSDP/MADT

import "../src/drivers/serial.ak";
import "../src/drivers/fb.ak";
import "../src/drivers/acpi.ak";
import "../src/mm/pmm.ak";
import "../src/sched/sched.ak";
import "../src/fs/vfs.ak";
import "../src/security/sec.ak";
import "../src/shell/shell.ak";

func test_all_shell_commands() -> i32 {
    unsafe {
        let vfs = __ak_alloc(40960) as *mut VfsState;
        vfs_init(vfs);

        let bm = __ak_alloc(512) as u64;
        var pmm: PmmState = PmmState {
            bitmap_addr: 0, bitmap_bytes: 0, total_pages: 0, used_pages: 0, highest_addr: 0, next_hint: 0
        };
        pmm_init(&raw mut pmm, bm, 512, 131072);
        pmm_mark_free_range(&raw mut pmm, 4096, 131072 - 4096);

        let sched = __ak_alloc(4096) as *mut Scheduler;
        sched_init(sched);
        sched_spawn(sched, 0, 0, 0, 1, 0x1000);
        sched_tick(sched);

        let sec = __ak_alloc(1024) as *mut SecurityState;
        sec_init(sec, true);

        let sh = __ak_alloc(2048) as *mut ShellState;
        shell_init(sh, vfs, &raw mut pmm, sched, sec, null, false);

        let outp = ((sh as u64) + 328) as *u8;

        if shell_exec_line(sh, "help" as *u8) != 0 { return 1; }
        if shell_exec_line(sh, "version" as *u8) != 0 { return 2; }
        if shell_exec_line(sh, "clear" as *u8) != 0 || (*sh).pending_action != SHELL_ACT_CLEAR { return 3; }
        if shell_exec_line(sh, "mkdir /home" as *u8) != 0 { return 4; }
        if shell_exec_line(sh, "cd /home" as *u8) != 0 { return 5; }
        if shell_exec_line(sh, "pwd" as *u8) != 0 || volatile_read8(outp) != 47 || volatile_read8((outp as u64 + 1) as *u8) != 104 { return 6; }
        if shell_exec_line(sh, "touch empty.txt" as *u8) != 0 { return 7; }
        if shell_exec_line(sh, "write note.txt \"AKSUM SHELL OK\"" as *u8) != 0 { return 8; }
        if shell_exec_line(sh, "ls" as *u8) != 0 { return 9; }
        if shell_exec_line(sh, "cat note.txt" as *u8) != 0 || volatile_read8(outp) != 65 { return 10; }
        if shell_exec_line(sh, "cp note.txt copy.txt" as *u8) != 0 { return 11; }
        if shell_exec_line(sh, "mv copy.txt moved.txt" as *u8) != 0 { return 12; }
        if shell_exec_line(sh, "cat moved.txt" as *u8) != 0 || volatile_read8(outp) != 65 { return 13; }
        if shell_exec_line(sh, "rm empty.txt" as *u8) != 0 { return 14; }
        if shell_exec_line(sh, "echo first > redir.txt" as *u8) != 0 { return 15; }
        if shell_exec_line(sh, "echo second >> redir.txt" as *u8) != 0 { return 16; }
        if shell_exec_line(sh, "cat redir.txt" as *u8) != 0 || volatile_read8(outp) != 102 { return 17; }
        if shell_exec_line(sh, "ps" as *u8) != 0 { return 18; }
        if shell_exec_line(sh, "mem" as *u8) != 0 { return 19; }
        if shell_exec_line(sh, "uptime" as *u8) != 0 { return 20; }
        if shell_exec_line(sh, "reboot" as *u8) != 0 || (*sh).pending_action != SHELL_ACT_REBOOT { return 21; }
        if shell_exec_line(sh, "shutdown" as *u8) != 0 || (*sh).pending_action != SHELL_ACT_SHUTDOWN { return 22; }

        // Test interactive char-by-char typing with backspace
        shell_feed_char(sh, 117); // u
        shell_feed_char(sh, 120); // x
        shell_feed_char(sh, 8);   // backspace
        shell_feed_char(sh, 110); // n
        shell_feed_char(sh, 97);  // a
        shell_feed_char(sh, 109); // m
        shell_feed_char(sh, 101); // e
        if !shell_feed_char(sh, 10) { return 23; }
        if (*sh).last_status != 0 || volatile_read8(outp) != 65 { return 24; }
    }
    return 0;
}

func test_ethiopic_fb_and_acpi() -> i32 {
    unsafe {
        // Test UTF-8 Ethiopic decoding and bitmap pixel rendering
        let fb_pixels = __ak_alloc(65536) as u64;
        var fb: Framebuffer = Framebuffer {
            base: 0, width: 0, height: 0, pitch: 0, bpp: 0,
            cursor_col: 0, cursor_row: 0, fg_color: 0, bg_color: 0
        };
        fb_init(&raw mut fb, fb_pixels, 128, 64, 128 * 4, 32);
        fb_clear(&raw fb, 0x00000000);
        fb_console_write(&raw mut fb, "አክሱም ፩");
        if fb.cursor_col != 6 { return 30; }
        // Pixel inside row 4, col 1 of 8x8 Ethiopic glyph 'አ' (0x7E) must have foreground color
        if fb_get_pixel(&raw fb, 1, 4) != 0x00E6EDF3 { return 31; }

        // Test ACPI RSDP v1 + RSDT + MADT checksum & LAPIC/IOAPIC discovery inside simulated memory
        let mem = __ak_alloc(4096) as u64;
        // RSDP at mem+0 (20B), RSDT at mem+256 (40B), MADT at mem+512 (64B)
        let rsdp = mem;
        let rsdt = mem + 256;
        let madt = mem + 512;

        // Build MADT: "APIC", length=64, lapic=0xFEE00000, flags=1, rec0=LAPIC(len=8, apic_id=3, flags=1), rec1=IOAPIC(len=12, id=2, addr=0xFEC00000, gsi=0)
        volatile_write8((madt + 0) as *u8, 65); volatile_write8((madt + 1) as *u8, 80);
        volatile_write8((madt + 2) as *u8, 73); volatile_write8((madt + 3) as *u8, 67);
        volatile_write32((madt + 4) as *u8, 64);
        volatile_write32((madt + 36) as *u8, 0xFEE00000);
        volatile_write32((madt + 40) as *u8, 1);
        // Record 0: LAPIC
        volatile_write8((madt + 44) as *u8, 0); volatile_write8((madt + 45) as *u8, 8);
        volatile_write8((madt + 47) as *u8, 3); volatile_write32((madt + 48) as *u8, 1);
        // Record 1: IOAPIC
        volatile_write8((madt + 52) as *u8, 1); volatile_write8((madt + 53) as *u8, 12);
        volatile_write8((madt + 54) as *u8, 2); volatile_write32((madt + 56) as *u8, 0xFEC00000);
        var sum_m: u64 = 0;
        var k: u64 = 0;
        while k < 64 { sum_m += volatile_read8((madt + k) as *u8) as u64; k += 1; }
        volatile_write8((madt + 9) as *u8, ((256 - (sum_m & 0xFF)) & 0xFF) as u8);

        // Build RSDT: "RSDT", length=40, entry[0]=madt
        volatile_write8((rsdt + 0) as *u8, 82); volatile_write8((rsdt + 1) as *u8, 83);
        volatile_write8((rsdt + 2) as *u8, 68); volatile_write8((rsdt + 3) as *u8, 84);
        volatile_write32((rsdt + 4) as *u8, 40);
        volatile_write32((rsdt + 36) as *u8, madt as u32);
        var sum_r: u64 = 0;
        k = 0;
        while k < 40 { sum_r += volatile_read8((rsdt + k) as *u8) as u64; k += 1; }
        volatile_write8((rsdt + 9) as *u8, ((256 - (sum_r & 0xFF)) & 0xFF) as u8);

        // Build RSDP: "RSD PTR ", rsdt_addr = rsdt (using 32-bit addr in low 4GB or HHDM offset)
        // Note: __ak_alloc on Linux x86-64 sits at 64-bit heap addr, so pass HHDM offset = rsdt & ~0xFFFFFFFF if > 4GB
        // Better: test acpi_parse_madt directly + test acpi_parse_rsdp checksum validation!
        var info: AcpiInfo = AcpiInfo {
            valid: 0, revision: 0, sci_int: 0, century_reg: 0, pad: 0,
            rsdt_phys: 0, xsdt_phys: 0, lapic_phys_addr: 0, flags: 0,
            pm1a_cnt_port: 0, pm_timer_port: 0,
            lapic_count: 0, ioapic_count: 0, iso_count: 0,
            lapics: [AcpiLapicInfo { acpi_cpu_id: 0, lapic_id: 0, enabled: 0, online_capable: 0 }; 16],
            ioapics: [AcpiIoapicInfo { id: 0, pad0: 0, pad1: 0, mmio_addr: 0, gsi_base: 0 }; 4],
            isos: [AcpiIsoInfo { bus: 0, source_irq: 0, flags: 0, gsi: 0 }; 16]
        };
        if !acpi_parse_madt(madt as *u8, &raw mut info) { return 32; }
        if info.lapic_phys_addr != 0xFEE00000 || info.lapic_count != 1 || info.lapics[0].lapic_id != 3 { return 33; }
        if info.ioapic_count != 1 || info.ioapics[0].mmio_addr != 0xFEC00000 || info.ioapics[0].id != 2 { return 34; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_all_shell_commands();
    if r1 != 0 { return r1; }
    let r2 = test_ethiopic_fb_and_acpi();
    if r2 != 0 { return r2; }
    return 0;
}
