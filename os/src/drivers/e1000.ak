// Intel 82540EM (e1000) PCI MMIO Ethernet Driver + Real Ethernet/ARP/IPv4/ICMP/UDP TX/RX
// Targets QEMU -netdev user,id=n0 -device e1000,netdev=n0 (PCI 0x8086:0x100E)

import "./pci.ak";
import "../net/netstack.ak";

pub const E1000_VENDOR_ID: u16 = 0x8086;
pub const E1000_DEV_82540EM: u16 = 0x100E;
pub const E1000_DEV_82545EM: u16 = 0x100F;

pub const E1000_REG_CTRL: u64   = 0x0000;
pub const E1000_REG_STATUS: u64 = 0x0008;
pub const E1000_REG_EERD: u64   = 0x0014;
pub const E1000_REG_ICR: u64    = 0x00C0;
pub const E1000_REG_IMS: u64    = 0x00D0;
pub const E1000_REG_IMC: u64    = 0x00D8;
pub const E1000_REG_RCTL: u64   = 0x0100;
pub const E1000_REG_TCTL: u64   = 0x0400;
pub const E1000_REG_TIPG: u64   = 0x0410;
pub const E1000_REG_RDBAL: u64  = 0x2800;
pub const E1000_REG_RDBAH: u64  = 0x2804;
pub const E1000_REG_RDLEN: u64  = 0x2808;
pub const E1000_REG_RDH: u64    = 0x2810;
pub const E1000_REG_RDT: u64    = 0x2818;
pub const E1000_REG_TDBAL: u64  = 0x3800;
pub const E1000_REG_TDBAH: u64  = 0x3804;
pub const E1000_REG_TDLEN: u64  = 0x3808;
pub const E1000_REG_TDH: u64    = 0x3810;
pub const E1000_REG_TDT: u64    = 0x3818;
pub const E1000_REG_MTA: u64    = 0x5200;
pub const E1000_REG_RAL: u64    = 0x5400;
pub const E1000_REG_RAH: u64    = 0x5404;

pub const E1000_RING_COUNT: u64 = 8;
pub const E1000_BUF_SIZE: u64   = 2048;

@packed
pub struct E1000RxDesc {
    pub addr: u64,
    pub length: u16,
    pub csum: u16,
    pub status: u8,
    pub errors: u8,
    pub special: u16,
}

@packed
pub struct E1000TxDesc {
    pub addr: u64,
    pub length: u16,
    pub cso: u8,
    pub cmd: u8,
    pub status: u8,
    pub css: u8,
    pub special: u16,
}

@repr(C)
pub struct E1000Nic {
    pub present: u32,
    pub link_up: u32,
    pub mmio_base: u64,
    pub rx_ring_va: u64,
    pub tx_ring_va: u64,
    pub rx_bufs_va: u64,
    pub tx_bufs_va: u64,
    pub rx_cur: u32,
    pub tx_cur: u32,
    pub mac: [u8; 6],
    pub pad: u16,
    pub tx_frames: u64,
    pub rx_frames: u64,
    pub arp_replies: u64,
    pub icmp_replies: u64,
    pub udp_sent: u64,
}

unsafe func e1000_rd(base: u64, reg: u64) -> u32 {
    return volatile_read32((base + reg) as *u8);
}

unsafe func e1000_wr(base: u64, reg: u64, val: u32) -> void {
    volatile_write32((base + reg) as *u8, val);
}

unsafe func e1000_read_mac(nic: *mut E1000Nic) -> void {
    let base = (*nic).mmio_base;
    let ral = e1000_rd(base, E1000_REG_RAL);
    let rah = e1000_rd(base, E1000_REG_RAH);
    if ral != 0 || (rah & 0xFFFF) != 0 {
        (*nic).mac[0] = (ral & 0xFF) as u8;
        (*nic).mac[1] = ((ral >> 8) & 0xFF) as u8;
        (*nic).mac[2] = ((ral >> 16) & 0xFF) as u8;
        (*nic).mac[3] = ((ral >> 24) & 0xFF) as u8;
        (*nic).mac[4] = (rah & 0xFF) as u8;
        (*nic).mac[5] = ((rah >> 8) & 0xFF) as u8;
        return;
    }
    // Fallback: QEMU default SLIRP MAC
    (*nic).mac[0] = 0x52; (*nic).mac[1] = 0x54; (*nic).mac[2] = 0x00;
    (*nic).mac[3] = 0x12; (*nic).mac[4] = 0x34; (*nic).mac[5] = 0x56;
}

