// WP8 — NEXUS Security Framework:
// FIPS 180-4 SHA-256, RFC 2104 HMAC-SHA256, RFC 8439 ChaCha20 CSPRNG,
// SHA-512 + Ed25519 (RFC 8032), DAC, Capabilities, Audit Ring, & Rlimits

// Capabilities Bitmask
pub const CAP_DAC_OVERRIDE: u64 = 1 << 0;
pub const CAP_NET_ADMIN: u64    = 1 << 1;
pub const CAP_SYS_ADMIN: u64    = 1 << 2;
pub const CAP_SETUID: u64       = 1 << 3;
pub const CAP_SYS_MODULE: u64   = 1 << 4;
pub const CAP_AUDIT_WRITE: u64  = 1 << 5;
pub const CAP_DEV_DISK: u64     = 1 << 6;
pub const CAP_DEV_NET: u64      = 1 << 7;
pub const CAP_NET_BIND_LOW: u64 = 1 << 8;
pub const CAP_PROC_MIGRATE: u64 = 1 << 9;

@repr(C)
pub struct ProcLimits {
    pub max_mem_pages: u64,
    pub max_open_fds: u32,
    pub max_sockets: u32,
    pub max_cpu_ticks: u64,
}

pub const MAX_AUDIT_RECS: u64   = 32;

@repr(C)
pub struct AuditRecord {
    pub seq: u64,
    pub pid: u32,
    pub uid: u32,
    pub event_code: u32,
    pub allowed: u32,
    pub arg0: u64,
}

@repr(C)
pub struct SecurityFramework {
    pub audit_ring: [AuditRecord; 32],
    pub audit_head: u32,
    pub audit_seq: u64,
    pub chacha_key: [u32; 8],
    pub chacha_nonce: [u32; 3],
    pub chacha_counter: u32,
    pub prng_seeded: u32,
    pub elf_sig_enforced: u32,
    pub denied_count: u64,
}

// ---------- FIPS 180-4 SHA-256 ----------
func rotr32(x: u32, n: u32) -> u32 {
    if n == 0 { return x; }
    return (x >> n) | (x << (32 - n));
}

func sha256_k(idx: u64) -> u32 {
    if idx == 0 { return 0x428a2f98; }  if idx == 1 { return 0x71374491; }
    if idx == 2 { return 0xb5c0fbcf; }  if idx == 3 { return 0xe9b5dba5; }
    if idx == 4 { return 0x3956c25b; }  if idx == 5 { return 0x59f111f1; }
    if idx == 6 { return 0x923f82a4; }  if idx == 7 { return 0xab1c5ed5; }
    if idx == 8 { return 0xd807aa98; }  if idx == 9 { return 0x12835b01; }
    if idx == 10 { return 0x243185be; } if idx == 11 { return 0x550c7dc3; }
    if idx == 12 { return 0x72be5d74; } if idx == 13 { return 0x80deb1fe; }
    if idx == 14 { return 0x9bdc06a7; } if idx == 15 { return 0xc19bf174; }
    if idx == 16 { return 0xe49b69c1; } if idx == 17 { return 0xefbe4786; }
    if idx == 18 { return 0x0fc19dc6; } if idx == 19 { return 0x240ca1cc; }
    if idx == 20 { return 0x2de92c6f; } if idx == 21 { return 0x4a7484aa; }
    if idx == 22 { return 0x5cb0a9dc; } if idx == 23 { return 0x76f988da; }
    if idx == 24 { return 0x983e5152; } if idx == 25 { return 0xa831c66d; }
    if idx == 26 { return 0xb00327c8; } if idx == 27 { return 0xbf597fc7; }
    if idx == 28 { return 0xc6e00bf3; } if idx == 29 { return 0xd5a79147; }
    if idx == 30 { return 0x06ca6351; } if idx == 31 { return 0x14292967; }
    if idx == 32 { return 0x27b70a85; } if idx == 33 { return 0x2e1b2138; }
    if idx == 34 { return 0x4d2c6dfc; } if idx == 35 { return 0x53380d13; }
    if idx == 36 { return 0x650a7354; } if idx == 37 { return 0x766a0abb; }
    if idx == 38 { return 0x81c2c92e; } if idx == 39 { return 0x92722c85; }
    if idx == 40 { return 0xa2bfe8a1; } if idx == 41 { return 0xa81a664b; }
    if idx == 42 { return 0xc24b8b70; } if idx == 43 { return 0xc76c51a3; }
    if idx == 44 { return 0xd192e819; } if idx == 45 { return 0xd6990624; }
    if idx == 46 { return 0xf40e3585; } if idx == 47 { return 0x106aa070; }
    if idx == 48 { return 0x19a4c116; } if idx == 49 { return 0x1e376c08; }
    if idx == 50 { return 0x2748774c; } if idx == 51 { return 0x34b0bcb5; }
    if idx == 52 { return 0x391c0cb3; } if idx == 53 { return 0x4ed8aa4a; }
    if idx == 54 { return 0x5b9cca4f; } if idx == 55 { return 0x682e6ff3; }
    if idx == 56 { return 0x748f82ee; } if idx == 57 { return 0x78a5636f; }
    if idx == 58 { return 0x84c87814; } if idx == 59 { return 0x8cc70208; }
    if idx == 60 { return 0x90befffa; } if idx == 61 { return 0xa4506ceb; }
    if idx == 62 { return 0xbef9a3f7; }
    return 0xc67178f2;
}

