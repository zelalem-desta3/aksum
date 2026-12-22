// Real RFC-793 TCP/IP Implementation over Intel e1000 Ethernet Driver
// Provides: Pseudo-header checksum + RX verification, socket table, ephemeral ports,
// 3-way handshake (SYN/SYN-ACK/ACK), bidirectional data TX/RX, receive buffering,
// flow control (rcv_wnd / snd_wnd), timeout + retransmission, FIN teardown, RST handling,
// and strict malformed-packet validation.

import "../drivers/e1000.ak";
import "./netstack.ak";

pub const TCP_MAX_SOCKETS: u64 = 4;
pub const TCP_RX_CAP: u64      = 2048;

pub const TCP_ST_CLOSED: u32      = 0;
pub const TCP_ST_SYN_SENT: u32    = 1;
pub const TCP_ST_ESTABLISHED: u32 = 2;
pub const TCP_ST_FIN_WAIT_1: u32  = 3;
pub const TCP_ST_FIN_WAIT_2: u32  = 4;
pub const TCP_ST_CLOSE_WAIT: u32  = 5;
pub const TCP_ST_TIME_WAIT: u32   = 6;
pub const TCP_ST_LISTEN: u32      = 7;
pub const TCP_ST_SYN_RCVD: u32    = 8;

pub const TCP_ERR_OK: i64        = 0;
pub const TCP_ERR_INVAL: i64     = -22;
pub const TCP_ERR_ARP: i64       = -101;
pub const TCP_ERR_TIMEOUT: i64   = -110;
pub const TCP_ERR_RESET: i64     = -104;
pub const TCP_ERR_CLOSED: i64    = -107;
pub const TCP_ERR_NOSPC: i64     = -28;
pub const TCP_ERR_BADPKT: i64    = -74;

@repr(C)
pub struct LiveTcpSocket {
    pub in_use: u32,
    pub state: u32,
    pub local_ip: u32,
    pub remote_ip: u32,
    pub local_port: u16,
    pub remote_port: u16,
    pub rcv_wnd: u16,
    pub snd_wnd: u16,
    pub iss: u32,
    pub snd_una: u32,
    pub snd_nxt: u32,
    pub irs: u32,
    pub rcv_nxt: u32,
    pub ip_id: u16,
    pub pad: u16,
    pub rx_len: u32,
    pub last_rx_flags: u8,
    pub pad2: u8,
    pub pad3: u16,
    pub tx_segs: u64,
    pub rx_segs: u64,
    pub retransmits: u64,
    pub bad_packets: u64,
    pub dup_packets: u64,
    pub remote_mac: [u8; 6],
    pub pad4: u16,
    pub rx_buf: [u8; 2048],
}

@repr(C)
pub struct LiveTcpManager {
    pub next_port: u16,
    pub pad: u16,
    pub total_retransmits: u64,
    pub total_bad_packets: u64,
    pub socks: [LiveTcpSocket; 4],
}

func tcp_wr16(p: u64, v: u16) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, (v & 0xFF) as u8);
    }
}