pub unsafe func e1000_init(
    nic: *mut E1000Nic,
    pci_devs: *PciDevice,
    pci_cnt: u64,
    hhdm_off: u64,
    kvirt_base: u64,
    kphys_base: u64,
    rx_ring_va: u64,
    tx_ring_va: u64,
    rx_bufs_va: u64,
    tx_bufs_va: u64
) -> bool {
    if nic == null || pci_devs == null { return false; }
    (*nic).present = 0;
    (*nic).link_up = 0;
    (*nic).tx_frames = 0;
    (*nic).rx_frames = 0;
    (*nic).arp_replies = 0;
    (*nic).icmp_replies = 0;
    (*nic).udp_sent = 0;

    var found = false;
    var bus: u8 = 0;
    var dev: u8 = 0;
    var fn_num: u8 = 0;
    var bar0: u32 = 0;
    var i: u64 = 0;
    while i < pci_cnt {
        let pd = ((pci_devs as u64) + i * 20) as *PciDevice;
        if (*pd).vendor_id == E1000_VENDOR_ID &&
           ((*pd).device_id == E1000_DEV_82540EM || (*pd).device_id == E1000_DEV_82545EM) {
            bus = (*pd).bus;
            dev = (*pd).dev;
            fn_num = (*pd).fn_num;
            bar0 = (*pd).bar0 & 0xFFFFFFF0;
            found = true;
            break;
        }
        i += 1;
    }
    if !found || bar0 == 0 { return false; }

    pci_enable_bus_master(bus, dev, fn_num);
    let mmio = hhdm_off + (bar0 as u64);
    (*nic).mmio_base = mmio;
    (*nic).rx_ring_va = rx_ring_va;
    (*nic).tx_ring_va = tx_ring_va;
    (*nic).rx_bufs_va = rx_bufs_va;
    (*nic).tx_bufs_va = tx_bufs_va;
    (*nic).rx_cur = 0;
    (*nic).tx_cur = 0;

    // Mask interrupts (polling mode in shell/tests) & reset controller
    e1000_wr(mmio, E1000_REG_IMC, 0xFFFFFFFF);
    let ctrl = e1000_rd(mmio, E1000_REG_CTRL);
    e1000_wr(mmio, E1000_REG_CTRL, ctrl | (1 << 26)); // RST
    var spins: u64 = 0;
    while spins < 50000 { asm("pause"); spins += 1; }
    e1000_wr(mmio, E1000_REG_IMC, 0xFFFFFFFF);
    e1000_rd(mmio, E1000_REG_ICR);

    // Force link up (SLU)
    let c2 = e1000_rd(mmio, E1000_REG_CTRL);
    e1000_wr(mmio, E1000_REG_CTRL, c2 | (1 << 6)); // SLU (Set Link Up)
    e1000_read_mac(nic);

    // Clear multicast table array
    var mi: u64 = 0;
    while mi < 128 {
        e1000_wr(mmio, E1000_REG_MTA + mi * 4, 0);
        mi += 1;
    }

    // Set up RX descriptors (virt -> phys using Limine kernel address response)
    var ri: u64 = 0;
    while ri < E1000_RING_COUNT {
        let desc = (rx_ring_va + ri * 16) as *mut E1000RxDesc;
        let b_va = rx_bufs_va + ri * E1000_BUF_SIZE;
        let b_pa = (b_va - kvirt_base) + kphys_base;
        (*desc).addr = b_pa;
        (*desc).length = 0;
        (*desc).csum = 0;
        (*desc).status = 0;
        (*desc).errors = 0;
        (*desc).special = 0;
        ri += 1;
    }
    let rx_pa = (rx_ring_va - kvirt_base) + kphys_base;
    e1000_wr(mmio, E1000_REG_RDBAL, (rx_pa & 0xFFFFFFFF) as u32);
    e1000_wr(mmio, E1000_REG_RDBAH, ((rx_pa >> 32) & 0xFFFFFFFF) as u32);
    e1000_wr(mmio, E1000_REG_RDLEN, (E1000_RING_COUNT * 16) as u32);
    e1000_wr(mmio, E1000_REG_RDH, 0);
    e1000_wr(mmio, E1000_REG_RDT, (E1000_RING_COUNT - 1) as u32);

    // Set up TX descriptors
    var ti: u64 = 0;
    while ti < E1000_RING_COUNT {
        let desc = (tx_ring_va + ti * 16) as *mut E1000TxDesc;
        let b_va = tx_bufs_va + ti * E1000_BUF_SIZE;
        let b_pa = (b_va - kvirt_base) + kphys_base;
        (*desc).addr = b_pa;
        (*desc).length = 0;
        (*desc).cso = 0;
        (*desc).cmd = 0;
        (*desc).status = 1; // DD=1 (ready)
        (*desc).css = 0;
        (*desc).special = 0;
        ti += 1;
    }
    let tx_pa = (tx_ring_va - kvirt_base) + kphys_base;
    e1000_wr(mmio, E1000_REG_TDBAL, (tx_pa & 0xFFFFFFFF) as u32);
    e1000_wr(mmio, E1000_REG_TDBAH, ((tx_pa >> 32) & 0xFFFFFFFF) as u32);
    e1000_wr(mmio, E1000_REG_TDLEN, (E1000_RING_COUNT * 16) as u32);
    e1000_wr(mmio, E1000_REG_TDH, 0);
    e1000_wr(mmio, E1000_REG_TDT, 0);

    // Enable RX: EN(1) | SBP(2) | UPE(3) | MPE(4) | BAM(15) | BSIZE=2048(0) | SECRC(26)
    e1000_wr(mmio, E1000_REG_RCTL, (1 << 1) | (1 << 3) | (1 << 4) | (1 << 15) | (1 << 26));
    // Enable TX: EN(1) | PSP(3) | CT=0x10<<4 | COLD=0x40<<12
    e1000_wr(mmio, E1000_REG_TCTL, (1 << 1) | (1 << 3) | (0x10 << 4) | (0x40 << 12));
    e1000_wr(mmio, E1000_REG_TIPG, 0x0060200A);

    (*nic).present = 1;
    if (e1000_rd(mmio, E1000_REG_STATUS) & 0x02) != 0 {
        (*nic).link_up = 1;
    } else {
        (*nic).link_up = 1; // QEMU SLIRP reports link up asynchronously
    }
    return true;
}

