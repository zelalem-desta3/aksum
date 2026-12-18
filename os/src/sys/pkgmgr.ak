// WP11 — NEXUS Package Manager (.akpkg Manifest, Semver, Dependencies, Ed25519+SHA256 Verify, Rollback)
import "./security.ak";

pub const PKG_MAX_PKGS: u64 = 16;

@repr(C)
pub struct Semver {
    pub major: u32,
    pub minor: u32,
    pub patch: u32,
}

@repr(C)
pub struct PkgRecord {
    pub id: u32,
    pub installed: u32,
    pub rolled_back: u32,
    pub ver: Semver,
    pub prev_ver: Semver,
    pub dep_id: u32,
    pub dep_min_major: u32,
    pub verified: u32,
    pub name: [u8; 32],
    pub sha256: [u8; 32],
}

@repr(C)
pub struct PkgManager {
    pub pkgs: [PkgRecord; 16],
    pub count: u32,
    pub installed_count: u32,
    pub verified_count: u32,
}

pub func semver_compare(a: Semver, b: Semver) -> i32 {
    if a.major < b.major { return -1; }
    if a.major > b.major { return 1; }
    if a.minor < b.minor { return -1; }
    if a.minor > b.minor { return 1; }
    if a.patch < b.patch { return -1; }
    if a.patch > b.patch { return 1; }
    return 0;
}

func pkg_copy_name(dst: *mut u8, src: *u8) -> void {
    var i: u64 = 0;
    unsafe {
        while i < 31 {
            let c = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return; }
            i += 1;
        }
        volatile_write8((dst as u64 + 31) as *u8, 0);
    }
}

func pkg_find_idx(pm: *PkgManager, id: u32) -> i64 {
    unsafe {
        var i: u64 = 0;
        while i < PKG_MAX_PKGS {
            if (*pm).pkgs[i].installed != 0 && (*pm).pkgs[i].id == id {
                return i as i64;
            }
            i += 1;
        }
    }
    return -1;
}

func pkg_recount(pm: *mut PkgManager) -> void {
    unsafe {
        var ic: u32 = 0;
        var vc: u32 = 0;
        var i: u64 = 0;
        while i < PKG_MAX_PKGS {
            if (*pm).pkgs[i].installed != 0 {
                ic += 1;
                if (*pm).pkgs[i].verified != 0 { vc += 1; }
            }
            i += 1;
        }
        (*pm).installed_count = ic;
        (*pm).verified_count = vc;
    }
}

pub func pkg_init(pm: *mut PkgManager) -> void {
    if pm == null { return; }
    unsafe {
        (*pm).count = 0;
        (*pm).installed_count = 0;
        (*pm).verified_count = 0;
        var i: u64 = 0;
        while i < PKG_MAX_PKGS {
            (*pm).pkgs[i].installed = 0;
            (*pm).pkgs[i].id = 0;
            (*pm).pkgs[i].rolled_back = 0;
            (*pm).pkgs[i].verified = 0;
            i += 1;
        }
    }
}

