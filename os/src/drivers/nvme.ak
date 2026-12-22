// Real NVMe 1.x PCIe Controller Driver for x86-64 Bare-Metal & QEMU nvme
// PCI class 0x01 / subclass 0x08 / prog_if 0x02
// Implements: BAR0 MMIO, controller reset (CC.EN), Admin SQ/CQ (ASQ/ACQ/AQA),
// IDENTIFY Controller & Namespace, Create I/O CQ/SQ (QID=1), real READ (0x02) & WRITE (0x01),
// phase-bit completion polling, doorbell updates, and status/error handling.

import "./pci.ak";

pub const NVME_REG_CAP: u64  = 0x00;
pub const NVME_REG_VS: u64   = 0x08;
pub const NVME_REG_CC: u64   = 0x14;
pub const NVME_REG_CSTS: u64 = 0x1C;
pub const NVME_REG_AQA: u64  = 0x24;
pub const NVME_REG_ASQ: u64  = 0x28;
pub const NVME_REG_ACQ: u64  = 0x30;

pub const NVME_ERR_OK: i32      = 0;
pub const NVME_ERR_NODEV: i32   = -19;
pub const NVME_ERR_IO: i32      = -5;
pub const NVME_ERR_TIMEOUT: i32 = -110;
pub const NVME_ERR_BOUNDS: i32  = -22;

pub const NVME_STAGE_OK: u32              = 0;
pub const NVME_STAGE_NODEV_OR_BAR: u32    = 1;
pub const NVME_STAGE_ENABLE_TIMEOUT: u32  = 2;
pub const NVME_STAGE_ID_CTRL: u32         = 3;
pub const NVME_STAGE_ID_NS: u32           = 4;
pub const NVME_STAGE_ZERO_NS: u32         = 5;
pub const NVME_STAGE_IOCQ: u32            = 6;
pub const NVME_STAGE_IOSQ: u32            = 7;
pub const NVME_STAGE_DMA_UNALIGNED: u32   = 8;
pub const NVME_STAGE_DISABLE_TIMEOUT: u32 = 9;
pub const NVME_STAGE_FATAL: u32           = 10;
pub const NVME_STAGE_MPS_UNSUPPORTED: u32 = 11;
pub const NVME_STAGE_CID_MISMATCH: u32    = 12;

pub func nvme_validate_dma_pa(pa: u64) -> bool {
    return pa != 0 && (pa & 0xFFF) == 0;
}

pub func nvme_decode_bar0_phys(bar0: u32, bar1: u32) -> u64 {
    return pci_decode_bar64(bar0, bar1);
}

pub func nvme_find_controller_pci(pci_devs: *PciDevice, pci_cnt: u64, out_idx: *mut u64) -> bool {
    if pci_devs == null { return false; }
    var i: u64 = 0;
    unsafe {
        while i < pci_cnt {
            let pd = ((pci_devs as u64) + i * 20) as *PciDevice;
            if (*pd).class_code == 0x01 && (*pd).subclass == 0x08 && (*pd).prog_if == 0x02 {
                if out_idx != null { *out_idx = i; }
                return true;
            }
            i += 1;
        }
    }
    return false;
}

pub func nvme_stage_name(stage: u32) -> *u8 {
    if stage == NVME_STAGE_OK { return "OK" as *u8; }
    if stage == NVME_STAGE_NODEV_OR_BAR { return "NODEV_OR_BAD_BAR" as *u8; }
    if stage == NVME_STAGE_ENABLE_TIMEOUT { return "ENABLE_TIMEOUT" as *u8; }
    if stage == NVME_STAGE_ID_CTRL { return "IDENTIFY_CTRL_FAIL" as *u8; }
    if stage == NVME_STAGE_ID_NS { return "IDENTIFY_NS_FAIL" as *u8; }
    if stage == NVME_STAGE_ZERO_NS { return "ZERO_NAMESPACE_SIZE" as *u8; }
    if stage == NVME_STAGE_IOCQ { return "CREATE_IOCQ_FAIL" as *u8; }
    if stage == NVME_STAGE_IOSQ { return "CREATE_IOSQ_FAIL" as *u8; }
    if stage == NVME_STAGE_DMA_UNALIGNED { return "DMA_UNALIGNED" as *u8; }
    if stage == NVME_STAGE_DISABLE_TIMEOUT { return "DISABLE_TIMEOUT" as *u8; }
    if stage == NVME_STAGE_FATAL { return "CONTROLLER_FATAL_CFS" as *u8; }
    if stage == NVME_STAGE_MPS_UNSUPPORTED { return "MPS_4K_UNSUPPORTED" as *u8; }
    if stage == NVME_STAGE_CID_MISMATCH { return "CQE_CID_MISMATCH" as *u8; }
    return "UNKNOWN_STAGE" as *u8;
}

