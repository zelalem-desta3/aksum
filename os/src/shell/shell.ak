// Interactive AKSUM OS Kernel Shell
// Supports quoting, output redirection ('>' / '>>'), and built-in commands:
// help, version, uname, clear, ls, cd, pwd, mkdir, touch, cat, write, cp, mv, rm,
// chmod, ps, mem, uptime, audit, echo, reboot, shutdown.

import "../drivers/serial.ak";
import "../drivers/fb.ak";
import "../mm/pmm.ak";
import "../sched/sched.ak";
import "../fs/vfs.ak";
import "../security/sec.ak";

pub const SHELL_LINE_CAP: u64 = 256;
pub const SHELL_MAX_ARGS: u64 = 16;

pub const SHELL_ACT_NONE: u32     = 0;
pub const SHELL_ACT_REBOOT: u32   = 1;
pub const SHELL_ACT_SHUTDOWN: u32 = 2;
pub const SHELL_ACT_CLEAR: u32    = 3;

@repr(C)
pub struct ShellState {
    pub vfs: *mut VfsState,      // 0
    pub pmm: *mut PmmState,      // 8
    pub sched: *mut Scheduler,   // 16
    pub sec: *mut SecurityState, // 24
    pub fb: *mut Framebuffer,    // 32
    pub cmd_count: u64,          // 40
    pub last_status: i32,        // 48
    pub pending_action: u32,     // 52
    pub line_len: u64,           // 56
    pub line_buf: [u8; 256],     // 64..320
    pub out_len: u64,            // 320..328
    pub out_buf: [u8; 1024],     // 328..1352
    pub hw_console: u8,          // 1352
    pub pad: [u8; 7],            // 1353..1360
}

@repr(C) struct ShNumBuf { pub b: [u8; 32] }
@repr(C) struct ShWorkBuf { pub b: [u8; 256] }
@repr(C) struct ShCatBuf { pub b: [u8; 512] }
@repr(C) struct ShPathBuf { pub b: [u8; 128] }
@repr(C) struct ShArgvBuf { pub ptrs: [u64; 16] }

func sh_line_ptr(sh: *mut ShellState) -> *mut u8 { return ((sh as u64) + 64) as *mut u8; }
func sh_out_ptr(sh: *mut ShellState) -> *mut u8  { return ((sh as u64) + 328) as *mut u8; }

pub func shell_init(
    sh: *mut ShellState,
    vfs: *mut VfsState,
    pmm: *mut PmmState,
    sched: *mut Scheduler,
    sec: *mut SecurityState,
    fb: *mut Framebuffer,
    hw_console: bool
) -> void {
    if sh == null { return; }
    unsafe {
        (*sh).vfs = vfs;
        (*sh).pmm = pmm;
        (*sh).sched = sched;
        (*sh).sec = sec;
        (*sh).fb = fb;
        (*sh).cmd_count = 0;
        (*sh).last_status = 0;
        (*sh).pending_action = SHELL_ACT_NONE;
        (*sh).line_len = 0;
        (*sh).out_len = 0;
        if hw_console { (*sh).hw_console = 1; } else { (*sh).hw_console = 0; }
        volatile_write8(sh_line_ptr(sh) as *u8, 0);
        volatile_write8(sh_out_ptr(sh) as *u8, 0);
    }
}

func sh_emit_byte(sh: *mut ShellState, ch: u8) -> void {
    unsafe {
        if (*sh).out_len + 1 < 1024 {
            let idx = (*sh).out_len;
            let op = sh_out_ptr(sh);
            volatile_write8(((op as u64) + idx) as *u8, ch);
            (*sh).out_len += 1;
            volatile_write8(((op as u64) + idx + 1) as *u8, 0);
        }
    }
}

func sh_emit_cstr(sh: *mut ShellState, p: *u8) -> void {
    if p == null { return; }
    var i: u64 = 0;
    unsafe {
        while true {
            let ch = volatile_read8((p as u64 + i) as *u8);
            if ch == 0 { break; }
            sh_emit_byte(sh, ch);
            i += 1;
        }
    }
}

