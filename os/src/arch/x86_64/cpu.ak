// x86-64 CPU Architecture: GDT, TSS, IDT, 8259 PIC, LAPIC, 8254 PIT, CPUID

pub const KERNEL_CS: u16 = 0x08;
pub const KERNEL_DS: u16 = 0x10;
pub const USER_DS: u16   = 0x1B; // 0x18 | RPL 3
pub const USER_CS: u16   = 0x23; // 0x20 | RPL 3
pub const TSS_SEL: u16   = 0x28;

pub const IDT_ATTR_INT_GATE: u8  = 0x8E; // P=1, DPL=0, Interrupt Gate (0xE)
pub const IDT_ATTR_TRAP_GATE: u8 = 0x8F; // P=1, DPL=0, Trap Gate (0xF)
pub const IDT_ATTR_USER_INT: u8  = 0xEE; // P=1, DPL=3, Interrupt Gate

@packed
pub struct Gdtr {
    pub limit: u16,
    pub base: u64,
}

@packed
pub struct Idtr {
    pub limit: u16,
    pub base: u64,
}

@packed
pub struct GdtEntry {
    pub limit_lo: u16,
    pub base_lo: u16,
    pub base_mid: u8,
    pub access: u8,
    pub gran: u8,
    pub base_hi: u8,
}

@packed
pub struct TssDesc {
    pub limit_lo: u16,
    pub base_lo: u16,
    pub base_mid: u8,
    pub access: u8,
    pub gran: u8,
    pub base_hi: u8,
    pub base_upper: u32,
    pub reserved: u32,
}

@packed
pub struct Tss64 {
    pub rsv0: u32,
    pub rsp0: u64,
    pub rsp1: u64,
    pub rsp2: u64,
    pub rsv1: u64,
    pub ist1: u64,
    pub ist2: u64,
    pub ist3: u64,
    pub ist4: u64,
    pub ist5: u64,
    pub ist6: u64,
    pub ist7: u64,
    pub rsv2: u64,
    pub rsv3: u16,
    pub iomap_base: u16,
}

@packed
pub struct GdtTable {
    pub null_desc: GdtEntry,
    pub kcode: GdtEntry,
    pub kdata: GdtEntry,
    pub udata: GdtEntry,
    pub ucode: GdtEntry,
    pub tss: TssDesc,
}

@packed
pub struct IdtGate {
    pub off_lo: u16,
    pub selector: u16,
    pub ist: u8,
    pub attr: u8,
    pub off_mid: u16,
    pub off_hi: u32,
    pub zero: u32,
}

@repr(C)
pub struct InterruptFrame {
    pub r15: u64,
    pub r14: u64,
    pub r13: u64,
    pub r12: u64,
    pub r11: u64,
    pub r10: u64,
    pub r9: u64,
    pub r8: u64,
    pub rdi: u64,
    pub rsi: u64,
    pub rbp: u64,
    pub rbx: u64,
    pub rdx: u64,
    pub rcx: u64,
    pub rax: u64,
    pub vector: u64,
    pub err_code: u64,
    pub rip: u64,
    pub cs: u64,
    pub rflags: u64,
    pub rsp: u64,
    pub ss: u64,
}

pub func gdt_make_entry(base: u32, limit: u32, access: u8, gran: u8) -> GdtEntry {
    return GdtEntry {
        limit_lo: (limit & 0xFFFF) as u16,
        base_lo: (base & 0xFFFF) as u16,
        base_mid: ((base >> 16) & 0xFF) as u8,
        access: access,
        gran: ((((limit >> 16) & 0x0F) as u8) | (gran & 0xF0)),
        base_hi: ((base >> 24) & 0xFF) as u8,
    };
}

pub func gdt_make_tss_desc(tss_addr: u64, tss_limit: u32) -> TssDesc {
    return TssDesc {
        limit_lo: (tss_limit & 0xFFFF) as u16,
        base_lo: (tss_addr & 0xFFFF) as u16,
        base_mid: ((tss_addr >> 16) & 0xFF) as u8,
        access: 0x89, // Present=1, Type=0x9 (Available 64-bit TSS)
        gran: ((tss_limit >> 16) & 0x0F) as u8,
        base_hi: ((tss_addr >> 24) & 0xFF) as u8,
        base_upper: ((tss_addr >> 32) & 0xFFFFFFFF) as u32,
        reserved: 0,
    };
}