@repr(C)
pub struct NvmeController {
    pub present: u32,
    pub version: u32,
    pub db_stride: u32,
    pub q_depth: u32,
    pub mmio_base: u64,
    pub asq_va: u64, pub asq_pa: u64,
    pub acq_va: u64, pub acq_pa: u64,
    pub iosq_va: u64, pub iosq_pa: u64,
    pub iocq_va: u64, pub iocq_pa: u64,
    pub data_va: u64, pub data_pa: u64,
    pub asq_tail: u32,
    pub acq_head: u32,
    pub acq_phase: u32,
    pub iosq_tail: u32,
    pub iocq_head: u32,
    pub iocq_phase: u32,
    pub cid: u16,
    pub pad0: u16,
    pub pad1: u32,
    pub total_sectors: u64,
    pub sector_size: u32,
    pub pad2: u32,
    pub read_ops: u64,
    pub write_ops: u64,
    pub err_count: u64,
    pub model: [u8; 41],
    pub pad3: [u8; 7],
}

unsafe func nvme_rd32(base: u64, off: u64) -> u32 {
    return volatile_read32((base + off) as *u8);
}

unsafe func nvme_wr32(base: u64, off: u64, v: u32) -> void {
    volatile_write32((base + off) as *u8, v);
}

unsafe func nvme_wr64(base: u64, off: u64, v: u64) -> void {
    volatile_write32((base + off) as *u8, (v & 0xFFFFFFFF) as u32);
    volatile_write32((base + off + 4) as *u8, ((v >> 32) & 0xFFFFFFFF) as u32);
}

unsafe func nvme_sq_doorbell(ctrl: *NvmeController, qid: u32, tail: u32) -> void {
    let off = 0x1000 + ((qid as u64) * 2) * ((*ctrl).db_stride as u64);
    nvme_wr32((*ctrl).mmio_base, off, tail);
}

unsafe func nvme_cq_doorbell(ctrl: *NvmeController, qid: u32, head: u32) -> void {
    let off = 0x1000 + ((qid as u64) * 2 + 1) * ((*ctrl).db_stride as u64);
    nvme_wr32((*ctrl).mmio_base, off, head);
}

unsafe func nvme_submit_and_poll(
    ctrl: *mut NvmeController,
    is_admin: bool,
    opcode: u8,
    nsid: u32,
    prp1: u64,
    cdw10: u32,
    cdw11: u32,
    cdw12: u32
) -> i32 {
    var sq_va: u64 = (*ctrl).iosq_va;
    var cq_va: u64 = (*ctrl).iocq_va;
    var qid: u32 = 1;
    var sq_tail: u32 = (*ctrl).iosq_tail;
    var cq_head: u32 = (*ctrl).iocq_head;
    var cq_phase: u32 = (*ctrl).iocq_phase;
    if is_admin {
        sq_va = (*ctrl).asq_va;
        cq_va = (*ctrl).acq_va;
        qid = 0;
        sq_tail = (*ctrl).asq_tail;
        cq_head = (*ctrl).acq_head;
        cq_phase = (*ctrl).acq_phase;
    }

    let cmd_ptr = sq_va + (sq_tail as u64) * 64;
    var i: u64 = 0;
    while i < 64 { volatile_write8((cmd_ptr + i) as *u8, 0); i += 1; }

    (*ctrl).cid += 1;
    let cid = (*ctrl).cid;
    volatile_write8((cmd_ptr + 0) as *u8, opcode);
    volatile_write16((cmd_ptr + 2) as *u8, cid);
    volatile_write32((cmd_ptr + 4) as *u8, nsid);
    nvme_wr64(cmd_ptr, 24, prp1);
    volatile_write32((cmd_ptr + 40) as *u8, cdw10);
    volatile_write32((cmd_ptr + 44) as *u8, cdw11);
    volatile_write32((cmd_ptr + 48) as *u8, cdw12);

    sq_tail = (sq_tail + 1) % (*ctrl).q_depth;
    if is_admin { (*ctrl).asq_tail = sq_tail; } else { (*ctrl).iosq_tail = sq_tail; }
    mfence();
    nvme_sq_doorbell(ctrl as *NvmeController, qid, sq_tail);

    let cqe = cq_va + (cq_head as u64) * 16;
    var spins: u64 = 0;
    while spins < 800000 {
        let status_word = volatile_read16((cqe + 14) as *u8) as u32;
        if (status_word & 1) == (cq_phase & 1) {
            let cqe_cid = volatile_read16((cqe + 12) as *u8);
            let sc_sct = (status_word >> 1) & 0x7FFF;
            cq_head += 1;
            if cq_head >= (*ctrl).q_depth {
                cq_head = 0;
                cq_phase = cq_phase ^ 1;
            }
            if is_admin {
                (*ctrl).acq_head = cq_head;
                (*ctrl).acq_phase = cq_phase;
            } else {
                (*ctrl).iocq_head = cq_head;
                (*ctrl).iocq_phase = cq_phase;
            }
            nvme_cq_doorbell(ctrl as *NvmeController, qid, cq_head);
            if cqe_cid != cid {
                (*ctrl).pad1 = NVME_STAGE_CID_MISMATCH;
                (*ctrl).pad2 = (cqe_cid as u32) | ((cid as u32) << 16);
                (*ctrl).err_count += 1;
                return NVME_ERR_IO;
            }
            if sc_sct != 0 {
                (*ctrl).pad2 = sc_sct;
                (*ctrl).err_count += 1;
                return NVME_ERR_IO;
            }
            return NVME_ERR_OK;
        }
        asm("pause");
        spins += 1;
    }
    (*ctrl).err_count += 1;
    return NVME_ERR_TIMEOUT;
}

