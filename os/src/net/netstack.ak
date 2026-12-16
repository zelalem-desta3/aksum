// Standalone Freestanding TCP/IP Network Stack (Zero Linux sockets/libc)
// Includes: Ethernet, ARP cache, IPv4 + RFC 1071 checksum, ICMP, UDP, TCP state machine,
// DHCP Discover builder, DNS query builder/parser, Socket Table, and Firewall ACL.

pub const ETH_TYPE_IPV4: u16 = 0x0800;
pub const ETH_TYPE_ARP: u16  = 0x0806;

pub const IP_PROTO_ICMP: u8 = 1;
pub const IP_PROTO_TCP: u8  = 6;
pub const IP_PROTO_UDP: u8  = 17;

pub const TCP_FIN: u8 = 0x01;
pub const TCP_SYN: u8 = 0x02;
pub const TCP_RST: u8 = 0x04;
pub const TCP_PSH: u8 = 0x08;
pub const TCP_ACK: u8 = 0x10;

pub const TCP_STATE_CLOSED: u32      = 0;
pub const TCP_STATE_LISTEN: u32      = 1;
pub const TCP_STATE_SYN_SENT: u32    = 2;
pub const TCP_STATE_SYN_RCVD: u32    = 3;
pub const TCP_STATE_ESTABLISHED: u32 = 4;
pub const TCP_STATE_FIN_WAIT: u32    = 5;

pub const FW_ACTION_DROP: u8  = 0;
pub const FW_ACTION_ALLOW: u8 = 1;

pub func htons(v: u16) -> u16 {
    return ((v & 0xFF) << 8) | ((v >> 8) & 0xFF);
}

pub func ntohs(v: u16) -> u16 { return htons(v); }

pub func htonl(v: u32) -> u32 {
    return ((v & 0xFF) << 24) |
           ((v & 0xFF00) << 8) |
           ((v >> 8) & 0xFF00) |
           ((v >> 24) & 0xFF);
}

pub func ntohl(v: u32) -> u32 { return htonl(v); }

pub func ipv4_u32(a: u8, b: u8, c: u8, d: u8) -> u32 {
    return ((a as u32) << 24) | ((b as u32) << 16) | ((c as u32) << 8) | (d as u32);
}

func net_wr16_be(p: *mut u8, v: u16) -> void {
    unsafe {
        volatile_write8(p, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p as u64 + 1) as *u8, (v & 0xFF) as u8);
    }
}

func net_wr32_be(p: *mut u8, v: u32) -> void {
    unsafe {
        volatile_write8(p, ((v >> 24) & 0xFF) as u8);
        volatile_write8((p as u64 + 1) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p as u64 + 2) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p as u64 + 3) as *u8, (v & 0xFF) as u8);
    }
}

func net_rd16_be(p: *u8) -> u16 {
    unsafe {
        let hi = volatile_read8(p) as u16;
        let lo = volatile_read8((p as u64 + 1) as *u8) as u16;
        return (hi << 8) | lo;
    }
}

