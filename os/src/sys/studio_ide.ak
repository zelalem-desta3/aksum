// WP10 — AKSUM Studio Native IDE Engine (Ge'ez + Latin Lexer, Syntax Highlighting, Diagnostics & Templates)

pub const STUDIO_TOK_KEYWORD: u8 = 1;
pub const STUDIO_TOK_IDENT: u8   = 2;
pub const STUDIO_TOK_NUMBER: u8  = 3;
pub const STUDIO_TOK_STRING: u8  = 4;
pub const STUDIO_TOK_COMMENT: u8 = 5;
pub const STUDIO_TOK_SYMBOL: u8  = 6;

@repr(C)
pub struct StudioToken {
    pub kind: u8,
    pub is_geez: u8,
    pub pad: u16,
    pub start: u32,
    pub len: u32,
}

@repr(C)
pub struct StudioDiag {
    pub line: u32,
    pub col: u32,
    pub severity: u32,
    pub msg: [u8; 48],
}

@repr(C)
pub struct StudioProject {
    pub name: [u8; 32],
    pub file_count: u32,
    pub diag_count: u32,
    pub diags: [StudioDiag; 8],
}

func stu_cstr_eq(src: *u8, start: u32, len: u32, kw: *u8) -> bool {
    var i: u32 = 0;
    unsafe {
        while i < len {
            let a = volatile_read8((src as u64 + (start + i) as u64) as *u8);
            let b = volatile_read8((kw as u64 + i as u64) as *u8);
            if a != b || b == 0 { return false; }
            i += 1;
        }
        return volatile_read8((kw as u64 + len as u64) as *u8) == 0;
    }
}