func sh_emit_str(sh: *mut ShellState, s: str) -> void {
    sh_emit_cstr(sh, s as *u8);
}

func sh_emit_u64(sh: *mut ShellState, v: u64) -> void {
    unsafe {
        var tmp: ShNumBuf = ShNumBuf { b: [0; 32] };
        let tp = (&raw mut tmp) as *mut u8;
        fmt_u64_dec(v, tp, 32);
        sh_emit_cstr(sh, tp as *u8);
    }
}

func sh_flush_consoles(sh: *mut ShellState) -> void {
    unsafe {
        if (*sh).hw_console == 0 { return; }
        let outp = sh_out_ptr(sh) as *u8;
        var i: u64 = 0;
        while i < (*sh).out_len {
            let ch = volatile_read8(((outp as u64) + i) as *u8);
            if ch == 10 { serial_putc(COM1_PORT, 13); }
            serial_putc(COM1_PORT, ch);
            i += 1;
        }
        if (*sh).fb != null {
            var off: u64 = 0;
            while true {
                var adv: u64 = 0;
                let cp = utf8_next_cp((outp as u64 + off) as *u8, &raw mut adv);
                if cp == 0 || adv == 0 { break; }
                off += adv;
                fb_console_putc_cp((*sh).fb, cp);
            }
        }
    }
}

func sh_cstr_eq(a: *u8, lit: str) -> bool {
    let b = lit as *u8;
    var i: u64 = 0;
    unsafe {
        while true {
            let ca = volatile_read8((a as u64 + i) as *u8);
            let cb = volatile_read8((b as u64 + i) as *u8);
            if ca != cb { return false; }
            if ca == 0 { return true; }
            i += 1;
        }
    }
}

func sh_cstr_len(a: *u8) -> u64 {
    var i: u64 = 0;
    unsafe {
        while volatile_read8((a as u64 + i) as *u8) != 0 { i += 1; }
    }
    return i;
}

func sh_tokenize(buf: *mut u8, argv: *mut u64, max_args: u64) -> u64 {
    var argc: u64 = 0;
    var i: u64 = 0;
    unsafe {
        while argc < max_args {
            while volatile_read8((buf as u64 + i) as *u8) == 32 || volatile_read8((buf as u64 + i) as *u8) == 9 {
                i += 1;
            }
            let ch = volatile_read8((buf as u64 + i) as *u8);
            if ch == 0 { break; }

            var quote: u8 = 0;
            if ch == 34 || ch == 39 {
                quote = ch;
                i += 1;
            }
            let start = (buf as u64) + i;
            volatile_write64(((argv as u64) + argc * 8) as *u8, start);
            argc += 1;

            while true {
                let c = volatile_read8((buf as u64 + i) as *u8);
                if c == 0 { break; }
                if quote != 0 {
                    if c == quote {
                        volatile_write8((buf as u64 + i) as *u8, 0);
                        i += 1;
                        break;
                    }
                } else {
                    if c == 32 || c == 9 {
                        volatile_write8((buf as u64 + i) as *u8, 0);
                        i += 1;
                        break;
                    }
                }
                i += 1;
            }
        }
    }
    return argc;
}

