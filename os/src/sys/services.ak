// WP12 — NEXUS System Services Manager, Dependency Graph, Restart Policy & svcctl

pub const SVC_MAX_SERVICES: u64    = 16;
pub const SVC_STOPPED: u32         = 0;
pub const SVC_STARTING: u32        = 1;
pub const SVC_RUNNING: u32         = 2;
pub const SVC_FAILED: u32          = 3;

pub const SVC_RESTART_NEVER: u32   = 0;
pub const SVC_RESTART_ON_FAIL: u32 = 1;
pub const SVC_RESTART_ALWAYS: u32  = 2;

@repr(C)
pub struct ServiceEntry {
    pub id: u32,
    pub active: u32,
    pub state: u32,
    pub dep_id: u32,
    pub restart_policy: u32,
    pub restart_count: u32,
    pub max_restarts: u32,
    pub pid: u32,
    pub name: [u8; 32],
}

@repr(C)
pub struct ServiceManager {
    pub services: [ServiceEntry; 16],
    pub count: u32,
    pub running_count: u32,
    pub syslog_count: u64,
}

func svc_copy_name(dst: *mut u8, src: *u8) -> void {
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

func svc_find_idx(sm: *ServiceManager, id: u32) -> i64 {
    unsafe {
        var i: u64 = 0;
        while i < SVC_MAX_SERVICES {
            if (*sm).services[i].active != 0 && (*sm).services[i].id == id {
                return i as i64;
            }
            i += 1;
        }
    }
    return -1;
}

func svc_recount_running(sm: *mut ServiceManager) -> void {
    unsafe {
        var r: u32 = 0;
        var i: u64 = 0;
        while i < SVC_MAX_SERVICES {
            if (*sm).services[i].active != 0 && (*sm).services[i].state == SVC_RUNNING {
                r += 1;
            }
            i += 1;
        }
        (*sm).running_count = r;
    }
}

pub func svc_init(sm: *mut ServiceManager) -> void {
    if sm == null { return; }
    unsafe {
        (*sm).count = 0;
        (*sm).running_count = 0;
        (*sm).syslog_count = 0;
        var i: u64 = 0;
        while i < SVC_MAX_SERVICES {
            (*sm).services[i].active = 0;
            (*sm).services[i].id = 0;
            (*sm).services[i].state = SVC_STOPPED;
            i += 1;
        }
    }
}

pub func svc_register(sm: *mut ServiceManager, id: u32, name: *u8, dep_id: u32, policy: u32, max_restarts: u32) -> i32 {
    if sm == null || id == 0 || name == null { return -1; }
    unsafe {
        if svc_find_idx(sm as *ServiceManager, id) >= 0 { return -2; }
        var i: u64 = 0;
        while i < SVC_MAX_SERVICES {
            if (*sm).services[i].active == 0 {
                (*sm).services[i].active = 1;
                (*sm).services[i].id = id;
                (*sm).services[i].state = SVC_STOPPED;
                (*sm).services[i].dep_id = dep_id;
                (*sm).services[i].restart_policy = policy;
                (*sm).services[i].restart_count = 0;
                (*sm).services[i].max_restarts = max_restarts;
                (*sm).services[i].pid = 100 + id;
                svc_copy_name(&raw mut (*sm).services[i].name[0], name);
                (*sm).count += 1;
                return id as i32;
            }
            i += 1;
        }
    }
    return -3;
}

pub func svc_start(sm: *mut ServiceManager, id: u32, depth: u32) -> bool {
    if sm == null || depth >= 16 { return false; }
    unsafe {
        let idx = svc_find_idx(sm as *ServiceManager, id);
        if idx < 0 { return false; }
        let u = idx as u64;
        if (*sm).services[u].state == SVC_RUNNING { return true; }
        let dep = (*sm).services[u].dep_id;
        if dep != 0 && dep != id {
            if !svc_start(sm, dep, depth + 1) { return false; }
        }
        (*sm).services[u].state = SVC_RUNNING;
        (*sm).syslog_count += 1;
        svc_recount_running(sm);
        return true;
    }
}

pub func svc_stop(sm: *mut ServiceManager, id: u32) -> bool {
    if sm == null { return false; }
    unsafe {
        let idx = svc_find_idx(sm as *ServiceManager, id);
        if idx < 0 { return false; }
        (*sm).services[idx as u64].state = SVC_STOPPED;
        (*sm).syslog_count += 1;
        svc_recount_running(sm);
        return true;
    }
}

pub func svc_report_crash(sm: *mut ServiceManager, id: u32) -> u32 {
    if sm == null { return SVC_FAILED; }
    unsafe {
        let idx = svc_find_idx(sm as *ServiceManager, id);
        if idx < 0 { return SVC_FAILED; }
        let u = idx as u64;
        (*sm).services[u].state = SVC_FAILED;
        (*sm).syslog_count += 1;
        let pol = (*sm).services[u].restart_policy;
        if pol != SVC_RESTART_NEVER && (*sm).services[u].restart_count < (*sm).services[u].max_restarts {
            (*sm).services[u].restart_count += 1;
            (*sm).services[u].state = SVC_RUNNING;
        }
        svc_recount_running(sm);
        return (*sm).services[u].state;
    }
}

pub func svc_register_defaults(sm: *mut ServiceManager) -> u32 {
    if sm == null { return 0; }
    svc_register(sm, 1, "syslogd" as *u8, 0, SVC_RESTART_ALWAYS, 5);
    svc_register(sm, 2, "timesyncd" as *u8, 1, SVC_RESTART_ON_FAIL, 3);
    svc_register(sm, 3, "devmgrd" as *u8, 1, SVC_RESTART_ALWAYS, 5);
    svc_register(sm, 4, "vfsd" as *u8, 3, SVC_RESTART_ALWAYS, 5);
    svc_register(sm, 5, "netd" as *u8, 3, SVC_RESTART_ON_FAIL, 3);
    svc_register(sm, 6, "sessiond" as *u8, 4, SVC_RESTART_ON_FAIL, 3);
    svc_start(sm, 2, 0);
    svc_start(sm, 5, 0);
    svc_start(sm, 6, 0);
    unsafe { return (*sm).running_count; }
}

pub func svc_ctl(sm: *mut ServiceManager, op: u64, svc_id: u64) -> i64 {
    if sm == null { return -1; }
    unsafe {
        if op == 0 { return (*sm).running_count as i64; }
        if op == 1 { return (*sm).count as i64; }
        if op == 2 {
            if svc_start(sm, svc_id as u32, 0) { return 0; }
            return -1;
        }
        if op == 3 {
            if svc_stop(sm, svc_id as u32) { return 0; }
            return -1;
        }
        if op == 4 { return svc_report_crash(sm, svc_id as u32) as i64; }
    }
    return -1;
}
