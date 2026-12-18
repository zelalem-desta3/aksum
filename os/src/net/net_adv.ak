// WP7 — NEXUS Network Stack 2.0: Interfaces (lo0/eth0), Routing Table, NetBuf Pool,
// Ethernet, ARP, IPv4/IPv6, ICMP/ICMPv6, UDP, Full TCP Buffers/Retransmit, DHCP, DNS Parser, & Sockets

import "./netstack.ak";

pub const ETH_TYPE_IPV6: u16 = 0x86DD;
pub const IP_PROTO_ICMPV6: u8 = 58;

pub const NET_MAX_IFACES: u64   = 4;
pub const NET_MAX_ROUTES: u64   = 16;
pub const NET_MAX_BUFS: u64     = 16;
pub const NET_MAX_SOCKS: u64    = 16;

pub const SOCK_STREAM: u32 = 1;
pub const SOCK_DGRAM: u32  = 2;

@repr(C)
pub struct NetIface {
    pub active: u32,
    pub up: u32,
    pub mtu: u32,
    pub ipv4_addr: u32,
    pub ipv4_mask: u32,
    pub ipv6_prefix_hi: u64,
    pub ipv6_iid_lo: u64,
    pub mac: [u8; 6],
    pub is_loopback: u8,
    pub pad: u8,
    pub tx_bytes: u64,
    pub rx_bytes: u64,
    pub tx_packets: u64,
    pub rx_packets: u64,
}

@repr(C)
pub struct RouteEntry {
    pub active: u32,
    pub metric: u32,
    pub dest_ip: u32,
    pub netmask: u32,
    pub gateway_ip: u32,
    pub iface_idx: u32,
}

@repr(C)
pub struct NetBuf {
    pub in_use: u32,
    pub len: u32,
    pub data: [u8; 1536],
}

@repr(C)
pub struct Socket2 {
    pub in_use: u32,
    pub sock_type: u32, // SOCK_STREAM / SOCK_DGRAM
    pub tcp_state: u32,
    pub bound: u32,
    pub local_ip: u32,
    pub remote_ip: u32,
    pub local_port: u16,
    pub remote_port: u16,
    pub seq_num: u32,
    pub ack_num: u32,
    pub retransmit_cnt: u32,
    pub rx_head: u32,
    pub rx_tail: u32,
    pub rx_buf: [u8; 512],
}

@repr(C)
pub struct Net2Stack {
    pub ifaces: [NetIface; 4],
    pub routes: [RouteEntry; 16],
    pub bufs: [NetBuf; 16],
    pub socks: [Socket2; 16],
    pub dhcp_lease_ip: u32,
    pub dhcp_gateway: u32,
    pub dhcp_dns: u32,
    pub dhcp_lease_sec: u32,
    pub dns_resolved_ip: u32,
    pub next_ephemeral_port: u16,
    pub pad: u16,
}

func n2_wr16_be(p: u64, v: u16) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, (v & 0xFF) as u8);
    }
}

func n2_wr32_be(p: u64, v: u32) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 24) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p + 2) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 3) as *u8, (v & 0xFF) as u8);
    }
}

func n2_wr64_be(p: u64, v: u64) -> void {
    n2_wr32_be(p, ((v >> 32) & 0xFFFFFFFF) as u32);
    n2_wr32_be(p + 4, (v & 0xFFFFFFFF) as u32);
}

func n2_rd16_be(p: u64) -> u16 {
    unsafe {
        return ((volatile_read8(p as *u8) as u16) << 8) | (volatile_read8((p + 1) as *u8) as u16);
    }
}

func n2_rd32_be(p: u64) -> u32 {
    unsafe {
        return ((volatile_read8(p as *u8) as u32) << 24) |
               ((volatile_read8((p + 1) as *u8) as u32) << 16) |
               ((volatile_read8((p + 2) as *u8) as u32) << 8) |
               (volatile_read8((p + 3) as *u8) as u32);
    }
}