func sh_cmd_ls(sh: *mut ShellState, target: *u8) -> i32 {
    unsafe {
        let v = (*sh).vfs;
        if v == null { return 1; }
        var dir_ino = (*v).cwd_ino as i32;
        if target != null {
            dir_ino = vfs_resolve_ino(v as *VfsState, target);
            if dir_ino < 0 {
                sh_emit_str(sh, "ls: not found\n");
                return 1;
            }
        }
        if (*v).nodes[dir_ino as u64].kind != VFS_TYPE_DIR {
            let nm = ((v as u64) + (dir_ino as u64) * 1080 + 24) as *u8;
            sh_emit_cstr(sh, nm);
            sh_emit_str(sh, "\n");
            return 0;
        }
        var found: u64 = 0;
        var i: u64 = 1;
        while i < VFS_MAX_NODES {
            if (*v).nodes[i].in_use != 0 && (*v).nodes[i].parent_ino == (dir_ino as u32) {
                let nm = ((v as u64) + i * 1080 + 24) as *u8;
                sh_emit_cstr(sh, nm);
                if (*v).nodes[i].kind == VFS_TYPE_DIR {
                    sh_emit_str(sh, "/");
                }
                sh_emit_str(sh, "  ");
                found += 1;
            }
            i += 1;
        }
        if found == 0 { sh_emit_str(sh, "(empty)"); }
        sh_emit_str(sh, "\n");
        return 0;
    }
}

func sh_cmd_cat(sh: *mut ShellState, path: *u8) -> i32 {
    unsafe {
        if path == null || (*sh).vfs == null {
            sh_emit_str(sh, "usage: cat <file>\n");
            return 1;
        }
        let fd = vfs_open_cstr((*sh).vfs, path, VFS_O_RDONLY);
        if fd < 0 {
            sh_emit_str(sh, "cat: cannot open\n");
            return 1;
        }
        var buf: ShCatBuf = ShCatBuf { b: [0; 512] };
        let bp = (&raw mut buf) as *mut u8;
        while true {
            let n = vfs_read((*sh).vfs, fd, bp, 511);
            if n <= 0 { break; }
            volatile_write8(((bp as u64) + (n as u64)) as *u8, 0);
            sh_emit_cstr(sh, bp as *u8);
        }
        vfs_close((*sh).vfs, fd);
        sh_emit_str(sh, "\n");
        return 0;
    }
}

func sh_cmd_ps(sh: *mut ShellState) -> i32 {
    unsafe {
        let s = (*sh).sched;
        if s == null { return 1; }
        sh_emit_str(sh, "TID  STATE    PRIO  TICKS  NAME\n");
        var i: u64 = 0;
        while i < MAX_TASKS {
            let st = (*s).tasks[i].state;
            if st != TASK_UNUSED {
                sh_emit_u64(sh, (*s).tasks[i].tid);
                sh_emit_str(sh, "    ");
                if st == TASK_READY { sh_emit_str(sh, "READY   "); }
                else if st == TASK_RUNNING { sh_emit_str(sh, "RUN     "); }
                else if st == TASK_BLOCKED { sh_emit_str(sh, "BLOCKED "); }
                else { sh_emit_str(sh, "DEAD    "); }
                sh_emit_str(sh, " ");
                sh_emit_u64(sh, (*s).tasks[i].priority);
                sh_emit_str(sh, "     ");
                sh_emit_u64(sh, (*s).tasks[i].total_ticks);
                sh_emit_str(sh, "      ");
                let nm = ((s as u64) + i * 120 + 112) as *u8;
                sh_emit_cstr(sh, nm);
                sh_emit_str(sh, "\n");
            }
            i += 1;
        }
        return 0;
    }
}