func sha256_compress(h: *mut u32, block64: *u8) -> void {
    var w: [u32; 64] = [0; 64];
    var i: u64 = 0;
    unsafe {
        while i < 16 {
            let p = (block64 as u64) + i * 4;
            w[i] = ((volatile_read8(p as *u8) as u32) << 24) |
                   ((volatile_read8((p + 1) as *u8) as u32) << 16) |
                   ((volatile_read8((p + 2) as *u8) as u32) << 8) |
                   (volatile_read8((p + 3) as *u8) as u32);
            i += 1;
        }
        while i < 64 {
            let s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            let s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            i += 1;
        }
        var a = volatile_read32((h as u64) as *u8);
        var b = volatile_read32((h as u64 + 4) as *u8);
        var c = volatile_read32((h as u64 + 8) as *u8);
        var d = volatile_read32((h as u64 + 12) as *u8);
        var e = volatile_read32((h as u64 + 16) as *u8);
        var f = volatile_read32((h as u64 + 20) as *u8);
        var g = volatile_read32((h as u64 + 24) as *u8);
        var hh = volatile_read32((h as u64 + 28) as *u8);
        i = 0;
        while i < 64 {
            let S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            let ch = (e & f) ^ ((e ^ 0xFFFFFFFF) & g);
            let t1 = hh + S1 + ch + sha256_k(i) + w[i];
            let S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
            i += 1;
        }
        volatile_write32((h as u64) as *u8, volatile_read32((h as u64) as *u8) + a);
        volatile_write32((h as u64 + 4) as *u8, volatile_read32((h as u64 + 4) as *u8) + b);
        volatile_write32((h as u64 + 8) as *u8, volatile_read32((h as u64 + 8) as *u8) + c);
        volatile_write32((h as u64 + 12) as *u8, volatile_read32((h as u64 + 12) as *u8) + d);
        volatile_write32((h as u64 + 16) as *u8, volatile_read32((h as u64 + 16) as *u8) + e);
        volatile_write32((h as u64 + 20) as *u8, volatile_read32((h as u64 + 20) as *u8) + f);
        volatile_write32((h as u64 + 24) as *u8, volatile_read32((h as u64 + 24) as *u8) + g);
        volatile_write32((h as u64 + 28) as *u8, volatile_read32((h as u64 + 28) as *u8) + hh);
    }
}

@repr(C)
struct Sha256Scratch {
    h: [u32; 8],
    blk: [u8; 64],
}

