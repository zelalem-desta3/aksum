// WP4/WP2 Inter-Process Communication: Kernel Pipes, Named Message Channels, & Event Signals

pub const MAX_PIPES: u64    = 16;
pub const PIPE_CAP: u64     = 1024;
pub const MAX_CHANNELS: u64 = 8;

@repr(C)
pub struct KernelPipe {
    pub in_use: u32,
    pub read_open: u32,
    pub write_open: u32,
    pub head: u32,
    pub tail: u32,
    pub count: u32,
    pub buf: [u8; 1024],
}

@repr(C)
pub struct PipeTable {
    pub pipes: [KernelPipe; 16],
    pub active_count: u32,
    pub pad: u32,
}

@repr(C)
pub struct MsgChannel {
    pub in_use: u32,
    pub name_hash: u32,
    pub head: u32,
    pub tail: u32,
    pub tags: [u64; 8],
    pub payloads: [u64; 8],
}

@repr(C)
pub struct ChannelTable {
    pub chans: [MsgChannel; 8],
}

pub func pipe_table_init(pt: *mut PipeTable) -> void {
    if pt == null { return; }
    unsafe {
        (*pt).active_count = 0;
        var i: u64 = 0;
        while i < MAX_PIPES {
            (*pt).pipes[i].in_use = 0;
            (*pt).pipes[i].read_open = 0;
            (*pt).pipes[i].write_open = 0;
            (*pt).pipes[i].head = 0;
            (*pt).pipes[i].tail = 0;
            (*pt).pipes[i].count = 0;
            i += 1;
        }
    }
}

pub func pipe_create(pt: *mut PipeTable) -> i32 {
    if pt == null { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_PIPES {
            if (*pt).pipes[i].in_use == 0 {
                (*pt).pipes[i].in_use = 1;
                (*pt).pipes[i].read_open = 1;
                (*pt).pipes[i].write_open = 1;
                (*pt).pipes[i].head = 0;
                (*pt).pipes[i].tail = 0;
                (*pt).pipes[i].count = 0;
                (*pt).active_count += 1;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func pipe_write(pt: *mut PipeTable, pid: i32, src: *u8, len: u64) -> i64 {
    if pt == null || src == null || pid < 0 || (pid as u64) >= MAX_PIPES { return -1; }
    unsafe {
        let i = pid as u64;
        if (*pt).pipes[i].in_use == 0 || (*pt).pipes[i].write_open == 0 { return -1; }
        if (*pt).pipes[i].read_open == 0 { return -32; } // EPIPE
        var w: u64 = 0;
        while w < len && ((*pt).pipes[i].count as u64) < PIPE_CAP {
            (*pt).pipes[i].buf[(*pt).pipes[i].head as u64] = volatile_read8((src as u64 + w) as *u8);
            (*pt).pipes[i].head = ((*pt).pipes[i].head + 1) & 1023;
            (*pt).pipes[i].count += 1;
            w += 1;
        }
        return w as i64;
    }
}

pub func pipe_read(pt: *mut PipeTable, pid: i32, dst: *mut u8, max_len: u64) -> i64 {
    if pt == null || dst == null || pid < 0 || (pid as u64) >= MAX_PIPES { return -1; }
    unsafe {
        let i = pid as u64;
        if (*pt).pipes[i].in_use == 0 || (*pt).pipes[i].read_open == 0 { return -1; }
        var r: u64 = 0;
        while r < max_len && (*pt).pipes[i].count > 0 {
            volatile_write8((dst as u64 + r) as *u8, (*pt).pipes[i].buf[(*pt).pipes[i].tail as u64]);
            (*pt).pipes[i].tail = ((*pt).pipes[i].tail + 1) & 1023;
            (*pt).pipes[i].count -= 1;
            r += 1;
        }
        return r as i64;
    }
}

pub func pipe_close(pt: *mut PipeTable, pid: i32, close_read: bool, close_write: bool) -> bool {
    if pt == null || pid < 0 || (pid as u64) >= MAX_PIPES { return false; }
    unsafe {
        let i = pid as u64;
        if (*pt).pipes[i].in_use == 0 { return false; }
        if close_read { (*pt).pipes[i].read_open = 0; }
        if close_write { (*pt).pipes[i].write_open = 0; }
        if (*pt).pipes[i].read_open == 0 && (*pt).pipes[i].write_open == 0 {
            (*pt).pipes[i].in_use = 0;
            if (*pt).active_count > 0 { (*pt).active_count -= 1; }
        }
        return true;
    }
}

pub func chan_table_init(ct: *mut ChannelTable) -> void {
    if ct == null { return; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_CHANNELS {
            (*ct).chans[i].in_use = 0;
            (*ct).chans[i].head = 0;
            (*ct).chans[i].tail = 0;
            i += 1;
        }
    }
}

pub func chan_open(ct: *mut ChannelTable, name_hash: u32) -> i32 {
    if ct == null || name_hash == 0 { return -1; }
    unsafe {
        var i: u64 = 0;
        while i < MAX_CHANNELS {
            if (*ct).chans[i].in_use != 0 && (*ct).chans[i].name_hash == name_hash {
                return i as i32;
            }
            i += 1;
        }
        i = 0;
        while i < MAX_CHANNELS {
            if (*ct).chans[i].in_use == 0 {
                (*ct).chans[i].in_use = 1;
                (*ct).chans[i].name_hash = name_hash;
                (*ct).chans[i].head = 0;
                (*ct).chans[i].tail = 0;
                return i as i32;
            }
            i += 1;
        }
    }
    return -1;
}

pub func chan_send(ct: *mut ChannelTable, cid: i32, tag: u64, payload: u64) -> bool {
    if ct == null || cid < 0 || (cid as u64) >= MAX_CHANNELS { return false; }
    unsafe {
        let c = cid as u64;
        if (*ct).chans[c].in_use == 0 { return false; }
        let nxt = ((*ct).chans[c].head + 1) & 7;
        if nxt == (*ct).chans[c].tail { return false; }
        let idx = (*ct).chans[c].head as u64;
        (*ct).chans[c].tags[idx] = tag;
        (*ct).chans[c].payloads[idx] = payload;
        (*ct).chans[c].head = nxt;
        return true;
    }
}

pub func chan_recv(ct: *mut ChannelTable, cid: i32, out_tag: *mut u64, out_payload: *mut u64) -> bool {
    if ct == null || cid < 0 || (cid as u64) >= MAX_CHANNELS { return false; }
    unsafe {
        let c = cid as u64;
        if (*ct).chans[c].in_use == 0 || (*ct).chans[c].tail == (*ct).chans[c].head { return false; }
        let idx = (*ct).chans[c].tail as u64;
        if out_tag != null { *out_tag = (*ct).chans[c].tags[idx]; }
        if out_payload != null { *out_payload = (*ct).chans[c].payloads[idx]; }
        (*ct).chans[c].tail = ((*ct).chans[c].tail + 1) & 7;
        return true;
    }
}