pub func shell_exec_line(sh: *mut ShellState, line_cstr: *u8) -> i32 {
    if sh == null || line_cstr == null { return 1; }
    unsafe {
        (*sh).out_len = 0;
        volatile_write8(sh_out_ptr(sh) as *u8, 0);
        (*sh).pending_action = SHELL_ACT_NONE;

        var work: ShWorkBuf = ShWorkBuf { b: [0; 256] };
        let wp = (&raw mut work) as *mut u8;
        var wi: u64 = 0;
        while wi + 1 < 256 {
            let ch = volatile_read8((line_cstr as u64 + wi) as *u8);
            volatile_write8(((wp as u64) + wi) as *u8, ch);
            if ch == 0 { break; }
            wi += 1;
        }
        volatile_write8(((wp as u64) + wi) as *u8, 0);

        var argv: ShArgvBuf = ShArgvBuf { ptrs: [0; 16] };
        let ap = (&raw mut argv) as *mut u64;
        var argc = sh_tokenize(wp, ap, SHELL_MAX_ARGS);
        if argc == 0 { return 0; }

        var redir_path: *u8 = null;
        var redir_append = false;
        if argc >= 3 {
            let r_tok = volatile_read64(((ap as u64) + (argc - 2) * 8) as *u8) as *u8;
            if sh_cstr_eq(r_tok, ">") {
                redir_path = volatile_read64(((ap as u64) + (argc - 1) * 8) as *u8) as *u8;
                argc -= 2;
            } else if sh_cstr_eq(r_tok, ">>") {
                redir_path = volatile_read64(((ap as u64) + (argc - 1) * 8) as *u8) as *u8;
                redir_append = true;
                argc -= 2;
            }
        }

        (*sh).cmd_count += 1;
        let cmd = volatile_read64(ap as *u8) as *u8;
        var status: i32 = 0;

        if sh_cstr_eq(cmd, "help") {
            sh_emit_str(sh, "AKSUM OS Shell: help version uname clear ls cd pwd mkdir touch cat write cp mv rm ps mem uptime audit echo reboot shutdown\n");
        } else if sh_cstr_eq(cmd, "version") {
            sh_emit_str(sh, "AKSUM OS 0.1.0 (Native Ge'ez Systems Kernel x86_64)\n");
        } else if sh_cstr_eq(cmd, "uname") {
            sh_emit_str(sh, "AKSUM OS 0.1.0 x86_64 UEFI/Limine\n");
        } else if sh_cstr_eq(cmd, "clear") {
            (*sh).pending_action = SHELL_ACT_CLEAR;
            if (*sh).fb != null && (*sh).hw_console != 0 {
                fb_clear((*sh).fb as *Framebuffer, (*(*sh).fb).bg_color);
                (*(*sh).fb).cursor_col = 0;
                (*(*sh).fb).cursor_row = 0;
            }
        } else if sh_cstr_eq(cmd, "pwd") {
            if (*sh).vfs != null {
                var pbuf: ShPathBuf = ShPathBuf { b: [0; 128] };
                let pp = (&raw mut pbuf) as *mut u8;
                vfs_getcwd((*sh).vfs as *VfsState, pp, 128);
                sh_emit_cstr(sh, pp as *u8);
                sh_emit_str(sh, "\n");
            }
        } else if sh_cstr_eq(cmd, "cd") {
            var dst = "/" as *u8;
            if argc >= 2 { dst = volatile_read64(((ap as u64) + 8) as *u8) as *u8; }
            if (*sh).vfs == null || !vfs_chdir_cstr((*sh).vfs, dst) {
                sh_emit_str(sh, "cd: invalid directory\n");
                status = 1;
            }
        } else if sh_cstr_eq(cmd, "ls") {
            var tgt: *u8 = null;
            if argc >= 2 { tgt = volatile_read64(((ap as u64) + 8) as *u8) as *u8; }
            status = sh_cmd_ls(sh, tgt);
        } else if sh_cstr_eq(cmd, "mkdir") {
            if argc < 2 || (*sh).vfs == null || vfs_mkdir_cstr((*sh).vfs, volatile_read64(((ap as u64) + 8) as *u8) as *u8) < 0 {
                sh_emit_str(sh, "mkdir: failed\n");
                status = 1;
            }
        } else if sh_cstr_eq(cmd, "touch") {
            if argc < 2 || (*sh).vfs == null {
                sh_emit_str(sh, "usage: touch <file>\n");
                status = 1;
            } else {
                let fd = vfs_open_cstr((*sh).vfs, volatile_read64(((ap as u64) + 8) as *u8) as *u8, VFS_O_CREAT | VFS_O_RDWR);
                if fd < 0 {
                    sh_emit_str(sh, "touch: failed\n");
                    status = 1;
                } else {
                    vfs_close((*sh).vfs, fd);
                }
            }
        } else if sh_cstr_eq(cmd, "cat") {
            var p: *u8 = null;
            if argc >= 2 { p = volatile_read64(((ap as u64) + 8) as *u8) as *u8; }
            status = sh_cmd_cat(sh, p);
        } else if sh_cstr_eq(cmd, "write") {
            if argc < 3 || (*sh).vfs == null {
                sh_emit_str(sh, "usage: write <file> <text...>\n");
                status = 1;
            } else {
                let fd = vfs_open_cstr((*sh).vfs, volatile_read64(((ap as u64) + 8) as *u8) as *u8, VFS_O_CREAT | VFS_O_RDWR | VFS_O_TRUNC);
                if fd < 0 {
                    sh_emit_str(sh, "write: cannot open\n");
                    status = 1;
                } else {
                    var ai: u64 = 2;
                    while ai < argc {
                        let txt = volatile_read64(((ap as u64) + ai * 8) as *u8) as *u8;
                        let n = sh_cstr_len(txt);
                        vfs_write((*sh).vfs, fd, txt, n);
                        if ai + 1 < argc {
                            vfs_write((*sh).vfs, fd, " " as *u8, 1);
                        }
                        ai += 1;
                    }
                    vfs_close((*sh).vfs, fd);
                }
            }
        } else if sh_cstr_eq(cmd, "cp") {
            if argc < 3 || (*sh).vfs == null ||
               !vfs_copy_cstr((*sh).vfs, volatile_read64(((ap as u64) + 8) as *u8) as *u8,
                              volatile_read64(((ap as u64) + 16) as *u8) as *u8) {
                sh_emit_str(sh, "cp: failed\n");
                status = 1;
            }
        } else if sh_cstr_eq(cmd, "mv") {
            if argc < 3 || (*sh).vfs == null ||
               !vfs_move_cstr((*sh).vfs, volatile_read64(((ap as u64) + 8) as *u8) as *u8,
                              volatile_read64(((ap as u64) + 16) as *u8) as *u8) {
                sh_emit_str(sh, "mv: failed\n");
                status = 1;
            }
        } else if sh_cstr_eq(cmd, "rm") {
            if argc < 2 || (*sh).vfs == null || !vfs_unlink_cstr((*sh).vfs, volatile_read64(((ap as u64) + 8) as *u8) as *u8) {
                sh_emit_str(sh, "rm: failed\n");
                status = 1;
            }
        } else if sh_cstr_eq(cmd, "echo") {
            var ai: u64 = 1;
            while ai < argc {
                sh_emit_cstr(sh, volatile_read64(((ap as u64) + ai * 8) as *u8) as *u8);
                if ai + 1 < argc { sh_emit_str(sh, " "); }
                ai += 1;
            }
            sh_emit_str(sh, "\n");
        } else if sh_cstr_eq(cmd, "ps") {
            status = sh_cmd_ps(sh);
        } else if sh_cstr_eq(cmd, "mem") {
            if (*sh).pmm != null {
                let free_p = pmm_free_pages((*sh).pmm as *PmmState);
                let tot_p = (*(*sh).pmm).total_pages;
                sh_emit_str(sh, "PMM free=");
                sh_emit_u64(sh, free_p * 4);
                sh_emit_str(sh, "KB / total=");
                sh_emit_u64(sh, tot_p * 4);
                sh_emit_str(sh, "KB\n");
            } else {
                sh_emit_str(sh, "PMM uninitialized\n");
            }
        } else if sh_cstr_eq(cmd, "uptime") {
            var ticks: u64 = 0;
            if (*sh).sched != null { ticks = (*(*sh).sched).tick_count; }
            sh_emit_str(sh, "uptime ticks=");
            sh_emit_u64(sh, ticks);
            sh_emit_str(sh, " secs=");
            sh_emit_u64(sh, ticks / 100);
            sh_emit_str(sh, "\n");
        } else if sh_cstr_eq(cmd, "audit") {
            if (*sh).sec != null {
                sh_emit_str(sh, "SEC events=");
                sh_emit_u64(sh, (*(*sh).sec).total_events as u64);
                sh_emit_str(sh, " denied=");
                sh_emit_u64(sh, (*(*sh).sec).denied_count);
                sh_emit_str(sh, " faults=");
                sh_emit_u64(sh, (*(*sh).sec).fault_count);
                sh_emit_str(sh, "\n");
            }
        } else if sh_cstr_eq(cmd, "reboot") {
            (*sh).pending_action = SHELL_ACT_REBOOT;
            sh_emit_str(sh, "Rebooting AKSUM OS...\n");
        } else if sh_cstr_eq(cmd, "shutdown") {
            (*sh).pending_action = SHELL_ACT_SHUTDOWN;
            sh_emit_str(sh, "Shutting down AKSUM OS...\n");
        } else {
            sh_emit_str(sh, "Unknown command: ");
            sh_emit_cstr(sh, cmd);
            sh_emit_str(sh, "\n");
            status = 127;
        }

        if redir_path != null && (*sh).vfs != null && status == 0 {
            var flags = VFS_O_CREAT | VFS_O_RDWR;
            if redir_append { flags = flags | VFS_O_APPEND; } else { flags = flags | VFS_O_TRUNC; }
            let fd = vfs_open_cstr((*sh).vfs, redir_path, flags);
            if fd >= 0 {
                vfs_write((*sh).vfs, fd, sh_out_ptr(sh) as *u8, (*sh).out_len);
                vfs_close((*sh).vfs, fd);
                (*sh).out_len = 0;
                volatile_write8(sh_out_ptr(sh) as *u8, 0);
            } else {
                status = 1;
            }
        }

        (*sh).last_status = status;
        sh_flush_consoles(sh);
        return status;
    }
}

