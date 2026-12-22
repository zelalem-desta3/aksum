// Real RFC-2131 DHCP Client & RFC-1035 DNS Resolver over Intel e1000 UDP/IPv4
// Tested live against QEMU SLIRP DHCP (10.0.2.2/67) and real host UDP DNS responders.

import "../drivers/e1000.ak";
import "./netstack.ak";

@repr(C)
pub struct DhcpLease {
    pub valid: u32,
    pub client_ip: u32,
    pub netmask: u32,
    pub gateway_ip: u32,
    pub dns_ip: u32,
    pub server_ip: u32,
    pub lease_secs: u32,
    pub pad: u32,
}

func dd_wr16(p: u64, v: u16) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, (v & 0xFF) as u8);
    }
}

func dd_wr32(p: u64, v: u32) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 24) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p + 2) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 3) as *u8, (v & 0xFF) as u8);
    }
}

func dd_rd16(p: u64) -> u16 {
    unsafe {
        return ((volatile_read8(p as *u8) as u16) << 8) | (volatile_read8((p + 1) as *u8) as u16);
    }
}

func dd_rd32(p: u64) -> u32 {
    unsafe {
        return ((volatile_read8(p as *u8) as u32) << 24) |
               ((volatile_read8((p + 1) as *u8) as u32) << 16) |
               ((volatile_read8((p + 2) as *u8) as u32) << 8) |
               (volatile_read8((p + 3) as *u8) as u32);
    }
}

unsafe func dd_send_udp_frame(
    nic: *mut E1000Nic,
    dst_mac: *u8,
    src_ip: u32,
    dst_ip: u32,
    src_port: u16,
    dst_port: u16,
    payload: *u8,
    plen: u16,
    tx_scratch: *mut u8
) -> bool {
    let f = tx_scratch as u64;
    var k: u64 = 0;
    while k < 6 {
        volatile_write8((f + k) as *u8, volatile_read8((dst_mac as u64 + k) as *u8));
        volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
        k += 1;
    }
    dd_wr16(f + 12, ETH_TYPE_IPV4);
    var udp_buf: [u8; 512] = [0; 512];
    if (plen as u64) > 500 { return false; }
    let ulen = net_build_udp((&raw mut udp_buf[0] as u64) as *mut u8, src_port, dst_port, payload, plen);
    let iplen = net_build_ipv4((f + 14) as *mut u8, src_ip, dst_ip, IP_PROTO_UDP, 0x4455, (&raw udp_buf[0] as u64) as *u8, ulen as u16);
    return e1000_send_frame(nic, tx_scratch as *u8, 14 + iplen);
}

unsafe func dd_parse_dhcp_options(opts: u64, max_len: u64, out_msg_type: *mut u8, lease: *mut DhcpLease) -> void {
    var i: u64 = 0;
    while i < max_len {
        let code = volatile_read8((opts + i) as *u8);
        if code == 255 { break; } // End
        if code == 0 { i += 1; continue; } // Pad
        if i + 1 >= max_len { break; }
        let len = volatile_read8((opts + i + 1) as *u8) as u64;
        if i + 2 + len > max_len { break; }
        let val = opts + i + 2;
        if code == 53 && len == 1 {
            *out_msg_type = volatile_read8(val as *u8);
        } else if code == 1 && len == 4 {
            (*lease).netmask = dd_rd32(val);
        } else if code == 3 && len >= 4 {
            (*lease).gateway_ip = dd_rd32(val);
        } else if code == 6 && len >= 4 {
            (*lease).dns_ip = dd_rd32(val);
        } else if code == 51 && len == 4 {
            (*lease).lease_secs = dd_rd32(val);
        } else if code == 54 && len == 4 {
            (*lease).server_ip = dd_rd32(val);
        }
        i += 2 + len;
    }
}