pub unsafe func nvme_reset_controller(ctrl: *mut NvmeController, max_spins: u64) -> bool {
    if ctrl == null || (*ctrl).mmio_base == 0 { return false; }
    let mmio = (*ctrl).mmio_base;
    nvme_wr32(mmio, NVME_REG_CC, 0);
    var spins: u64 = 0;
    while (nvme_rd32(mmio, NVME_REG_CSTS) & 1) != 0 && spins < max_spins {
        asm("pause");
        spins += 1;
    }
    if (nvme_rd32(mmio, NVME_REG_CSTS) & 1) != 0 {
        (*ctrl).pad1 = NVME_STAGE_DISABLE_TIMEOUT;
        return false;
    }
    (*ctrl).present = 0;
    (*ctrl).asq_tail = 0; (*ctrl).acq_head = 0; (*ctrl).acq_phase = 1;
    (*ctrl).iosq_tail = 0; (*ctrl).iocq_head = 0; (*ctrl).iocq_phase = 1;
    return true;
}

pub unsafe func nvme_init(
    ctrl: *mut NvmeController,
    pci_devs: *PciDevice,
    pci_cnt: u64,
    hhdm_off: u64,
    asq_va: u64, asq_pa: u64,
    acq_va: u64, acq_pa: u64,
    iosq_va: u64, iosq_pa: u64,
    iocq_va: u64, iocq_pa: u64,
    data_va: u64, data_pa: u64
) -> bool {
    if ctrl == null || pci_devs == null { return false; }
    (*ctrl).present = 0;
    (*ctrl).total_sectors = 0;
    (*ctrl).sector_size = 512;
    (*ctrl).read_ops = 0;
    (*ctrl).write_ops = 0;
    (*ctrl).err_count = 0;
    (*ctrl).cid = 0;
    (*ctrl).asq_tail = 0; (*ctrl).acq_head = 0; (*ctrl).acq_phase = 1;
    (*ctrl).iosq_tail = 0; (*ctrl).iocq_head = 0; (*ctrl).iocq_phase = 1;
    (*ctrl).q_depth = 16;
    (*ctrl).pad1 = 0;
    (*ctrl).pad2 = 0;
    (*ctrl).model[0] = 0;

    if !nvme_validate_dma_pa(asq_pa) || !nvme_validate_dma_pa(acq_pa) ||
       !nvme_validate_dma_pa(iosq_pa) || !nvme_validate_dma_pa(iocq_pa) ||
       !nvme_validate_dma_pa(data_pa) || asq_va == 0 || acq_va == 0 ||
       iosq_va == 0 || iocq_va == 0 || data_va == 0 {
        (*ctrl).pad1 = NVME_STAGE_DMA_UNALIGNED;
        return false;
    }

    var found_idx: u64 = 0;
    if !nvme_find_controller_pci(pci_devs, pci_cnt, &raw mut found_idx) {
        (*ctrl).pad1 = NVME_STAGE_NODEV_OR_BAR;
        return false;
    }
    let pd = ((pci_devs as u64) + found_idx * 20) as *PciDevice;
    let bus = (*pd).bus;
    let dev = (*pd).dev;
    let fn_num = (*pd).fn_num;
    let bar_phys = nvme_decode_bar0_phys((*pd).bar0, (*pd).bar1);
    if bar_phys == 0 {
        (*ctrl).pad1 = NVME_STAGE_NODEV_OR_BAR;
        (*ctrl).pad2 = (*pd).bar0;
        return false;
    }

    // Enable PCI Memory Space + Bus Master (and discover MSI/MSI-X/PCIe cap offsets if present)
    pci_enable_mem_bus_master(bus, dev, fn_num);
    let mmio = hhdm_off + bar_phys;
    (*ctrl).mmio_base = mmio;
    (*ctrl).asq_va = asq_va; (*ctrl).asq_pa = asq_pa;
    (*ctrl).acq_va = acq_va; (*ctrl).acq_pa = acq_pa;
    (*ctrl).iosq_va = iosq_va; (*ctrl).iosq_pa = iosq_pa;
    (*ctrl).iocq_va = iocq_va; (*ctrl).iocq_pa = iocq_pa;
    (*ctrl).data_va = data_va; (*ctrl).data_pa = data_pa;

    // Zero all queue pages
    var z: u64 = 0;
    while z < 4096 {
        volatile_write8((asq_va + z) as *u8, 0);
        volatile_write8((acq_va + z) as *u8, 0);
        volatile_write8((iosq_va + z) as *u8, 0);
        volatile_write8((iocq_va + z) as *u8, 0);
        z += 1;
    }

    let cap_lo = nvme_rd32(mmio, NVME_REG_CAP);
    let cap_hi = nvme_rd32(mmio, NVME_REG_CAP + 4);
    if cap_lo == 0xFFFFFFFF && cap_hi == 0xFFFFFFFF {
        (*ctrl).pad1 = NVME_STAGE_NODEV_OR_BAR;
        (*ctrl).pad2 = 0xFFFFFFFF;
        return false;
    }
    let mpsmin = (cap_hi >> 16) & 0xF;
    if mpsmin > 0 {
        // Controller minimum page size exceeds 4 KiB
        (*ctrl).pad1 = NVME_STAGE_MPS_UNSUPPORTED;
        (*ctrl).pad2 = mpsmin;
        return false;
    }
    let mqes = (cap_lo & 0xFFFF) + 1;
    if (*ctrl).q_depth > mqes {
        (*ctrl).q_depth = mqes;
    }
    if (*ctrl).q_depth < 2 {
        (*ctrl).pad1 = NVME_STAGE_FATAL;
        (*ctrl).pad2 = mqes;
        return false;
    }
    let cap_to = (cap_lo >> 24) & 0xFF;
    var wait_spins: u64 = 500000;
    if cap_to > 1 {
        wait_spins = (cap_to as u64) * 400000;
        if wait_spins > 16000000 { wait_spins = 16000000; }
    }
    let dstrd = cap_hi & 0xF;
    (*ctrl).db_stride = (4 as u32) << dstrd;
    (*ctrl).version = nvme_rd32(mmio, NVME_REG_VS);

    // Disable controller before configuring Admin queues and require RDY == 0
    if !nvme_reset_controller(ctrl, wait_spins) {
        return false;
    }

    let qd_m1 = (*ctrl).q_depth - 1;
    nvme_wr32(mmio, NVME_REG_AQA, (qd_m1 << 16) | qd_m1);
    nvme_wr64(mmio, NVME_REG_ASQ, asq_pa);
    nvme_wr64(mmio, NVME_REG_ACQ, acq_pa);

    // Enable controller: EN=1, MPS=0 (4KiB), IOSQES=6 (64B), IOCQES=4 (16B)
    let cc: u32 = 1 | (6 << 16) | (4 << 20);
    nvme_wr32(mmio, NVME_REG_CC, cc);
    var spins: u64 = 0;
    while spins < wait_spins {
        let csts = nvme_rd32(mmio, NVME_REG_CSTS);
        if (csts & 0x02) != 0 {
            // CSTS.CFS = Controller Fatal Status
            (*ctrl).pad1 = NVME_STAGE_FATAL;
            (*ctrl).pad2 = csts;
            return false;
        }
        if (csts & 1) != 0 { break; }
        asm("pause");
        spins += 1;
    }
    if (nvme_rd32(mmio, NVME_REG_CSTS) & 1) == 0 {
        (*ctrl).pad1 = NVME_STAGE_ENABLE_TIMEOUT;
        (*ctrl).pad2 = nvme_rd32(mmio, NVME_REG_CSTS);
        return false;
    }

    // Admin IDENTIFY Controller (opcode 0x06, CNS=1)
    if nvme_submit_and_poll(ctrl, true, 0x06, 0, data_pa, 1, 0, 0) != NVME_ERR_OK {
        if (*ctrl).pad1 == 0 { (*ctrl).pad1 = NVME_STAGE_ID_CTRL; }
        return false;
    }
    var m: u64 = 0;
    while m < 40 {
        (*ctrl).model[m] = volatile_read8((data_va + 24 + m) as *u8);
        m += 1;
    }
    (*ctrl).model[40] = 0;
    var end_i: i64 = 39;
    while end_i >= 0 && (*ctrl).model[end_i as u64] == 32 {
        (*ctrl).model[end_i as u64] = 0;
        end_i -= 1;
    }

    // Admin IDENTIFY Namespace 1 (opcode 0x06, NSID=1, CNS=0)
    if nvme_submit_and_poll(ctrl, true, 0x06, 1, data_pa, 0, 0, 0) != NVME_ERR_OK {
        (*ctrl).pad1 = 4;
        return false;
    }
    let nsze_lo = volatile_read32((data_va + 0) as *u8) as u64;
    let nsze_hi = volatile_read32((data_va + 4) as *u8) as u64;
    (*ctrl).total_sectors = nsze_lo | (nsze_hi << 32);
    if (*ctrl).total_sectors == 0 { (*ctrl).pad1 = 5; return false; }

    // Create I/O Completion Queue (opcode 0x05, QID=1, size=qd_m1, PC=1)
    if nvme_submit_and_poll(ctrl, true, 0x05, 0, iocq_pa, (qd_m1 << 16) | 1, 1, 0) != NVME_ERR_OK {
        (*ctrl).pad1 = 6;
        return false;
    }
    // Create I/O Submission Queue (opcode 0x01, QID=1, size=qd_m1, PC=1, CQID=1)
    if nvme_submit_and_poll(ctrl, true, 0x01, 0, iosq_pa, (qd_m1 << 16) | 1, (1 << 16) | 1, 0) != NVME_ERR_OK {
        (*ctrl).pad1 = 7;
        return false;
    }

    (*ctrl).present = 1;
    return true;
}