func tcp_wr32(p: u64, v: u32) -> void {
    unsafe {
        volatile_write8(p as *u8, ((v >> 24) & 0xFF) as u8);
        volatile_write8((p + 1) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((p + 2) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((p + 3) as *u8, (v & 0xFF) as u8);
    }
}

func tcp_rd16(p: u64) -> u16 {
    unsafe {
        return ((volatile_read8(p as *u8) as u16) << 8) | (volatile_read8((p + 1) as *u8) as u16);
    }
}

func tcp_rd32(p: u64) -> u32 {
    unsafe {
        return ((volatile_read8(p as *u8) as u32) << 24) |
               ((volatile_read8((p + 1) as *u8) as u32) << 16) |
               ((volatile_read8((p + 2) as *u8) as u32) << 8) |
               (volatile_read8((p + 3) as *u8) as u32);
    }
}

// Compute RFC 1071 TCP checksum including IPv4 pseudo-header
pub func tcp_checksum(src_ip: u32, dst_ip: u32, tcp_seg: *u8, tcp_len: u64) -> u16 {
    if tcp_seg == null || tcp_len < 20 || tcp_len > 1500 { return 0xFFFF; }
    var sum: u32 = 0;
    // Pseudo-header
    sum += (src_ip >> 16) & 0xFFFF;
    sum += src_ip & 0xFFFF;
    sum += (dst_ip >> 16) & 0xFFFF;
    sum += dst_ip & 0xFFFF;
    sum += IP_PROTO_TCP as u32;
    sum += tcp_len as u32;

    var i: u64 = 0;
    unsafe {
        while i + 1 < tcp_len {
            let w = tcp_rd16((tcp_seg as u64) + i) as u32;
            sum += w;
            i += 2;
        }
        if i < tcp_len {
            let tail = (volatile_read8(((tcp_seg as u64) + i) as *u8) as u32) << 8;
            sum += tail;
        }
    }
    while (sum >> 16) != 0 {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return ((sum ^ 0xFFFF) & 0xFFFF) as u16;
}

// Validate a raw Ethernet+IPv4+TCP frame (used both live and in security regression tests)
pub func tcp_validate_eth_frame(frame: *u8, frame_len: u64, out_ip_hdr_len: *mut u64, out_tcp_hdr_len: *mut u64, out_payload_len: *mut u64) -> bool {
    if frame == null || frame_len < 54 { return false; } // 14 + 20 + 20
    let f = frame as u64;
    unsafe {
        if tcp_rd16(f + 12) != ETH_TYPE_IPV4 { return false; }
        let ver_ihl = volatile_read8((f + 14) as *u8);
        if (ver_ihl >> 4) != 4 { return false; }
        let ihl = ((ver_ihl & 0x0F) as u64) * 4;
        if ihl < 20 || 14 + ihl + 20 > frame_len { return false; }
        let ip_total = tcp_rd16(f + 16) as u64;
        if ip_total < ihl + 20 || 14 + ip_total > frame_len { return false; }
        if volatile_read8((f + 23) as *u8) != IP_PROTO_TCP { return false; }
        if !net_verify_ipv4_checksum((f + 14) as *u8, ihl) { return false; }

        let tcp_ptr = f + 14 + ihl;
        let tcp_len = ip_total - ihl;
        let doff = (((volatile_read8((tcp_ptr + 12) as *u8) >> 4) & 0x0F) as u64) * 4;
        if doff < 20 || doff > tcp_len { return false; }

        let src_ip = tcp_rd32(f + 26);
        let dst_ip = tcp_rd32(f + 30);
        if tcp_checksum(src_ip, dst_ip, tcp_ptr as *u8, tcp_len) != 0 { return false; }

        if out_ip_hdr_len != null { *out_ip_hdr_len = ihl; }
        if out_tcp_hdr_len != null { *out_tcp_hdr_len = doff; }
        if out_payload_len != null { *out_payload_len = tcp_len - doff; }
    }
    return true;
}

pub func tcp_mgr_init(mgr: *mut LiveTcpManager) -> void {
    if mgr == null { return; }
    unsafe {
        (*mgr).next_port = 49152;
        (*mgr).total_retransmits = 0;
        (*mgr).total_bad_packets = 0;
        var i: u64 = 0;
        while i < TCP_MAX_SOCKETS {
            (*mgr).socks[i].in_use = 0;
            (*mgr).socks[i].state = TCP_ST_CLOSED;
            (*mgr).socks[i].rx_len = 0;
            (*mgr).socks[i].rcv_wnd = TCP_RX_CAP as u16;
            (*mgr).socks[i].snd_wnd = 4096;
            (*mgr).socks[i].tx_segs = 0;
            (*mgr).socks[i].rx_segs = 0;
            (*mgr).socks[i].retransmits = 0;
            (*mgr).socks[i].bad_packets = 0;
            (*mgr).socks[i].dup_packets = 0;
            i += 1;
        }
    }
}

pub func tcp_socket_open(mgr: *mut LiveTcpManager, local_ip: u32, iss_seed: u32) -> i32 {
    if mgr == null { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < TCP_MAX_SOCKETS {
            if (*mgr).socks[i].in_use == 0 {
                let s = &raw mut (*mgr).socks[i];
                (*s).in_use = 1;
                (*s).state = TCP_ST_CLOSED;
                (*s).local_ip = local_ip;
                (*s).remote_ip = 0;
                let port = (*mgr).next_port;
                (*mgr).next_port += 1;
                if (*mgr).next_port > 60000 { (*mgr).next_port = 49152; }
                (*s).local_port = port;
                (*s).remote_port = 0;
                (*s).rcv_wnd = TCP_RX_CAP as u16;
                (*s).snd_wnd = 4096;
                (*s).iss = iss_seed;
                if (*s).iss == 0 { (*s).iss = 0x10203040; }
                (*s).snd_una = (*s).iss;
                (*s).snd_nxt = (*s).iss;
                (*s).irs = 0;
                (*s).rcv_nxt = 0;
                (*s).ip_id = 1;
                (*s).rx_len = 0;
                (*s).last_rx_flags = 0;
                (*s).tx_segs = 0;
                (*s).rx_segs = 0;
                (*s).retransmits = 0;
                (*s).bad_packets = 0;
                (*s).dup_packets = 0;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func tcp_socket_close_handle(mgr: *mut LiveTcpManager, fd: i32) -> void {
    if mgr == null || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS { return; }
    unsafe {
        (*mgr).socks[fd as u64].in_use = 0;
        (*mgr).socks[fd as u64].state = TCP_ST_CLOSED;
        (*mgr).socks[fd as u64].rx_len = 0;
    }
}

// Build & transmit one Ethernet+IPv4+TCP segment over e1000
unsafe func tcp_send_segment(
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    sock: *mut LiveTcpSocket,
    seq: u32,
    ack: u32,
    flags: u8,
    payload: *u8,
    plen: u16,
    tx_scratch: *mut u8
) -> bool {
    if (plen as u64) > 1400 { return false; }
    let f = tx_scratch as u64;
    var k: u64 = 0;
    while k < 6 {
        volatile_write8((f + k) as *u8, (*sock).remote_mac[k]);
        volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
        k += 1;
    }
    tcp_wr16(f + 12, ETH_TYPE_IPV4);

    var tcp_seg: [u8; 1460] = [0; 1460];
    let t = (&raw mut tcp_seg[0] as u64);
    tcp_wr16(t + 0, (*sock).local_port);
    tcp_wr16(t + 2, (*sock).remote_port);
    tcp_wr32(t + 4, seq);
    tcp_wr32(t + 8, ack);
    volatile_write8((t + 12) as *u8, 0x50); // data offset = 5 (20 bytes)
    volatile_write8((t + 13) as *u8, flags);
    let avail_wnd = (TCP_RX_CAP - ((*sock).rx_len as u64)) as u16;
    (*sock).rcv_wnd = avail_wnd;
    tcp_wr16(t + 14, avail_wnd);
    tcp_wr16(t + 16, 0);
    tcp_wr16(t + 18, 0);
    var i: u64 = 0;
    while i < (plen as u64) && payload != null {
        volatile_write8((t + 20 + i) as *u8, volatile_read8((payload as u64 + i) as *u8));
        i += 1;
    }
    let tcp_len = 20 + (plen as u64);
    let csum = tcp_checksum((*sock).local_ip, (*sock).remote_ip, t as *u8, tcp_len);
    tcp_wr16(t + 16, csum);

    (*sock).ip_id += 1;
    let ip_len = net_build_ipv4((f + 14) as *mut u8, (*sock).local_ip, (*sock).remote_ip, IP_PROTO_TCP, (*sock).ip_id, t as *u8, tcp_len as u16);
    if !e1000_send_frame(nic, tx_scratch as *u8, 14 + ip_len) { return false; }
    (*ns).tx_packets += 1;
    (*sock).tx_segs += 1;
    return true;
}

// Poll RX ring and handle incoming TCP segments matching this socket.
// Also responds to incoming ARP requests for our local IP (needed by Ethernet-frame proxy/switch!).
// Returns: 1 if a matching valid TCP segment was processed, 0 if idle, -1 on RST.
unsafe func tcp_poll_one(
    mgr: *mut LiveTcpManager,
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    sock: *mut LiveTcpSocket,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> i32 {
    let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
    if rxn == 0 { return 0; }
    (*ns).rx_packets += 1;
    let r = rx_scratch as u64;
    let etype = tcp_rd16(r + 12);

    // Handle ARP request targeting our local IP
    if etype == ETH_TYPE_ARP && rxn >= 42 && tcp_rd16(r + 20) == 1 {
        let tpa = tcp_rd32(r + 38);
        if tpa == (*ns).local_ip {
            let f = tx_scratch as u64;
            var k: u64 = 0;
            while k < 6 {
                volatile_write8((f + k) as *u8, volatile_read8((r + 6 + k) as *u8));
                volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
                k += 1;
            }
            tcp_wr16(f + 12, ETH_TYPE_ARP);
            tcp_wr16(f + 14, 1);
            tcp_wr16(f + 16, 0x0800);
            volatile_write8((f + 18) as *u8, 6);
            volatile_write8((f + 19) as *u8, 4);
            tcp_wr16(f + 20, 2); // ARP Reply
            k = 0;
            while k < 6 {
                volatile_write8((f + 22 + k) as *u8, (*nic).mac[k]);
                volatile_write8((f + 32 + k) as *u8, volatile_read8((r + 22 + k) as *u8));
                k += 1;
            }
            tcp_wr32(f + 28, (*ns).local_ip);
            tcp_wr32(f + 38, tcp_rd32(r + 28));
            e1000_send_frame(nic, tx_scratch as *u8, 42);
        }
        return 0;
    }

    if etype != ETH_TYPE_IPV4 { return 0; }
    var ihl: u64 = 0;
    var doff: u64 = 0;
    var plen: u64 = 0;
    if !tcp_validate_eth_frame(rx_scratch as *u8, rxn, &raw mut ihl, &raw mut doff, &raw mut plen) {
        if rxn >= 34 && volatile_read8((r + 23) as *u8) == IP_PROTO_TCP {
            (*sock).bad_packets += 1;
            (*mgr).total_bad_packets += 1;
        }
        return 0;
    }
    let src_ip = tcp_rd32(r + 26);
    let dst_ip = tcp_rd32(r + 30);
    let t = r + 14 + ihl;
    let src_port = tcp_rd16(t + 0);
    let dst_port = tcp_rd16(t + 2);
    var tsock: *mut LiveTcpSocket = sock;
    var matched: bool = false;
    if src_ip == (*sock).remote_ip && dst_ip == (*sock).local_ip &&
       src_port == (*sock).remote_port && dst_port == (*sock).local_port {
        matched = true;
    } else {
        var si: u64 = 0;
        while si < TCP_MAX_SOCKETS {
            let cand = &raw mut (*mgr).socks[si];
            if (*cand).in_use != 0 && (*cand).state != TCP_ST_CLOSED && (*cand).state != TCP_ST_LISTEN &&
               src_ip == (*cand).remote_ip && dst_ip == (*cand).local_ip &&
               src_port == (*cand).remote_port && dst_port == (*cand).local_port {
                tsock = cand;
                matched = true;
                break;
            }
            si += 1;
        }
    }
    if !matched { return 0; }
    let is_primary = (tsock == sock);

    let rx_seq = tcp_rd32(t + 4);
    let rx_ack = tcp_rd32(t + 8);
    let flags = volatile_read8((t + 13) as *u8);
    let peer_wnd = tcp_rd16(t + 14);
    (*tsock).snd_wnd = peer_wnd;
    (*tsock).last_rx_flags = flags;
    (*tsock).rx_segs += 1;

    if (flags & TCP_RST) != 0 {
        (*tsock).state = TCP_ST_CLOSED;
        if is_primary { return -1; }
        return 0;
    }

    if (*tsock).state == TCP_ST_SYN_SENT {
        if (flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) && rx_ack == (*tsock).snd_nxt {
            (*tsock).irs = rx_seq;
            (*tsock).rcv_nxt = rx_seq + 1;
            (*tsock).snd_una = rx_ack;
            (*tsock).state = TCP_ST_ESTABLISHED;
            // Send 3rd handshake ACK
            tcp_send_segment(nic, ns, tsock, (*tsock).snd_nxt, (*tsock).rcv_nxt, TCP_ACK, null, 0, tx_scratch);
            if is_primary { return 1; }
        }
        return 0;
    }

    // Update ACKed bytes
    if (flags & TCP_ACK) != 0 {
        if rx_ack > (*tsock).snd_una && rx_ack <= (*tsock).snd_nxt {
            (*tsock).snd_una = rx_ack;
        }
    }

    // Handle payload in ESTABLISHED / FIN_WAIT states
    if plen > 0 {
        if rx_seq == (*tsock).rcv_nxt {
            let pay_ptr = t + doff;
            var copied: u64 = 0;
            while copied < plen && ((*tsock).rx_len as u64) < TCP_RX_CAP {
                (*tsock).rx_buf[(*tsock).rx_len as u64] = volatile_read8((pay_ptr + copied) as *u8);
                (*tsock).rx_len += 1;
                copied += 1;
            }
            (*tsock).rcv_nxt += copied as u32;
            tcp_send_segment(nic, ns, tsock, (*tsock).snd_nxt, (*tsock).rcv_nxt, TCP_ACK, null, 0, tx_scratch);
        } else {
            // Duplicate / out-of-order segment: re-ACK current rcv_nxt
            (*tsock).dup_packets += 1;
            tcp_send_segment(nic, ns, tsock, (*tsock).snd_nxt, (*tsock).rcv_nxt, TCP_ACK, null, 0, tx_scratch);
        }
    }

    if (flags & TCP_FIN) != 0 {
        if rx_seq + (plen as u32) == (*tsock).rcv_nxt {
            (*tsock).rcv_nxt += 1;
        }
        if (*tsock).state == TCP_ST_ESTABLISHED {
            (*tsock).state = TCP_ST_CLOSE_WAIT;
            tcp_send_segment(nic, ns, tsock, (*tsock).snd_nxt, (*tsock).rcv_nxt, TCP_ACK, null, 0, tx_scratch);
        } else if (*tsock).state == TCP_ST_FIN_WAIT_1 || (*tsock).state == TCP_ST_FIN_WAIT_2 {
            (*tsock).state = TCP_ST_TIME_WAIT;
            tcp_send_segment(nic, ns, tsock, (*tsock).snd_nxt, (*tsock).rcv_nxt, TCP_ACK, null, 0, tx_scratch);
        }
    }
    if (*tsock).state == TCP_ST_FIN_WAIT_1 && (*tsock).snd_una == (*tsock).snd_nxt && (flags & TCP_FIN) == 0 {
        (*tsock).state = TCP_ST_FIN_WAIT_2;
    }
    if is_primary { return 1; }
    return 0;
}

// Connect via 3-way handshake with retransmission on timeout
pub unsafe func tcp_live_connect(
    mgr: *mut LiveTcpManager,
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    fd: i32,
    dst_ip: u32,
    dst_port: u16,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> i64 {
    if mgr == null || nic == null || (*nic).present == 0 || ns == null || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS {
        return TCP_ERR_INVAL;
    }
    let sock = &raw mut (*mgr).socks[fd as u64];
    if (*sock).in_use == 0 { return TCP_ERR_INVAL; }
    (*sock).remote_ip = dst_ip;
    (*sock).remote_port = dst_port;

    // Resolve ARP for dst_ip (or gateway if off-subnet)
    var next_hop = dst_ip;
    if (dst_ip & (*ns).netmask) != ((*ns).local_ip & (*ns).netmask) {
        next_hop = (*ns).gateway_ip;
    }
    if !net_arp_lookup(ns as *NetStack, next_hop, (&raw mut (*sock).remote_mac[0] as u64) as *mut u8) {
        if !e1000_arp_resolve(nic, ns, next_hop, (&raw mut (*sock).remote_mac[0] as u64) as *mut u8, tx_scratch, rx_scratch) {
            return TCP_ERR_ARP;
        }
    }

    (*sock).state = TCP_ST_SYN_SENT;
    (*sock).snd_una = (*sock).iss;
    (*sock).snd_nxt = (*sock).iss + 1;

    var attempt: u32 = 0;
    while attempt < 4 {
        if attempt > 0 {
            (*sock).retransmits += 1;
            (*mgr).total_retransmits += 1;
        }
        if !tcp_send_segment(nic, ns, sock, (*sock).iss, 0, TCP_SYN, null, 0, tx_scratch) {
            return TCP_ERR_INVAL;
        }
        var ticks: u64 = 0;
        while ticks < 40 {
            var burst: u64 = 0;
            while burst < 256 {
                let pr = tcp_poll_one(mgr, nic, ns, sock, tx_scratch, rx_scratch);
                if pr < 0 { return TCP_ERR_RESET; }
                if (*sock).state == TCP_ST_ESTABLISHED { return TCP_ERR_OK; }
                asm("pause");
                burst += 1;
            }
            asm("hlt");
            ticks += 1;
        }
        attempt += 1;
    }
    (*sock).state = TCP_ST_CLOSED;
    return TCP_ERR_TIMEOUT;
}

// Transmit payload with ACK confirmation and retransmission on timeout
pub unsafe func tcp_live_send(
    mgr: *mut LiveTcpManager,
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    fd: i32,
    data: *u8,
    len: u64,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> i64 {
    if mgr == null || nic == null || ns == null || data == null || len == 0 || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS {
        return TCP_ERR_INVAL;
    }
    let sock = &raw mut (*mgr).socks[fd as u64];
    if (*sock).in_use == 0 || (*sock).state != TCP_ST_ESTABLISHED { return TCP_ERR_CLOSED; }

    var sent: u64 = 0;
    while sent < len {
        var chunk = len - sent;
        if chunk > 1024 { chunk = 1024; }
        // Respect peer flow-control receive window (snd_wnd)
        if (*sock).snd_wnd > 0 && chunk > ((*sock).snd_wnd as u64) {
            chunk = (*sock).snd_wnd as u64;
        }
        let seg_seq = (*sock).snd_nxt;
        let expected_ack = seg_seq + (chunk as u32);
        (*sock).snd_nxt = expected_ack;

        var acked = false;
        var attempt: u32 = 0;
        while attempt < 5 && !acked {
            if attempt > 0 {
                (*sock).retransmits += 1;
                (*mgr).total_retransmits += 1;
            }
            if !tcp_send_segment(nic, ns, sock, seg_seq, (*sock).rcv_nxt, TCP_PSH | TCP_ACK, ((data as u64) + sent) as *u8, chunk as u16, tx_scratch) {
                return TCP_ERR_INVAL;
            }
            var ticks: u64 = 0;
            while ticks < 40 && !acked {
                var burst: u64 = 0;
                while burst < 256 {
                    let pr = tcp_poll_one(mgr, nic, ns, sock, tx_scratch, rx_scratch);
                    if pr < 0 { return TCP_ERR_RESET; }
                    if (*sock).snd_una >= expected_ack {
                        acked = true;
                        break;
                    }
                    asm("pause");
                    burst += 1;
                }
                if !acked {
                    asm("hlt");
                    ticks += 1;
                }
            }
            attempt += 1;
        }
        if !acked { return TCP_ERR_TIMEOUT; }
        sent += chunk;
    }
    return sent as i64;
}

// Receive buffered payload (polls NIC until data arrives or timeout)
pub unsafe func tcp_live_recv(
    mgr: *mut LiveTcpManager,
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    fd: i32,
    out_buf: *mut u8,
    max_len: u64,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> i64 {
    if mgr == null || nic == null || ns == null || out_buf == null || max_len == 0 || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS {
        return TCP_ERR_INVAL;
    }
    let sock = &raw mut (*mgr).socks[fd as u64];
    if (*sock).in_use == 0 { return TCP_ERR_CLOSED; }

    var ticks: u64 = 0;
    while (*sock).rx_len == 0 && ticks < 80 {
        var burst: u64 = 0;
        while (*sock).rx_len == 0 && burst < 256 {
            let pr = tcp_poll_one(mgr, nic, ns, sock, tx_scratch, rx_scratch);
            if pr < 0 { return TCP_ERR_RESET; }
            if (*sock).state == TCP_ST_CLOSE_WAIT || (*sock).state == TCP_ST_TIME_WAIT { break; }
            asm("pause");
            burst += 1;
        }
        if (*sock).state == TCP_ST_CLOSE_WAIT || (*sock).state == TCP_ST_TIME_WAIT { break; }
        if (*sock).rx_len == 0 {
            asm("hlt");
            ticks += 1;
        }
    }
    if (*sock).rx_len == 0 { return 0; }
    var take = (*sock).rx_len as u64;
    if take > max_len { take = max_len; }
    var i: u64 = 0;
    while i < take {
        volatile_write8(((out_buf as u64) + i) as *u8, (*sock).rx_buf[i]);
        i += 1;
    }
    // Shift remaining bytes in buffer
    let rem = ((*sock).rx_len as u64) - take;
    i = 0;
    while i < rem {
        (*sock).rx_buf[i] = (*sock).rx_buf[i + take];
        i += 1;
    }
    (*sock).rx_len = rem as u32;
    return take as i64;
}

// Graceful FIN+ACK teardown with retransmission on timeout
pub unsafe func tcp_live_close(
    mgr: *mut LiveTcpManager,
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    fd: i32,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8
) -> i64 {
    if mgr == null || nic == null || ns == null || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS {
        return TCP_ERR_INVAL;
    }
    let sock = &raw mut (*mgr).socks[fd as u64];
    if (*sock).in_use == 0 { return TCP_ERR_OK; }
    if (*sock).state != TCP_ST_ESTABLISHED && (*sock).state != TCP_ST_CLOSE_WAIT {
        (*sock).state = TCP_ST_CLOSED;
        (*sock).in_use = 0;
        return TCP_ERR_OK;
    }

    let fin_seq = (*sock).snd_nxt;
    (*sock).snd_nxt = fin_seq + 1;
    (*sock).state = TCP_ST_FIN_WAIT_1;
    var attempt: u32 = 0;
    while attempt < 3 {
        if attempt > 0 {
            (*sock).retransmits += 1;
            (*mgr).total_retransmits += 1;
        }
        tcp_send_segment(nic, ns, sock, fin_seq, (*sock).rcv_nxt, TCP_FIN | TCP_ACK, null, 0, tx_scratch);
        var ticks: u64 = 0;
        while ticks < 35 {
            var burst: u64 = 0;
            while burst < 256 {
                let pr = tcp_poll_one(mgr, nic, ns, sock, tx_scratch, rx_scratch);
                if pr < 0 || (*sock).state == TCP_ST_TIME_WAIT {
                    (*sock).state = TCP_ST_CLOSED;
                    (*sock).in_use = 0;
                    return TCP_ERR_OK;
                }
                asm("pause");
                burst += 1;
            }
            asm("hlt");
            ticks += 1;
        }
        attempt += 1;
    }
    (*sock).state = TCP_ST_CLOSED;
    (*sock).in_use = 0;
    return TCP_ERR_OK;
}

// ---------- OS 0.5: Real TCP Server (listen / accept / concurrent multi-client) & Socket API ----------

pub func tcp_live_listen(mgr: *mut LiveTcpManager, local_ip: u32, port: u16) -> i32 {
    if mgr == null || port == 0 { return -1; }
    let fd = tcp_socket_open(mgr, local_ip, 0x20001000);
    if fd < 0 { return -1; }
    unsafe {
        let s = &raw mut (*mgr).socks[fd as u64];
        (*s).local_port = port;
        (*s).state = TCP_ST_LISTEN;
    }
    return fd;
}

// Process one incoming Ethernet frame for a listening TCP server & all active child sockets.
// Supports up to 3 simultaneous ESTABLISHED client connections (slots 0..3 minus listener).
// Echoes received payload back as "AKSUM05-SRV:" + payload and handles graceful FIN teardown.
// Returns: 1 = new client accepted, 2 = client data echoed, 3 = client closed, 0 = idle.
pub unsafe func tcp_live_server_poll(
    mgr: *mut LiveTcpManager,
    nic: *mut E1000Nic,
    ns: *mut NetStack,
    listen_port: u16,
    iss_counter: *mut u32,
    tx_scratch: *mut u8,
    rx_scratch: *mut u8,
    out_accepted: *mut u64,
    out_echoed: *mut u64,
    out_closed: *mut u64
) -> i32 {
    let rxn = e1000_poll_rx(nic, rx_scratch, 1518);
    if rxn == 0 { return 0; }
    (*ns).rx_packets += 1;
    let r = rx_scratch as u64;
    let etype = tcp_rd16(r + 12);

    // Handle ARP request for our IP
    if etype == ETH_TYPE_ARP && rxn >= 42 && tcp_rd16(r + 20) == 1 {
        if tcp_rd32(r + 38) == (*ns).local_ip {
            let f = tx_scratch as u64;
            var k: u64 = 0;
            while k < 6 {
                volatile_write8((f + k) as *u8, volatile_read8((r + 6 + k) as *u8));
                volatile_write8((f + 6 + k) as *u8, (*nic).mac[k]);
                k += 1;
            }
            tcp_wr16(f + 12, ETH_TYPE_ARP);
            tcp_wr16(f + 14, 1); tcp_wr16(f + 16, 0x0800);
            volatile_write8((f + 18) as *u8, 6); volatile_write8((f + 19) as *u8, 4);
            tcp_wr16(f + 20, 2);
            k = 0;
            while k < 6 {
                volatile_write8((f + 22 + k) as *u8, (*nic).mac[k]);
                volatile_write8((f + 32 + k) as *u8, volatile_read8((r + 22 + k) as *u8));
                k += 1;
            }
            tcp_wr32(f + 28, (*ns).local_ip);
            tcp_wr32(f + 38, tcp_rd32(r + 28));
            e1000_send_frame(nic, tx_scratch as *u8, 42);
        }
        return 0;
    }

    if etype != ETH_TYPE_IPV4 { return 0; }
    var ihl: u64 = 0;
    var doff: u64 = 0;
    var plen: u64 = 0;
    if !tcp_validate_eth_frame(rx_scratch as *u8, rxn, &raw mut ihl, &raw mut doff, &raw mut plen) {
        (*mgr).total_bad_packets += 1;
        return 0;
    }

    let src_ip = tcp_rd32(r + 26);
    let dst_ip = tcp_rd32(r + 30);
    if dst_ip != (*ns).local_ip { return 0; }
    let t = r + 14 + ihl;
    let src_port = tcp_rd16(t + 0);
    let dst_port = tcp_rd16(t + 2);
    if dst_port != listen_port { return 0; }

    let rx_seq = tcp_rd32(t + 4);
    let rx_ack = tcp_rd32(t + 8);
    let flags = volatile_read8((t + 13) as *u8);

    // Search existing active child socket matching (src_ip, src_port)
    var i: u64 = 0;
    var match_idx: i64 = -1;
    while i < TCP_MAX_SOCKETS {
        let s = &raw mut (*mgr).socks[i];
        if (*s).in_use != 0 && (*s).state != TCP_ST_LISTEN &&
           (*s).remote_ip == src_ip && (*s).remote_port == src_port && (*s).local_port == listen_port {
            match_idx = i as i64;
            break;
        }
        i += 1;
    }

    // New incoming SYN on listening port
    if match_idx < 0 && (flags & TCP_SYN) != 0 && (flags & TCP_ACK) == 0 {
        var free_idx: i64 = -1;
        i = 0;
        while i < TCP_MAX_SOCKETS {
            if (*mgr).socks[i].in_use == 0 { free_idx = i as i64; break; }
            i += 1;
        }
        if free_idx < 0 { return 0; }
        let s = &raw mut (*mgr).socks[free_idx as u64];
        (*s).in_use = 1;
        (*s).state = TCP_ST_SYN_RCVD;
        (*s).local_ip = (*ns).local_ip;
        (*s).remote_ip = src_ip;
        (*s).local_port = listen_port;
        (*s).remote_port = src_port;
        (*s).irs = rx_seq;
        (*s).rcv_nxt = rx_seq + 1;
        *iss_counter += 0x10000;
        (*s).iss = *iss_counter;
        (*s).snd_una = (*s).iss;
        (*s).snd_nxt = (*s).iss + 1;
        (*s).rx_len = 0;
        (*s).rcv_wnd = TCP_RX_CAP as u16;
        (*s).snd_wnd = tcp_rd16(t + 14);
        var mk: u64 = 0;
        while mk < 6 {
            (*s).remote_mac[mk] = volatile_read8((r + 6 + mk) as *u8);
            mk += 1;
        }
        tcp_send_segment(nic, ns, s, (*s).iss, (*s).rcv_nxt, TCP_SYN | TCP_ACK, null, 0, tx_scratch);
        return 0;
    }

    if match_idx < 0 { return 0; }
    let s = &raw mut (*mgr).socks[match_idx as u64];
    (*s).rx_segs += 1;
    if (flags & TCP_RST) != 0 {
        // RFC 5961 / window check: ignore out-of-window blind RST injection
        if tcp_validate_rst_seq((*s).rcv_nxt, (*s).rcv_wnd, rx_seq) {
            (*s).state = TCP_ST_CLOSED;
            (*s).in_use = 0;
            return 3;
        }
        return 0;
    }

    if (*s).state == TCP_ST_SYN_RCVD {
        if (flags & TCP_ACK) != 0 && rx_ack == (*s).snd_nxt {
            (*s).snd_una = rx_ack;
            (*s).state = TCP_ST_ESTABLISHED;
            *out_accepted += 1;
            // Fall through if piggybacked payload arrived
            if plen == 0 && (flags & TCP_FIN) == 0 { return 1; }
        } else {
            return 0;
        }
    }

    if (flags & TCP_ACK) != 0 && rx_ack > (*s).snd_una && rx_ack <= (*s).snd_nxt {
        (*s).snd_una = rx_ack;
    }

    if plen > 0 && (*s).state == TCP_ST_ESTABLISHED {
        // Enforce strict in-order payload sequence number (reject replayed/spoofed segments)
        if !tcp_validate_payload_seq((*s).rcv_nxt, rx_seq) {
            tcp_send_segment(nic, ns, s, (*s).snd_nxt, (*s).rcv_nxt, TCP_ACK, null, 0, tx_scratch);
            return 0;
        }
        let pay_ptr = t + doff;
        var reply: [u8; 256] = [0; 256];
        let pfx = "AKSUM05-SRV:" as *u8;
        var rlen: u64 = 0;
        while rlen < 12 { reply[rlen] = volatile_read8((pfx as u64 + rlen) as *u8); rlen += 1; }
        var cp: u64 = 0;
        while cp < plen && rlen < 240 {
            reply[rlen] = volatile_read8((pay_ptr + cp) as *u8);
            rlen += 1;
            cp += 1;
        }
        (*s).rcv_nxt = rx_seq + (plen as u32);
        let eseq = (*s).snd_nxt;
        (*s).snd_nxt = eseq + (rlen as u32);
        tcp_send_segment(nic, ns, s, eseq, (*s).rcv_nxt, TCP_PSH | TCP_ACK, (&raw reply[0] as u64) as *u8, rlen as u16, tx_scratch);
        *out_echoed += 1;
        return 2;
    }

    if (flags & TCP_FIN) != 0 && tcp_validate_payload_seq((*s).rcv_nxt, rx_seq) {
        (*s).rcv_nxt = rx_seq + (plen as u32) + 1;
        let fseq = (*s).snd_nxt;
        (*s).snd_nxt = fseq + 1;
        tcp_send_segment(nic, ns, s, fseq, (*s).rcv_nxt, TCP_FIN | TCP_ACK, null, 0, tx_scratch);
        (*s).state = TCP_ST_CLOSED;
        (*s).in_use = 0;
        *out_closed += 1;
        return 3;
    }
    return 0;
}

pub func tcp_validate_rst_seq(rcv_nxt: u32, rcv_wnd: u16, rx_seq: u32) -> bool {
    let diff = rx_seq - rcv_nxt;
    return diff == 0 || diff < (rcv_wnd as u32);
}

pub func tcp_validate_payload_seq(rcv_nxt: u32, rx_seq: u32) -> bool {
    return rx_seq == rcv_nxt;
}

// POSIX-style Socket API wrappers
pub func sock_socket(mgr: *mut LiveTcpManager, local_ip: u32, iss: u32) -> i32 {
    return tcp_socket_open(mgr, local_ip, iss);
}
pub func sock_bind(mgr: *mut LiveTcpManager, fd: i32, port: u16) -> bool {
    if mgr == null || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS || port == 0 { return false; }
    unsafe { (*mgr).socks[fd as u64].local_port = port; }
    return true;
}
pub func sock_listen(mgr: *mut LiveTcpManager, fd: i32) -> bool {
    if mgr == null || fd < 0 || (fd as u64) >= TCP_MAX_SOCKETS { return false; }
    unsafe { (*mgr).socks[fd as u64].state = TCP_ST_LISTEN; }
    return true;
}
pub func sock_close(mgr: *mut LiveTcpManager, fd: i32) -> void {
    tcp_socket_close_handle(mgr, fd);
}