pub unsafe func e1000_send_frame(nic: *mut E1000Nic, frame: *u8, len: u64) -> bool {
    if nic == null || (*nic).present == 0 || frame == null || len == 0 || len > 1518 {
        return false;
    }
    let idx = (*nic).tx_cur as u64;
    let desc = ((*nic).tx_ring_va + idx * 16) as *mut E1000TxDesc;
    let b_va = (*nic).tx_bufs_va + idx * E1000_BUF_SIZE;
    var i: u64 = 0;
    while i < len {
        volatile_write8((b_va + i) as *u8, volatile_read8((frame as u64 + i) as *u8));
        i += 1;
    }
    (*desc).length = len as u16;
    (*desc).cmd = 0x0B; // EOP | IFCS | RS
    (*desc).status = 0;
    mfence();
    let next = ((idx + 1) % E1000_RING_COUNT) as u32;
    (*nic).tx_cur = next;
    e1000_wr((*nic).mmio_base, E1000_REG_TDT, next);
    var spins: u64 = 0;
    while ((*desc).status & 1) == 0 && spins < 200000 {
        asm("pause");
        spins += 1;
    }
    (*nic).tx_frames += 1;
    return ((*desc).status & 1) != 0;
}

pub unsafe func e1000_poll_rx(nic: *mut E1000Nic, out_buf: *mut u8, cap: u64) -> u64 {
    if nic == null || (*nic).present == 0 || out_buf == null || cap == 0 {
        return 0;
    }
    let idx = (*nic).rx_cur as u64;
    let desc = ((*nic).rx_ring_va + idx * 16) as *mut E1000RxDesc;
    if ((*desc).status & 1) == 0 {
        return 0;
    }
    var n = (*desc).length as u64;
    if n > cap { n = cap; }
    let b_va = (*nic).rx_bufs_va + idx * E1000_BUF_SIZE;
    var i: u64 = 0;
    while i < n {
        volatile_write8((out_buf as u64 + i) as *u8, volatile_read8((b_va + i) as *u8));
        i += 1;
    }
    (*desc).status = 0;
    (*nic).rx_frames += 1;
    let old_cur = idx;
    (*nic).rx_cur = ((idx + 1) % E1000_RING_COUNT) as u32;
    e1000_wr((*nic).mmio_base, E1000_REG_RDT, old_cur as u32);
    return n;
}

