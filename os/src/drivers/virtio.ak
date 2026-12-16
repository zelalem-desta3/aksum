// VirtIO Split-Virtqueue Driver Core (virtio-blk & virtio-net descriptor rings)

pub const VIRTIO_STATUS_ACK: u32       = 1;
pub const VIRTIO_STATUS_DRIVER: u32    = 2;
pub const VIRTIO_STATUS_DRIVER_OK: u32 = 4;
pub const VIRTIO_STATUS_FEAT_OK: u32   = 8;

pub const VIRTQ_DESC_F_NEXT: u16  = 1;
pub const VIRTQ_DESC_F_WRITE: u16 = 2;

pub const VIRTIO_BLK_T_IN: u32  = 0;
pub const VIRTIO_BLK_T_OUT: u32 = 1;

@packed
pub struct VirtqDesc {
    pub addr: u64,
    pub len: u32,
    pub flags: u16,
    pub next: u16,
}

@packed
pub struct VirtqUsedElem {
    pub id: u32,
    pub len: u32,
}

@repr(C)
pub struct VirtioBlkReqHdr {
    pub req_type: u32,
    pub reserved: u32,
    pub sector: u64,
}

@repr(C)
pub struct VirtioNetHdr {
    pub flags: u8,
    pub gso_type: u8,
    pub hdr_len: u16,
    pub gso_size: u16,
    pub csum_start: u16,
    pub csum_offset: u16,
    pub num_buffers: u16,
}

@repr(C)
pub struct VirtQueue {
    pub size: u16,
    pub last_used_idx: u16,
    pub avail_idx: u16,
    pub desc_addr: u64,   // array of size VirtqDesc (16B each)
    pub avail_addr: u64,  // flags(2), idx(2), ring[size](2 each)
    pub used_addr: u64,   // flags(2), idx(2), ring[size](8 each)
}

pub func virtq_init(
    vq: *mut VirtQueue,
    qsz: u16,
    desc_addr: u64,
    avail_addr: u64,
    used_addr: u64
) -> bool {
    if vq == null || qsz == 0 || desc_addr == 0 || avail_addr == 0 || used_addr == 0 {
        return false;
    }
    unsafe {
        (*vq).size = qsz;
        (*vq).last_used_idx = 0;
        (*vq).avail_idx = 0;
        (*vq).desc_addr = desc_addr;
        (*vq).avail_addr = avail_addr;
        (*vq).used_addr = used_addr;

        volatile_write16(avail_addr as *u8, 0);
        volatile_write16((avail_addr + 2) as *u8, 0);
        volatile_write16(used_addr as *u8, 0);
        volatile_write16((used_addr + 2) as *u8, 0);
    }
    return true;
}

pub func virtq_set_desc(
    vq: *VirtQueue,
    idx: u16,
    buf_addr: u64,
    len: u32,
    flags: u16,
    next: u16
) -> bool {
    if vq == null { return false; }
    unsafe {
        if idx >= (*vq).size { return false; }
        let d = ((*vq).desc_addr + (idx as u64) * 16) as *mut VirtqDesc;
        (*d).addr = buf_addr;
        (*d).len = len;
        (*d).flags = flags;
        (*d).next = next;
    }
    return true;
}

pub func virtq_submit(vq: *mut VirtQueue, head_idx: u16) -> bool {
    if vq == null { return false; }
    unsafe {
        if head_idx >= (*vq).size { return false; }
        let slot = (*vq).avail_idx % (*vq).size;
        let ring_addr = (*vq).avail_addr + 4 + (slot as u64) * 2;
        volatile_write16(ring_addr as *u8, head_idx);
        mfence();
        (*vq).avail_idx += 1;
        volatile_write16(((*vq).avail_addr + 2) as *u8, (*vq).avail_idx);
        mfence();
    }
    return true;
}

pub func virtq_poll_used(vq: *mut VirtQueue, out_elem: *mut VirtqUsedElem) -> bool {
    if vq == null || out_elem == null { return false; }
    unsafe {
        let dev_idx = volatile_read16(((*vq).used_addr + 2) as *u8);
        if (*vq).last_used_idx == dev_idx { return false; }
        let slot = (*vq).last_used_idx % (*vq).size;
        let elem = ((*vq).used_addr + 4 + (slot as u64) * 8) as *VirtqUsedElem;
        (*out_elem).id = (*elem).id;
        (*out_elem).len = (*elem).len;
        (*vq).last_used_idx += 1;
    }
    return true;
}
