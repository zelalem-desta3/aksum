// WP1 — Kernel Architecture 2.0: Per-CPU, SMP, Local APIC, I/O APIC, IPI, TLB Shootdown,
// Deferred SoftIRQs, Kernel Event Framework, High-Resolution Timers, and Panic Diagnostics

import "./cpu.ak";

pub const MAX_CPUS: u64 = 16;
pub const MAX_TIMERS: u64 = 32;
pub const MAX_SOFTIRQS: u64 = 8;
pub const MAX_KEVENTS: u64 = 32;

// Local APIC Registers
pub const LAPIC_REG_ID: u32      = 0x020;
pub const LAPIC_REG_VER: u32     = 0x030;
pub const LAPIC_REG_TPR: u32     = 0x080;
pub const LAPIC_REG_EOI: u32     = 0x0B0;
pub const LAPIC_REG_SVR: u32     = 0x0F0;
pub const LAPIC_REG_ESR: u32     = 0x280;
pub const LAPIC_REG_ICR_LO: u32  = 0x300;
pub const LAPIC_REG_ICR_HI: u32  = 0x310;
pub const LAPIC_REG_LVT_TMR: u32 = 0x320;
pub const LAPIC_REG_TMR_ICR: u32 = 0x380;
pub const LAPIC_REG_TMR_CCR: u32 = 0x390;
pub const LAPIC_REG_TMR_DCR: u32 = 0x3E0;

// Standard IPI Vectors
pub const IPI_VEC_RESCHED: u8      = 0xF0;
pub const IPI_VEC_TLB_SHOOT: u8    = 0xF1;
pub const IPI_VEC_PANIC_HALT: u8   = 0xF2;
pub const LAPIC_TIMER_VEC: u8      = 0xEF;
pub const LAPIC_SPURIOUS_VEC: u8   = 0xFF;

// SoftIRQ kinds
pub const SOFTIRQ_TIMER: u32   = 0;
pub const SOFTIRQ_NET_RX: u32  = 1;
pub const SOFTIRQ_NET_TX: u32  = 2;
pub const SOFTIRQ_BLK_IO: u32  = 3;
pub const SOFTIRQ_TASKLET: u32 = 4;

// Clock sources
pub const CLOCK_PIT: u32  = 1;
pub const CLOCK_TSC: u32  = 2;
pub const CLOCK_HPET: u32 = 3;

@repr(C)
pub struct PerCpuData {
    pub cpu_id: u32,
    pub lapic_id: u32,
    pub online: u8,
    pub is_bsp: u8,
    pub irq_nesting: u16,
    pub current_pid: u64,
    pub current_tid: u64,
    pub kernel_rsp: u64,
    pub user_rsp: u64,
    pub ist1_df: u64,
    pub ist2_nmi: u64,
    pub ist3_pf: u64,
    pub ticks: u64,
    pub ipi_rx_count: u64,
    pub tlb_ack_seq: u64,
}

@repr(C)
pub struct SmpState {
    pub cpus: [PerCpuData; 16],
    pub cpu_count: u32,
    pub online_count: u32,
    pub bsp_id: u32,
    pub smp_active: u32,
    pub lapic_virt_base: u64,
    pub ioapic_virt_base: u64,
    pub tlb_shootdown_seq: u64,
    pub tlb_target_va: u64,
    pub tlb_target_cr3: u64,
}

@repr(C)
pub struct KernelTimer {
    pub active: u32,
    pub periodic: u32,
    pub id: u64,
    pub deadline_ns: u64,
    pub interval_ns: u64,
    pub tag: u64,
    pub fired_count: u64,
}

@repr(C)
pub struct KernelEvent {
    pub kind: u32,
    pub src_cpu: u32,
    pub arg0: u64,
    pub arg1: u64,
    pub timestamp_ns: u64,
}