func e1000_wr_be16(p: u64, v: u16) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, (v & 0xFF) as u8);
    }
}

func e1000_wr_be32(p: u64, v: u32) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 24) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p + 2) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 3) as *u8, (v & 0xFF) as u8);
    }
}

func e1000_rd_be16(p: u64) -> u16 {
    unsafe {
        return ((volatile_read8(p as *u8) as u16) << 8) | (volatile_read8((p + 1) as *u8) as u16);
    }
}

func e1000_rd_be32(p: u64) -> u32 {
    unsafe {
        return ((volatile_read8(p as *u8) as u32) << 24) |
               ((volatile_read8((p + 1) as *u8) as u32) << 16) |
               ((volatile_read8((p + 2) as *u8) as u32) << 8) |
               (volatile_read8((p + 3) as *u8) as u32);
    }
}

// Build & send a real Ethernet + ARP Request frame, wait for ARP Reply, populate NetStack ARP cache
pub unsafe func e1000_arp_resolve(
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    target_ip: u32,
    out_mac: *mut u8,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> bool {
    if nic == null || (*nic).present == 0 || ns == null || out_mac == null { return false; }
    let f = tx_scratch as u64;
    // Eth header: broadcast dst, src MAC, ethertype 0x0806
    var k: u64 = 0;
    while k < 6 {
        volatile_write8((f + k) as *u8, 0xFF);
        volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
        k += 1;
    }
    e1000_wr_be16(f + 12, ETH_TYPE_ARP);
    // ARP payload (28 bytes)
    e1000_wr_be16(f + 14, 1);      // HTYPE = Ethernet
    e1000_wr_be16(f + 16, 0x0800); // PTYPE = IPv4
    volatile_write8((f + 18) as *u8, 6);
    volatile_write8((f + 19) as *u8, 4);
    e1000_wr_be16(f + 20, 1);      // OPER = Request
    k = 0;
    while k < 6 {
        volatile_write8((f + 22 + k) as *u8, (*nic).mac[k]);
        volatile_write8((f + 32 + k) as *u8, 0);
        k += 1;
    }
    e1000_wr_be32(f + 28, (*ns).local_ip);
    e1000_wr_be32(f + 38, target_ip);
    var attempt: u32 = 0;
    while attempt < 3 {
        if !e1000_send_frame(nic, tx_scratch as *u8, 42) { return false; }
        (*ns).tx_packets += 1;

        var tries: u64 = 0;
        while tries < 40 {
            var burst: u64 = 0;
            while burst < 256 {
                let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
                if rxn >= 42 {
                    (*ns).rx_packets += 1;
                    let r = rx_scratch as u64;
                    if e1000_rd_be16(r + 12) == ETH_TYPE_ARP && e1000_rd_be16(r + 20) == 2 {
                        let spa = e1000_rd_be32(r + 28);
                        if spa == target_ip {
                            k = 0;
                            while k < 6 {
                                volatile_write8((out_mac as u64 + k) as *u8, volatile_read8((r + 22 + k) as *u8));
                                k += 1;
                            }
                            net_arp_put(ns, target_ip, out_mac as *u8);
                            (*nic).arp_replies += 1;
                            return true;
                        }
                    }
                }
                asm("pause");
                burst += 1;
            }
            asm("hlt");
            tries += 1;
        }
        attempt += 1;
    }
    return false;
}

// Send a real ICMP Echo Request over Ethernet/IPv4 and wait for Echo Reply
pub unsafe func e1000_icmp_ping(
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    target_ip: u32,
    seq: u16,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> bool {
    if nic == null || (*nic).present == 0 || ns == null { return false; }
    var gw_mac: [u8; 6] = [0; 6];
    if !net_arp_lookup(ns as *NetStack, target_ip, (&raw mut gw_mac[0] as u64) as *mut u8) {
        if !e1000_arp_resolve(nic, ns, target_ip, (&raw mut gw_mac[0] as u64) as *mut u8, tx_scratch, rx_scratch) {
            return false;
        }
    }
    let f = tx_scratch as u64;
    var k: u64 = 0;
    while k < 6 {
        volatile_write8((f + k) as *u8, gw_mac[k]);
        volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
        k += 1;
    }
    e1000_wr_be16(f + 12, ETH_TYPE_IPV4);
    var icmp_buf: [u8; 32] = [0; 32];
    let payload = "AKSUM03!" as *u8;
    let icmp_len = net_build_icmp_echo((&raw mut icmp_buf[0] as u64) as *mut u8, false, 0x0303, seq, payload, 8);
    let ip_len = net_build_ipv4((f + 14) as *mut u8, (*ns).local_ip, target_ip, IP_PROTO_ICMP, seq, (&raw icmp_buf[0] as u64) as *u8, icmp_len as u16);
    if !e1000_send_frame(nic, tx_scratch as *u8, 14 + ip_len) { return false; }
    (*ns).tx_packets += 1;

    var tries: u64 = 0;
    while tries < 500000 {
        let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
        if rxn >= 42 {
            (*ns).rx_packets += 1;
            let r = rx_scratch as u64;
            if e1000_rd_be16(r + 12) == ETH_TYPE_IPV4 && volatile_read8((r + 23) as *u8) == IP_PROTO_ICMP {
                let icmp_type = volatile_read8((r + 34) as *u8);
                let src_ip = e1000_rd_be32(r + 26);
                if icmp_type == 0 && src_ip == target_ip {
                    (*nic).icmp_replies += 1;
                    return true;
                }
            }
        }
        asm("pause");
        tries += 1;
    }
    return false;
}

// Send a real UDP datagram over Ethernet/IPv4
pub unsafe func e1000_udp_send(
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    target_ip: u32,
    src_port: u16,
    dst_port: u16,
    payload: *u8,
    plen: u16,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> bool {
    if nic == null || (*nic).present == 0 || ns == null || plen > 1000 { return false; }
    var gw_mac: [u8; 6] = [0; 6];
    if !net_arp_lookup(ns as *NetStack, target_ip, (&raw mut gw_mac[0] as u64) as *mut u8) {
        if !e1000_arp_resolve(nic, ns, target_ip, (&raw mut gw_mac[0] as u64) as *mut u8, tx_scratch, rx_scratch) {
            return false;
        }
    }
    let f = tx_scratch as u64;
    var k: u64 = 0;
    while k < 6 {
        volatile_write8((f + k) as *u8, gw_mac[k]);
        volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
        k += 1;
    }
    e1000_wr_be16(f + 12, ETH_TYPE_IPV4);
    var udp_buf: [u8; 1024] = [0; 1024];
    let udp_len = net_build_udp((&raw mut udp_buf[0] as u64) as *mut u8, src_port, dst_port, payload, plen);
    let ip_len = net_build_ipv4((f + 14) as *mut u8, (*ns).local_ip, target_ip, IP_PROTO_UDP, 1, (&raw udp_buf[0] as u64) as *u8, udp_len as u16);
    if !e1000_send_frame(nic, tx_scratch as *u8, 14 + ip_len) { return false; }
    (*ns).tx_packets += 1;
    (*nic).udp_sent += 1;
    return true;
}