func stu_is_ident_char(b: u8) -> bool {
    return (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || (b >= 48 && b <= 57) || b == 95 || b >= 0x80;
}

func stu_is_keyword(src: *u8, start: u32, len: u32) -> bool {
    if stu_cstr_eq(src, start, len, "func" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "let" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "var" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "if" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "else" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "while" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "return" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "struct" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "import" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "unsafe" as *u8) { return true; }
    // Ethiopic Ge'ez AKSUM keywords
    if stu_cstr_eq(src, start, len, "ተግባር" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "ይሁን" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "ተለዋዋጭ" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "ከሆነ" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "መልስ" as *u8) { return true; }
    if stu_cstr_eq(src, start, len, "መዋቅር" as *u8) { return true; }
    return false;
}

pub func studio_tokenize_geez_ak(src: *u8, out_toks: *mut StudioToken, max_toks: u32) -> u32 {
    if src == null || out_toks == null { return 0; }
    var pos: u32 = 0;
    var count: u32 = 0;
    var ptr = out_toks;
    unsafe {
        while count < max_toks {
            let b = volatile_read8((src as u64 + pos as u64) as *u8);
            if b == 0 { break; }
            if b == 32 || b == 9 || b == 10 || b == 13 {
                pos += 1;
            } else if b == 47 && volatile_read8((src as u64 + pos as u64 + 1) as *u8) == 47 {
                let s = pos;
                while volatile_read8((src as u64 + pos as u64) as *u8) != 0 && volatile_read8((src as u64 + pos as u64) as *u8) != 10 {
                    pos += 1;
                }
                (*ptr).kind = STUDIO_TOK_COMMENT;
                (*ptr).is_geez = 0;
                (*ptr).pad = 0;
                (*ptr).start = s;
                (*ptr).len = pos - s;
                ptr = ((ptr as u64) + 12) as *mut StudioToken;
                count += 1;
            } else if b == 34 {
                let s = pos;
                pos += 1;
                while volatile_read8((src as u64 + pos as u64) as *u8) != 0 && volatile_read8((src as u64 + pos as u64) as *u8) != 34 {
                    pos += 1;
                }
                if volatile_read8((src as u64 + pos as u64) as *u8) == 34 { pos += 1; }
                (*ptr).kind = STUDIO_TOK_STRING;
                (*ptr).is_geez = 0;
                (*ptr).pad = 0;
                (*ptr).start = s;
                (*ptr).len = pos - s;
                ptr = ((ptr as u64) + 12) as *mut StudioToken;
                count += 1;
            } else if b >= 48 && b <= 57 {
                let s = pos;
                while volatile_read8((src as u64 + pos as u64) as *u8) >= 48 && volatile_read8((src as u64 + pos as u64) as *u8) <= 57 {
                    pos += 1;
                }
                (*ptr).kind = STUDIO_TOK_NUMBER;
                (*ptr).is_geez = 0;
                (*ptr).pad = 0;
                (*ptr).start = s;
                (*ptr).len = pos - s;
                ptr = ((ptr as u64) + 12) as *mut StudioToken;
                count += 1;
            } else if (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || b == 95 || b >= 0x80 {
                let s = pos;
                var geez: u8 = 0;
                while stu_is_ident_char(volatile_read8((src as u64 + pos as u64) as *u8)) {
                    if volatile_read8((src as u64 + pos as u64) as *u8) >= 0x80 { geez = 1; }
                    pos += 1;
                }
                let l = pos - s;
                var k: u8 = STUDIO_TOK_IDENT;
                if stu_is_keyword(src, s, l) { k = STUDIO_TOK_KEYWORD; }
                (*ptr).kind = k;
                (*ptr).is_geez = geez;
                (*ptr).pad = 0;
                (*ptr).start = s;
                (*ptr).len = l;
                ptr = ((ptr as u64) + 12) as *mut StudioToken;
                count += 1;
            } else {
                (*ptr).kind = STUDIO_TOK_SYMBOL;
                (*ptr).is_geez = 0;
                (*ptr).pad = 0;
                (*ptr).start = pos;
                (*ptr).len = 1;
                ptr = ((ptr as u64) + 12) as *mut StudioToken;
                count += 1;
                pos += 1;
            }
        }
    }
    return count;
}

func stu_add_diag(proj: *mut StudioProject, line: u32, col: u32, sev: u32, msg: *u8) -> void {
    unsafe {
        if (*proj).diag_count >= 8 { return; }
        let idx = (*proj).diag_count as u64;
        (*proj).diags[idx].line = line;
        (*proj).diags[idx].col = col;
        (*proj).diags[idx].severity = sev;
        var i: u64 = 0;
        while i < 47 {
            let c = volatile_read8((msg as u64 + i) as *u8);
            (*proj).diags[idx].msg[i] = c;
            if c == 0 { break; }
            i += 1;
        }
        (*proj).diags[idx].msg[47] = 0;
        (*proj).diag_count += 1;
    }
}

pub func studio_check_source(src: *u8, proj: *mut StudioProject) -> u32 {
    if src == null || proj == null { return 0; }
    unsafe {
        (*proj).diag_count = 0;
        var braces: i32 = 0;
        var parens: i32 = 0;
        var line: u32 = 1;
        var col: u32 = 1;
        var pos: u64 = 0;
        while true {
            let c = volatile_read8((src as u64 + pos) as *u8);
            if c == 0 { break; }
            if c == 10 { line += 1; col = 1; } else { col += 1; }
            if c == 123 { braces += 1; }
            else if c == 125 {
                braces -= 1;
                if braces < 0 { stu_add_diag(proj, line, col, 2, "unmatched closing brace" as *u8); braces = 0; }
            }
            else if c == 40 { parens += 1; }
            else if c == 41 {
                parens -= 1;
                if parens < 0 { stu_add_diag(proj, line, col, 2, "unmatched closing paren" as *u8); parens = 0; }
            }
            pos += 1;
        }
        if braces > 0 { stu_add_diag(proj, line, col, 2, "unclosed block brace" as *u8); }
        if parens > 0 { stu_add_diag(proj, line, col, 2, "unclosed parenthesis" as *u8); }
        return (*proj).diag_count;
    }
}

pub func studio_scaffold_geez_template(dst: *mut u8, cap: u64) -> u64 {
    if dst == null || cap == 0 { return 0; }
    let tpl = "ተግባር main() -> i32 {\n    ይሁን x = 42;\n    መልስ x;\n}\n";
    let src = tpl as *u8;
    var i: u64 = 0;
    unsafe {
        while i + 1 < cap {
            let c = volatile_read8((src as u64 + i) as *u8);
            volatile_write8((dst as u64 + i) as *u8, c);
            if c == 0 { return i; }
            i += 1;
        }
        volatile_write8((dst as u64 + cap - 1) as *u8, 0);
    }
    return cap - 1;
}