@repr(C)
pub struct KernelTimeAndEvents {
    pub clock_kind: u32,
    pub tsc_khz: u64,
    pub hpet_virt_base: u64,
    pub monotonic_ns: u64,
    pub rtc_unix_sec: u64,
    pub softirq_pending: u64,
    pub softirq_handled: [u64; 8],
    pub timers: [KernelTimer; 32],
    pub next_timer_id: u64,
    pub events: [KernelEvent; 32],
    pub ev_head: u32,
    pub ev_tail: u32,
}

@repr(C)
pub struct CrashReport {
    pub active: u32,
    pub cpu_id: u32,
    pub vector: u64,
    pub err_code: u64,
    pub rip: u64,
    pub rsp: u64,
    pub rbp: u64,
    pub cr2: u64,
    pub cr3: u64,
    pub bt_frames: [u64; 8],
    pub bt_depth: u32,
    pub msg: [u8; 64],
}

pub func smp_init(s: *mut SmpState, lapic_virt: u64, ioapic_virt: u64, bsp_lapic_id: u32) -> void {
    if s == null { return; }
    unsafe {
        (*s).cpu_count = 1;
        (*s).online_count = 1;
        (*s).bsp_id = 0;
        (*s).smp_active = 0;
        (*s).lapic_virt_base = lapic_virt;
        (*s).ioapic_virt_base = ioapic_virt;
        (*s).tlb_shootdown_seq = 0;
        (*s).tlb_target_va = 0;
        (*s).tlb_target_cr3 = 0;

        var i: u64 = 0;
        while i < MAX_CPUS {
            (*s).cpus[i].cpu_id = i as u32;
            (*s).cpus[i].lapic_id = 0;
            (*s).cpus[i].online = 0;
            (*s).cpus[i].is_bsp = 0;
            (*s).cpus[i].irq_nesting = 0;
            (*s).cpus[i].current_pid = 0;
            (*s).cpus[i].current_tid = 0;
            (*s).cpus[i].kernel_rsp = 0;
            (*s).cpus[i].user_rsp = 0;
            (*s).cpus[i].ist1_df = 0;
            (*s).cpus[i].ist2_nmi = 0;
            (*s).cpus[i].ist3_pf = 0;
            (*s).cpus[i].ticks = 0;
            (*s).cpus[i].ipi_rx_count = 0;
            (*s).cpus[i].tlb_ack_seq = 0;
            i += 1;
        }
        (*s).cpus[0].lapic_id = bsp_lapic_id;
        (*s).cpus[0].online = 1;
        (*s).cpus[0].is_bsp = 1;
    }
}

pub func smp_register_ap(s: *mut SmpState, lapic_id: u32) -> i32 {
    if s == null { return -1; }
    unsafe {
        let cnt = (*s).cpu_count as u64;
        if cnt >= MAX_CPUS { return -1; }
        var i: u64 = 0;
        while i < cnt {
            if (*s).cpus[i].lapic_id == lapic_id { return i as i32; }
            i += 1;
        }
        (*s).cpus[cnt].cpu_id = cnt as u32;
        (*s).cpus[cnt].lapic_id = lapic_id;
        (*s).cpus[cnt].online = 0;
        (*s).cpus[cnt].is_bsp = 0;
        (*s).cpu_count += 1;
        return cnt as i32;
    }
}

pub func smp_bring_ap_online(s: *mut SmpState, cpu_id: u32, kernel_rsp: u64, ist1: u64, ist2: u64, ist3: u64) -> bool {
    if s == null || (cpu_id as u64) >= MAX_CPUS { return false; }
    unsafe {
        if (cpu_id as u32) >= (*s).cpu_count { return false; }
        let idx = cpu_id as u64;
        (*s).cpus[idx].kernel_rsp = kernel_rsp;
        (*s).cpus[idx].ist1_df = ist1;
        (*s).cpus[idx].ist2_nmi = ist2;
        (*s).cpus[idx].ist3_pf = ist3;
        if (*s).cpus[idx].online == 0 {
            (*s).cpus[idx].online = 1;
            (*s).online_count += 1;
        }
        if (*s).online_count > 1 { (*s).smp_active = 1; }
    }
    return true;
}