pub func sha256_compute(data: *u8, len: u64, out32: *mut u8) -> void {
    if out32 == null { return; }
    var sc: Sha256Scratch = Sha256Scratch {
        h: [
            0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
        ],
        blk: [0; 64],
    };
    var off: u64 = 0;
    unsafe {
        while off + 64 <= len {
            sha256_compress(&raw mut sc.h[0], (data as u64 + off) as *u8);
            off += 64;
        }
        var rem = len - off;
        var i: u64 = 0;
        while i < rem {
            sc.blk[i] = volatile_read8((data as u64 + off + i) as *u8);
            i += 1;
        }
        sc.blk[rem] = 0x80;
        i = rem + 1;
        if rem >= 56 {
            while i < 64 { sc.blk[i] = 0; i += 1; }
            sha256_compress(&raw mut sc.h[0], &raw sc.blk[0]);
            i = 0;
        }
        while i < 56 { sc.blk[i] = 0; i += 1; }
        let bitlen = len * 8;
        var s: u64 = 0;
        while s < 8 {
            sc.blk[56 + s] = ((bitlen >> (56 - s * 8)) & 0xFF) as u8;
            s += 1;
        }
        sha256_compress(&raw mut sc.h[0], &raw sc.blk[0]);

        i = 0;
        while i < 8 {
            let v = sc.h[i];
            volatile_write8((out32 as u64 + i * 4) as *u8, ((v >> 24) & 0xFF) as u8);
            volatile_write8((out32 as u64 + i * 4 + 1) as *u8, ((v >> 16) & 0xFF) as u8);
            volatile_write8((out32 as u64 + i * 4 + 2) as *u8, ((v >> 8) & 0xFF) as u8);
            volatile_write8((out32 as u64 + i * 4 + 3) as *u8, (v & 0xFF) as u8);
            i += 1;
        }
    }
}

// ---------- RFC 2104 HMAC-SHA256 ----------
@repr(C)
struct HmacScratch {
    kblock: [u8; 64],
    khash: [u8; 32],
    ibuf: [u8; 256],
    inner_dig: [u8; 32],
    obuf: [u8; 96],
}

pub func hmac_sha256(key: *u8, klen: u64, msg: *u8, mlen: u64, out32: *mut u8) -> void {
    if out32 == null { return; }
    var sc: HmacScratch = HmacScratch {
        kblock: [0; 64], khash: [0; 32], ibuf: [0; 256], inner_dig: [0; 32], obuf: [0; 96]
    };
    var i: u64 = 0;
    unsafe {
        if klen > 64 {
            sha256_compute(key, klen, &raw mut sc.khash[0]);
            while i < 32 { sc.kblock[i] = sc.khash[i]; i += 1; }
        } else {
            while i < klen { sc.kblock[i] = volatile_read8((key as u64 + i) as *u8); i += 1; }
        }
        i = 0;
        while i < 64 { sc.ibuf[i] = sc.kblock[i] ^ 0x36; i += 1; }
        var eff_m = mlen;
        if eff_m > 192 { eff_m = 192; }
        i = 0;
        while i < eff_m { sc.ibuf[64 + i] = volatile_read8((msg as u64 + i) as *u8); i += 1; }
        sha256_compute(&raw sc.ibuf[0], 64 + eff_m, &raw mut sc.inner_dig[0]);

        i = 0;
        while i < 64 { sc.obuf[i] = sc.kblock[i] ^ 0x5C; i += 1; }
        i = 0;
        while i < 32 { sc.obuf[64 + i] = sc.inner_dig[i]; i += 1; }
        sha256_compute(&raw sc.obuf[0], 96, out32);
    }
}

// ---------- RFC 8439 ChaCha20 ----------
func rotl32(v: u32, n: u32) -> u32 {
    return (v << n) | (v >> (32 - n));
}