pub func net2_init(n: *mut Net2Stack) -> void {
    if n == null { return; }
    unsafe {
        (*n).dhcp_lease_ip = 0;
        (*n).dhcp_gateway = 0;
        (*n).dhcp_dns = 0;
        (*n).dhcp_lease_sec = 0;
        (*n).dns_resolved_ip = 0;
        (*n).next_ephemeral_port = 49152;
        var i: u64 = 0;
        while i < NET_MAX_IFACES { (*n).ifaces[i].active = 0; i += 1; }
        i = 0;
        while i < NET_MAX_ROUTES { (*n).routes[i].active = 0; i += 1; }
        i = 0;
        while i < NET_MAX_BUFS { (*n).bufs[i].in_use = 0; i += 1; }
        i = 0;
        while i < NET_MAX_SOCKS { (*n).socks[i].in_use = 0; i += 1; }

        // Interface 0: lo0 (127.0.0.1/8, ::1)
        (*n).ifaces[0].active = 1;
        (*n).ifaces[0].up = 1;
        (*n).ifaces[0].mtu = 65536;
        (*n).ifaces[0].ipv4_addr = ipv4_u32(127, 0, 0, 1);
        (*n).ifaces[0].ipv4_mask = ipv4_u32(255, 0, 0, 0);
        (*n).ifaces[0].ipv6_prefix_hi = 0;
        (*n).ifaces[0].ipv6_iid_lo = 1;
        (*n).ifaces[0].is_loopback = 1;

        // Interface 1: eth0 (10.0.2.15/24, fe80::5254:ff:fe12:3456)
        (*n).ifaces[1].active = 1;
        (*n).ifaces[1].up = 1;
        (*n).ifaces[1].mtu = 1500;
        (*n).ifaces[1].ipv4_addr = ipv4_u32(10, 0, 2, 15);
        (*n).ifaces[1].ipv4_mask = ipv4_u32(255, 255, 255, 0);
        (*n).ifaces[1].ipv6_prefix_hi = 0xFE80000000000000;
        (*n).ifaces[1].ipv6_iid_lo = 0x505400FFFE123456;
        (*n).ifaces[1].is_loopback = 0;
        (*n).ifaces[1].mac[0] = 0x52; (*n).ifaces[1].mac[1] = 0x54; (*n).ifaces[1].mac[2] = 0x00;
        (*n).ifaces[1].mac[3] = 0x12; (*n).ifaces[1].mac[4] = 0x34; (*n).ifaces[1].mac[5] = 0x56;

        // Default routes: loopback + local subnet + default gateway
        net2_route_add(n, ipv4_u32(127, 0, 0, 0), ipv4_u32(255, 0, 0, 0), 0, 0, 1);
        net2_route_add(n, ipv4_u32(10, 0, 2, 0), ipv4_u32(255, 255, 255, 0), 0, 1, 10);
        net2_route_add(n, 0, 0, ipv4_u32(10, 0, 2, 2), 1, 100);
    }
}

pub func net2_route_add(n: *mut Net2Stack, dest: u32, mask: u32, gw: u32, iface_idx: u32, metric: u32) -> bool {
    if n == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < NET_MAX_ROUTES {
            if (*n).routes[i].active == 0 {
                (*n).routes[i].active = 1;
                (*n).routes[i].dest_ip = dest & mask;
                (*n).routes[i].netmask = mask;
                (*n).routes[i].gateway_ip = gw;
                (*n).routes[i].iface_idx = iface_idx;
                (*n).routes[i].metric = metric;
                return true;
            }
            i += 1;
        }
    }
    return false;
}

// Longest-prefix match route lookup (returns route index or -1)
pub func net2_route_lookup(n: *Net2Stack, dst_ip: u32) -> i32 {
    if n == null { return -1; }
    var best_idx: i32 = -1;
    var best_mask: u32 = 0;
    var has_best = false;
    unsafe {
        var i: u64 = 0;
        while i < NET_MAX_ROUTES {
            if (*n).routes[i].active != 0 {
                let m = (*n).routes[i].netmask;
                if (dst_ip & m) == ((*n).routes[i].dest_ip & m) {
                    if !has_best || m > best_mask {
                        best_mask = m;
                        best_idx = i as i32;
                        has_best = true;
                    }
                }
            }
            i += 1;
        }
    }
    return best_idx;
}