pub func shell_feed_char(sh: *mut ShellState, ch: u8) -> bool {
    if sh == null || ch == 0 { return false; }
    unsafe {
        let lp = sh_line_ptr(sh);
        if ch == 10 || ch == 13 {
            if (*sh).hw_console != 0 {
                serial_putc(COM1_PORT, 13);
                serial_putc(COM1_PORT, 10);
                if (*sh).fb != null { fb_console_putc((*sh).fb, 10); }
            }
            let len = (*sh).line_len;
            volatile_write8(((lp as u64) + len) as *u8, 0);
            shell_exec_line(sh, lp as *u8);
            (*sh).line_len = 0;
            volatile_write8(lp as *u8, 0);
            if (*sh).hw_console != 0 && (*sh).pending_action != SHELL_ACT_SHUTDOWN && (*sh).pending_action != SHELL_ACT_REBOOT {
                serial_write_cstr(COM1_PORT, "aksum> ");
                if (*sh).fb != null { fb_console_write((*sh).fb, "aksum> "); }
            }
            return true;
        }
        if ch == 8 || ch == 127 {
            if (*sh).line_len > 0 {
                (*sh).line_len -= 1;
                volatile_write8(((lp as u64) + (*sh).line_len) as *u8, 0);
                if (*sh).hw_console != 0 {
                    serial_putc(COM1_PORT, 8);
                    serial_putc(COM1_PORT, 32);
                    serial_putc(COM1_PORT, 8);
                    if (*sh).fb != null { fb_console_putc((*sh).fb, 8); }
                }
            }
            return false;
        }
        if ch >= 32 && (*sh).line_len + 1 < SHELL_LINE_CAP {
            let idx = (*sh).line_len;
            volatile_write8(((lp as u64) + idx) as *u8, ch);
            (*sh).line_len += 1;
            volatile_write8(((lp as u64) + idx + 1) as *u8, 0);
            if (*sh).hw_console != 0 {
                serial_putc(COM1_PORT, ch);
                if (*sh).fb != null { fb_console_putc((*sh).fb, ch); }
            }
        }
    }
    return false;
}