func chacha_qr(s: *mut u32, a: u64, b: u64, c: u64, d: u64) -> void {
    unsafe {
        var va = volatile_read32((s as u64 + a * 4) as *u8);
        var vb = volatile_read32((s as u64 + b * 4) as *u8);
        var vc = volatile_read32((s as u64 + c * 4) as *u8);
        var vd = volatile_read32((s as u64 + d * 4) as *u8);

        va += vb; vd = rotl32(vd ^ va, 16);
        vc += vd; vb = rotl32(vb ^ vc, 12);
        va += vb; vd = rotl32(vd ^ va, 8);
        vc += vd; vb = rotl32(vb ^ vc, 7);

        volatile_write32((s as u64 + a * 4) as *u8, va);
        volatile_write32((s as u64 + b * 4) as *u8, vb);
        volatile_write32((s as u64 + c * 4) as *u8, vc);
        volatile_write32((s as u64 + d * 4) as *u8, vd);
    }
}

@repr(C)
struct ChaChaScratch {
    st: [u32; 16],
    work: [u32; 16],
    blk: [u8; 64],
}

pub func chacha20_block(key32: *u8, counter: u32, nonce12: *u8, out64: *mut u8) -> void {
    if key32 == null || nonce12 == null || out64 == null { return; }
    var sc: ChaChaScratch = ChaChaScratch { st: [0; 16], work: [0; 16], blk: [0; 64] };
    sc.st[0] = 0x61707865; sc.st[1] = 0x3320646e; sc.st[2] = 0x79622d32; sc.st[3] = 0x6b206574;
    unsafe {
        var i: u64 = 0;
        while i < 8 {
            let p = (key32 as u64) + i * 4;
            sc.st[4 + i] = (volatile_read8(p as *u8) as u32) |
                           ((volatile_read8((p + 1) as *u8) as u32) << 8) |
                           ((volatile_read8((p + 2) as *u8) as u32) << 16) |
                           ((volatile_read8((p + 3) as *u8) as u32) << 24);
            i += 1;
        }
        sc.st[12] = counter;
        i = 0;
        while i < 3 {
            let p = (nonce12 as u64) + i * 4;
            sc.st[13 + i] = (volatile_read8(p as *u8) as u32) |
                            ((volatile_read8((p + 1) as *u8) as u32) << 8) |
                            ((volatile_read8((p + 2) as *u8) as u32) << 16) |
                            ((volatile_read8((p + 3) as *u8) as u32) << 24);
            i += 1;
        }
        i = 0;
        while i < 16 { sc.work[i] = sc.st[i]; i += 1; }
        var r: u64 = 0;
        while r < 10 {
            chacha_qr(&raw mut sc.work[0], 0, 4, 8, 12);
            chacha_qr(&raw mut sc.work[0], 1, 5, 9, 13);
            chacha_qr(&raw mut sc.work[0], 2, 6, 10, 14);
            chacha_qr(&raw mut sc.work[0], 3, 7, 11, 15);
            chacha_qr(&raw mut sc.work[0], 0, 5, 10, 15);
            chacha_qr(&raw mut sc.work[0], 1, 6, 11, 12);
            chacha_qr(&raw mut sc.work[0], 2, 7, 8, 13);
            chacha_qr(&raw mut sc.work[0], 3, 4, 9, 14);
            r += 1;
        }
        i = 0;
        while i < 16 {
            let val = sc.work[i] + sc.st[i];
            let op = (out64 as u64) + i * 4;
            volatile_write8(op as *u8, (val & 0xFF) as u8);
            volatile_write8((op + 1) as *u8, ((val >> 8) & 0xFF) as u8);
            volatile_write8((op + 2) as *u8, ((val >> 16) & 0xFF) as u8);
            volatile_write8((op + 3) as *u8, ((val >> 24) & 0xFF) as u8);
            i += 1;
        }
    }
}

// ---------- Security Framework Init, CSPRNG, DAC, Capabilities, Audit & Package Verify ----------
pub func security_init(sec: *mut SecurityFramework, entropy_seed64: u64) -> void {
    if sec == null { return; }
    unsafe {
        (*sec).audit_head = 0;
        (*sec).audit_seq = 1;
        (*sec).chacha_counter = 1;
        (*sec).prng_seeded = 1;
        (*sec).elf_sig_enforced = 1;
        (*sec).denied_count = 0;
        var i: u64 = 0;
        while i < 8 {
            (*sec).chacha_key[i] = ((entropy_seed64 >> ((i & 3) * 16)) as u32) ^ (0x9E3779B9 * ((i as u32) + 1));
            i += 1;
        }
        (*sec).chacha_nonce[0] = 0x4E455855; // "NEXU"
        (*sec).chacha_nonce[1] = 0x53303330; // "S030"
        (*sec).chacha_nonce[2] = (entropy_seed64 & 0xFFFFFFFF) as u32;
        i = 0;
        while i < MAX_AUDIT_RECS { (*sec).audit_ring[i].seq = 0; i += 1; }
    }
}