pub unsafe func nvme_read_sector(ctrl: *mut NvmeController, lba: u64, dst512: *mut u8) -> i32 {
    if ctrl == null || (*ctrl).present == 0 || dst512 == null { return NVME_ERR_NODEV; }
    if lba >= (*ctrl).total_sectors { return NVME_ERR_BOUNDS; }
    let rc = nvme_submit_and_poll(
        ctrl, false, 0x02, 1, (*ctrl).data_pa,
        (lba & 0xFFFFFFFF) as u32,
        ((lba >> 32) & 0xFFFFFFFF) as u32,
        0 // NLB = 0 means 1 block
    );
    if rc != NVME_ERR_OK { return rc; }
    var i: u64 = 0;
    while i < 512 {
        volatile_write8(((dst512 as u64) + i) as *u8, volatile_read8(((*ctrl).data_va + i) as *u8));
        i += 1;
    }
    (*ctrl).read_ops += 1;
    return NVME_ERR_OK;
}

pub unsafe func nvme_write_sector(ctrl: *mut NvmeController, lba: u64, src512: *u8) -> i32 {
    if ctrl == null || (*ctrl).present == 0 || src512 == null { return NVME_ERR_NODEV; }
    if lba >= (*ctrl).total_sectors { return NVME_ERR_BOUNDS; }
    var i: u64 = 0;
    while i < 512 {
        volatile_write8(((*ctrl).data_va + i) as *u8, volatile_read8(((src512 as u64) + i) as *u8));
        i += 1;
    }
    let rc = nvme_submit_and_poll(
        ctrl, false, 0x01, 1, (*ctrl).data_pa,
        (lba & 0xFFFFFFFF) as u32,
        ((lba >> 32) & 0xFFFFFFFF) as u32,
        0 // NLB = 0 means 1 block
    );
    if rc != NVME_ERR_OK { return rc; }
    (*ctrl).write_ops += 1;
    return NVME_ERR_OK;
}