pub unsafe func lapic_init_hardware(lapic_virt: u64) -> bool {
    if lapic_virt == 0 { return false; }
    // Enable Local APIC via Spurious Interrupt Vector Register (bit 8)
    let svr = lapic_read(lapic_virt, LAPIC_REG_SVR);
    lapic_write(lapic_virt, LAPIC_REG_SVR, svr | 0x100 | (LAPIC_SPURIOUS_VEC as u32));
    lapic_write(lapic_virt, LAPIC_REG_TPR, 0);
    return true;
}

pub unsafe func lapic_timer_setup(lapic_virt: u64, vec: u8, initial_count: u32, periodic: bool) -> void {
    if lapic_virt == 0 { return; }
    lapic_write(lapic_virt, LAPIC_REG_TMR_DCR, 0x3); // Divide by 16
    var lvt: u32 = vec as u32;
    if periodic { lvt = lvt | 0x20000; }
    lapic_write(lapic_virt, LAPIC_REG_LVT_TMR, lvt);
    lapic_write(lapic_virt, LAPIC_REG_TMR_ICR, initial_count);
}

pub unsafe func ioapic_route_irq(ioapic_virt: u64, irq: u8, vector: u8, dest_lapic_id: u8, masked: bool) -> void {
    if ioapic_virt == 0 || irq >= 24 { return; }
    let reg_lo: u32 = 0x10 + (irq as u32) * 2;
    let reg_hi: u32 = reg_lo + 1;
    var lo: u32 = vector as u32;
    if masked { lo = lo | (1 << 16); }
    let hi: u32 = (dest_lapic_id as u32) << 24;
    ioapic_write(ioapic_virt, reg_hi, hi);
    ioapic_write(ioapic_virt, reg_lo, lo);
}

pub unsafe func lapic_send_ipi(lapic_virt: u64, dest_lapic_id: u8, vector: u8, delivery_mode: u32) -> void {
    if lapic_virt == 0 { return; }
    lapic_write(lapic_virt, LAPIC_REG_ICR_HI, (dest_lapic_id as u32) << 24);
    let icr_lo = (vector as u32) | ((delivery_mode & 0x7) << 8) | (1 << 14);
    lapic_write(lapic_virt, LAPIC_REG_ICR_LO, icr_lo);
}

// Software-verifiable TLB shootdown coordination protocol
pub func smp_tlb_shootdown_begin(s: *mut SmpState, cr3: u64, va: u64) -> u64 {
    if s == null { return 0; }
    unsafe {
        (*s).tlb_target_cr3 = cr3;
        (*s).tlb_target_va = va;
        (*s).tlb_shootdown_seq += 1;
        let seq = (*s).tlb_shootdown_seq;
        // BSP self-acknowledges
        (*s).cpus[0].tlb_ack_seq = seq;
        var i: u64 = 1;
        while i < ((*s).cpu_count as u64) {
            if (*s).cpus[i].online != 0 {
                (*s).cpus[i].ipi_rx_count += 1;
                if (*s).lapic_virt_base != 0 {
                    lapic_send_ipi((*s).lapic_virt_base, (*s).cpus[i].lapic_id as u8, IPI_VEC_TLB_SHOOT, 0);
                }
            }
            i += 1;
        }
        return seq;
    }
}

pub func smp_tlb_shootdown_ack(s: *mut SmpState, cpu_id: u32) -> bool {
    if s == null || (cpu_id as u64) >= MAX_CPUS { return false; }
    unsafe {
        if (*s).cpus[cpu_id as u64].online == 0 { return false; }
        (*s).cpus[cpu_id as u64].tlb_ack_seq = (*s).tlb_shootdown_seq;
    }
    return true;
}