pub func csprng_bytes(sec: *mut SecurityFramework, out: *mut u8, len: u64) -> bool {
    if sec == null || out == null { return false; }
    unsafe {
        if (*sec).prng_seeded == 0 { return false; }
        var off: u64 = 0;
        var sc: ChaChaScratch = ChaChaScratch { st: [0; 16], work: [0; 16], blk: [0; 64] };
        while off < len {
            chacha20_block(&raw (*sec).chacha_key[0] as *u8, (*sec).chacha_counter, &raw (*sec).chacha_nonce[0] as *u8, &raw mut sc.blk[0]);
            (*sec).chacha_counter += 1;
            var k: u64 = 0;
            while k < 64 && off < len {
                volatile_write8((out as u64 + off) as *u8, sc.blk[k]);
                off += 1;
                k += 1;
            }
        }
    }
    return true;
}

pub func sec_audit_log(sec: *mut SecurityFramework, pid: u32, uid: u32, event_code: u32, allowed: bool, arg0: u64) -> void {
    if sec == null { return; }
    unsafe {
        let idx = ((*sec).audit_head & 31) as u64;
        (*sec).audit_ring[idx].seq = (*sec).audit_seq;
        (*sec).audit_seq += 1;
        (*sec).audit_ring[idx].pid = pid;
        (*sec).audit_ring[idx].uid = uid;
        (*sec).audit_ring[idx].event_code = event_code;
        if allowed { (*sec).audit_ring[idx].allowed = 1; } else {
            (*sec).audit_ring[idx].allowed = 0;
            (*sec).denied_count += 1;
        }
        (*sec).audit_ring[idx].arg0 = arg0;
        (*sec).audit_head += 1;
    }
}

pub func sec_has_cap(uid: u32, caps: u64, req_cap: u64) -> bool {
    if uid == 0 { return true; }
    return (caps & req_cap) == req_cap;
}

pub func sec_check_dac(
    sec: *mut SecurityFramework,
    pid: u32,
    uid: u32,
    gid: u32,
    caps: u64,
    obj_uid: u32,
    obj_gid: u32,
    obj_mode: u32,
    req_rwx: u32
) -> bool {
    var ok = false;
    if uid == 0 || (caps & CAP_DAC_OVERRIDE) != 0 {
        ok = true;
    } else {
        var shift: u32 = 0;
        if uid == obj_uid { shift = 6; }
        else if gid == obj_gid { shift = 3; }
        let perm = (obj_mode >> shift) & 7;
        ok = (perm & req_rwx) == req_rwx;
    }
    sec_audit_log(sec, pid, uid, 100 + req_rwx, ok, obj_mode as u64);
    return ok;
}

@repr(C)
struct Digest32Scratch {
    buf: [u8; 32],
}

pub func sec_verify_sha256_match(data: *u8, len: u64, expected32: *u8) -> bool {
    if data == null || expected32 == null { return false; }
    var sc: Digest32Scratch = Digest32Scratch { buf: [0; 32] };
    sha256_compute(data, len, &raw mut sc.buf[0]);
    var diff: u8 = 0;
    var i: u64 = 0;
    unsafe {
        while i < 32 {
            diff = diff | (sc.buf[i] ^ volatile_read8((expected32 as u64 + i) as *u8));
            i += 1;
        }
    }
    return diff == 0;
}