pub unsafe func dhcp_acquire_lease(
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    xid: u32,
    out_lease: *mut DhcpLease,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> bool {
    if nic == null || (*nic).present == 0 || ns == null || out_lease == null { return false; }
    (*out_lease).valid = 0;
    (*out_lease).client_ip = 0;
    (*out_lease).netmask = 0xFFFFFF00;
    (*out_lease).gateway_ip = 0;
    (*out_lease).dns_ip = 0;
    (*out_lease).server_ip = 0;
    (*out_lease).lease_secs = 0;

    var bcast: [u8; 6] = [0xFF; 6];
    var pkt: [u8; 320] = [0; 320];
    let p = (&raw mut pkt[0] as u64);

    // 1. Build & send DHCPDISCOVER (msg type 1)
    volatile_write8((p + 0) as *u8, 1);   // BOOTREQUEST
    volatile_write8((p + 1) as *u8, 1);   // Ethernet
    volatile_write8((p + 2) as *u8, 6);   // HLEN
    dd_wr32(p + 4, xid);
    dd_wr16(p + 10, 0x8000);              // Broadcast flag
    var k: u64 = 0;
    while k < 6 { volatile_write8((p + 28 + k) as *u8, (*nic).mac[k]); k += 1; }
    dd_wr32(p + 236, 0x63825363);         // DHCP Magic Cookie
    volatile_write8((p + 240) as *u8, 53); volatile_write8((p + 241) as *u8, 1); volatile_write8((p + 242) as *u8, 1); // DISCOVER
    volatile_write8((p + 243) as *u8, 55); volatile_write8((p + 244) as *u8, 3); // Parameter Request List
    volatile_write8((p + 245) as *u8, 1);  // Netmask
    volatile_write8((p + 246) as *u8, 3);  // Router
    volatile_write8((p + 247) as *u8, 6);  // DNS
    volatile_write8((p + 248) as *u8, 255); // END

    if !dd_send_udp_frame(nic, (&raw bcast[0] as u64) as *u8, 0, 0xFFFFFFFF, 68, 67, p as *u8, 252, tx_scratch) {
        return false;
    }

    // 2. Wait for DHCPOFFER (msg type 2)
    var got_offer = false;
    var ticks: u64 = 0;
    while ticks < 60 && !got_offer {
        var b: u64 = 0;
        while b < 256 {
            let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
            if rxn >= 282 {
                let r = rx_scratch as u64;
                if dd_rd16(r + 12) == ETH_TYPE_IPV4 && volatile_read8((r + 23) as *u8) == IP_PROTO_UDP {
                    let ihl = ((volatile_read8((r + 14) as *u8) & 0x0F) as u64) * 4;
                    if ihl >= 20 && 14 + ihl + 8 + 240 <= rxn {
                        let udp = r + 14 + ihl;
                        if dd_rd16(udp) == 67 && dd_rd16(udp + 2) == 68 {
                            let bo = udp + 8;
                            if volatile_read8(bo as *u8) == 2 && dd_rd32(bo + 4) == xid && dd_rd32(bo + 236) == 0x63825363 {
                                var mtype: u8 = 0;
                                let opts_off = 14 + ihl + 8 + 240;
                                dd_parse_dhcp_options(bo + 240, rxn - opts_off, &raw mut mtype, out_lease);
                                if mtype == 2 {
                                    (*out_lease).client_ip = dd_rd32(bo + 16);
                                    got_offer = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            asm("pause");
            b += 1;
        }
        if !got_offer { asm("hlt"); ticks += 1; }
    }
    if !got_offer { return false; }

    // 3. Build & send DHCPREQUEST (msg type 3)
    volatile_write8((p + 242) as *u8, 3); // REQUEST
    volatile_write8((p + 243) as *u8, 50); volatile_write8((p + 244) as *u8, 4); dd_wr32(p + 245, (*out_lease).client_ip);
    volatile_write8((p + 249) as *u8, 54); volatile_write8((p + 250) as *u8, 4); dd_wr32(p + 251, (*out_lease).server_ip);
    volatile_write8((p + 255) as *u8, 255); // END
    if !dd_send_udp_frame(nic, (&raw bcast[0] as u64) as *u8, 0, 0xFFFFFFFF, 68, 67, p as *u8, 260, tx_scratch) {
        return false;
    }

    // 4. Wait for DHCPACK (msg type 5)
    var got_ack = false;
    ticks = 0;
    while ticks < 60 && !got_ack {
        var b: u64 = 0;
        while b < 256 {
            let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
            if rxn >= 282 {
                let r = rx_scratch as u64;
                if dd_rd16(r + 12) == ETH_TYPE_IPV4 && volatile_read8((r + 23) as *u8) == IP_PROTO_UDP {
                    let ihl = ((volatile_read8((r + 14) as *u8) & 0x0F) as u64) * 4;
                    if ihl >= 20 && 14 + ihl + 8 + 240 <= rxn {
                        let udp = r + 14 + ihl;
                        if dd_rd16(udp) == 67 && dd_rd16(udp + 2) == 68 {
                            let bo = udp + 8;
                            if volatile_read8(bo as *u8) == 2 && dd_rd32(bo + 4) == xid && dd_rd32(bo + 236) == 0x63825363 {
                                var mtype: u8 = 0;
                                let opts_off = 14 + ihl + 8 + 240;
                                dd_parse_dhcp_options(bo + 240, rxn - opts_off, &raw mut mtype, out_lease);
                                if mtype == 5 {
                                    (*out_lease).client_ip = dd_rd32(bo + 16);
                                    (*out_lease).valid = 1;
                                    got_ack = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            asm("pause");
            b += 1;
        }
        if !got_ack { asm("hlt"); ticks += 1; }
    }
    if !got_ack { return false; }

    (*ns).local_ip = (*out_lease).client_ip;
    if (*out_lease).netmask != 0 { (*ns).netmask = (*out_lease).netmask; }
    if (*out_lease).gateway_ip != 0 { (*ns).gateway_ip = (*out_lease).gateway_ip; }
    return true;
}

// Encode ASCII dotted domain (e.g. "aksum.local") into RFC-1035 label format
func dns_encode_qname(name: *u8, out_buf: u64, cap: u64) -> u64 {
    var src_i: u64 = 0;
    var dst_i: u64 = 0;
    unsafe {
        while true {
            let len_pos = dst_i;
            dst_i += 1;
            if dst_i >= cap { return 0; }
            var label_len: u64 = 0;
            while true {
                let c = volatile_read8((name as u64 + src_i) as *u8);
                if c == 0 || c == 46 { break; } // NUL or '.'
                if dst_i >= cap || label_len >= 63 { return 0; }
                volatile_write8((out_buf + dst_i) as *u8, c);
                dst_i += 1;
                src_i += 1;
                label_len += 1;
            }
            volatile_write8((out_buf + len_pos) as *u8, label_len as u8);
            let sep = volatile_read8((name as u64 + src_i) as *u8);
            if sep == 0 {
                volatile_write8((out_buf + dst_i) as *u8, 0);
                return dst_i + 1;
            }
            src_i += 1;
        }
    }
    return 0;
}

func dns_skip_name(dns: u64, off: u64, total: u64) -> u64 {
    var p = off;
    var steps: u64 = 0;
    unsafe {
        while p < total && steps < 64 {
            let l = volatile_read8((dns + p) as *u8) as u64;
            if l == 0 { return p + 1; }
            if (l & 0xC0) == 0xC0 { return p + 2; } // compression pointer
            p += 1 + l;
            steps += 1;
        }
    }
    return total;
}

// Resolve IPv4 A record via UDP DNS server (txid verified, supports RFC-1035 compression)
pub unsafe func dns_resolve_a(
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    dns_ip: u32,
    dns_port: u16,
    hostname: *u8,
    txid: u16,
    out_ip: *mut u32,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> bool {
    if nic == null || (*nic).present == 0 || ns == null || hostname == null || out_ip == null { return false; }

    var next_hop = dns_ip;
    if (dns_ip & (*ns).netmask) != ((*ns).local_ip & (*ns).netmask) {
        next_hop = (*ns).gateway_ip;
    }
    var gw_mac: [u8; 6] = [0; 6];
    if !net_arp_lookup(ns as *NetStack, next_hop, (&raw mut gw_mac[0] as u64) as *mut u8) {
        if !e1000_arp_resolve(nic, ns, next_hop, (&raw mut gw_mac[0] as u64) as *mut u8, tx_scratch, rx_scratch) {
            return false;
        }
    }

    var qbuf: [u8; 256] = [0; 256];
    let q = (&raw mut qbuf[0] as u64);
    dd_wr16(q + 0, txid);
    dd_wr16(q + 2, 0x0100); // RD=1 standard query
    dd_wr16(q + 4, 1);      // QDCOUNT=1
    let qn_len = dns_encode_qname(hostname, q + 12, 200);
    if qn_len == 0 { return false; }
    let tail = q + 12 + qn_len;
    dd_wr16(tail + 0, 1);   // QTYPE = A
    dd_wr16(tail + 2, 1);   // QCLASS = IN
    let total_q = (12 + qn_len + 4) as u16;
    let src_port: u16 = 53000 + (txid & 0x3FF);

    if !dd_send_udp_frame(nic, (&raw gw_mac[0] as u64) as *u8, (*ns).local_ip, dns_ip, src_port, dns_port, q as *u8, total_q, tx_scratch) {
        return false;
    }

    var ticks: u64 = 0;
    while ticks < 60 {
        var b: u64 = 0;
        while b < 256 {
            let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
            if rxn >= 54 {
                let r = rx_scratch as u64;
                if dd_rd16(r + 12) == ETH_TYPE_IPV4 && volatile_read8((r + 23) as *u8) == IP_PROTO_UDP {
                    let ihl = ((volatile_read8((r + 14) as *u8) & 0x0F) as u64) * 4;
                    if ihl >= 20 && 14 + ihl + 8 + 12 <= rxn {
                        let udp = r + 14 + ihl;
                        if dd_rd16(udp) == dns_port && dd_rd16(udp + 2) == src_port {
                            let dns = udp + 8;
                            let dlen = rxn - (14 + ihl + 8);
                            if dlen >= 12 && dd_rd16(dns) == txid {
                            let flags = dd_rd16(dns + 2);
                            let rcode = flags & 0x0F;
                            if (flags & 0x8000) != 0 && rcode == 0 {
                                let qd = dd_rd16(dns + 4) as u64;
                                let an = dd_rd16(dns + 6) as u64;
                                var off: u64 = 12;
                                var qi: u64 = 0;
                                while qi < qd && off < dlen {
                                    off = dns_skip_name(dns, off, dlen) + 4;
                                    qi += 1;
                                }
                                var ai: u64 = 0;
                                while ai < an && off < dlen {
                                    off = dns_skip_name(dns, off, dlen);
                                    if off + 10 > dlen { break; }
                                    let rtype = dd_rd16(dns + off);
                                    let rclass = dd_rd16(dns + off + 2);
                                    let rdlen = dd_rd16(dns + off + 8) as u64;
                                    off += 10;
                                    if rdlen > dlen - off { break; }
                                    if rtype == 1 && rclass == 1 && rdlen == 4 && off + 4 <= dlen {
                                        *out_ip = dd_rd32(dns + off);
                                        return true;
                                    }
                                    off += rdlen;
                                    ai += 1;
                                }
                            }
                            return false;
                        }
                        }
                    }
                }
            }
            asm("pause");
            b += 1;
        }
        asm("hlt");
        ticks += 1;
    }
    return false;
}