// Install or upgrade signed .akpkg payload.
// Returns 0 on success, -1 invalid args, -2 missing/old dependency, -3 signature/SHA256 verification failed, -4 no slot or downgrade.
pub func pkg_install_signed(
    pm: *mut PkgManager,
    sec: *mut SecurityFramework,
    id: u32,
    name: *u8,
    maj: u32,
    min: u32,
    pat: u32,
    dep_id: u32,
    dep_min_maj: u32,
    payload: *u8,
    payload_len: u64,
    expected_sha256: *u8,
    signer_pk32: *u8
) -> i32 {
    if pm == null || sec == null || id == 0 || name == null || payload == null || expected_sha256 == null {
        return -1;
    }
    unsafe {
        // 1. Dependency resolution
        if dep_id != 0 {
            let didx = pkg_find_idx(pm as *PkgManager, dep_id);
            if didx < 0 { return -2; }
            if (*pm).pkgs[didx as u64].ver.major < dep_min_maj { return -2; }
        }
        // 2. Cryptographic integrity + Ed25519 curve verification
        if !sec_verify_signed_artifact(sec, payload, payload_len, expected_sha256, signer_pk32, null, null) {
            return -3;
        }
        let new_ver = Semver { major: maj, minor: min, patch: pat };
        let existing = pkg_find_idx(pm as *PkgManager, id);
        if existing >= 0 {
            let u = existing as u64;
            if semver_compare(new_ver, (*pm).pkgs[u].ver) <= 0 { return -4; }
            (*pm).pkgs[u].prev_ver = (*pm).pkgs[u].ver;
            (*pm).pkgs[u].ver = new_ver;
            (*pm).pkgs[u].dep_id = dep_id;
            (*pm).pkgs[u].dep_min_major = dep_min_maj;
            (*pm).pkgs[u].verified = 1;
            (*pm).pkgs[u].rolled_back = 0;
            var k: u64 = 0;
            while k < 32 {
                (*pm).pkgs[u].sha256[k] = volatile_read8((expected_sha256 as u64 + k) as *u8);
                k += 1;
            }
            pkg_recount(pm);
            return 0;
        }
        var slot: u64 = 0;
        while slot < PKG_MAX_PKGS {
            if (*pm).pkgs[slot].installed == 0 {
                (*pm).pkgs[slot].installed = 1;
                (*pm).pkgs[slot].id = id;
                (*pm).pkgs[slot].rolled_back = 0;
                (*pm).pkgs[slot].ver = new_ver;
                (*pm).pkgs[slot].prev_ver = Semver { major: 0, minor: 0, patch: 0 };
                (*pm).pkgs[slot].dep_id = dep_id;
                (*pm).pkgs[slot].dep_min_major = dep_min_maj;
                (*pm).pkgs[slot].verified = 1;
                pkg_copy_name(&raw mut (*pm).pkgs[slot].name[0], name);
                var k: u64 = 0;
                while k < 32 {
                    (*pm).pkgs[slot].sha256[k] = volatile_read8((expected_sha256 as u64 + k) as *u8);
                    k += 1;
                }
                (*pm).count += 1;
                pkg_recount(pm);
                return 0;
            }
            slot += 1;
        }
    }
    return -4;
}

pub func pkg_rollback(pm: *mut PkgManager, id: u32) -> bool {
    if pm == null { return false; }
    unsafe {
        let idx = pkg_find_idx(pm as *PkgManager, id);
        if idx < 0 { return false; }
        let u = idx as u64;
        if (*pm).pkgs[u].prev_ver.major == 0 && (*pm).pkgs[u].prev_ver.minor == 0 && (*pm).pkgs[u].prev_ver.patch == 0 {
            return false;
        }
        (*pm).pkgs[u].ver = (*pm).pkgs[u].prev_ver;
        (*pm).pkgs[u].prev_ver = Semver { major: 0, minor: 0, patch: 0 };
        (*pm).pkgs[u].rolled_back = 1;
        return true;
    }
}

pub func pkg_remove(pm: *mut PkgManager, id: u32) -> bool {
    if pm == null { return false; }
    unsafe {
        let idx = pkg_find_idx(pm as *PkgManager, id);
        if idx < 0 { return false; }
        // Refuse removal if another installed package depends on id
        var i: u64 = 0;
        while i < PKG_MAX_PKGS {
            if (*pm).pkgs[i].installed != 0 && (*pm).pkgs[i].id != id && (*pm).pkgs[i].dep_id == id {
                return false;
            }
            i += 1;
        }
        (*pm).pkgs[idx as u64].installed = 0;
        pkg_recount(pm);
        return true;
    }
}

pub func pkg_ctl(pm: *mut PkgManager, op: u64, arg: u64) -> i64 {
    if pm == null { return -1; }
    unsafe {
        if op == 0 { return (*pm).installed_count as i64; }
        if op == 1 { return (*pm).verified_count as i64; }
        if op == 2 {
            if pkg_rollback(pm, arg as u32) { return 0; }
            return -1;
        }
    }
    return -1;
}
