// Host-executed unit tests for GDT, TSS, IDT, PIT, SpinLock, Mutex, and Scheduler

import "../src/arch/x86_64/cpu.ak";
import "../src/sched/sched.ak";

func test_cpu_tables() -> i32 {
    var gdt: GdtTable = GdtTable {
        null_desc: GdtEntry { limit_lo: 0, base_lo: 0, base_mid: 0, access: 0, gran: 0, base_hi: 0 },
        kcode: GdtEntry { limit_lo: 0, base_lo: 0, base_mid: 0, access: 0, gran: 0, base_hi: 0 },
        kdata: GdtEntry { limit_lo: 0, base_lo: 0, base_mid: 0, access: 0, gran: 0, base_hi: 0 },
        udata: GdtEntry { limit_lo: 0, base_lo: 0, base_mid: 0, access: 0, gran: 0, base_hi: 0 },
        ucode: GdtEntry { limit_lo: 0, base_lo: 0, base_mid: 0, access: 0, gran: 0, base_hi: 0 },
        tss: TssDesc { limit_lo: 0, base_lo: 0, base_mid: 0, access: 0, gran: 0, base_hi: 0, base_upper: 0, reserved: 0 },
    };
    var tss: Tss64 = Tss64 {
        rsv0: 0, rsp0: 0, rsp1: 0, rsp2: 0, rsv1: 0,
        ist1: 0, ist2: 0, ist3: 0, ist4: 0, ist5: 0, ist6: 0, ist7: 0,
        rsv2: 0, rsv3: 0, iomap_base: 0
    };
    var gdtr: Gdtr = Gdtr { limit: 0, base: 0 };
    gdt_init_table(&raw mut gdt, &raw mut tss, 0xffffffff80050000, &raw mut gdtr);
    if gdtr.limit != 55 { return 1; }
    if gdt.kcode.access != 0x9A || gdt.ucode.access != 0xFA || gdt.tss.access != 0x89 { return 2; }
    if tss.rsp0 != 0xffffffff80050000 || tss.iomap_base != 104 { return 3; }

    var gate: IdtGate = IdtGate {
        off_lo: 0, selector: 0, ist: 0, attr: 0, off_mid: 0, off_hi: 0, zero: 0
    };
    let expect_handler: u64 = 0xffffffff80001234;
    idt_encode_gate(&raw mut gate, expect_handler, KERNEL_CS, 1, IDT_ATTR_INT_GATE);
    if idt_gate_handler_addr(&raw gate) != expect_handler { return 4; }
    if gate.selector != KERNEL_CS || gate.ist != 1 || gate.attr != 0x8E { return 5; }

    if pit_calc_divisor(100) != 11931 { return 6; }
    return 0;
}

func test_sync_and_sched() -> i32 {
    unsafe {
        var lk: SpinLock = SpinLock { locked: 0 };
        spinlock_init(&raw mut lk);
        if !spinlock_try_lock(&raw mut lk) { return 10; }
        if spinlock_try_lock(&raw mut lk) { return 11; }
        spinlock_unlock(&raw mut lk);
        if !spinlock_try_lock(&raw mut lk) { return 12; }
        spinlock_unlock(&raw mut lk);

        var mx: Mutex = Mutex { state: 0, owner_tid: 0 };
        mutex_init(&raw mut mx);
        if !mutex_try_lock(&raw mut mx, 7) { return 13; }
        if mutex_unlock(&raw mut mx, 9) { return 14; }
        if !mutex_unlock(&raw mut mx, 7) { return 15; }

        let s = __ak_alloc(4096) as *mut Scheduler;
        let stk1 = __ak_alloc(4096) as u64;
        let stk2 = __ak_alloc(4096) as u64;
        sched_init(s);

        let tid1 = sched_spawn(s, 0xffffffff80002000, stk1, 4096, 2, 0x10000);
        let tid2 = sched_spawn(s, 0xffffffff80003000, stk2, 4096, 5, 0x20000);
        if tid1 != 1 || tid2 != 2 { return 16; }

        if (*s).task_count != 2 { return 17; }
        let ret_slot = (*s).tasks[1].rsp + 48;
        if volatile_read64(ret_slot as *u8) != 0xffffffff80003000 { return 18; }
        var k: u64 = 0;
        while k < 3 {
            if sched_tick(s) { return 19; }
            k += 1;
        }
        if !sched_tick(s) { return 20; }
        let nxt = sched_pick_next(s);
        if nxt != 1 || (*s).tasks[1].state != TASK_RUNNING { return 21; }

        sched_sleep_current(s, 5);
        if (*s).tasks[1].state != TASK_BLOCKED { return 22; }
        let nxt2 = sched_pick_next(s);
        if nxt2 != 0 { return 23; }
        var t: u64 = 0;
        while t < 5 {
            sched_tick(s);
            t += 1;
        }
        if (*s).tasks[1].state != TASK_READY { return 24; }
        sched_exit_current(s, 0);
        if (*s).tasks[0].state != TASK_DEAD { return 25; }
    }
    return 0;
}

func main() -> i32 {
    let r1 = test_cpu_tables();
    if r1 != 0 { return r1; }
    let r2 = test_sync_and_sched();
    if r2 != 0 { return r2; }
    return 0;
}