pub func gdt_init_table(tbl: *mut GdtTable, tss: *mut Tss64, rsp0: u64, gdtr: *mut Gdtr) -> void {
    if tbl == null || tss == null || gdtr == null { return; }
    unsafe {
        (*tss).rsv0 = 0;
        (*tss).rsp0 = rsp0;
        (*tss).rsp1 = 0;
        (*tss).rsp2 = 0;
        (*tss).rsv1 = 0;
        (*tss).ist1 = rsp0;
        (*tss).ist2 = 0;
        (*tss).ist3 = 0;
        (*tss).ist4 = 0;
        (*tss).ist5 = 0;
        (*tss).ist6 = 0;
        (*tss).ist7 = 0;
        (*tss).rsv2 = 0;
        (*tss).rsv3 = 0;
        (*tss).iomap_base = 104;

        (*tbl).null_desc = gdt_make_entry(0, 0, 0, 0);
        (*tbl).kcode = gdt_make_entry(0, 0xFFFFF, 0x9A, 0xA0); // L=1, G=1
        (*tbl).kdata = gdt_make_entry(0, 0xFFFFF, 0x92, 0xC0);
        (*tbl).udata = gdt_make_entry(0, 0xFFFFF, 0xF2, 0xC0); // DPL=3
        (*tbl).ucode = gdt_make_entry(0, 0xFFFFF, 0xFA, 0xA0); // DPL=3, L=1
        (*tbl).tss = gdt_make_tss_desc(tss as u64, 103);

        (*gdtr).limit = 55; // 5*8 + 16 - 1 = 55
        (*gdtr).base = tbl as u64;
    }
}

pub func idt_encode_gate(gate: *mut IdtGate, handler_addr: u64, sel: u16, ist: u8, attr: u8) -> void {
    if gate == null { return; }
    unsafe {
        (*gate).off_lo = (handler_addr & 0xFFFF) as u16;
        (*gate).selector = sel;
        (*gate).ist = ist & 0x07;
        (*gate).attr = attr;
        (*gate).off_mid = ((handler_addr >> 16) & 0xFFFF) as u16;
        (*gate).off_hi = ((handler_addr >> 32) & 0xFFFFFFFF) as u32;
        (*gate).zero = 0;
    }
}

pub func idt_gate_handler_addr(gate: *IdtGate) -> u64 {
    if gate == null { return 0; }
    unsafe {
        let lo = (*gate).off_lo as u64;
        let mid = ((*gate).off_mid as u64) << 16;
        let hi = ((*gate).off_hi as u64) << 32;
        return lo | mid | hi;
    }
}

pub func pit_calc_divisor(freq_hz: u32) -> u16 {
    if freq_hz == 0 { return 1193; }
    let div = 1193182 / freq_hz;
    if div == 0 { return 1; }
    if div > 65535 { return 65535; }
    return div as u16;
}

pub unsafe func cpu_load_gdt(gdtr: *Gdtr) -> void {
    lgdt(gdtr as u64);
}

pub unsafe func cpu_load_idt(idtr: *Idtr) -> void {
    lidt(idtr as u64);
}

pub unsafe func cpu_load_tss(sel: u16) -> void {
    ltr(sel);
}

pub unsafe func io_wait() -> void {
    outb(0x80, 0);
}

pub unsafe func pic_remap(offset1: u8, offset2: u8) -> void {
    let m1 = inb(0x21);
    let m2 = inb(0xA1);
    outb(0x20, 0x11); // ICW1 init
    io_wait();
    outb(0xA0, 0x11);
    io_wait();
    outb(0x21, offset1);
    io_wait();
    outb(0xA1, offset2);
    io_wait();
    outb(0x21, 0x04); // Cascade on IRQ2
    io_wait();
    outb(0xA1, 0x02);
    io_wait();
    outb(0x21, 0x01); // 8086 mode
    io_wait();
    outb(0xA1, 0x01);
    io_wait();
    outb(0x21, m1);
    outb(0xA1, m2);
}

pub unsafe func pic_mask_all_except_timer_kbd() -> void {
    // Enable IRQ0 (timer) & IRQ1 (keyboard) on master, mask all on slave
    outb(0x21, 0xFC);
    outb(0xA1, 0xFF);
}

pub unsafe func pic_enable_timer_kbd_mouse() -> void {
    // Master PIC: unmask IRQ0 (PIT timer), IRQ1 (PS/2 keyboard), IRQ2 (cascade to slave PIC)
    // Slave PIC : unmask IRQ12 (PS/2 mouse, bit 4 on slave)
    outb(0x21, 0xF8);
    outb(0xA1, 0xEF);
}