pub func smp_tlb_shootdown_complete(s: *SmpState) -> bool {
    if s == null { return true; }
    unsafe {
        let target = (*s).tlb_shootdown_seq;
        var i: u64 = 0;
        while i < ((*s).cpu_count as u64) {
            if (*s).cpus[i].online != 0 && (*s).cpus[i].tlb_ack_seq < target {
                return false;
            }
            i += 1;
        }
    }
    return true;
}

// Timekeeping, Timers, SoftIRQs & Events
pub func ktime_init(t: *mut KernelTimeAndEvents, clock_kind: u32, tsc_khz: u64, hpet_virt: u64) -> void {
    if t == null { return; }
    unsafe {
        (*t).clock_kind = clock_kind;
        if tsc_khz == 0 { (*t).tsc_khz = 2000000; } else { (*t).tsc_khz = tsc_khz; }
        (*t).hpet_virt_base = hpet_virt;
        (*t).monotonic_ns = 0;
        (*t).rtc_unix_sec = 1767225600; // 2026-01-01 default baseline until RTC reads
        (*t).softirq_pending = 0;
        (*t).next_timer_id = 1;
        (*t).ev_head = 0;
        (*t).ev_tail = 0;
        var i: u64 = 0;
        while i < MAX_SOFTIRQS {
            (*t).softirq_handled[i] = 0;
            i += 1;
        }
        i = 0;
        while i < MAX_TIMERS {
            (*t).timers[i].active = 0;
            (*t).timers[i].id = 0;
            (*t).timers[i].fired_count = 0;
            i += 1;
        }
    }
}

pub func ktimer_schedule(t: *mut KernelTimeAndEvents, delay_ns: u64, interval_ns: u64, tag: u64) -> u64 {
    if t == null { return 0; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_TIMERS {
            if (*t).timers[i].active == 0 {
                let id = (*t).next_timer_id;
                (*t).next_timer_id += 1;
                (*t).timers[i].active = 1;
                if interval_ns > 0 { (*t).timers[i].periodic = 1; } else { (*t).timers[i].periodic = 0; }
                (*t).timers[i].id = id;
                (*t).timers[i].deadline_ns = (*t).monotonic_ns + delay_ns;
                (*t).timers[i].interval_ns = interval_ns;
                (*t).timers[i].tag = tag;
                (*t).timers[i].fired_count = 0;
                return id;
            }
            i += 1;
        }
    }
    return 0;
}

