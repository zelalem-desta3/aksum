// WP14 — AKSUM OS Userspace Self-Hosting Compiler Probe (Ring-3 ELF64)
// Compiles an AKSUM source snippet inside userspace into a standalone W^X-safe x86-64 ELF64 binary.
import "./user_rt.ak";

const SH_TOK_EOF: u32    = 0;
const SH_TOK_FUNC: u32   = 1;
const SH_TOK_IDENT: u32  = 2;
const SH_TOK_RETURN: u32 = 3;
const SH_TOK_INT: u32    = 4;
const SH_TOK_LPAREN: u32 = 5;
const SH_TOK_RPAREN: u32 = 6;
const SH_TOK_LBRACE: u32 = 7;
const SH_TOK_RBRACE: u32 = 8;
const SH_TOK_SEMI: u32   = 9;
const SH_TOK_ARROW: u32  = 10;

@repr(C)
struct ShToken {
    kind: u32,
    ival: u64,
    start: u32,
    len: u32,
}

func sh_is_alpha(c: u8) -> bool {
    return (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || c == 95;
}

func sh_is_digit(c: u8) -> bool {
    return c >= 48 && c <= 57;
}

func sh_match_kw(src: *u8, start: u32, len: u32, kw: *u8) -> bool {
    var i: u32 = 0;
    unsafe {
        while i < len {
            let ca = volatile_read8((src as u64 + (start + i) as u64) as *u8);
            let cb = volatile_read8((kw as u64 + i as u64) as *u8);
            if ca != cb || cb == 0 { return false; }
            i += 1;
        }
        return volatile_read8((kw as u64 + len as u64) as *u8) == 0;
    }
}

func sh_lex(src: *u8, toks: *mut ShToken, max_toks: u32) -> u32 {
    var pos: u32 = 0;
    var count: u32 = 0;
    unsafe {
        while count + 1 < max_toks {
            let c = volatile_read8((src as u64 + pos as u64) as *u8);
            if c == 0 { break; }
            if c == 32 || c == 10 || c == 13 || c == 9 {
                pos += 1;
            } else if sh_is_alpha(c) {
                let s = pos;
                while sh_is_alpha(volatile_read8((src as u64 + pos as u64) as *u8)) || sh_is_digit(volatile_read8((src as u64 + pos as u64) as *u8)) {
                    pos += 1;
                }
                let l = pos - s;
                var kind: u32 = SH_TOK_IDENT;
                if sh_match_kw(src, s, l, "func" as *u8) { kind = SH_TOK_FUNC; }
                else if sh_match_kw(src, s, l, "return" as *u8) { kind = SH_TOK_RETURN; }
                (*toks).kind = kind;
                (*toks).ival = 0;
                (*toks).start = s;
                (*toks).len = l;
                toks = ((toks as u64) + 24) as *mut ShToken;
                count += 1;
            } else if sh_is_digit(c) {
                var v: u64 = 0;
                let s = pos;
                while sh_is_digit(volatile_read8((src as u64 + pos as u64) as *u8)) {
                    v = v * 10 + (volatile_read8((src as u64 + pos as u64) as *u8) - 48) as u64;
                    pos += 1;
                }
                (*toks).kind = SH_TOK_INT;
                (*toks).ival = v;
                (*toks).start = s;
                (*toks).len = pos - s;
                toks = ((toks as u64) + 24) as *mut ShToken;
                count += 1;
            } else if c == 45 && volatile_read8((src as u64 + pos as u64 + 1) as *u8) == 62 {
                (*toks).kind = SH_TOK_ARROW; (*toks).ival = 0; (*toks).start = pos; (*toks).len = 2;
                toks = ((toks as u64) + 24) as *mut ShToken;
                count += 1;
                pos += 2;
            } else {
                var k: u32 = SH_TOK_EOF;
                if c == 40 { k = SH_TOK_LPAREN; }
                else if c == 41 { k = SH_TOK_RPAREN; }
                else if c == 123 { k = SH_TOK_LBRACE; }
                else if c == 125 { k = SH_TOK_RBRACE; }
                else if c == 59 { k = SH_TOK_SEMI; }
                if k != SH_TOK_EOF {
                    (*toks).kind = k; (*toks).ival = 0; (*toks).start = pos; (*toks).len = 1;
                    toks = ((toks as u64) + 24) as *mut ShToken;
                    count += 1;
                }
                pos += 1;
            }
        }
        (*toks).kind = SH_TOK_EOF;
    }
    return count;
}

func sh_wr16(dst: *mut u8, off: u64, v: u16) -> void {
    unsafe {
        volatile_write8((dst as u64 + off) as *u8, (v & 0xFF) as u8);
        volatile_write8((dst as u64 + off + 1) as *u8, ((v >> 8) & 0xFF) as u8);
    }
}

func sh_wr32(dst: *mut u8, off: u64, v: u32) -> void {
    unsafe {
        volatile_write8((dst as u64 + off) as *u8, (v & 0xFF) as u8);
        volatile_write8((dst as u64 + off + 1) as *u8, ((v >> 8) & 0xFF) as u8);
        volatile_write8((dst as u64 + off + 2) as *u8, ((v >> 16) & 0xFF) as u8);
        volatile_write8((dst as u64 + off + 3) as *u8, ((v >> 24) & 0xFF) as u8);
    }
}

func sh_wr64(dst: *mut u8, off: u64, v: u64) -> void {
    sh_wr32(dst, off, (v & 0xFFFFFFFF) as u32);
    sh_wr32(dst, off + 4, (v >> 32) as u32);
}

// Compile `func main() -> i32 { return <imm>; }` into standalone Ring-3 ELF64 at out_elf (max >= 512 bytes)
pub func sh_compile_to_elf64(src: *u8, out_elf: *mut u8, max_bytes: u64) -> u64 {
    if src == null || out_elf == null || max_bytes < 512 { return 0; }
    unsafe {
        var toks: [ShToken; 32] = [ShToken { kind: 0, ival: 0, start: 0, len: 0 }; 32];
        let n = sh_lex(src, &raw mut toks[0], 32);
        if n < 8 { return 0; }
        // Parse `func ident ( ) -> ident { return INT ; }`
        var ret_val: u32 = 0;
        var found_ret = false;
        var i: u32 = 0;
        while i + 1 < n {
            if toks[i].kind == SH_TOK_RETURN && toks[i + 1].kind == SH_TOK_INT {
                ret_val = toks[i + 1].ival as u32;
                found_ret = true;
                break;
            }
            i += 1;
        }
        if !found_ret { return 0; }

        rt_memset(out_elf, 0, 512);
        // ELF64 Header (64 bytes)
        volatile_write8(out_elf, 0x7F);
        volatile_write8((out_elf as u64 + 1) as *u8, 69);  // 'E'
        volatile_write8((out_elf as u64 + 2) as *u8, 76);  // 'L'
        volatile_write8((out_elf as u64 + 3) as *u8, 70);  // 'F'
        volatile_write8((out_elf as u64 + 4) as *u8, 2);   // ELFCLASS64
        volatile_write8((out_elf as u64 + 5) as *u8, 1);   // ELFDATA2LSB
        volatile_write8((out_elf as u64 + 6) as *u8, 1);   // EV_CURRENT
        sh_wr16(out_elf, 16, 2);           // ET_EXEC
        sh_wr16(out_elf, 18, 62);          // EM_X86_64
        sh_wr32(out_elf, 20, 1);           // e_version
        sh_wr64(out_elf, 24, 0x400100);    // e_entry
        sh_wr64(out_elf, 32, 64);          // e_phoff
        sh_wr16(out_elf, 52, 64);          // e_ehsize
        sh_wr16(out_elf, 54, 56);          // e_phentsize
        sh_wr16(out_elf, 56, 1);           // e_phnum

        // Program Header (56 bytes at offset 64): PT_LOAD R|X
        sh_wr32(out_elf, 64, 1);           // PT_LOAD
        sh_wr32(out_elf, 68, 5);           // PF_R | PF_X (strict W^X)
        sh_wr64(out_elf, 72, 0);           // p_offset
        sh_wr64(out_elf, 80, 0x400000);    // p_vaddr
        sh_wr64(out_elf, 88, 0x400000);    // p_paddr
        sh_wr64(out_elf, 96, 272);         // p_filesz
        sh_wr64(out_elf, 104, 272);        // p_memsz
        sh_wr64(out_elf, 112, 4096);       // p_align

        // Emit x86-64 machine code at file offset 256 (vaddr 0x400100):
        // BF <imm32>   (mov edi, ret_val)
        // 31 C0        (xor eax, eax -> SYS_EXIT = 0)
        // CD 80        (int 0x80)
        // F4           (hlt)
        let code_off: u64 = 256;
        volatile_write8((out_elf as u64 + code_off) as *u8, 0xBF);
        sh_wr32(out_elf, code_off + 1, ret_val);
        volatile_write8((out_elf as u64 + code_off + 5) as *u8, 0x31);
        volatile_write8((out_elf as u64 + code_off + 6) as *u8, 0xC0);
        volatile_write8((out_elf as u64 + code_off + 7) as *u8, 0xCD);
        volatile_write8((out_elf as u64 + code_off + 8) as *u8, 0x80);
        volatile_write8((out_elf as u64 + code_off + 9) as *u8, 0xF4);
        return 272;
    }
}

@no_mangle
pub func main() -> i32 {
    unsafe {
        var elf_buf: [u8; 512] = [0; 512];
        let src = "func main() -> i32 { return 42; }";
        let sz = sh_compile_to_elf64(src as *u8, &raw mut elf_buf[0], 512);
        if sz != 272 { return 1; }
        if elf_buf[0] != 0x7F || elf_buf[1] != 69 || elf_buf[2] != 76 || elf_buf[3] != 70 { return 2; }
        let fd = rt_open("/tmp/selfhost_out.elf", 1 | 64);
        if fd >= 0 {
            rt_write(fd, &raw elf_buf[0], sz);
            rt_close(fd);
        }
        rt_print("[SELFHOST] Compiled Ring-3 ELF64 (272 bytes, W^X R+X, entry=0x400100)\n");
    }
    return 0;
}