pub unsafe func pic_send_eoi(irq: u8) -> void {
    if irq >= 8 { outb(0xA0, 0x20); }
    outb(0x20, 0x20);
}

pub unsafe func pit_init(freq_hz: u32) -> void {
    let div = pit_calc_divisor(freq_hz);
    outb(0x43, 0x36); // Ch0, lo/hi byte, square wave
    outb(0x40, (div & 0xFF) as u8);
    outb(0x40, ((div >> 8) & 0xFF) as u8);
}

pub unsafe func lapic_eoi(lapic_virt_base: u64) -> void {
    if lapic_virt_base != 0 {
        volatile_write32((lapic_virt_base + 0xB0) as *u8, 0);
    }
}

pub unsafe func cpu_read_vendor(out_13: *mut u8) -> u32 {
    let max_leaf = cpuid_eax(0, 0);
    let b = cpuid_ebx(0, 0);
    let d = cpuid_edx(0, 0);
    let c = cpuid_ecx(0, 0);
    if out_13 != null {
        volatile_write32(out_13 as *u8, b);
        volatile_write32((out_13 as u64 + 4) as *u8, d);
        volatile_write32((out_13 as u64 + 8) as *u8, c);
        volatile_write8((out_13 as u64 + 12) as *u8, 0);
    }
    return max_leaf;
}

pub unsafe func lapic_read(lapic_virt_base: u64, reg: u32) -> u32 {
    if lapic_virt_base == 0 { return 0; }
    return volatile_read32((lapic_virt_base + (reg as u64)) as *u8);
}

pub unsafe func lapic_write(lapic_virt_base: u64, reg: u32, val: u32) -> void {
    if lapic_virt_base == 0 { return; }
    volatile_write32((lapic_virt_base + (reg as u64)) as *u8, val);
}

pub unsafe func ioapic_read(ioapic_virt_base: u64, reg: u32) -> u32 {
    if ioapic_virt_base == 0 { return 0; }
    volatile_write32(ioapic_virt_base as *u8, reg);
    return volatile_read32((ioapic_virt_base + 0x10) as *u8);
}

pub unsafe func ioapic_write(ioapic_virt_base: u64, reg: u32, val: u32) -> void {
    if ioapic_virt_base == 0 { return; }
    volatile_write32(ioapic_virt_base as *u8, reg);
    volatile_write32((ioapic_virt_base + 0x10) as *u8, val);
}

pub func tss_set_ist(tss: *mut Tss64, ist_idx: u8, stack_top: u64) -> bool {
    if tss == null || ist_idx == 0 || ist_idx > 7 { return false; }
    unsafe {
        if ist_idx == 1 { (*tss).ist1 = stack_top; }
        else if ist_idx == 2 { (*tss).ist2 = stack_top; }
        else if ist_idx == 3 { (*tss).ist3 = stack_top; }
        else if ist_idx == 4 { (*tss).ist4 = stack_top; }
        else if ist_idx == 5 { (*tss).ist5 = stack_top; }
        else if ist_idx == 6 { (*tss).ist6 = stack_top; }
        else if ist_idx == 7 { (*tss).ist7 = stack_top; }
    }
    return true;
}

pub const CPU_FEAT_APIC: u32    = 1 << 0;
pub const CPU_FEAT_SSE2: u32    = 1 << 1;
pub const CPU_FEAT_LM: u32      = 1 << 2;
pub const CPU_FEAT_NX: u32      = 1 << 3;
pub const CPU_FEAT_SYSCALL: u32 = 1 << 4;

pub unsafe func cpu_detect_features() -> u32 {
    var mask: u32 = 0;
    let max_std = cpuid_eax(0, 0);
    if max_std >= 1 {
        let edx1 = cpuid_edx(1, 0);
        if (edx1 & (1 << 9)) != 0 { mask = mask | CPU_FEAT_APIC; }
        if (edx1 & (1 << 26)) != 0 { mask = mask | CPU_FEAT_SSE2; }
    }
    let max_ext = cpuid_eax(0x80000000, 0);
    if max_ext >= 0x80000001 {
        let edxe = cpuid_edx(0x80000001, 0);
        if (edxe & (1 << 29)) != 0 { mask = mask | CPU_FEAT_LM; }
        if (edxe & (1 << 20)) != 0 { mask = mask | CPU_FEAT_NX; }
        if (edxe & (1 << 11)) != 0 { mask = mask | CPU_FEAT_SYSCALL; }
    }
    return mask;
}

pub unsafe func cpu_rdtsc() -> u64 {
    return rdtsc();
}