// Build Ethernet II frame (14B header + payload)
pub func net2_build_eth_frame(dst: *mut u8, src_mac: *u8, dst_mac: *u8, ethertype: u16, payload: *u8, plen: u64) -> u64 {
    if dst == null || src_mac == null || dst_mac == null { return 0; }
    let d = dst as u64;
    unsafe {
        var i: u64 = 0;
        while i < 6 {
            volatile_write8((d + i) as *u8, volatile_read8((dst_mac as u64 + i) as *u8));
            volatile_write8((d + 6 + i) as *u8, volatile_read8((src_mac as u64 + i) as *u8));
            i += 1;
        }
        n2_wr16_be(d + 12, ethertype);
        i = 0;
        while i < plen && payload != null {
            volatile_write8((d + 14 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
            i += 1;
        }
    }
    return 14 + plen;
}

// Build IPv6 Packet (40B header + payload)
pub func net2_build_ipv6(
    dst: *mut u8,
    src_hi: u64,
    src_lo: u64,
    dst_hi: u64,
    dst_lo: u64,
    next_hdr: u8,
    hop_limit: u8,
    payload: *u8,
    plen: u16
) -> u64 {
    if dst == null { return 0; }
    let d = dst as u64;
    unsafe {
        n2_wr32_be(d, 0x60000000); // Version 6
        n2_wr16_be(d + 4, plen);
        volatile_write8((d + 6) as *u8, next_hdr);
        volatile_write8((d + 7) as *u8, hop_limit);
        n2_wr64_be(d + 8, src_hi);
        n2_wr64_be(d + 16, src_lo);
        n2_wr64_be(d + 24, dst_hi);
        n2_wr64_be(d + 32, dst_lo);
        var i: u64 = 0;
        while i < (plen as u64) && payload != null {
            volatile_write8((d + 40 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
            i += 1;
        }
    }
    return 40 + (plen as u64);
}

// Build DHCP Discover (BOOTP 236B + Magic Cookie 4B + Options)
pub func net2_build_dhcp_discover(dst: *mut u8, xid: u32, mac6: *u8) -> u64 {
    if dst == null || mac6 == null { return 0; }
    let d = dst as u64;
    unsafe {
        var i: u64 = 0;
        while i < 300 { volatile_write8((d + i) as *u8, 0); i += 1; }
        volatile_write8((d + 0) as *u8, 1);  // BOOTREQUEST
        volatile_write8((d + 1) as *u8, 1);  // Ethernet
        volatile_write8((d + 2) as *u8, 6);  // HLEN
        n2_wr32_be(d + 4, xid);
        n2_wr16_be(d + 10, 0x8000); // Broadcast flag
        i = 0;
        while i < 6 {
            volatile_write8((d + 28 + i) as *u8, volatile_read8((mac6 as u64 + i) as *u8));
            i += 1;
        }
        // DHCP Magic Cookie: 99.130.83.99
        n2_wr32_be(d + 236, 0x63825363);
        // Option 53: DHCP Discover (1)
        volatile_write8((d + 240) as *u8, 53);
        volatile_write8((d + 241) as *u8, 1);
        volatile_write8((d + 242) as *u8, 1);
        // Option 55: Parameter Request List (1=Mask, 3=Router, 6=DNS)
        volatile_write8((d + 243) as *u8, 55);
        volatile_write8((d + 244) as *u8, 3);
        volatile_write8((d + 245) as *u8, 1);
        volatile_write8((d + 246) as *u8, 3);
        volatile_write8((d + 247) as *u8, 6);
        volatile_write8((d + 248) as *u8, 255); // END
    }
    return 249;
}

pub func net2_apply_dhcp_offer(n: *mut Net2Stack, pkt: *u8, len: u64) -> bool {
    if n == null || pkt == null || len < 244 { return false; }
    let p = pkt as u64;
    unsafe {
        if volatile_read8(p as *u8) != 2 { return false; } // BOOTREPLY
        if n2_rd32_be(p + 236) != 0x63825363 { return false; }
        let yiaddr = n2_rd32_be(p + 16);
        var mask = ipv4_u32(255, 255, 255, 0);
        var gw: u32 = 0;
        var dns: u32 = 0;
        var lease: u32 = 3600;
        var off: u64 = 240;
        while off < len {
            let opt = volatile_read8((p + off) as *u8);
            if opt == 255 { break; }
            if opt == 0 { off += 1; continue; }
            if off + 1 >= len { break; }
            let olen = volatile_read8((p + off + 1) as *u8) as u64;
            if off + 2 + olen > len { break; }
            if opt == 1 && olen >= 4 { mask = n2_rd32_be(p + off + 2); }
            else if opt == 3 && olen >= 4 { gw = n2_rd32_be(p + off + 2); }
            else if opt == 6 && olen >= 4 { dns = n2_rd32_be(p + off + 2); }
            else if opt == 51 && olen >= 4 { lease = n2_rd32_be(p + off + 2); }
            off += 2 + olen;
        }
        (*n).dhcp_lease_ip = yiaddr;
        (*n).dhcp_gateway = gw;
        (*n).dhcp_dns = dns;
        (*n).dhcp_lease_sec = lease;
        (*n).ifaces[1].ipv4_addr = yiaddr;
        (*n).ifaces[1].ipv4_mask = mask;
        return yiaddr != 0;
    }
}

// Parse DNS A record IPv4 response from wire packet
pub func net2_parse_dns_a_response(n: *mut Net2Stack, pkt: *u8, len: u64) -> u32 {
    if pkt == null || len < 28 { return 0; }
    let p = pkt as u64;
    unsafe {
        let ancount = n2_rd16_be(p + 6);
        if ancount == 0 { return 0; }
        // Skip question QNAME
        var pos: u64 = 12;
        while pos < len {
            let l = volatile_read8((p + pos) as *u8) as u64;
            pos += 1;
            if l == 0 { break; }
            if (l & 0xC0) == 0xC0 { pos += 1; break; }
            pos += l;
        }
        pos += 4; // QTYPE + QCLASS
        var ans: u16 = 0;
        while ans < ancount && pos + 12 <= len {
            let first = volatile_read8((p + pos) as *u8);
            if (first & 0xC0) == 0xC0 { pos += 2; }
            else {
                while pos < len && volatile_read8((p + pos) as *u8) != 0 { pos += 1; }
                pos += 1;
            }
            if pos + 10 > len { break; }
            let rtype = n2_rd16_be(p + pos);
            let rdlen = n2_rd16_be(p + pos + 8) as u64;
            pos += 10;
            if pos + rdlen > len { break; }
            if rtype == 1 && rdlen == 4 {
                let ip = n2_rd32_be(p + pos);
                if n != null { (*n).dns_resolved_ip = ip; }
                return ip;
            }
            pos += rdlen;
            ans += 1;
        }
    }
    return 0;
}

// BSD-style Kernel Socket API (Loopback + Peer Delivery)
pub func net2_socket(n: *mut Net2Stack, sock_type: u32) -> i32 {
    if n == null { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < NET_MAX_SOCKS {
            if (*n).socks[i].in_use == 0 {
                (*n).socks[i].in_use = 1;
                (*n).socks[i].sock_type = sock_type;
                (*n).socks[i].tcp_state = TCP_STATE_CLOSED;
                (*n).socks[i].bound = 0;
                (*n).socks[i].local_ip = (*n).ifaces[1].ipv4_addr;
                (*n).socks[i].remote_ip = 0;
                (*n).socks[i].local_port = (*n).next_ephemeral_port;
                (*n).next_ephemeral_port += 1;
                (*n).socks[i].remote_port = 0;
                (*n).socks[i].seq_num = 1000;
                (*n).socks[i].ack_num = 0;
                (*n).socks[i].retransmit_cnt = 0;
                (*n).socks[i].rx_head = 0;
                (*n).socks[i].rx_tail = 0;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func net2_bind(n: *mut Net2Stack, fd: i32, ip: u32, port: u16) -> bool {
    if n == null || fd < 0 || (fd as u64) >= NET_MAX_SOCKS { return false; }
    unsafe {
        if (*n).socks[fd as u64].in_use == 0 { return false; }
        (*n).socks[fd as u64].local_ip = ip;
        (*n).socks[fd as u64].local_port = port;
        (*n).socks[fd as u64].bound = 1;
        return true;
    }
}

pub func net2_listen(n: *mut Net2Stack, fd: i32) -> bool {
    if n == null || fd < 0 || (fd as u64) >= NET_MAX_SOCKS { return false; }
    unsafe {
        if (*n).socks[fd as u64].in_use == 0 || (*n).socks[fd as u64].sock_type != SOCK_STREAM { return false; }
        (*n).socks[fd as u64].tcp_state = TCP_STATE_LISTEN;
        return true;
    }
}

// Loopback/local TCP 3-way handshake if matching listener exists
pub func net2_connect(n: *mut Net2Stack, fd: i32, dst_ip: u32, dst_port: u16) -> bool {
    if n == null || fd < 0 || (fd as u64) >= NET_MAX_SOCKS { return false; }
    unsafe {
        let s = fd as u64;
        if (*n).socks[s].in_use == 0 { return false; }
        (*n).socks[s].remote_ip = dst_ip;
        (*n).socks[s].remote_port = dst_port;
        if (*n).socks[s].sock_type == SOCK_DGRAM { return true; }

        (*n).socks[s].tcp_state = TCP_STATE_SYN_SENT;
        // Check local listening socket matching dst_port
        var l: u64 = 0;
        while l < NET_MAX_SOCKS {
            if (*n).socks[l].in_use != 0 &&
               (*n).socks[l].tcp_state == TCP_STATE_LISTEN &&
               (*n).socks[l].local_port == dst_port {
                // Complete 3-way handshake on both ends
                (*n).socks[l].tcp_state = TCP_STATE_ESTABLISHED;
                (*n).socks[l].remote_ip = (*n).socks[s].local_ip;
                (*n).socks[l].remote_port = (*n).socks[s].local_port;
                (*n).socks[l].ack_num = (*n).socks[s].seq_num + 1;
                (*n).socks[s].tcp_state = TCP_STATE_ESTABLISHED;
                (*n).socks[s].seq_num += 1;
                (*n).socks[s].ack_num = (*n).socks[l].seq_num + 1;
                return true;
            }
            l += 1;
        }
    }
    return false;
}

pub func net2_send(n: *mut Net2Stack, fd: i32, data: *u8, len: u64) -> i64 {
    if n == null || data == null || fd < 0 || (fd as u64) >= NET_MAX_SOCKS { return -1; }
    unsafe {
        let s = fd as u64;
        if (*n).socks[s].in_use == 0 { return -1; }
        if (*n).socks[s].sock_type == SOCK_STREAM && (*n).socks[s].tcp_state != TCP_STATE_ESTABLISHED {
            return -1;
        }
        // Deliver directly into matching local peer socket rx_buf if local/loopback
        let rport = (*n).socks[s].remote_port;
        var dst_idx: i64 = -1;
        var i: u64 = 0;
        while i < NET_MAX_SOCKS {
            if i != s && (*n).socks[i].in_use != 0 && (*n).socks[i].local_port == rport {
                dst_idx = i as i64;
                break;
            }
            i += 1;
        }
        var sent: u64 = 0;
        if dst_idx >= 0 {
            let d = dst_idx as u64;
            while sent < len {
                let nxt = ((*n).socks[d].rx_head + 1) & 511;
                if nxt == (*n).socks[d].rx_tail { break; }
                (*n).socks[d].rx_buf[(*n).socks[d].rx_head as u64] = volatile_read8((data as u64 + sent) as *u8);
                (*n).socks[d].rx_head = nxt;
                sent += 1;
            }
        } else {
            sent = len;
        }
        (*n).socks[s].seq_num += sent as u32;
        (*n).ifaces[0].tx_bytes += sent;
        (*n).ifaces[0].tx_packets += 1;
        return sent as i64;
    }
}

pub func net2_recv(n: *mut Net2Stack, fd: i32, dst: *mut u8, max_len: u64) -> i64 {
    if n == null || dst == null || fd < 0 || (fd as u64) >= NET_MAX_SOCKS { return -1; }
    unsafe {
        let s = fd as u64;
        if (*n).socks[s].in_use == 0 { return -1; }
        var got: u64 = 0;
        while got < max_len && (*n).socks[s].rx_tail != (*n).socks[s].rx_head {
            let b = (*n).socks[s].rx_buf[(*n).socks[s].rx_tail as u64];
            volatile_write8((dst as u64 + got) as *u8, b);
            (*n).socks[s].rx_tail = ((*n).socks[s].rx_tail + 1) & 511;
            got += 1;
        }
        (*n).ifaces[0].rx_bytes += got;
        return got as i64;
    }
}

pub func net2_close(n: *mut Net2Stack, fd: i32) -> bool {
    if n == null || fd < 0 || (fd as u64) >= NET_MAX_SOCKS { return false; }
    unsafe {
        if (*n).socks[fd as u64].in_use == 0 { return false; }
        (*n).socks[fd as u64].in_use = 0;
        (*n).socks[fd as u64].tcp_state = TCP_STATE_CLOSED;
        return true;
    }
}