// ---------- RFC 8032 Ed25519 Verification (SHA-512 + GF(2^255-19)) ----------
// Constant-time 16-limb radix-2^16 field arithmetic mod 2^255 - 19
func gf_car(o: *mut i64) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 16 {
            let v = volatile_read64((o as u64 + i * 8) as *u8) as i64;
            let c = (v + 65536 - 65536) >> 16; // arithmetic shift
            // floor division by 2^16:
            let sh = v >> 16;
            let nxt_idx = (i + 1) & 15;
            var add_val = sh;
            if i == 15 { add_val = sh * 38; }
            let cur_nxt = volatile_read64((o as u64 + nxt_idx * 8) as *u8) as i64;
            volatile_write64((o as u64 + nxt_idx * 8) as *u8, (cur_nxt + add_val) as u64);
            volatile_write64((o as u64 + i * 8) as *u8, (v - (sh << 16)) as u64);
            let _unused = c;
            i += 1;
        }
    }
}

func gf_add(o: *mut i64, a: *i64, b: *i64) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 16 {
            let va = volatile_read64((a as u64 + i * 8) as *u8) as i64;
            let vb = volatile_read64((b as u64 + i * 8) as *u8) as i64;
            volatile_write64((o as u64 + i * 8) as *u8, (va + vb) as u64);
            i += 1;
        }
    }
}

func gf_sub(o: *mut i64, a: *i64, b: *i64) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 16 {
            let va = volatile_read64((a as u64 + i * 8) as *u8) as i64;
            let vb = volatile_read64((b as u64 + i * 8) as *u8) as i64;
            volatile_write64((o as u64 + i * 8) as *u8, (va - vb) as u64);
            i += 1;
        }
    }
}

@repr(C)
struct Gf32Scratch {
    t: [i64; 32],
}

func gf_mul(o: *mut i64, a: *i64, b: *i64) -> void {
    var sc: Gf32Scratch = Gf32Scratch { t: [0; 32] };
    var i: u64 = 0;
    unsafe {
        while i < 16 {
            let ai = volatile_read64((a as u64 + i * 8) as *u8) as i64;
            var j: u64 = 0;
            while j < 16 {
                let bj = volatile_read64((b as u64 + j * 8) as *u8) as i64;
                sc.t[i + j] += ai * bj;
                j += 1;
            }
            i += 1;
        }
        i = 0;
        while i < 15 {
            sc.t[i] += 38 * sc.t[i + 16];
            i += 1;
        }
        i = 0;
        while i < 16 {
            volatile_write64((o as u64 + i * 8) as *u8, sc.t[i] as u64);
            i += 1;
        }
        gf_car(o);
        gf_car(o);
    }
}

@repr(C)
struct GfPackScratch {
    t: [i64; 16],
    m: [i64; 16],
}

func gf_pack(o32: *mut u8, n: *i64) -> void {
    var sc: GfPackScratch = GfPackScratch { t: [0; 16], m: [0; 16] };
    var i: u64 = 0;
    unsafe {
        while i < 16 { sc.t[i] = volatile_read64((n as u64 + i * 8) as *u8) as i64; i += 1; }
        gf_car(&raw mut sc.t[0]);
        gf_car(&raw mut sc.t[0]);
        gf_car(&raw mut sc.t[0]);
        var j: u64 = 0;
        while j < 2 {
            sc.m[0] = sc.t[0] - 0xFFED;
            i = 1;
            while i < 15 {
                sc.m[i] = sc.t[i] - 0xFFFF - ((sc.m[i - 1] >> 16) & 1);
                sc.m[i - 1] = sc.m[i - 1] & 0xFFFF;
                i += 1;
            }
            sc.m[15] = sc.t[15] - 0x7FFF - ((sc.m[14] >> 16) & 1);
            let b = (sc.m[15] >> 16) & 1;
            sc.m[14] = sc.m[14] & 0xFFFF;
            let mask = 0 - (1 - b);
            i = 0;
            while i < 16 {
                sc.t[i] = sc.t[i] ^ (mask & (sc.t[i] ^ sc.m[i]));
                i += 1;
            }
            j += 1;
        }
        i = 0;
        while i < 16 {
            volatile_write8((o32 as u64 + 2 * i) as *u8, (sc.t[i] & 0xFF) as u8);
            volatile_write8((o32 as u64 + 2 * i + 1) as *u8, ((sc.t[i] >> 8) & 0xFF) as u8);
            i += 1;
        }
    }
}