pub func ktimer_cancel(t: *mut KernelTimeAndEvents, timer_id: u64) -> bool {
    if t == null || timer_id == 0 { return false; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_TIMERS {
            if (*t).timers[i].active != 0 && (*t).timers[i].id == timer_id {
                (*t).timers[i].active = 0;
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func softirq_raise(t: *mut KernelTimeAndEvents, kind: u32) -> void {
    if t == null || (kind as u64) >= MAX_SOFTIRQS { return; }
    unsafe {
        let bit = (1 as u64) << (kind as u64);
        (*t).softirq_pending = (*t).softirq_pending | bit;
    }
}

pub func softirq_run(t: *mut KernelTimeAndEvents) -> u64 {
    if t == null { return 0; }
    var ran: u64 = 0;
    unsafe {
        var kind: u64 = 0;
        while kind < MAX_SOFTIRQS {
            let bit = (1 as u64) << kind;
            if ((*t).softirq_pending & bit) != 0 {
                (*t).softirq_pending = (*t).softirq_pending & (bit ^ 0xFFFFFFFFFFFFFFFF);
                (*t).softirq_handled[kind] += 1;
                ran += 1;
            }
            kind += 1;
        }
    }
    return ran;
}

pub func kevent_push(t: *mut KernelTimeAndEvents, kind: u32, src_cpu: u32, arg0: u64, arg1: u64) -> bool {
    if t == null { return false; }
    unsafe {
        let next = ((*t).ev_head + 1) & 31;
        if next == (*t).ev_tail { return false; }
        let idx = (*t).ev_head as u64;
        (*t).events[idx].kind = kind;
        (*t).events[idx].src_cpu = src_cpu;
        (*t).events[idx].arg0 = arg0;
        (*t).events[idx].arg1 = arg1;
        (*t).events[idx].timestamp_ns = (*t).monotonic_ns;
        (*t).ev_head = next;
        return true;
    }
}

pub func kevent_pop(t: *mut KernelTimeAndEvents, out: *mut KernelEvent) -> bool {
    if t == null || out == null { return false; }
    unsafe {
        if (*t).ev_tail == (*t).ev_head { return false; }
        let idx = (*t).ev_tail as u64;
        (*out).kind = (*t).events[idx].kind;
        (*out).src_cpu = (*t).events[idx].src_cpu;
        (*out).arg0 = (*t).events[idx].arg0;
        (*out).arg1 = (*t).events[idx].arg1;
        (*out).timestamp_ns = (*t).events[idx].timestamp_ns;
        (*t).ev_tail = ((*t).ev_tail + 1) & 31;
        return true;
    }
}

pub func ktime_advance_ns(t: *mut KernelTimeAndEvents, delta_ns: u64) -> u64 {
    if t == null { return 0; }
    var fired: u64 = 0;
    unsafe {
        (*t).monotonic_ns += delta_ns;
        let now = (*t).monotonic_ns;
        var i: u64 = 0;
        while i < MAX_TIMERS {
            if (*t).timers[i].active != 0 && now >= (*t).timers[i].deadline_ns {
                (*t).timers[i].fired_count += 1;
                fired += 1;
                softirq_raise(t, SOFTIRQ_TIMER);
                kevent_push(t, 1, 0, (*t).timers[i].id, (*t).timers[i].tag);
                if (*t).timers[i].periodic != 0 && (*t).timers[i].interval_ns > 0 {
                    (*t).timers[i].deadline_ns += (*t).timers[i].interval_ns;
                } else {
                    (*t).timers[i].active = 0;
                }
            }
            i += 1;
        }
    }
    return fired;
}

pub func crash_record(
    rep: *mut CrashReport,
    cpu_id: u32,
    vec: u64,
    err: u64,
    rip: u64,
    rsp: u64,
    rbp: u64,
    cr2: u64,
    cr3: u64,
    reason: str
) -> void {
    if rep == null { return; }
    unsafe {
        (*rep).active = 1;
        (*rep).cpu_id = cpu_id;
        (*rep).vector = vec;
        (*rep).err_code = err;
        (*rep).rip = rip;
        (*rep).rsp = rsp;
        (*rep).rbp = rbp;
        (*rep).cr2 = cr2;
        (*rep).cr3 = cr3;
        (*rep).bt_depth = 0;
        // Bounded RBP frame walk only if canonical higher-half kernel address
        var cur_rbp = rbp;
        var d: u32 = 0;
        while d < 8 && cur_rbp >= 0xffffffff80000000 && (cur_rbp & 7) == 0 {
            let ret_ip = volatile_read64((cur_rbp + 8) as *u8);
            if ret_ip == 0 { break; }
            (*rep).bt_frames[d as u64] = ret_ip;
            (*rep).bt_depth = d + 1;
            let next_rbp = volatile_read64(cur_rbp as *u8);
            if next_rbp <= cur_rbp { break; }
            cur_rbp = next_rbp;
            d += 1;
        }
        let s = reason as *u8;
        var i: u64 = 0;
        while i < 63 {
            let c = volatile_read8((s as u64 + i) as *u8);
            (*rep).msg[i] = c;
            if c == 0 { break; }
            i += 1;
        }
        (*rep).msg[i] = 0;
    }
}