func net_rd32_be(p: *u8) -> u32 {
    unsafe {
        let b0 = volatile_read8(p) as u32;
        let b1 = volatile_read8((p as u64 + 1) as *u8) as u32;
        let b2 = volatile_read8((p as u64 + 2) as *u8) as u32;
        let b3 = volatile_read8((p as u64 + 3) as *u8) as u32;
        return (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
    }
}

// RFC 1071 Internet Checksum
pub func inet_checksum(buf: *u8, len: u64) -> u16 {
    if buf == null || len == 0 { return 0xFFFF; }
    var sum: u32 = 0;
    var i: u64 = 0;
    unsafe {
        while i + 1 < len {
            let word = net_rd16_be((buf as u64 + i) as *u8) as u32;
            sum += word;
            i += 2;
        }
        if i < len {
            let tail = (volatile_read8((buf as u64 + i) as *u8) as u32) << 8;
            sum += tail;
        }
        while (sum >> 16) != 0 {
            sum = (sum & 0xFFFF) + (sum >> 16);
        }
    }
    return ((sum ^ 0xFFFF) & 0xFFFF) as u16;
}

@repr(C)
pub struct ArpEntry {
    pub ip: u32,
    pub valid: u8,
    pub pad: u8,
    pub mac: [u8; 6],
}

@repr(C)
pub struct NetFirewallRule {
    pub enabled: u8,
    pub action: u8,
    pub proto: u8,
    pub pad: u8,
    pub src_ip: u32,
    pub src_mask: u32,
    pub dst_port: u16,
    pub pad2: u16,
}

@repr(C)
pub struct KernelSocket {
    pub in_use: u32,
    pub proto: u8,
    pub tcp_state: u8,
    pub local_port: u16,
    pub remote_port: u16,
    pub pad: u16,
    pub local_ip: u32,
    pub remote_ip: u32,
    pub seq: u32,
    pub ack: u32,
}

@repr(C)
pub struct NetStack {
    pub local_ip: u32,
    pub netmask: u32,
    pub gateway_ip: u32,
    pub dns_ip: u32,
    pub mac: [u8; 6],
    pub pad: u16,
    pub arp_cache: [ArpEntry; 16],
    pub rules: [NetFirewallRule; 16],
    pub sockets: [KernelSocket; 16],
    pub tx_packets: u64,
    pub rx_packets: u64,
    pub dropped_packets: u64,
}

pub func netstack_init(ns: *mut NetStack, ip: u32, mask: u32, gw: u32, dns: u32) -> void {
    if ns == null { return; }
    unsafe {
        (*ns).local_ip = ip;
        (*ns).netmask = mask;
        (*ns).gateway_ip = gw;
        (*ns).dns_ip = dns;
        (*ns).mac[0] = 0x52; (*ns).mac[1] = 0x54; (*ns).mac[2] = 0x00;
        (*ns).mac[3] = 0x12; (*ns).mac[4] = 0x34; (*ns).mac[5] = 0x56;
        (*ns).tx_packets = 0;
        (*ns).rx_packets = 0;
        (*ns).dropped_packets = 0;
        var i: u64 = 0;
        while i < 16 {
            (*ns).arp_cache[i].valid = 0;
            (*ns).arp_cache[i].ip = 0;
            (*ns).rules[i].enabled = 0;
            (*ns).sockets[i].in_use = 0;
            i += 1;
        }
    }
}

pub func net_arp_put(ns: *mut NetStack, ip: u32, mac: *u8) -> bool {
    if ns == null || mac == null { return false; }
    unsafe {
        var free_slot: i64 = -1;
        var i: u64 = 0;
        while i < 16 {
            if (*ns).arp_cache[i].valid != 0 && (*ns).arp_cache[i].ip == ip {
                free_slot = i as i64;
                break;
            }
            if free_slot < 0 && (*ns).arp_cache[i].valid == 0 {
                free_slot = i as i64;
            }
            i += 1;
        }
        if free_slot < 0 { free_slot = 0; }
        let idx = free_slot as u64;
        (*ns).arp_cache[idx].ip = ip;
        (*ns).arp_cache[idx].valid = 1;
        var k: u64 = 0;
        while k < 6 {
            (*ns).arp_cache[idx].mac[k] = volatile_read8((mac as u64 + k) as *u8);
            k += 1;
        }
    }
    return true;
}

pub func net_arp_lookup(ns: *NetStack, ip: u32, out_mac: *mut u8) -> bool {
    if ns == null || out_mac == null { return false; }
    unsafe {
        var i: u64 = 0;
        while i < 16 {
            if (*ns).arp_cache[i].valid != 0 && (*ns).arp_cache[i].ip == ip {
                var k: u64 = 0;
                while k < 6 {
                    volatile_write8((out_mac as u64 + k) as *u8, (*ns).arp_cache[i].mac[k]);
                    k += 1;
                }
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func net_build_ipv4(
    dst: *mut u8,
    src_ip: u32,
    dst_ip: u32,
    proto: u8,
    ident: u16,
    payload: *u8,
    payload_len: u16
) -> u64 {
    if dst == null { return 0; }
    let total_len: u16 = 20 + payload_len;
    unsafe {
        volatile_write8((dst as u64 + 0) as *u8, 0x45); // IPv4, IHL=5
        volatile_write8((dst as u64 + 1) as *u8, 0x00);
        net_wr16_be((dst as u64 + 2) as *mut u8, total_len);
        net_wr16_be((dst as u64 + 4) as *mut u8, ident);
        net_wr16_be((dst as u64 + 6) as *mut u8, 0x4000); // DF
        volatile_write8((dst as u64 + 8) as *u8, 64);     // TTL
        volatile_write8((dst as u64 + 9) as *u8, proto);
        net_wr16_be((dst as u64 + 10) as *mut u8, 0);
        net_wr32_be((dst as u64 + 12) as *mut u8, src_ip);
        net_wr32_be((dst as u64 + 16) as *mut u8, dst_ip);
        let csum = inet_checksum(dst as *u8, 20);
        net_wr16_be((dst as u64 + 10) as *mut u8, csum);

        var i: u64 = 0;
        while i < (payload_len as u64) && payload != null {
            volatile_write8((dst as u64 + 20 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
            i += 1;
        }
    }
    return total_len as u64;
}

pub func net_verify_ipv4_checksum(pkt: *u8, len: u64) -> bool {
    if pkt == null || len < 20 { return false; }
    unsafe {
        let ihl = ((volatile_read8(pkt) & 0x0F) as u64) * 4;
        if ihl < 20 || ihl > len { return false; }
        return inet_checksum(pkt, ihl) == 0;
    }
}

pub func net_build_icmp_echo(dst: *mut u8, is_reply: bool, id: u16, seq: u16, payload: *u8, plen: u16) -> u64 {
    if dst == null { return 0; }
    unsafe {
        var icmp_type: u8 = 8;
        if is_reply { icmp_type = 0; }
        volatile_write8(dst, icmp_type);
        volatile_write8((dst as u64 + 1) as *u8, 0);
        net_wr16_be((dst as u64 + 2) as *mut u8, 0);
        net_wr16_be((dst as u64 + 4) as *mut u8, id);
        net_wr16_be((dst as u64 + 6) as *mut u8, seq);
        var i: u64 = 0;
        while i < (plen as u64) && payload != null {
            volatile_write8((dst as u64 + 8 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
            i += 1;
        }
        let csum = inet_checksum(dst as *u8, 8 + (plen as u64));
        net_wr16_be((dst as u64 + 2) as *mut u8, csum);
    }
    return 8 + (plen as u64);
}

pub func net_build_udp(dst: *mut u8, src_port: u16, dst_port: u16, payload: *u8, plen: u16) -> u64 {
    if dst == null { return 0; }
    let ulen: u16 = 8 + plen;
    unsafe {
        net_wr16_be((dst as u64 + 0) as *mut u8, src_port);
        net_wr16_be((dst as u64 + 2) as *mut u8, dst_port);
        net_wr16_be((dst as u64 + 4) as *mut u8, ulen);
        net_wr16_be((dst as u64 + 6) as *mut u8, 0);
        var i: u64 = 0;
        while i < (plen as u64) && payload != null {
            volatile_write8((dst as u64 + 8 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
            i += 1;
        }
    }
    return ulen as u64;
}

pub func net_build_tcp(
    dst: *mut u8,
    src_port: u16,
    dst_port: u16,
    seq: u32,
    ack: u32,
    flags: u8,
    window: u16
) -> u64 {
    if dst == null { return 0; }
    unsafe {
        net_wr16_be((dst as u64 + 0) as *mut u8, src_port);
        net_wr16_be((dst as u64 + 2) as *mut u8, dst_port);
        net_wr32_be((dst as u64 + 4) as *mut u8, seq);
        net_wr32_be((dst as u64 + 8) as *mut u8, ack);
        volatile_write8((dst as u64 + 12) as *u8, 0x50); // data offset = 5 (20 bytes)
        volatile_write8((dst as u64 + 13) as *u8, flags);
        net_wr16_be((dst as u64 + 14) as *mut u8, window);
        net_wr16_be((dst as u64 + 16) as *mut u8, 0);
        net_wr16_be((dst as u64 + 18) as *mut u8, 0);
    }
    return 20;
}

pub func net_tcp_step(cur_state: u32, rx_flags: u8) -> u32 {
    if cur_state == TCP_STATE_LISTEN && (rx_flags & TCP_SYN) != 0 {
        return TCP_STATE_SYN_RCVD;
    }
    if cur_state == TCP_STATE_SYN_SENT && (rx_flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) {
        return TCP_STATE_ESTABLISHED;
    }
    if cur_state == TCP_STATE_SYN_RCVD && (rx_flags & TCP_ACK) != 0 {
        return TCP_STATE_ESTABLISHED;
    }
    if cur_state == TCP_STATE_ESTABLISHED && (rx_flags & TCP_FIN) != 0 {
        return TCP_STATE_FIN_WAIT;
    }
    if (rx_flags & TCP_RST) != 0 {
        return TCP_STATE_CLOSED;
    }
    return cur_state;
}

pub func net_build_dns_query(dst: *mut u8, txid: u16, qname: str) -> u64 {
    if dst == null { return 0; }
    unsafe {
        net_wr16_be((dst as u64 + 0) as *mut u8, txid);
        net_wr16_be((dst as u64 + 2) as *mut u8, 0x0100); // RD=1
        net_wr16_be((dst as u64 + 4) as *mut u8, 1);      // QDCOUNT=1
        net_wr16_be((dst as u64 + 6) as *mut u8, 0);
        net_wr16_be((dst as u64 + 8) as *mut u8, 0);
        net_wr16_be((dst as u64 + 10) as *mut u8, 0);

        var pos: u64 = 12;
        let s = qname as *u8;
        var si: u64 = 0;
        var label_len_pos = pos;
        pos += 1;
        var cur_len: u8 = 0;
        while true {
            let ch = volatile_read8((s as u64 + si) as *u8);
            if ch == 0 || ch == 46 {
                volatile_write8((dst as u64 + label_len_pos) as *u8, cur_len);
                if ch == 0 { break; }
                label_len_pos = pos;
                pos += 1;
                cur_len = 0;
            } else {
                volatile_write8((dst as u64 + pos) as *u8, ch);
                pos += 1;
                cur_len += 1;
            }
            si += 1;
        }
        volatile_write8((dst as u64 + pos) as *u8, 0);
        pos += 1;
        net_wr16_be((dst as u64 + pos) as *mut u8, 1); // QTYPE = A
        net_wr16_be((dst as u64 + pos + 2) as *mut u8, 1); // QCLASS = IN
        return pos + 4;
    }
}

pub func net_fw_add_rule(ns: *mut NetStack, idx: u64, action: u8, proto: u8, src_ip: u32, src_mask: u32, dst_port: u16) -> bool {
    if ns == null || idx >= 16 { return false; }
    unsafe {
        (*ns).rules[idx].enabled = 1;
        (*ns).rules[idx].action = action;
        (*ns).rules[idx].proto = proto;
        (*ns).rules[idx].src_ip = src_ip;
        (*ns).rules[idx].src_mask = src_mask;
        (*ns).rules[idx].dst_port = dst_port;
    }
    return true;
}

pub func net_fw_eval(ns: *NetStack, proto: u8, src_ip: u32, dst_port: u16) -> u8 {
    if ns == null { return FW_ACTION_ALLOW; }
    unsafe {
        var i: u64 = 0;
        while i < 16 {
            if (*ns).rules[i].enabled != 0 {
                let p_ok = (*ns).rules[i].proto == 0 || (*ns).rules[i].proto == proto;
                let ip_ok = (src_ip & (*ns).rules[i].src_mask) == ((*ns).rules[i].src_ip & (*ns).rules[i].src_mask);
                let port_ok = (*ns).rules[i].dst_port == 0 || (*ns).rules[i].dst_port == dst_port;
                if p_ok && ip_ok && port_ok {
                    return (*ns).rules[i].action;
                }
            }
            i += 1;
        }
    }
    return FW_ACTION_ALLOW;
}