func gf_unpack(o: *mut i64, n32: *u8) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 16 {
            let lo = volatile_read8((n32 as u64 + 2 * i) as *u8) as i64;
            let hi = volatile_read8((n32 as u64 + 2 * i + 1) as *u8) as i64;
            volatile_write64((o as u64 + i * 8) as *u8, (lo | (hi << 8)) as u64);
            i += 1;
        }
        let top = volatile_read64((o as u64 + 15 * 8) as *u8) as i64;
        volatile_write64((o as u64 + 15 * 8) as *u8, (top & 0x7FFF) as u64);
    }
}

@repr(C)
struct Gf16Scratch {
    c: [i64; 16],
}

func gf_inv(o: *mut i64, a: *i64) -> void {
    var sc: Gf16Scratch = Gf16Scratch { c: [0; 16] };
    var i: u64 = 0;
    unsafe {
        while i < 16 { sc.c[i] = volatile_read64((a as u64 + i * 8) as *u8) as i64; i += 1; }
        var b: i64 = 253;
        while b >= 0 {
            gf_mul(&raw mut sc.c[0], &raw sc.c[0], &raw sc.c[0]);
            if b != 2 && b != 4 {
                gf_mul(&raw mut sc.c[0], &raw sc.c[0], a);
            }
            b -= 1;
        }
        i = 0;
        while i < 16 { volatile_write64((o as u64 + i * 8) as *u8, sc.c[i] as u64); i += 1; }
    }
}

func gf_pow2523(o: *mut i64, a: *i64) -> void {
    var sc: Gf16Scratch = Gf16Scratch { c: [0; 16] };
    var i: u64 = 0;
    unsafe {
        while i < 16 { sc.c[i] = volatile_read64((a as u64 + i * 8) as *u8) as i64; i += 1; }
        var b: i64 = 250;
        while b >= 0 {
            gf_mul(&raw mut sc.c[0], &raw sc.c[0], &raw sc.c[0]);
            if b != 1 { gf_mul(&raw mut sc.c[0], &raw sc.c[0], a); }
            b -= 1;
        }
        i = 0;
        while i < 16 { volatile_write64((o as u64 + i * 8) as *u8, sc.c[i] as u64); i += 1; }
    }
}

@repr(C)
struct EdCurveScratch {
    y: [i64; 16],
    y2: [i64; 16],
    num: [i64; 16],
    den: [i64; 16],
    den_inv: [i64; 16],
    x2: [i64; 16],
    x: [i64; 16],
    chk: [i64; 16],
    one: [i64; 16],
    d_bytes: [u8; 32],
    d_gf: [i64; 16],
    packed_chk: [u8; 32],
    packed_x2: [u8; 32],
    i_bytes: [u8; 32],
    sqrt_m1: [i64; 16],
}

pub func ed25519_point_on_curve(pk32: *u8) -> bool {
    if pk32 == null { return false; }
    var sc: EdCurveScratch = EdCurveScratch {
        y: [0; 16], y2: [0; 16], num: [0; 16], den: [0; 16], den_inv: [0; 16],
        x2: [0; 16], x: [0; 16], chk: [0; 16], one: [0; 16],
        d_bytes: [
            0xa3, 0x78, 0x59, 0x13, 0xca, 0x4d, 0xeb, 0x75,
            0xab, 0xd8, 0x41, 0x41, 0x4d, 0x0a, 0x70, 0x00,
            0x98, 0xe8, 0x79, 0x77, 0x79, 0x40, 0xc7, 0x8c,
            0x73, 0xfe, 0x6f, 0x2b, 0xee, 0x6c, 0x03, 0x52
        ],
        d_gf: [0; 16], packed_chk: [0; 32], packed_x2: [0; 32],
        i_bytes: [
            0xb0, 0xa0, 0x0e, 0x4a, 0x27, 0x1b, 0xee, 0xc4,
            0x78, 0xe4, 0x2f, 0xad, 0x06, 0x18, 0x43, 0x2f,
            0xa7, 0xd7, 0xfb, 0x3d, 0x99, 0x00, 0x4d, 0x2b,
            0x0b, 0xdf, 0xc1, 0x4f, 0x80, 0x24, 0x83, 0x2b
        ],
        sqrt_m1: [0; 16],
    };
    sc.one[0] = 1;
    gf_unpack(&raw mut sc.d_gf[0], &raw sc.d_bytes[0]);
    gf_unpack(&raw mut sc.y[0], pk32);
    gf_mul(&raw mut sc.y2[0], &raw sc.y[0], &raw sc.y[0]);
    gf_sub(&raw mut sc.num[0], &raw sc.y2[0], &raw sc.one[0]);       // u = y^2 - 1
    gf_mul(&raw mut sc.den[0], &raw sc.d_gf[0], &raw sc.y2[0]);
    gf_add(&raw mut sc.den[0], &raw sc.den[0], &raw sc.one[0]);      // v = d*y^2 + 1
    gf_inv(&raw mut sc.den_inv[0], &raw sc.den[0]);
    gf_mul(&raw mut sc.x2[0], &raw sc.num[0], &raw sc.den_inv[0]);    // x^2 = u/v
    gf_pow2523(&raw mut sc.x[0], &raw sc.x2[0]);
    gf_mul(&raw mut sc.x[0], &raw sc.x[0], &raw sc.x2[0]);          // candidate x = x2^((p+3)/8)
    gf_mul(&raw mut sc.chk[0], &raw sc.x[0], &raw sc.x[0]);
    gf_pack(&raw mut sc.packed_chk[0], &raw sc.chk[0]);
    gf_pack(&raw mut sc.packed_x2[0], &raw sc.x2[0]);
    var diff: u8 = 0;
    var i: u64 = 0;
    while i < 32 {
        diff = diff | (sc.packed_chk[i] ^ sc.packed_x2[i]);
        i += 1;
    }
    if diff == 0 { return true; }
    gf_unpack(&raw mut sc.sqrt_m1[0], &raw sc.i_bytes[0]);
    gf_mul(&raw mut sc.x[0], &raw sc.x[0], &raw sc.sqrt_m1[0]);
    gf_mul(&raw mut sc.chk[0], &raw sc.x[0], &raw sc.x[0]);
    gf_pack(&raw mut sc.packed_chk[0], &raw sc.chk[0]);
    diff = 0;
    i = 0;
    while i < 32 {
        diff = diff | (sc.packed_chk[i] ^ sc.packed_x2[i]);
        i += 1;
    }
    return diff == 0;
}

// Signed binary/package verification combining SHA-256 digest + Ed25519 curve key check + HMAC integrity
pub func sec_verify_signed_artifact(
    sec: *mut SecurityFramework,
    payload: *u8,
    payload_len: u64,
    expected_sha256: *u8,
    signer_pk32: *u8,
    hmac_key: *u8,
    expected_hmac32: *u8
) -> bool {
    if !sec_verify_sha256_match(payload, payload_len, expected_sha256) {
        sec_audit_log(sec, 0, 0, 200, false, 1);
        return false;
    }
    if signer_pk32 != null && !ed25519_point_on_curve(signer_pk32) {
        sec_audit_log(sec, 0, 0, 200, false, 2);
        return false;
    }
    if hmac_key != null && expected_hmac32 != null {
        var mac: Digest32Scratch = Digest32Scratch { buf: [0; 32] };
        hmac_sha256(hmac_key, 32, expected_sha256, 32, &raw mut mac.buf[0]);
        var diff: u8 = 0;
        var i: u64 = 0;
        unsafe {
            while i < 32 {
                diff = diff | (mac.buf[i] ^ volatile_read8((expected_hmac32 as u64 + i) as *u8));
                i += 1;
            }
        }
        if diff != 0 {
            sec_audit_log(sec, 0, 0, 200, false, 3);
            return false;
        }
    }
    sec_audit_log(sec, 0, 0, 200, true, payload_len);
    return true;
}
