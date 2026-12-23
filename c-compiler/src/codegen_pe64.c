#include "codegen_pe64.h"
#include "mem.h"
#include "pe64.h"
#include "x86_64_enc.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Native Windows x64 PE32+ Backend (Win64 ABI + KERNEL32/msvcrt IAT + .reloc)
 *
 * Conventions:
 *   - Integer/pointer args 0..3: RCX, RDX, R8, R9
 *   - Float/double args 0..3:    XMM0, XMM1, XMM2, XMM3
 *   - Args 4+:                   [rsp + 32 + 8*(i-4)] above 32-byte shadow space
 *   - Return value:              RAX (int/ptr) or XMM0 (float/double)
 *   - Callee-saved saved in every generated function: RBP, RBX, R12, R13, R14, R15
 *   - Stack alignment:           rsp % 16 == 0 before EVERY call instruction
 *   - Imports:                   KERNEL32.dll + msvcrt.dll (guaranteed Windows system DLLs)
 * ============================================================================ */

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} ByteVec;

static void bv_init(ByteVec *v) { v->buf = NULL; v->len = 0; v->cap = 0; }
static void bv_free(ByteVec *v) { free(v->buf); v->buf = NULL; v->len = 0; v->cap = 0; }
static void bv_reserve(ByteVec *v, size_t extra) {
    if (v->len + extra > v->cap) {
        size_t ncap = v->cap ? v->cap * 2 : 256;
        while (ncap < v->len + extra) ncap *= 2;
        v->buf = (uint8_t *)ak_realloc(v->buf, ncap);
        v->cap = ncap;
    }
}
static uint32_t bv_append(ByteVec *v, const void *data, size_t n, size_t align) {
    if (align > 1) {
        size_t pad = (align - (v->len % align)) % align;
        if (pad) {
            bv_reserve(v, pad);
            memset(v->buf + v->len, 0, pad);
            v->len += pad;
        }
    }
    uint32_t off = (uint32_t)v->len;
    if (n) {
        bv_reserve(v, n);
        if (data) memcpy(v->buf + v->len, data, n);
        else memset(v->buf + v->len, 0, n);
        v->len += n;
    }
    return off;
}
static uint32_t bv_add_cstr(ByteVec *v, const char *s) {
    if (!s) s = "";
    return bv_append(v, s, strlen(s) + 1, 1);
}

/* Raw RIP-relative fixup for IAT calls: FF 15 <disp32> */
typedef struct {
    size_t disp_off;
    int dll_idx;
    int fn_idx;
} IatFixup;

/* Raw RIP-relative fixup for global/function addresses */
typedef enum {
    PE_SYM_FUNC = 0,
    PE_SYM_GLOBAL,
    PE_SYM_DATA_OFF,
    PE_SYM_RODATA_OFF
} PeSymFixKind;

typedef struct {
    PeSymFixKind kind;
    size_t disp_off;
    uint32_t target_idx;
    char *sym_name;
} PeFixup;

typedef struct {
    Pe64Image pe;
    int dll_k32;
    int dll_crt;

    /* KERNEL32.dll import indices */
    int i_ExitProcess;
    int i_GetStdHandle;
    int i_WriteFile;
    int i_ReadFile;
    int i_SetConsoleOutputCP;
    int i_SetConsoleCP;
    int i_GetProcessHeap;
    int i_HeapAlloc;
    int i_HeapReAlloc;
    int i_HeapFree;
    int i_CreateFileW;
    int i_GetFileSizeEx;
    int i_CloseHandle;
    int i_MultiByteToWideChar;
    int i_WideCharToMultiByte;
    int i_GetCommandLineW;
    int i_GetEnvironmentVariableW;
    int i_CreateThread;
    int i_WaitForSingleObject;
    int i_GetExitCodeThread;
    int i_GetTickCount64;
    int i_Sleep;

    /* msvcrt.dll import indices */
    int i_strlen;
    int i_strcmp;
    int i_memcpy;
    int i_memset;
    int i_snprintf;
    int i_sqrt;

    X64Buf code;
    ByteVec rdata;
    ByteVec data;

    IatFixup *iat_fixups;
    size_t iat_count;
    size_t iat_cap;

    PeFixup *sym_fixups;
    size_t sym_count;
    size_t sym_cap;

    /* .data offsets */
    uint32_t d_self_ptr;      /* 8B absolute pointer for DIR64 .reloc */
    uint32_t d_stdout;        /* 8B HANDLE */
    uint32_t d_stdin;         /* 8B HANDLE */
    uint32_t d_stderr;        /* 8B HANDLE */
    uint32_t d_heap;          /* 8B HANDLE */
    uint32_t d_alloc_count;   /* 8B i64 */
    uint32_t d_free_count;    /* 8B i64 */
    uint32_t d_live_bytes;    /* 8B i64 */
    uint32_t d_peak_bytes;    /* 8B i64 */
    uint32_t d_argc;          /* 8B i64 */
    uint32_t d_argv;          /* 8B char** */
    uint32_t d_cmdline_utf8;  /* 8B char* */
    uint32_t d_tmp_written;   /* 8B DWORD */
    uint32_t d_tmp_buf;       /* 256B scratch buffer */

    /* .rdata string offsets */
    uint32_t r_nl;
    uint32_t r_space;
    uint32_t r_true;
    uint32_t r_false;
    uint32_t r_empty;
    uint32_t r_fmt_i64;
    uint32_t r_fmt_u64;
    uint32_t r_fmt_f64;
    uint32_t r_fmt_ptr;
    uint32_t r_div_zero_msg;

    /* Runtime helper labels */
    uint32_t lbl_print_cstr;
    uint32_t lbl_print_i64;
    uint32_t lbl_print_u64;
    uint32_t lbl_print_f64;
    uint32_t lbl_print_bool;
    uint32_t lbl_print_char;
    uint32_t lbl_print_space;
    uint32_t lbl_print_nl;
    uint32_t lbl_print_ptr;
    uint32_t lbl_alloc;
    uint32_t lbl_free;
    uint32_t lbl_mem_alloc_count;
    uint32_t lbl_mem_free_count;
    uint32_t lbl_mem_live_bytes;
    uint32_t lbl_mem_peak_bytes;
    uint32_t lbl_str_concat;
    uint32_t lbl_str_len;
    uint32_t lbl_str_byte_len;
    uint32_t lbl_str_char_at;
    uint32_t lbl_str_eq;
    uint32_t lbl_i64_to_str;
    uint32_t lbl_f64_to_str;
    uint32_t lbl_ptr_to_str;
    uint32_t lbl_array_new;
    uint32_t lbl_array_push;
    uint32_t lbl_array_get;
    uint32_t lbl_array_set;
    uint32_t lbl_array_len;
    uint32_t lbl_struct_new;
    uint32_t lbl_struct_get;
    uint32_t lbl_struct_set;
    uint32_t lbl_file_read;
    uint32_t lbl_file_write;
    uint32_t lbl_read_line;
    uint32_t lbl_env;
    uint32_t lbl_init_args;
    uint32_t lbl_argc;
    uint32_t lbl_argv;
    uint32_t lbl_sqrt;
    uint32_t lbl_abs;
    uint32_t lbl_min;
    uint32_t lbl_max;
    uint32_t lbl_memcpy;
    uint32_t lbl_div_check;
    uint32_t lbl_mem_read8;
    uint32_t lbl_mem_read64;
    uint32_t lbl_mem_write8;
    uint32_t lbl_mem_write64;
    uint32_t lbl_atomic_load;
    uint32_t lbl_atomic_store;
    uint32_t lbl_atomic_add;
    uint32_t lbl_atomic_cas;
    uint32_t lbl_thread_spawn;
    uint32_t lbl_thread_join;
    uint32_t lbl_thread_trampoline;
    uint32_t lbl_to_geez_num;
    uint32_t lbl_f_to_i;
    uint32_t lbl_i_to_f;
    uint32_t lbl_print_array;

    /* Per-module tables */
    uint32_t *str_ro_offs;
    uint32_t *global_data_offs;
    uint32_t *fn_labels;
    size_t fn_count;
    const IRModule *mod;
} PeCtx;

static void emit_b(X64Buf *b, uint8_t byte) {
    if (b->len + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 1024;
        b->code = (uint8_t *)ak_realloc(b->code, ncap);
        b->cap = ncap;
    }
    b->code[b->len++] = byte;
}

static void emit_d32(X64Buf *b, int32_t v) {
    uint32_t u = (uint32_t)v;
    emit_b(b, (uint8_t)(u & 0xFFu));
    emit_b(b, (uint8_t)((u >> 8) & 0xFFu));
    emit_b(b, (uint8_t)((u >> 16) & 0xFFu));
    emit_b(b, (uint8_t)((u >> 24) & 0xFFu));
}

static void pe_add_iat_fixup(PeCtx *c, size_t disp_off, int dll_idx, int fn_idx) {
    if (c->iat_count == c->iat_cap) {
        size_t ncap = c->iat_cap ? c->iat_cap * 2 : 64;
        c->iat_fixups = (IatFixup *)ak_realloc(c->iat_fixups, ncap * sizeof(IatFixup));
        c->iat_cap = ncap;
    }
    c->iat_fixups[c->iat_count].disp_off = disp_off;
    c->iat_fixups[c->iat_count].dll_idx = dll_idx;
    c->iat_fixups[c->iat_count].fn_idx = fn_idx;
    c->iat_count++;
}

static void pe_add_sym_fixup(PeCtx *c, PeSymFixKind kind, size_t disp_off, uint32_t idx, const char *name) {
    if (c->sym_count == c->sym_cap) {
        size_t ncap = c->sym_cap ? c->sym_cap * 2 : 64;
        c->sym_fixups = (PeFixup *)ak_realloc(c->sym_fixups, ncap * sizeof(PeFixup));
        c->sym_cap = ncap;
    }
    c->sym_fixups[c->sym_count].kind = kind;
    c->sym_fixups[c->sym_count].disp_off = disp_off;
    c->sym_fixups[c->sym_count].target_idx = idx;
    c->sym_fixups[c->sym_count].sym_name = name ? ak_strdup(name) : NULL;
    c->sym_count++;
}

/* call qword ptr [rip + disp32] */
static void emit_call_iat(PeCtx *c, int dll_idx, int fn_idx) {
    emit_b(&c->code, 0xFF);
    emit_b(&c->code, 0x15);
    size_t disp_off = c->code.len;
    emit_d32(&c->code, 0);
    pe_add_iat_fixup(c, disp_off, dll_idx, fn_idx);
}

/* lea reg, [rip + disp32] into .data */
static void emit_lea_data_off(PeCtx *c, X64Reg dst, uint32_t data_off) {
    uint8_t rex = 0x48 | ((dst >= 8) ? 0x04 : 0x00);
    emit_b(&c->code, rex);
    emit_b(&c->code, 0x8D);
    emit_b(&c->code, (uint8_t)(((dst & 7) << 3) | 0x05));
    size_t disp_off = c->code.len;
    emit_d32(&c->code, 0);
    pe_add_sym_fixup(c, PE_SYM_DATA_OFF, disp_off, data_off, NULL);
}

/* lea reg, [rip + disp32] into .rdata */
static void emit_lea_rdata_off(PeCtx *c, X64Reg dst, uint32_t rdata_off) {
    uint8_t rex = 0x48 | ((dst >= 8) ? 0x04 : 0x00);
    emit_b(&c->code, rex);
    emit_b(&c->code, 0x8D);
    emit_b(&c->code, (uint8_t)(((dst & 7) << 3) | 0x05));
    size_t disp_off = c->code.len;
    emit_d32(&c->code, 0);
    pe_add_sym_fixup(c, PE_SYM_RODATA_OFF, disp_off, rdata_off, NULL);
}

/* mov reg, qword ptr [rip + disp32] from .data */
static void emit_load_data64(PeCtx *c, X64Reg dst, uint32_t data_off) {
    uint8_t rex = 0x48 | ((dst >= 8) ? 0x04 : 0x00);
    emit_b(&c->code, rex);
    emit_b(&c->code, 0x8B);
    emit_b(&c->code, (uint8_t)(((dst & 7) << 3) | 0x05));
    size_t disp_off = c->code.len;
    emit_d32(&c->code, 0);
    pe_add_sym_fixup(c, PE_SYM_DATA_OFF, disp_off, data_off, NULL);
}

/* mov qword ptr [rip + disp32], src into .data */
static void emit_store_data64(PeCtx *c, uint32_t data_off, X64Reg src) {
    uint8_t rex = 0x48 | ((src >= 8) ? 0x04 : 0x00);
    emit_b(&c->code, rex);
    emit_b(&c->code, 0x89);
    emit_b(&c->code, (uint8_t)(((src & 7) << 3) | 0x05));
    size_t disp_off = c->code.len;
    emit_d32(&c->code, 0);
    pe_add_sym_fixup(c, PE_SYM_DATA_OFF, disp_off, data_off, NULL);
}

/* mov rax, imm64 -> x64_mov_imm64 helper; mov [rsp+off], reg */
static void emit_store_rsp(X64Buf *b, int32_t disp, X64Reg src) {
    uint8_t rex = 0x48 | ((src >= 8) ? 0x04 : 0x00);
    emit_b(b, rex);
    emit_b(b, 0x89);
    emit_b(b, (uint8_t)(0x80 | ((src & 7) << 3) | 4));
    emit_b(b, 0x24);
    emit_d32(b, disp);
}

static void emit_mov_xmm_rr(X64Buf *b, X64Xmm dst, X64Xmm src) {
    /* movsd dst, src: F2 0F 10 /r */
    emit_b(b, 0xF2); emit_b(b, 0x0F); emit_b(b, 0x10);
    emit_b(b, (uint8_t)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}

static void emit_mov_r_xmm(X64Buf *b, X64Reg dst, X64Xmm src) {
    /* movq r64, xmm: 66 48 0F 7E /r (reg=xmm, rm=r64) */
    emit_b(b, 0x66);
    emit_b(b, (uint8_t)(0x48 | ((dst >= 8) ? 0x01 : 0x00)));
    emit_b(b, 0x0F); emit_b(b, 0x7E);
    emit_b(b, (uint8_t)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}

static void emit_mov_xmm_r(X64Buf *b, X64Xmm dst, X64Reg src) {
    /* movq xmm, r64: 66 48 0F 6E /r (reg=xmm, rm=r64) */
    emit_b(b, 0x66);
    emit_b(b, (uint8_t)(0x48 | ((src >= 8) ? 0x01 : 0x00)));
    emit_b(b, 0x0F); emit_b(b, 0x6E);
    emit_b(b, (uint8_t)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}

static void emit_lock_xadd64(X64Buf *b, X64Reg base, X64Reg src_dst) {
    /* lock xadd qword [base], src_dst -> returns old [base] in src_dst */
    emit_b(b, 0xF0);
    uint8_t rex = 0x48 | ((src_dst >= 8) ? 0x04 : 0x00) | ((base >= 8) ? 0x01 : 0x00);
    emit_b(b, rex);
    emit_b(b, 0x0F); emit_b(b, 0xC1);
    if ((base & 7) == 5) {
        emit_b(b, (uint8_t)(0x40 | ((src_dst & 7) << 3) | (base & 7)));
        emit_b(b, 0x00);
    } else if ((base & 7) == 4) {
        emit_b(b, (uint8_t)(((src_dst & 7) << 3) | 4));
        emit_b(b, 0x24);
    } else {
        emit_b(b, (uint8_t)(((src_dst & 7) << 3) | (base & 7)));
    }
}

static void emit_lock_cmpxchg64(X64Buf *b, X64Reg base, X64Reg newv) {
    /* lock cmpxchg qword [base], newv (compares [base] with RAX) */
    emit_b(b, 0xF0);
    uint8_t rex = 0x48 | ((newv >= 8) ? 0x04 : 0x00) | ((base >= 8) ? 0x01 : 0x00);
    emit_b(b, rex);
    emit_b(b, 0x0F); emit_b(b, 0xB1);
    if ((base & 7) == 5) {
        emit_b(b, (uint8_t)(0x40 | ((newv & 7) << 3) | (base & 7)));
        emit_b(b, 0x00);
    } else if ((base & 7) == 4) {
        emit_b(b, (uint8_t)(((newv & 7) << 3) | 4));
        emit_b(b, 0x24);
    } else {
        emit_b(b, (uint8_t)(((newv & 7) << 3) | (base & 7)));
    }
}

static void emit_mfence(X64Buf *b) {
    emit_b(b, 0x0F); emit_b(b, 0xAE); emit_b(b, 0xF0);
}

/* Standard aligned Win64 helper prologue/epilogue (saves RBX, R12, R13, R14).
 * Entry rsp%16==8 -> push rbp(0) push rbx(8) push r12(0) push r13(8) push r14(0)
 * => any sub rsp, (multiple of 16) keeps rsp%16==0!
 */
static void emit_rt_prologue(X64Buf *b, int32_t stack_sz) {
    int32_t aligned = (stack_sz + 15) & ~15;
    if (aligned < 32) aligned = 32;
    x64_push(b, X64_RBP);
    x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_push(b, X64_RBX);
    x64_push(b, X64_R12);
    x64_push(b, X64_R13);
    x64_push(b, X64_R14);
    x64_sub_ri32(b, X64_RSP, aligned);
}

static void emit_rt_epilogue(X64Buf *b) {
    x64_lea_rbp(b, X64_RSP, -32);
    x64_pop(b, X64_R14);
    x64_pop(b, X64_R13);
    x64_pop(b, X64_R12);
    x64_pop(b, X64_RBX);
    x64_pop(b, X64_RBP);
    x64_ret(b);
}

/* Win64 helper: print_cstr(RCX = const char *s) */
static void emit_rt_print_cstr(PeCtx *c) {
    X64Buf *b = &c->code;
    uint32_t l_done = x64_new_label(b);
    x64_bind_label(b, c->lbl_print_cstr);
    emit_rt_prologue(b, 48);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_done);
    x64_mov_rr(b, X64_RBX, X64_RCX);          /* RBX = s */
    emit_call_iat(c, c->dll_crt, c->i_strlen);/* RAX = strlen(s) */
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_done);
    /* WriteFile(g_stdout, s, len, &d_tmp_written, NULL) */
    emit_load_data64(c, X64_RCX, c->d_stdout);
    x64_mov_rr(b, X64_RDX, X64_RBX);
    x64_mov_rr(b, X64_R8, X64_RAX);
    emit_lea_data_off(c, X64_R9, c->d_tmp_written);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 32, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_WriteFile);
    x64_bind_label(b, l_done);
    emit_rt_epilogue(b);
}

/* Win64 helper: alloc(RCX = size) -> RAX = zeroed heap ptr */
static void emit_rt_alloc(PeCtx *c) {
    X64Buf *b = &c->code;
    uint32_t l_ok = x64_new_label(b);
    x64_bind_label(b, c->lbl_alloc);
    emit_rt_prologue(b, 32);
    x64_cmp_ri32(b, X64_RCX, 0);
    x64_jcc_lbl(b, X64_CC_G, l_ok);
    x64_mov_imm32(b, X64_RCX, 1);
    x64_bind_label(b, l_ok);
    x64_mov_rr(b, X64_RBX, X64_RCX);          /* RBX = size */
    /* Track alloc counters */
    emit_lea_data_off(c, X64_R12, c->d_alloc_count);
    x64_mov_imm64(b, X64_RAX, 1);
    emit_lock_xadd64(b, X64_R12, X64_RAX);
    emit_lea_data_off(c, X64_R12, c->d_live_bytes);
    x64_mov_rr(b, X64_RAX, X64_RBX);
    emit_lock_xadd64(b, X64_R12, X64_RAX);
    /* RAX = old live + RBX = new live */
    x64_add_rr(b, X64_RAX, X64_RBX);
    emit_load_data64(c, X64_RCX, c->d_peak_bytes);
    uint32_t l_no_peak = x64_new_label(b);
    x64_cmp_rr(b, X64_RAX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_LE, l_no_peak);
    emit_store_data64(c, c->d_peak_bytes, X64_RAX);
    x64_bind_label(b, l_no_peak);
    /* HeapAlloc(g_heap, HEAP_ZERO_MEMORY=8, size) */
    emit_load_data64(c, X64_RCX, c->d_heap);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_mov_rr(b, X64_R8, X64_RBX);
    emit_call_iat(c, c->dll_k32, c->i_HeapAlloc);
    emit_rt_epilogue(b);
}

static void emit_rt_free(PeCtx *c) {
    X64Buf *b = &c->code;
    uint32_t l_done = x64_new_label(b);
    x64_bind_label(b, c->lbl_free);
    emit_rt_prologue(b, 32);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_done);
    x64_mov_rr(b, X64_R8, X64_RCX);
    emit_lea_data_off(c, X64_R12, c->d_free_count);
    x64_mov_imm64(b, X64_RAX, 1);
    emit_lock_xadd64(b, X64_R12, X64_RAX);
    emit_load_data64(c, X64_RCX, c->d_heap);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    emit_call_iat(c, c->dll_k32, c->i_HeapFree);
    x64_bind_label(b, l_done);
    emit_rt_epilogue(b);
}

/* Win64 helper: i64_to_str(RCX = i64) -> RAX = heap char* */
static void emit_rt_i64_to_str(PeCtx *c) {
    X64Buf *b = &c->code;
    x64_bind_label(b, c->lbl_i64_to_str);
    emit_rt_prologue(b, 32);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_imm32(b, X64_RCX, 32);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, 32);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_i64);
    x64_mov_rr(b, X64_R9, X64_RBX);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    x64_mov_rr(b, X64_RAX, X64_R12);
    emit_rt_epilogue(b);
}

/* Win64 helper: f64_to_str(XMM0 = f64) -> RAX = heap char* */
static void emit_rt_f64_to_str(PeCtx *c) {
    X64Buf *b = &c->code;
    x64_bind_label(b, c->lbl_f64_to_str);
    emit_rt_prologue(b, 32);
    emit_mov_r_xmm(b, X64_RBX, X64_XMM0);
    x64_mov_imm32(b, X64_RCX, 64);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, 64);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_f64);
    /* Variadic Win64 ABI: float arg 3 goes in BOTH R9 and XMM3! */
    x64_mov_rr(b, X64_R9, X64_RBX);
    emit_mov_xmm_r(b, X64_XMM3, X64_RBX);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    x64_mov_rr(b, X64_RAX, X64_R12);
    emit_rt_epilogue(b);
}

/* Win64 helper: ptr_to_str(RCX = ptr) -> RAX = heap char* */
static void emit_rt_ptr_to_str(PeCtx *c) {
    X64Buf *b = &c->code;
    x64_bind_label(b, c->lbl_ptr_to_str);
    emit_rt_prologue(b, 32);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_imm32(b, X64_RCX, 32);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, 32);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_ptr);
    x64_mov_rr(b, X64_R9, X64_RBX);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    x64_mov_rr(b, X64_RAX, X64_R12);
    emit_rt_epilogue(b);
}

static void emit_rt_print_numeric(PeCtx *c) {
    X64Buf *b = &c->code;
    /* print_i64(RCX) */
    x64_bind_label(b, c->lbl_print_i64);
    emit_rt_prologue(b, 32);
    x64_mov_rr(b, X64_R9, X64_RCX);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_mov_imm32(b, X64_RDX, 64);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_i64);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);

    /* print_u64(RCX) */
    x64_bind_label(b, c->lbl_print_u64);
    emit_rt_prologue(b, 32);
    x64_mov_rr(b, X64_R9, X64_RCX);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_mov_imm32(b, X64_RDX, 64);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_u64);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);

    /* print_f64(XMM0) */
    x64_bind_label(b, c->lbl_print_f64);
    emit_rt_prologue(b, 32);
    emit_mov_r_xmm(b, X64_R9, X64_XMM0);
    emit_mov_xmm_rr(b, X64_XMM3, X64_XMM0);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_mov_imm32(b, X64_RDX, 64);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_f64);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);

    /* print_ptr(RCX) */
    x64_bind_label(b, c->lbl_print_ptr);
    emit_rt_prologue(b, 32);
    x64_mov_rr(b, X64_R9, X64_RCX);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_mov_imm32(b, X64_RDX, 64);
    emit_lea_rdata_off(c, X64_R8, c->r_fmt_ptr);
    emit_call_iat(c, c->dll_crt, c->i_snprintf);
    emit_lea_data_off(c, X64_RCX, c->d_tmp_buf);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);

    /* print_bool(RCX) */
    uint32_t l_false = x64_new_label(b), l_bd = x64_new_label(b);
    x64_bind_label(b, c->lbl_print_bool);
    emit_rt_prologue(b, 32);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_false);
    emit_lea_rdata_off(c, X64_RCX, c->r_true);
    x64_jmp_lbl(b, l_bd);
    x64_bind_label(b, l_false);
    emit_lea_rdata_off(c, X64_RCX, c->r_false);
    x64_bind_label(b, l_bd);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);

    /* print_char(RCX = const char *utf8_char_str) */
    x64_bind_label(b, c->lbl_print_char);
    x64_jmp_lbl(b, c->lbl_print_cstr);

    /* print_space */
    x64_bind_label(b, c->lbl_print_space);
    emit_rt_prologue(b, 32);
    emit_lea_rdata_off(c, X64_RCX, c->r_space);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);

    /* print_nl */
    x64_bind_label(b, c->lbl_print_nl);
    emit_rt_prologue(b, 32);
    emit_lea_rdata_off(c, X64_RCX, c->r_nl);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);
}

static void emit_rt_str_helpers_clean(PeCtx *c) {
    X64Buf *b = &c->code;
    /* str_concat(RCX=a, RDX=b) */
    uint32_t l_a_ok = x64_new_label(b), l_b_ok = x64_new_label(b);
    x64_bind_label(b, c->lbl_str_concat);
    emit_rt_prologue(b, 64);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_NE, l_a_ok);
    emit_lea_rdata_off(c, X64_RCX, c->r_empty);
    x64_bind_label(b, l_a_ok);
    x64_test_rr(b, X64_RDX, X64_RDX);
    x64_jcc_lbl(b, X64_CC_NE, l_b_ok);
    emit_lea_rdata_off(c, X64_RDX, c->r_empty);
    x64_bind_label(b, l_b_ok);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_rr(b, X64_R12, X64_RDX);
    emit_call_iat(c, c->dll_crt, c->i_strlen);
    x64_mov_rr(b, X64_R13, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R12);
    emit_call_iat(c, c->dll_crt, c->i_strlen);
    x64_mov_rr(b, X64_R14, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R13);
    x64_add_rr(b, X64_RCX, X64_R14);
    x64_add_ri32(b, X64_RCX, 1);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rbp_store(b, -48, X64_RAX); /* save dst safely in local slot above shadow space */
    x64_mov_rr(b, X64_RCX, X64_RAX);
    x64_mov_rr(b, X64_RDX, X64_RBX);
    x64_mov_rr(b, X64_R8, X64_R13);
    emit_call_iat(c, c->dll_crt, c->i_memcpy);
    x64_mov_rbp_load(b, X64_RCX, -48);
    x64_add_rr(b, X64_RCX, X64_R13);
    x64_mov_rr(b, X64_RDX, X64_R12);
    x64_mov_rr(b, X64_R8, X64_R14);
    x64_add_ri32(b, X64_R8, 1);
    emit_call_iat(c, c->dll_crt, c->i_memcpy);
    x64_mov_rbp_load(b, X64_RAX, -48);
    emit_rt_epilogue(b);

    /* str_byte_len(RCX=s) -> RAX */
    uint32_t l_bl_ok = x64_new_label(b);
    x64_bind_label(b, c->lbl_str_byte_len);
    emit_rt_prologue(b, 32);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_NE, l_bl_ok);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_bl_ok);
    emit_call_iat(c, c->dll_crt, c->i_strlen);
    emit_rt_epilogue(b);

    /* str_len(RCX=s) -> RAX = UTF-8 codepoint count */
    uint32_t l_sl_loop = x64_new_label(b), l_sl_skip = x64_new_label(b), l_sl_done = x64_new_label(b);
    x64_bind_label(b, c->lbl_str_len);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_sl_done);
    x64_bind_label(b, l_sl_loop);
    x64_mov_mem8_load_z(b, X64_RDX, X64_RCX);
    x64_test_rr(b, X64_RDX, X64_RDX);
    x64_jcc_lbl(b, X64_CC_E, l_sl_done);
    x64_and_ri32(b, X64_RDX, 0xC0);
    x64_cmp_ri32(b, X64_RDX, 0x80);
    x64_jcc_lbl(b, X64_CC_E, l_sl_skip);
    x64_add_ri32(b, X64_RAX, 1);
    x64_bind_label(b, l_sl_skip);
    x64_add_ri32(b, X64_RCX, 1);
    x64_jmp_lbl(b, l_sl_loop);
    x64_bind_label(b, l_sl_done);
    x64_ret(b);

    /* str_char_at(RCX=s, RDX=cp_idx) -> RAX = heap UTF-8 string of that single codepoint */
    uint32_t l_ca_loop = x64_new_label(b), l_ca_len1 = x64_new_label(b),
             l_ca_len2 = x64_new_label(b), l_ca_len3 = x64_new_label(b),
             l_ca_len4 = x64_new_label(b), l_ca_have = x64_new_label(b),
             l_ca_hit  = x64_new_label(b), l_ca_empty = x64_new_label(b);
    x64_bind_label(b, c->lbl_str_char_at);
    emit_rt_prologue(b, 48);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_ca_empty);
    x64_cmp_ri32(b, X64_RDX, 0);
    x64_jcc_lbl(b, X64_CC_L, l_ca_empty);
    x64_mov_rr(b, X64_RBX, X64_RCX); /* p */
    x64_mov_rr(b, X64_R12, X64_RDX); /* target_idx */
    x64_xor_rr32(b, X64_R13, X64_R13); /* cur_idx */
    x64_bind_label(b, l_ca_loop);
    x64_mov_mem8_load_z(b, X64_RAX, X64_RBX);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_ca_empty);
    x64_cmp_ri32(b, X64_RAX, 0x80);
    x64_jcc_lbl(b, X64_CC_B, l_ca_len1);
    x64_cmp_ri32(b, X64_RAX, 0xE0);
    x64_jcc_lbl(b, X64_CC_B, l_ca_len2);
    x64_cmp_ri32(b, X64_RAX, 0xF0);
    x64_jcc_lbl(b, X64_CC_B, l_ca_len3);
    x64_jmp_lbl(b, l_ca_len4);
    x64_bind_label(b, l_ca_len1); x64_mov_imm32(b, X64_R14, 1); x64_jmp_lbl(b, l_ca_have);
    x64_bind_label(b, l_ca_len2); x64_mov_imm32(b, X64_R14, 2); x64_jmp_lbl(b, l_ca_have);
    x64_bind_label(b, l_ca_len3); x64_mov_imm32(b, X64_R14, 3); x64_jmp_lbl(b, l_ca_have);
    x64_bind_label(b, l_ca_len4); x64_mov_imm32(b, X64_R14, 4);
    x64_bind_label(b, l_ca_have);
    x64_cmp_rr(b, X64_R13, X64_R12);
    x64_jcc_lbl(b, X64_CC_E, l_ca_hit);
    x64_add_rr(b, X64_RBX, X64_R14);
    x64_add_ri32(b, X64_R13, 1);
    x64_jmp_lbl(b, l_ca_loop);
    x64_bind_label(b, l_ca_hit);
    x64_mov_rr(b, X64_RCX, X64_R14);
    x64_add_ri32(b, X64_RCX, 1);
    x64_call_lbl(b, c->lbl_alloc); /* zeroed buffer of R14+1 bytes */
    x64_mov_rbp_store(b, -48, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_RAX);
    x64_mov_rr(b, X64_RDX, X64_RBX);
    x64_mov_rr(b, X64_R8, X64_R14);
    emit_call_iat(c, c->dll_crt, c->i_memcpy);
    x64_mov_rbp_load(b, X64_RAX, -48);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_ca_empty);
    emit_lea_rdata_off(c, X64_RAX, c->r_empty);
    emit_rt_epilogue(b);

    /* str_eq(RCX=a, RDX=b) -> RAX = 1 if equal else 0 */
    uint32_t l_eq_chk = x64_new_label(b), l_eq_1 = x64_new_label(b), l_eq_0 = x64_new_label(b);
    x64_bind_label(b, c->lbl_str_eq);
    emit_rt_prologue(b, 32);
    x64_cmp_rr(b, X64_RCX, X64_RDX);
    x64_jcc_lbl(b, X64_CC_E, l_eq_1);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_eq_0);
    x64_test_rr(b, X64_RDX, X64_RDX);
    x64_jcc_lbl(b, X64_CC_NE, l_eq_chk);
    x64_bind_label(b, l_eq_0);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_eq_chk);
    emit_call_iat(c, c->dll_crt, c->i_strcmp);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_NE, l_eq_0);
    x64_bind_label(b, l_eq_1);
    x64_mov_imm32(b, X64_RAX, 1);
    emit_rt_epilogue(b);

    /* to_geez_num(RCX = i64) -> fallback to i64_to_str */
    x64_bind_label(b, c->lbl_to_geez_num);
    x64_jmp_lbl(b, c->lbl_i64_to_str);
}

/* Arrays & Structs:
 *   Array header (24 bytes): [0]=len, [8]=cap, [16]=data_ptr
 *   Struct: field_count * 8 bytes zeroed
 */
static void emit_rt_agg_helpers(PeCtx *c) {
    X64Buf *b = &c->code;
    /* array_new(RCX=initial_cap, RDX=elem_kind) -> RAX
     * Matches runtime.c: len starts at 0, cap = max(initial_cap, 4), elem_kind at [24].
     */
    uint32_t l_cap4 = x64_new_label(b);
    x64_bind_label(b, c->lbl_array_new);
    emit_rt_prologue(b, 48);
    x64_mov_rr(b, X64_R12, X64_RCX); /* cap */
    x64_mov_rr(b, X64_RBX, X64_RDX); /* elem_kind */
    x64_cmp_ri32(b, X64_R12, 4);
    x64_jcc_lbl(b, X64_CC_GE, l_cap4);
    x64_mov_imm32(b, X64_R12, 4);
    x64_bind_label(b, l_cap4);
    x64_mov_imm32(b, X64_RCX, 32);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R13, X64_RAX); /* header */
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_call_lbl(b, c->lbl_alloc); /* data_ptr */
    x64_xor_rr32(b, X64_RCX, X64_RCX);
    x64_mov_mem_store(b, X64_R13, 0, X64_RCX);  /* len = 0 */
    x64_mov_mem_store(b, X64_R13, 8, X64_R12);  /* cap */
    x64_mov_mem_store(b, X64_R13, 16, X64_RAX); /* items */
    x64_mov_mem_store(b, X64_R13, 24, X64_RBX); /* elem_kind */
    x64_mov_rr(b, X64_RAX, X64_R13);
    emit_rt_epilogue(b);

    /* array_push(RCX=arr, RDX=val) */
    uint32_t l_no_grow = x64_new_label(b), l_ap_done = x64_new_label(b);
    x64_bind_label(b, c->lbl_array_push);
    emit_rt_prologue(b, 64);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_ap_done);
    x64_mov_rr(b, X64_RBX, X64_RCX); /* arr */
    x64_mov_rr(b, X64_R12, X64_RDX); /* val */
    x64_mov_mem_load(b, X64_R13, X64_RBX, 0); /* len */
    x64_mov_mem_load(b, X64_R14, X64_RBX, 8); /* cap */
    x64_cmp_rr(b, X64_R13, X64_R14);
    x64_jcc_lbl(b, X64_CC_L, l_no_grow);
    /* grow cap * 2 */
    x64_add_rr(b, X64_R14, X64_R14);
    x64_cmp_ri32(b, X64_R14, 8);
    uint32_t l_g8 = x64_new_label(b);
    x64_jcc_lbl(b, X64_CC_GE, l_g8);
    x64_mov_imm32(b, X64_R14, 8);
    x64_bind_label(b, l_g8);
    x64_mov_rr(b, X64_RCX, X64_R14);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rbp_store(b, -48, X64_RAX); /* new_buf */
    x64_mov_rr(b, X64_RCX, X64_RAX);
    x64_mov_mem_load(b, X64_RDX, X64_RBX, 16);
    x64_mov_rr(b, X64_R8, X64_R13);
    x64_mov_imm32(b, X64_RAX, 8);
    x64_imul_rr(b, X64_R8, X64_RAX);
    emit_call_iat(c, c->dll_crt, c->i_memcpy);
    x64_mov_rbp_load(b, X64_RAX, -48);
    x64_mov_mem_store(b, X64_RBX, 16, X64_RAX);
    x64_mov_mem_store(b, X64_RBX, 8, X64_R14);
    x64_bind_label(b, l_no_grow);
    x64_mov_mem_load(b, X64_RAX, X64_RBX, 16);
    x64_mov_rr(b, X64_RCX, X64_R13);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_add_rr(b, X64_RAX, X64_RCX);
    x64_mov_mem_store(b, X64_RAX, 0, X64_R12);
    x64_add_ri32(b, X64_R13, 1);
    x64_mov_mem_store(b, X64_RBX, 0, X64_R13);
    x64_bind_label(b, l_ap_done);
    emit_rt_epilogue(b);

    /* array_get(RCX=arr, RDX=idx) -> RAX */
    uint32_t l_ag_zero = x64_new_label(b);
    x64_bind_label(b, c->lbl_array_get);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_ag_zero);
    x64_cmp_ri32(b, X64_RDX, 0);
    x64_jcc_lbl(b, X64_CC_L, l_ag_zero);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_cmp_rr(b, X64_RDX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_GE, l_ag_zero);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 16);
    x64_mov_imm32(b, X64_R8, 8);
    x64_imul_rr(b, X64_RDX, X64_R8);
    x64_add_rr(b, X64_RAX, X64_RDX);
    x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
    x64_ret(b);
    x64_bind_label(b, l_ag_zero);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_ret(b);

    /* array_set(RCX=arr, RDX=idx, R8=val) */
    uint32_t l_as_done = x64_new_label(b);
    x64_bind_label(b, c->lbl_array_set);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_as_done);
    x64_cmp_ri32(b, X64_RDX, 0);
    x64_jcc_lbl(b, X64_CC_L, l_as_done);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 8);
    x64_cmp_rr(b, X64_RDX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_GE, l_as_done);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 16);
    x64_mov_imm32(b, X64_R9, 8);
    x64_imul_rr(b, X64_RDX, X64_R9);
    x64_add_rr(b, X64_RAX, X64_RDX);
    x64_mov_mem_store(b, X64_RAX, 0, X64_R8);
    x64_bind_label(b, l_as_done);
    x64_ret(b);

    /* array_len(RCX=arr) -> RAX */
    uint32_t l_al_zero = x64_new_label(b);
    x64_bind_label(b, c->lbl_array_len);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_al_zero);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);
    x64_bind_label(b, l_al_zero);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_ret(b);

    /* struct_new(RCX=field_count) -> RAX */
    x64_bind_label(b, c->lbl_struct_new);
    emit_rt_prologue(b, 32);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_call_lbl(b, c->lbl_alloc);
    emit_rt_epilogue(b);

    /* struct_get(RCX=ptr, RDX=field_idx) -> RAX */
    uint32_t l_sg_zero = x64_new_label(b);
    x64_bind_label(b, c->lbl_struct_get);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_sg_zero);
    x64_mov_imm32(b, X64_R8, 8);
    x64_imul_rr(b, X64_RDX, X64_R8);
    x64_add_rr(b, X64_RCX, X64_RDX);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);
    x64_bind_label(b, l_sg_zero);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_ret(b);

    /* struct_set(RCX=ptr, RDX=field_idx, R8=val) */
    uint32_t l_ss_done = x64_new_label(b);
    x64_bind_label(b, c->lbl_struct_set);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_ss_done);
    x64_mov_imm32(b, X64_R9, 8);
    x64_imul_rr(b, X64_RDX, X64_R9);
    x64_add_rr(b, X64_RCX, X64_RDX);
    x64_mov_mem_store(b, X64_RCX, 0, X64_R8);
    x64_bind_label(b, l_ss_done);
    x64_ret(b);

    /* print_array(RCX=arr) */
    uint32_t l_pa_loop = x64_new_label(b), l_pa_end = x64_new_label(b), l_pa_comma = x64_new_label(b);
    x64_bind_label(b, c->lbl_print_array);
    emit_rt_prologue(b, 48);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_imm32(b, X64_RCX, '[');
    x64_mov_rbp_store(b, -48, X64_RCX);
    x64_lea_rbp(b, X64_RCX, -48);
    x64_call_lbl(b, c->lbl_print_cstr);
    x64_test_rr(b, X64_RBX, X64_RBX);
    x64_jcc_lbl(b, X64_CC_E, l_pa_end);
    x64_xor_rr32(b, X64_R12, X64_R12); /* i = 0 */
    x64_mov_mem_load(b, X64_R13, X64_RBX, 0); /* len */
    x64_mov_mem_load(b, X64_R14, X64_RBX, 16); /* items */
    x64_bind_label(b, l_pa_loop);
    x64_cmp_rr(b, X64_R12, X64_R13);
    x64_jcc_lbl(b, X64_CC_GE, l_pa_end);
    x64_test_rr(b, X64_R12, X64_R12);
    x64_jcc_lbl(b, X64_CC_E, l_pa_comma);
    x64_mov_imm32(b, X64_RCX, ',');
    x64_mov_rbp_store(b, -48, X64_RCX);
    x64_lea_rbp(b, X64_RCX, -48);
    x64_call_lbl(b, c->lbl_print_cstr);
    x64_call_lbl(b, c->lbl_print_space);
    x64_bind_label(b, l_pa_comma);
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_add_rr(b, X64_RCX, X64_R14);
    x64_mov_mem_load(b, X64_RCX, X64_RCX, 0);
    x64_call_lbl(b, c->lbl_print_i64);
    x64_add_ri32(b, X64_R12, 1);
    x64_jmp_lbl(b, l_pa_loop);
    x64_bind_label(b, l_pa_end);
    x64_mov_imm32(b, X64_RCX, ']');
    x64_mov_rbp_store(b, -48, X64_RCX);
    x64_lea_rbp(b, X64_RCX, -48);
    x64_call_lbl(b, c->lbl_print_cstr);
    emit_rt_epilogue(b);
}

/* Win32 Unicode File I/O, Stdin ReadLine, Env, Argv, Math, Atomics, Threads */
static void emit_rt_win32_io_and_misc(PeCtx *c) {
    X64Buf *b = &c->code;

    /* file_read(RCX=utf8_path) -> RAX = heap char* ("" on error)
     * Uses MultiByteToWideChar(CP_UTF8) + CreateFileW + GetFileSizeEx + ReadFile + CloseHandle
     * Full Ge'ez/Unicode filename support on Windows 10!
     */
    uint32_t l_fr_fail = x64_new_label(b), l_fr_close = x64_new_label(b);
    x64_bind_label(b, c->lbl_file_read);
    emit_rt_prologue(b, 128);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_fr_fail);
    x64_mov_rr(b, X64_RBX, X64_RCX); /* path */
    /* Allocate 1024*2 bytes wide buffer */
    x64_mov_imm32(b, X64_RCX, 2048);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX); /* wpath */
    /* MultiByteToWideChar(65001, 0, path, -1, wpath, 1024) */
    x64_mov_imm32(b, X64_RCX, 65001);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    x64_mov_rr(b, X64_R8, X64_RBX);
    x64_mov_imm32(b, X64_R9, -1);
    emit_store_rsp(b, 32, X64_R12);
    x64_mov_imm32(b, X64_RAX, 1024);
    emit_store_rsp(b, 40, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_MultiByteToWideChar);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_fr_fail);
    /* CreateFileW(wpath, GENERIC_READ=0x80000000, FILE_SHARE_READ=1, NULL, OPEN_EXISTING=3, 0x80, NULL) */
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, (int32_t)0x80000000u);
    x64_mov_imm32(b, X64_R8, 1);
    x64_xor_rr32(b, X64_R9, X64_R9);
    x64_mov_imm32(b, X64_RAX, 3);
    emit_store_rsp(b, 32, X64_RAX);
    x64_mov_imm32(b, X64_RAX, 0x80);
    emit_store_rsp(b, 40, X64_RAX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 48, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_CreateFileW);
    x64_cmp_ri32(b, X64_RAX, -1);
    x64_jcc_lbl(b, X64_CC_E, l_fr_fail);
    x64_mov_rr(b, X64_R13, X64_RAX); /* handle */
    /* GetFileSizeEx(handle, &size at [rbp-48]) */
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_mov_rbp_store(b, -48, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R13);
    x64_lea_rbp(b, X64_RDX, -48);
    emit_call_iat(c, c->dll_k32, c->i_GetFileSizeEx);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_fr_close);
    x64_mov_rbp_load(b, X64_R14, -48); /* size */
    x64_mov_rr(b, X64_RCX, X64_R14);
    x64_add_ri32(b, X64_RCX, 1);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rbp_store(b, -56, X64_RAX); /* buf */
    /* ReadFile(handle, buf, size, &read_bytes at [rbp-64], NULL) */
    x64_mov_rr(b, X64_RCX, X64_R13);
    x64_mov_rr(b, X64_RDX, X64_RAX);
    x64_mov_rr(b, X64_R8, X64_R14);
    x64_lea_rbp(b, X64_R9, -64);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 32, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_ReadFile);
    x64_mov_rr(b, X64_RCX, X64_R13);
    emit_call_iat(c, c->dll_k32, c->i_CloseHandle);
    x64_mov_rbp_load(b, X64_RAX, -56);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_fr_close);
    x64_mov_rr(b, X64_RCX, X64_R13);
    emit_call_iat(c, c->dll_k32, c->i_CloseHandle);
    x64_bind_label(b, l_fr_fail);
    emit_lea_rdata_off(c, X64_RAX, c->r_empty);
    emit_rt_epilogue(b);

    /* file_write(RCX=utf8_path, RDX=utf8_content) -> RAX = 1 ok / 0 fail */
    uint32_t l_fw_fail = x64_new_label(b);
    x64_bind_label(b, c->lbl_file_write);
    emit_rt_prologue(b, 128);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_fw_fail);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_rr(b, X64_R14, X64_RDX);
    x64_test_rr(b, X64_R14, X64_R14);
    uint32_t l_fw_c = x64_new_label(b);
    x64_jcc_lbl(b, X64_CC_NE, l_fw_c);
    emit_lea_rdata_off(c, X64_R14, c->r_empty);
    x64_bind_label(b, l_fw_c);
    x64_mov_imm32(b, X64_RCX, 2048);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX);
    x64_mov_imm32(b, X64_RCX, 65001);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    x64_mov_rr(b, X64_R8, X64_RBX);
    x64_mov_imm32(b, X64_R9, -1);
    emit_store_rsp(b, 32, X64_R12);
    x64_mov_imm32(b, X64_RAX, 1024);
    emit_store_rsp(b, 40, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_MultiByteToWideChar);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_fw_fail);
    /* CreateFileW(wpath, GENERIC_WRITE=0x40000000, 0, NULL, CREATE_ALWAYS=2, 0x80, NULL) */
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_imm32(b, X64_RDX, 0x40000000);
    x64_xor_rr32(b, X64_R8, X64_R8);
    x64_xor_rr32(b, X64_R9, X64_R9);
    x64_mov_imm32(b, X64_RAX, 2);
    emit_store_rsp(b, 32, X64_RAX);
    x64_mov_imm32(b, X64_RAX, 0x80);
    emit_store_rsp(b, 40, X64_RAX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 48, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_CreateFileW);
    x64_cmp_ri32(b, X64_RAX, -1);
    x64_jcc_lbl(b, X64_CC_E, l_fw_fail);
    x64_mov_rr(b, X64_R13, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R14);
    emit_call_iat(c, c->dll_crt, c->i_strlen);
    x64_mov_rr(b, X64_R8, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R13);
    x64_mov_rr(b, X64_RDX, X64_R14);
    x64_lea_rbp(b, X64_R9, -48);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 32, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_WriteFile);
    x64_mov_rr(b, X64_R12, X64_RAX);
    x64_mov_rr(b, X64_RCX, X64_R13);
    emit_call_iat(c, c->dll_k32, c->i_CloseHandle);
    x64_mov_rr(b, X64_RAX, X64_R12);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_fw_fail);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_rt_epilogue(b);

    /* read_line() -> RAX = heap UTF-8 line (strips \r\n) */
    uint32_t l_rl_loop = x64_new_label(b), l_rl_done = x64_new_label(b), l_rl_skip = x64_new_label(b);
    x64_bind_label(b, c->lbl_read_line);
    emit_rt_prologue(b, 80);
    x64_mov_imm32(b, X64_RCX, 4096);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_RBX, X64_RAX); /* buf */
    x64_xor_rr32(b, X64_R12, X64_R12); /* pos */
    x64_bind_label(b, l_rl_loop);
    x64_cmp_ri32(b, X64_R12, 4094);
    x64_jcc_lbl(b, X64_CC_GE, l_rl_done);
    emit_load_data64(c, X64_RCX, c->d_stdin);
    x64_lea_rbp(b, X64_RDX, -48); /* 1-byte ch */
    x64_mov_imm32(b, X64_R8, 1);
    x64_lea_rbp(b, X64_R9, -56);  /* got */
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_mov_rbp_store(b, -56, X64_RAX);
    emit_store_rsp(b, 32, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_ReadFile);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_rl_done);
    x64_mov_rbp_load(b, X64_RAX, -56);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_rl_done);
    x64_lea_rbp(b, X64_RDX, -48);
    x64_mov_mem8_load_z(b, X64_RAX, X64_RDX);
    x64_cmp_ri32(b, X64_RAX, 10); /* '\n' */
    x64_jcc_lbl(b, X64_CC_E, l_rl_done);
    x64_cmp_ri32(b, X64_RAX, 13); /* '\r' */
    x64_jcc_lbl(b, X64_CC_E, l_rl_skip);
    x64_mov_rr(b, X64_RCX, X64_RBX);
    x64_add_rr(b, X64_RCX, X64_R12);
    x64_mov_mem8_store(b, X64_RCX, X64_RAX);
    x64_add_ri32(b, X64_R12, 1);
    x64_bind_label(b, l_rl_skip);
    x64_jmp_lbl(b, l_rl_loop);
    x64_bind_label(b, l_rl_done);
    x64_mov_rr(b, X64_RCX, X64_RBX);
    x64_add_rr(b, X64_RCX, X64_R12);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_mov_mem8_store(b, X64_RCX, X64_RAX);
    x64_mov_rr(b, X64_RAX, X64_RBX);
    emit_rt_epilogue(b);

    /* env(RCX=utf8_name) -> RAX = heap UTF-8 value ("" if unset) */
    uint32_t l_env_empty = x64_new_label(b);
    x64_bind_label(b, c->lbl_env);
    emit_rt_prologue(b, 80);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_env_empty);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_imm32(b, X64_RCX, 512);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX); /* wname */
    x64_mov_imm32(b, X64_RCX, 65001);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    x64_mov_rr(b, X64_R8, X64_RBX);
    x64_mov_imm32(b, X64_R9, -1);
    emit_store_rsp(b, 32, X64_R12);
    x64_mov_imm32(b, X64_RAX, 256);
    emit_store_rsp(b, 40, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_MultiByteToWideChar);
    x64_mov_imm32(b, X64_RCX, 4096);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R13, X64_RAX); /* wval */
    x64_mov_rr(b, X64_RCX, X64_R12);
    x64_mov_rr(b, X64_RDX, X64_R13);
    x64_mov_imm32(b, X64_R8, 2048);
    emit_call_iat(c, c->dll_k32, c->i_GetEnvironmentVariableW);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_env_empty);
    x64_mov_imm32(b, X64_RCX, 4096);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R14, X64_RAX); /* uval */
    x64_mov_imm32(b, X64_RCX, 65001);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    x64_mov_rr(b, X64_R8, X64_R13);
    x64_mov_imm32(b, X64_R9, -1);
    emit_store_rsp(b, 32, X64_R14);
    x64_mov_imm32(b, X64_RAX, 4096);
    emit_store_rsp(b, 40, X64_RAX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 48, X64_RAX);
    emit_store_rsp(b, 56, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_WideCharToMultiByte);
    x64_mov_rr(b, X64_RAX, X64_R14);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_env_empty);
    emit_lea_rdata_off(c, X64_RAX, c->r_empty);
    emit_rt_epilogue(b);

    /* init_args(): convert GetCommandLineW() -> UTF-8 argc/argv (simple whitespace/quote split) */
    uint32_t l_ia_tok = x64_new_label(b), l_ia_ws = x64_new_label(b), l_ia_done = x64_new_label(b);
    uint32_t l_ia_q = x64_new_label(b), l_ia_scan = x64_new_label(b), l_ia_endtok = x64_new_label(b);
    x64_bind_label(b, c->lbl_init_args);
    emit_rt_prologue(b, 80);
    emit_call_iat(c, c->dll_k32, c->i_GetCommandLineW);
    x64_mov_rr(b, X64_RBX, X64_RAX);
    x64_mov_imm32(b, X64_RCX, 8192);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R12, X64_RAX); /* cmd_utf8 */
    emit_store_data64(c, c->d_cmdline_utf8, X64_R12);
    x64_mov_imm32(b, X64_RCX, 65001);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    x64_mov_rr(b, X64_R8, X64_RBX);
    x64_mov_imm32(b, X64_R9, -1);
    emit_store_rsp(b, 32, X64_R12);
    x64_mov_imm32(b, X64_RAX, 8192);
    emit_store_rsp(b, 40, X64_RAX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 48, X64_RAX);
    emit_store_rsp(b, 56, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_WideCharToMultiByte);
    x64_mov_imm32(b, X64_RCX, 128 * 8);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R13, X64_RAX); /* argv */
    emit_store_data64(c, c->d_argv, X64_R13);
    x64_xor_rr32(b, X64_R14, X64_R14); /* argc */
    x64_mov_rr(b, X64_RBX, X64_R12);   /* p */
    x64_bind_label(b, l_ia_ws);
    x64_mov_mem8_load_z(b, X64_RAX, X64_RBX);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_ia_done);
    x64_cmp_ri32(b, X64_RAX, ' ');
    x64_jcc_lbl(b, X64_CC_E, l_ia_q);
    x64_cmp_ri32(b, X64_RAX, '\t');
    x64_jcc_lbl(b, X64_CC_NE, l_ia_tok);
    x64_bind_label(b, l_ia_q);
    x64_add_ri32(b, X64_RBX, 1);
    x64_jmp_lbl(b, l_ia_ws);
    x64_bind_label(b, l_ia_tok);
    x64_cmp_ri32(b, X64_R14, 127);
    x64_jcc_lbl(b, X64_CC_GE, l_ia_done);
    x64_xor_rr32(b, X64_R8, X64_R8); /* in_quote */
    x64_cmp_ri32(b, X64_RAX, '"');
    uint32_t l_ia_noq = x64_new_label(b);
    x64_jcc_lbl(b, X64_CC_NE, l_ia_noq);
    x64_mov_imm32(b, X64_R8, 1);
    x64_add_ri32(b, X64_RBX, 1);
    x64_bind_label(b, l_ia_noq);
    /* argv[argc++] = p */
    x64_mov_rr(b, X64_RCX, X64_R14);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_add_rr(b, X64_RCX, X64_R13);
    x64_mov_mem_store(b, X64_RCX, 0, X64_RBX);
    x64_add_ri32(b, X64_R14, 1);
    x64_bind_label(b, l_ia_scan);
    x64_mov_mem8_load_z(b, X64_RAX, X64_RBX);
    x64_test_rr(b, X64_RAX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_E, l_ia_done);
    x64_test_rr(b, X64_R8, X64_R8);
    uint32_t l_ia_inq = x64_new_label(b);
    x64_jcc_lbl(b, X64_CC_NE, l_ia_inq);
    x64_cmp_ri32(b, X64_RAX, ' ');
    x64_jcc_lbl(b, X64_CC_E, l_ia_endtok);
    x64_cmp_ri32(b, X64_RAX, '\t');
    x64_jcc_lbl(b, X64_CC_E, l_ia_endtok);
    x64_add_ri32(b, X64_RBX, 1);
    x64_jmp_lbl(b, l_ia_scan);
    x64_bind_label(b, l_ia_inq);
    x64_cmp_ri32(b, X64_RAX, '"');
    x64_jcc_lbl(b, X64_CC_E, l_ia_endtok);
    x64_add_ri32(b, X64_RBX, 1);
    x64_jmp_lbl(b, l_ia_scan);
    x64_bind_label(b, l_ia_endtok);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_mov_mem8_store(b, X64_RBX, X64_RAX);
    x64_add_ri32(b, X64_RBX, 1);
    x64_jmp_lbl(b, l_ia_ws);
    x64_bind_label(b, l_ia_done);
    emit_store_data64(c, c->d_argc, X64_R14);
    emit_rt_epilogue(b);

    /* argc() -> RAX */
    x64_bind_label(b, c->lbl_argc);
    emit_load_data64(c, X64_RAX, c->d_argc);
    x64_ret(b);

    /* argv(RCX=idx) -> RAX */
    uint32_t l_av_empty = x64_new_label(b);
    x64_bind_label(b, c->lbl_argv);
    x64_cmp_ri32(b, X64_RCX, 0);
    x64_jcc_lbl(b, X64_CC_L, l_av_empty);
    emit_load_data64(c, X64_RAX, c->d_argc);
    x64_cmp_rr(b, X64_RCX, X64_RAX);
    x64_jcc_lbl(b, X64_CC_GE, l_av_empty);
    emit_load_data64(c, X64_RAX, c->d_argv);
    x64_mov_imm32(b, X64_RDX, 8);
    x64_imul_rr(b, X64_RCX, X64_RDX);
    x64_add_rr(b, X64_RAX, X64_RCX);
    x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
    x64_ret(b);
    x64_bind_label(b, l_av_empty);
    emit_lea_rdata_off(c, X64_RAX, c->r_empty);
    x64_ret(b);

    /* mem counters */
    x64_bind_label(b, c->lbl_mem_alloc_count); emit_load_data64(c, X64_RAX, c->d_alloc_count); x64_ret(b);
    x64_bind_label(b, c->lbl_mem_free_count);  emit_load_data64(c, X64_RAX, c->d_free_count);  x64_ret(b);
    x64_bind_label(b, c->lbl_mem_live_bytes);  emit_load_data64(c, X64_RAX, c->d_live_bytes);  x64_ret(b);
    x64_bind_label(b, c->lbl_mem_peak_bytes);  emit_load_data64(c, X64_RAX, c->d_peak_bytes);  x64_ret(b);

    /* sqrt(XMM0) -> XMM0 */
    x64_bind_label(b, c->lbl_sqrt);
    emit_rt_prologue(b, 32);
    emit_call_iat(c, c->dll_crt, c->i_sqrt);
    emit_rt_epilogue(b);

    /* f_to_i(XMM0) -> RAX */
    x64_bind_label(b, c->lbl_f_to_i);
    x64_cvttsd2si(b, X64_RAX, X64_XMM0);
    x64_ret(b);

    /* i_to_f(RCX) -> XMM0 */
    x64_bind_label(b, c->lbl_i_to_f);
    x64_cvtsi2sd(b, X64_XMM0, X64_RCX);
    x64_ret(b);

    /* abs(RCX) */
    uint32_t l_abs_pos = x64_new_label(b);
    x64_bind_label(b, c->lbl_abs);
    x64_mov_rr(b, X64_RAX, X64_RCX);
    x64_cmp_ri32(b, X64_RAX, 0);
    x64_jcc_lbl(b, X64_CC_GE, l_abs_pos);
    x64_neg(b, X64_RAX);
    x64_bind_label(b, l_abs_pos);
    x64_ret(b);

    /* min(RCX, RDX) */
    uint32_t l_min_a = x64_new_label(b);
    x64_bind_label(b, c->lbl_min);
    x64_mov_rr(b, X64_RAX, X64_RCX);
    x64_cmp_rr(b, X64_RCX, X64_RDX);
    x64_jcc_lbl(b, X64_CC_LE, l_min_a);
    x64_mov_rr(b, X64_RAX, X64_RDX);
    x64_bind_label(b, l_min_a);
    x64_ret(b);

    /* max(RCX, RDX) */
    uint32_t l_max_a = x64_new_label(b);
    x64_bind_label(b, c->lbl_max);
    x64_mov_rr(b, X64_RAX, X64_RCX);
    x64_cmp_rr(b, X64_RCX, X64_RDX);
    x64_jcc_lbl(b, X64_CC_GE, l_max_a);
    x64_mov_rr(b, X64_RAX, X64_RDX);
    x64_bind_label(b, l_max_a);
    x64_ret(b);

    /* memcpy(RCX, RDX, R8) */
    x64_bind_label(b, c->lbl_memcpy);
    emit_rt_prologue(b, 32);
    emit_call_iat(c, c->dll_crt, c->i_memcpy);
    emit_rt_epilogue(b);

    /* div_check(RCX=divisor) */
    uint32_t l_dc_ok = x64_new_label(b);
    x64_bind_label(b, c->lbl_div_check);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_NE, l_dc_ok);
    emit_rt_prologue(b, 32);
    emit_lea_rdata_off(c, X64_RCX, c->r_div_zero_msg);
    x64_call_lbl(b, c->lbl_print_cstr);
    x64_mov_imm32(b, X64_RCX, 1);
    emit_call_iat(c, c->dll_k32, c->i_ExitProcess);
    x64_bind_label(b, l_dc_ok);
    x64_ret(b);

    /* mem_read/write */
    x64_bind_label(b, c->lbl_mem_read8);  x64_mov_mem8_load_z(b, X64_RAX, X64_RCX); x64_ret(b);
    x64_bind_label(b, c->lbl_mem_read64); x64_mov_mem_load(b, X64_RAX, X64_RCX, 0); x64_ret(b);
    x64_bind_label(b, c->lbl_mem_write8); x64_mov_mem8_store(b, X64_RCX, X64_RDX);  x64_ret(b);
    x64_bind_label(b, c->lbl_mem_write64);x64_mov_mem_store(b, X64_RCX, 0, X64_RDX); x64_ret(b);

    /* atomics */
    x64_bind_label(b, c->lbl_atomic_load);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    emit_mfence(b);
    x64_ret(b);

    x64_bind_label(b, c->lbl_atomic_store);
    emit_mfence(b);
    x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
    emit_mfence(b);
    x64_ret(b);

    x64_bind_label(b, c->lbl_atomic_add);
    x64_mov_rr(b, X64_RAX, X64_RDX);
    emit_lock_xadd64(b, X64_RCX, X64_RAX);
    x64_ret(b);

    x64_bind_label(b, c->lbl_atomic_cas);
    /* RCX=ptr, RDX=expected, R8=desired -> RAX = old */
    x64_mov_rr(b, X64_RAX, X64_RDX);
    emit_lock_cmpxchg64(b, X64_RCX, X64_R8);
    x64_ret(b);

    /* thread_trampoline(RCX=ctx{fn,arg,ret}) -> EAX=0 */
    x64_bind_label(b, c->lbl_thread_trampoline);
    emit_rt_prologue(b, 32);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_mem_load(b, X64_RAX, X64_RBX, 0);
    x64_mov_mem_load(b, X64_RCX, X64_RBX, 8);
    x64_call_reg(b, X64_RAX);
    x64_mov_mem_store(b, X64_RBX, 16, X64_RAX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_rt_epilogue(b);

    /* thread_spawn(RCX=fn, RDX=arg) -> RAX = ctx_handle{fn,arg,ret,hThread} */
    x64_bind_label(b, c->lbl_thread_spawn);
    emit_rt_prologue(b, 64);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_rr(b, X64_R12, X64_RDX);
    x64_mov_imm32(b, X64_RCX, 32);
    x64_call_lbl(b, c->lbl_alloc);
    x64_mov_rr(b, X64_R13, X64_RAX);
    x64_mov_mem_store(b, X64_R13, 0, X64_RBX);
    x64_mov_mem_store(b, X64_R13, 8, X64_R12);
    /* CreateThread(NULL, 0, trampoline, ctx, 0, NULL) */
    x64_xor_rr32(b, X64_RCX, X64_RCX);
    x64_xor_rr32(b, X64_RDX, X64_RDX);
    x64_lea_lbl(b, X64_R8, c->lbl_thread_trampoline);
    x64_mov_rr(b, X64_R9, X64_R13);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_store_rsp(b, 32, X64_RAX);
    emit_store_rsp(b, 40, X64_RAX);
    emit_call_iat(c, c->dll_k32, c->i_CreateThread);
    x64_mov_mem_store(b, X64_R13, 24, X64_RAX);
    x64_mov_rr(b, X64_RAX, X64_R13);
    emit_rt_epilogue(b);

    /* thread_join(RCX=ctx) -> RAX = ret_val */
    uint32_t l_tj_zero = x64_new_label(b);
    x64_bind_label(b, c->lbl_thread_join);
    emit_rt_prologue(b, 32);
    x64_test_rr(b, X64_RCX, X64_RCX);
    x64_jcc_lbl(b, X64_CC_E, l_tj_zero);
    x64_mov_rr(b, X64_RBX, X64_RCX);
    x64_mov_mem_load(b, X64_RCX, X64_RBX, 24);
    x64_mov_imm32(b, X64_RDX, -1); /* INFINITE */
    emit_call_iat(c, c->dll_k32, c->i_WaitForSingleObject);
    x64_mov_mem_load(b, X64_RCX, X64_RBX, 24);
    emit_call_iat(c, c->dll_k32, c->i_CloseHandle);
    x64_mov_mem_load(b, X64_RAX, X64_RBX, 16);
    emit_rt_epilogue(b);
    x64_bind_label(b, l_tj_zero);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    emit_rt_epilogue(b);
}

/* ==================== IR Function Compilation (Win64 ABI) ==================== */

static int op_slot_off(const IRFunction *fn, const IROperand *op) {
    /* First 32 bytes below RBP hold saved RBX, R12, R13, R14 */
    if (op->kind == OP_VAR)  return -32 - 8 * (op->as.var.slot_id + 1);
    if (op->kind == OP_TEMP) return -32 - 8 * (fn->local_count + op->as.temp_id + 1);
    return 0;
}

static bool is_float_type(IRType t) {
    return t == IR_TY_F32 || t == IR_TY_F64;
}

static bool is_unsigned_type(IRType t) {
    return t == IR_TY_U8 || t == IR_TY_U16 || t == IR_TY_U32 || t == IR_TY_U64 || t == IR_TY_PTR;
}

static uint32_t find_func_label(const PeCtx *c, const char *name) {
    if (!name) return UINT32_MAX;
    for (size_t i = 0; i < c->mod->function_count; i++) {
        const IRFunction *f = &c->mod->functions[i];
        if ((f->name && strcmp(f->name, name) == 0) ||
            (f->asm_name && strcmp(f->asm_name, name) == 0) ||
            (f->export_name && strcmp(f->export_name, name) == 0)) {
            return c->fn_labels[i];
        }
    }
    return UINT32_MAX;
}

static uint32_t find_global_data_off(const PeCtx *c, const char *name) {
    if (!name) return UINT32_MAX;
    for (size_t i = 0; i < c->mod->global_count; i++) {
        const IRGlobal *g = &c->mod->globals[i];
        if ((g->name && strcmp(g->name, name) == 0) ||
            (g->asm_name && strcmp(g->asm_name, name) == 0)) {
            return c->global_data_offs[i];
        }
    }
    return UINT32_MAX;
}

static void emit_load_op(PeCtx *c, const IRFunction *fn, const IROperand *op, X64Reg dst) {
    X64Buf *b = &c->code;
    switch (op->kind) {
        case OP_NONE:
            x64_xor_rr32(b, dst, dst);
            break;
        case OP_IMM_I64:
            if (op->as.imm_i64 == 0) x64_xor_rr32(b, dst, dst);
            else x64_mov_imm64(b, dst, op->as.imm_i64);
            break;
        case OP_IMM_F64:
            if (op->type == IR_TY_F32) {
                float fv = (float)op->as.imm_f64;
                uint32_t bits = 0;
                memcpy(&bits, &fv, 4);
                x64_mov_imm64(b, dst, (int64_t)(uint64_t)bits);
            } else {
                uint64_t bits = 0;
                memcpy(&bits, &op->as.imm_f64, 8);
                x64_mov_imm64(b, dst, (int64_t)bits);
            }
            break;
        case OP_IMM_STR: {
            uint32_t idx = (uint32_t)op->as.str_id;
            uint32_t ro = (idx < c->mod->string_count) ? c->str_ro_offs[idx] : c->r_empty;
            emit_lea_rdata_off(c, dst, ro);
            break;
        }
        case OP_VAR:
        case OP_TEMP:
            x64_mov_rbp_load(b, dst, op_slot_off(fn, op));
            break;
    }
}

static void emit_store_op(PeCtx *c, const IRFunction *fn, const IROperand *op, X64Reg src) {
    if (op->kind == OP_VAR || op->kind == OP_TEMP) {
        x64_mov_rbp_store(&c->code, op_slot_off(fn, op), src);
    }
}

static void emit_to_str_rax(PeCtx *c, const IRFunction *fn, const IROperand *op) {
    X64Buf *b = &c->code;
    if (op->type == IR_TY_STR) {
        emit_load_op(c, fn, op, X64_RAX);
    } else if (op->type == IR_TY_F32) {
        emit_load_op(c, fn, op, X64_RAX);
        x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
        x64_cvtss2sd(b, X64_XMM0, X64_XMM0);
        x64_call_lbl(b, c->lbl_f64_to_str);
    } else if (op->type == IR_TY_F64) {
        emit_load_op(c, fn, op, X64_RAX);
        emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
        x64_call_lbl(b, c->lbl_f64_to_str);
    } else if (op->type == IR_TY_BOOL) {
        emit_load_op(c, fn, op, X64_RAX);
        uint32_t l_f = x64_new_label(b), l_d = x64_new_label(b);
        x64_test_rr(b, X64_RAX, X64_RAX);
        x64_jcc_lbl(b, X64_CC_E, l_f);
        emit_lea_rdata_off(c, X64_RAX, c->r_true);
        x64_jmp_lbl(b, l_d);
        x64_bind_label(b, l_f);
        emit_lea_rdata_off(c, X64_RAX, c->r_false);
        x64_bind_label(b, l_d);
    } else {
        emit_load_op(c, fn, op, X64_RCX);
        x64_call_lbl(b, c->lbl_i64_to_str);
    }
}

static uint32_t map_rt_call_label(const PeCtx *c, const char *name) {
    if (!name) return UINT32_MAX;
    if (strcmp(name, "aksum_rt_alloc") == 0 || strcmp(name, "__ak_alloc") == 0) return c->lbl_alloc;
    if (strcmp(name, "aksum_rt_free") == 0 || strcmp(name, "__ak_free") == 0) return c->lbl_free;
    if (strcmp(name, "aksum_rt_mem_alloc_count") == 0 || strcmp(name, "__ak_mem_alloc_count") == 0) return c->lbl_mem_alloc_count;
    if (strcmp(name, "aksum_rt_mem_free_count") == 0 || strcmp(name, "__ak_mem_free_count") == 0) return c->lbl_mem_free_count;
    if (strcmp(name, "aksum_rt_mem_live_bytes") == 0 || strcmp(name, "__ak_mem_live_bytes") == 0) return c->lbl_mem_live_bytes;
    if (strcmp(name, "aksum_rt_mem_peak_bytes") == 0 || strcmp(name, "__ak_mem_peak_bytes") == 0) return c->lbl_mem_peak_bytes;
    if (strcmp(name, "aksum_rt_i64_to_str") == 0 || strcmp(name, "__ak_i_to_str") == 0) return c->lbl_i64_to_str;
    if (strcmp(name, "aksum_rt_f_to_str") == 0 || strcmp(name, "__ak_f_to_str") == 0) return c->lbl_f64_to_str;
    if (strcmp(name, "aksum_rt_ptr_to_str") == 0 || strcmp(name, "__ak_ptr_to_str") == 0) return c->lbl_ptr_to_str;
    if (strcmp(name, "aksum_rt_str_len") == 0) return c->lbl_str_len;
    if (strcmp(name, "aksum_rt_str_byte_len") == 0 || strcmp(name, "__ak_str_byte_len") == 0) return c->lbl_str_byte_len;
    if (strcmp(name, "aksum_rt_str_char_at") == 0) return c->lbl_str_char_at;
    if (strcmp(name, "aksum_rt_str_concat") == 0) return c->lbl_str_concat;
    if (strcmp(name, "aksum_rt_str_eq") == 0) return c->lbl_str_eq;
    if (strcmp(name, "aksum_rt_to_geez_num") == 0) return c->lbl_to_geez_num;
    if (strcmp(name, "aksum_rt_array_len") == 0) return c->lbl_array_len;
    if (strcmp(name, "aksum_rt_file_read") == 0) return c->lbl_file_read;
    if (strcmp(name, "aksum_rt_file_write") == 0) return c->lbl_file_write;
    if (strcmp(name, "aksum_rt_read_line") == 0) return c->lbl_read_line;
    if (strcmp(name, "__ak_env") == 0) return c->lbl_env;
    if (strcmp(name, "aksum_rt_argc") == 0 || strcmp(name, "__ak_argc") == 0) return c->lbl_argc;
    if (strcmp(name, "aksum_rt_argv") == 0 || strcmp(name, "__ak_argv") == 0) return c->lbl_argv;
    if (strcmp(name, "aksum_rt_sqrt") == 0 || strcmp(name, "__ak_sqrt") == 0) return c->lbl_sqrt;
    if (strcmp(name, "aksum_rt_f_to_i") == 0 || strcmp(name, "__ak_f_to_i") == 0) return c->lbl_f_to_i;
    if (strcmp(name, "aksum_rt_i_to_f") == 0 || strcmp(name, "__ak_i_to_f") == 0) return c->lbl_i_to_f;
    if (strcmp(name, "aksum_rt_print_array") == 0) return c->lbl_print_array;
    if (strcmp(name, "aksum_rt_abs") == 0) return c->lbl_abs;
    if (strcmp(name, "aksum_rt_min") == 0) return c->lbl_min;
    if (strcmp(name, "aksum_rt_max") == 0) return c->lbl_max;
    if (strcmp(name, "aksum_rt_memcpy") == 0) return c->lbl_memcpy;
    if (strcmp(name, "aksum_rt_div_check") == 0) return c->lbl_div_check;
    if (strcmp(name, "aksum_rt_mem_read8") == 0 || strcmp(name, "__ak_mem_read8") == 0) return c->lbl_mem_read8;
    if (strcmp(name, "aksum_rt_mem_read64") == 0 || strcmp(name, "__ak_mem_read64") == 0) return c->lbl_mem_read64;
    if (strcmp(name, "aksum_rt_mem_write8") == 0 || strcmp(name, "__ak_mem_write8") == 0) return c->lbl_mem_write8;
    if (strcmp(name, "aksum_rt_mem_write64") == 0 || strcmp(name, "__ak_mem_write64") == 0) return c->lbl_mem_write64;
    if (strcmp(name, "aksum_rt_atomic_load") == 0 || strcmp(name, "__ak_atomic_load") == 0) return c->lbl_atomic_load;
    if (strcmp(name, "aksum_rt_atomic_store") == 0 || strcmp(name, "__ak_atomic_store") == 0) return c->lbl_atomic_store;
    if (strcmp(name, "aksum_rt_atomic_add") == 0 || strcmp(name, "__ak_atomic_add") == 0) return c->lbl_atomic_add;
    if (strcmp(name, "aksum_rt_atomic_cas") == 0 || strcmp(name, "__ak_atomic_cas") == 0) return c->lbl_atomic_cas;
    if (strcmp(name, "aksum_rt_thread_spawn") == 0 || strcmp(name, "__ak_thread_spawn") == 0) return c->lbl_thread_spawn;
    if (strcmp(name, "aksum_rt_thread_join") == 0 || strcmp(name, "__ak_thread_join") == 0) return c->lbl_thread_join;
    return UINT32_MAX;
}

static bool compile_function(PeCtx *c, size_t fn_idx, DiagList *diags) {
    const IRFunction *fn = &c->mod->functions[fn_idx];
    X64Buf *b = &c->code;
    static const X64Reg w_int_regs[4] = { X64_RCX, X64_RDX, X64_R8, X64_R9 };
    static const X64Xmm w_xmm_regs[4] = { X64_XMM0, X64_XMM1, X64_XMM2, X64_XMM3 };

    int max_args = 4;
    for (size_t bi = 0; bi < fn->block_count; bi++) {
        for (size_t ii = 0; ii < fn->blocks[bi].inst_count; ii++) {
            const IRInst *ins = &fn->blocks[bi].insts[ii];
            if ((ins->opcode == IR_CALL || ins->opcode == IR_CALL_INDIRECT) && ins->call_argc > max_args) {
                max_args = ins->call_argc;
            }
        }
    }

    int locals_bytes = (fn->local_count + fn->temp_count + 4) * 8;
    int32_t scratch_off = -32 - locals_bytes + 16;
    int out_shadow_bytes = max_args * 8;
    if (out_shadow_bytes < 32) out_shadow_bytes = 32;
    int32_t frame_sz = (locals_bytes + out_shadow_bytes + 15) & ~15;

    x64_bind_label(b, c->fn_labels[fn_idx]);
    x64_push(b, X64_RBP);
    x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_push(b, X64_RBX);
    x64_push(b, X64_R12);
    x64_push(b, X64_R13);
    x64_push(b, X64_R14);
    x64_sub_ri32(b, X64_RSP, frame_sz);

    /* Incoming Win64 parameters -> local slots */
    for (int pi = 0; pi < fn->param_count; pi++) {
        int slot = fn->param_slots ? fn->param_slots[pi] : pi;
        int32_t dst_off = -32 - 8 * (slot + 1);
        IRType pt = fn->param_types ? fn->param_types[pi] : IR_TY_I64;
        if (pi < 4) {
            if (pt == IR_TY_F32) {
                x64_movd_r_xmm(b, X64_RAX, w_xmm_regs[pi]);
                x64_mov_rbp_store(b, dst_off, X64_RAX);
            } else if (pt == IR_TY_F64) {
                emit_mov_r_xmm(b, X64_RAX, w_xmm_regs[pi]);
                x64_mov_rbp_store(b, dst_off, X64_RAX);
            } else {
                x64_mov_rbp_store(b, dst_off, w_int_regs[pi]);
            }
        } else {
            /* Win64 caller placed arg pi at [rbp + 16 + 32 + 8*(pi-4)] */
            int32_t src_off = 16 + 32 + 8 * (pi - 4);
            x64_mov_rbp_load(b, X64_RAX, src_off);
            x64_mov_rbp_store(b, dst_off, X64_RAX);
        }
    }

    /* Block labels */
    uint32_t *bb_lbls = (uint32_t *)ak_calloc(fn->block_count ? fn->block_count : 1, sizeof(uint32_t));
    for (size_t bi = 0; bi < fn->block_count; bi++) bb_lbls[bi] = x64_new_label(b);

    IROperand pending_args[64];
    int pending_argc = 0;
    int32_t stack_alloc_cursor = 0; /* bump not used; dynamic HeapAlloc for simplicity */
    (void)stack_alloc_cursor;

    for (size_t bi = 0; bi < fn->block_count; bi++) {
        const IRBasicBlock *bb = &fn->blocks[bi];
        x64_bind_label(b, bb_lbls[bi]);
        for (size_t ii = 0; ii < bb->inst_count; ii++) {
            const IRInst *ins = &bb->insts[ii];
            switch (ins->opcode) {
                case IR_MOV:
                case IR_PHI:
                    if (ins->opcode == IR_MOV) {
                        emit_load_op(c, fn, &ins->src1, X64_RAX);
                        emit_store_op(c, fn, &ins->dest, X64_RAX);
                    }
                    break;

                case IR_ADD:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_add_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_SUB:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_sub_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_MUL:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_imul_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_DIV:
                case IR_MOD:
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_call_lbl(b, c->lbl_div_check);
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_cqo(b);
                    x64_idiv_r(b, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, ins->opcode == IR_DIV ? X64_RAX : X64_RDX);
                    break;
                case IR_UDIV:
                case IR_UMOD:
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_call_lbl(b, c->lbl_div_check);
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_xor_rr32(b, X64_RDX, X64_RDX);
                    x64_div_r(b, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, ins->opcode == IR_UDIV ? X64_RAX : X64_RDX);
                    break;

                case IR_FADD:
                case IR_FSUB:
                case IR_FMUL:
                case IR_FDIV: {
                    bool is_f32 = (ins->dest.type == IR_TY_F32 || ins->src1.type == IR_TY_F32);
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    if (is_f32) {
                        x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
                        x64_movd_xmm_r(b, X64_XMM1, X64_RCX);
                        if (ins->opcode == IR_FADD) x64_addss(b, X64_XMM0, X64_XMM1);
                        else if (ins->opcode == IR_FSUB) x64_subss(b, X64_XMM0, X64_XMM1);
                        else if (ins->opcode == IR_FMUL) x64_mulss(b, X64_XMM0, X64_XMM1);
                        else x64_divss(b, X64_XMM0, X64_XMM1);
                        x64_movd_r_xmm(b, X64_RAX, X64_XMM0);
                    } else {
                        emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
                        emit_mov_xmm_r(b, X64_XMM1, X64_RCX);
                        if (ins->opcode == IR_FADD) x64_addsd(b, X64_XMM0, X64_XMM1);
                        else if (ins->opcode == IR_FSUB) x64_subsd(b, X64_XMM0, X64_XMM1);
                        else if (ins->opcode == IR_FMUL) x64_mulsd(b, X64_XMM0, X64_XMM1);
                        else x64_divsd(b, X64_XMM0, X64_XMM1);
                        emit_mov_r_xmm(b, X64_RAX, X64_XMM0);
                    }
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }

                case IR_BIT_AND:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_and_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_BIT_OR:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_or_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_BIT_XOR:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_xor_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_SHL:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_shl_cl(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_SHR:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_sar_cl(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_USHR:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_shr_cl(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;

                case IR_EQ: case IR_NEQ:
                case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
                case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE: {
                    if ((ins->opcode == IR_EQ || ins->opcode == IR_NEQ) &&
                        ins->src1.type == IR_TY_STR && ins->src2.type == IR_TY_STR) {
                        emit_load_op(c, fn, &ins->src1, X64_RCX);
                        emit_load_op(c, fn, &ins->src2, X64_RDX);
                        x64_call_lbl(b, c->lbl_str_eq);
                        if (ins->opcode == IR_NEQ) {
                            x64_test_rr(b, X64_RAX, X64_RAX);
                            x64_setcc_al(b, X64_CC_E);
                            x64_movzbq_r_al(b, X64_RAX);
                        }
                        emit_store_op(c, fn, &ins->dest, X64_RAX);
                        break;
                    }
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    x64_cmp_rr(b, X64_RAX, X64_RCX);
                    X64CC cc = X64_CC_E;
                    if (ins->opcode == IR_NEQ) cc = X64_CC_NE;
                    else if (ins->opcode == IR_LT) cc = X64_CC_L;
                    else if (ins->opcode == IR_LTE) cc = X64_CC_LE;
                    else if (ins->opcode == IR_GT) cc = X64_CC_G;
                    else if (ins->opcode == IR_GTE) cc = X64_CC_GE;
                    else if (ins->opcode == IR_ULT) cc = X64_CC_B;
                    else if (ins->opcode == IR_ULTE) cc = X64_CC_BE;
                    else if (ins->opcode == IR_UGT) cc = X64_CC_A;
                    else if (ins->opcode == IR_UGTE) cc = X64_CC_AE;
                    x64_setcc_al(b, cc);
                    x64_movzbq_r_al(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }

                case IR_FEQ: case IR_FNEQ: case IR_FLT: case IR_FLTE: case IR_FGT: case IR_FGTE: {
                    bool is_f32 = (ins->src1.type == IR_TY_F32 || ins->src2.type == IR_TY_F32);
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    emit_load_op(c, fn, &ins->src2, X64_RCX);
                    if (is_f32) {
                        x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
                        x64_movd_xmm_r(b, X64_XMM1, X64_RCX);
                        if (ins->opcode == IR_FLT || ins->opcode == IR_FLTE) x64_ucomiss(b, X64_XMM1, X64_XMM0);
                        else x64_ucomiss(b, X64_XMM0, X64_XMM1);
                    } else {
                        emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
                        emit_mov_xmm_r(b, X64_XMM1, X64_RCX);
                        if (ins->opcode == IR_FLT || ins->opcode == IR_FLTE) x64_ucomisd(b, X64_XMM1, X64_XMM0);
                        else x64_ucomisd(b, X64_XMM0, X64_XMM1);
                    }
                    if (ins->opcode == IR_FEQ) {
                        x64_setcc_al(b, X64_CC_E); x64_setcc_cl(b, X64_CC_NP); x64_andb_al_cl(b);
                    } else if (ins->opcode == IR_FNEQ) {
                        x64_setcc_al(b, X64_CC_NE); x64_setcc_cl(b, X64_CC_P); x64_orb_al_cl(b);
                    } else if (ins->opcode == IR_FLT || ins->opcode == IR_FGT) {
                        x64_setcc_al(b, X64_CC_A);
                    } else {
                        x64_setcc_al(b, X64_CC_AE);
                    }
                    x64_movzbq_r_al(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }

                case IR_NEG:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    x64_neg(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_FNEG:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    if (ins->dest.type == IR_TY_F32) x64_mov_imm64(b, X64_RCX, 0x80000000LL);
                    else x64_mov_imm64(b, X64_RCX, (int64_t)0x8000000000000000ULL);
                    x64_xor_rr(b, X64_RAX, X64_RCX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_NOT:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    x64_test_rr(b, X64_RAX, X64_RAX);
                    x64_setcc_al(b, X64_CC_E);
                    x64_movzbq_r_al(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_BIT_NOT:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    x64_not(b, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;

                case IR_CAST: {
                    IRType st = ins->src1.type, dt = ins->dest.type;
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    if (is_float_type(dt) && !is_float_type(st)) {
                        x64_cvtsi2sd(b, X64_XMM0, X64_RAX);
                        if (dt == IR_TY_F32) { x64_cvtsd2ss(b, X64_XMM0, X64_XMM0); x64_movd_r_xmm(b, X64_RAX, X64_XMM0); }
                        else emit_mov_r_xmm(b, X64_RAX, X64_XMM0);
                    } else if (!is_float_type(dt) && is_float_type(st)) {
                        if (st == IR_TY_F32) { x64_movd_xmm_r(b, X64_XMM0, X64_RAX); x64_cvtss2sd(b, X64_XMM0, X64_XMM0); }
                        else emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
                        x64_cvttsd2si(b, X64_RAX, X64_XMM0);
                    } else if (dt == IR_TY_F32 && st == IR_TY_F64) {
                        emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
                        x64_cvtsd2ss(b, X64_XMM0, X64_XMM0);
                        x64_movd_r_xmm(b, X64_RAX, X64_XMM0);
                    } else if (dt == IR_TY_F64 && st == IR_TY_F32) {
                        x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
                        x64_cvtss2sd(b, X64_XMM0, X64_XMM0);
                        emit_mov_r_xmm(b, X64_RAX, X64_XMM0);
                    } else if (dt == IR_TY_I8) x64_movsxb_rr(b, X64_RAX, X64_RAX);
                    else if (dt == IR_TY_U8) x64_movzxb_rr(b, X64_RAX, X64_RAX);
                    else if (dt == IR_TY_I16) x64_movsxw_rr(b, X64_RAX, X64_RAX);
                    else if (dt == IR_TY_U16) x64_movzxw_rr(b, X64_RAX, X64_RAX);
                    else if (dt == IR_TY_I32) x64_movsxd_rr(b, X64_RAX, X64_RAX);
                    else if (dt == IR_TY_U32) x64_mov_rr32(b, X64_RAX, X64_RAX);
                    else if (dt == IR_TY_BOOL) { x64_test_rr(b, X64_RAX, X64_RAX); x64_setcc_al(b, X64_CC_NE); x64_movzbq_r_al(b, X64_RAX); }
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }

                case IR_STR_CONCAT:
                    emit_to_str_rax(c, fn, &ins->src1);
                    x64_mov_rbp_store(b, scratch_off, X64_RAX);
                    emit_to_str_rax(c, fn, &ins->src2);
                    x64_mov_rr(b, X64_RDX, X64_RAX);
                    x64_mov_rbp_load(b, X64_RCX, scratch_off);
                    x64_call_lbl(b, c->lbl_str_concat);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;

                case IR_ARRAY_NEW:
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    emit_load_op(c, fn, &ins->src2, X64_RDX);
                    x64_call_lbl(b, c->lbl_array_new);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_ARRAY_PUSH:
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    emit_load_op(c, fn, &ins->src2, X64_RDX);
                    x64_call_lbl(b, c->lbl_array_push);
                    break;
                case IR_ARRAY_GET:
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    emit_load_op(c, fn, &ins->src2, X64_RDX);
                    x64_call_lbl(b, c->lbl_array_get);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_ARRAY_SET:
                    emit_load_op(c, fn, &ins->dest, X64_RCX);
                    emit_load_op(c, fn, &ins->src1, X64_RDX);
                    emit_load_op(c, fn, &ins->src2, X64_R8);
                    x64_call_lbl(b, c->lbl_array_set);
                    break;

                case IR_STRUCT_NEW:
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    x64_call_lbl(b, c->lbl_struct_new);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_STRUCT_GET:
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    emit_load_op(c, fn, &ins->src2, X64_RDX);
                    x64_call_lbl(b, c->lbl_struct_get);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                case IR_STRUCT_SET:
                    emit_load_op(c, fn, &ins->dest, X64_RCX);
                    emit_load_op(c, fn, &ins->src1, X64_RDX);
                    emit_load_op(c, fn, &ins->src2, X64_R8);
                    x64_call_lbl(b, c->lbl_struct_set);
                    break;

                case IR_ADDR_OF:
                    if (ins->src1.kind == OP_VAR || ins->src1.kind == OP_TEMP) {
                        x64_lea_rbp(b, X64_RAX, op_slot_off(fn, &ins->src1));
                    } else {
                        x64_xor_rr32(b, X64_RAX, X64_RAX);
                    }
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;

                case IR_STACK_ALLOC:
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    x64_call_lbl(b, c->lbl_alloc);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;

                case IR_LOAD:
                case IR_VLOAD: {
                    emit_load_op(c, fn, &ins->src1, X64_RCX);
                    int32_t disp = 0;
                    if (ins->src2.kind == OP_IMM_I64 &&
                        ins->src2.as.imm_i64 >= INT32_MIN && ins->src2.as.imm_i64 <= INT32_MAX) {
                        disp = (int32_t)ins->src2.as.imm_i64;
                    } else if (ins->src2.kind != OP_NONE) {
                        emit_load_op(c, fn, &ins->src2, X64_RAX);
                        x64_add_rr(b, X64_RCX, X64_RAX);
                    }
                    IRType t = ins->dest.type;
                    if (t == IR_TY_I8) x64_mov_mem8_load_s_disp(b, X64_RAX, X64_RCX, disp);
                    else if (t == IR_TY_U8 || t == IR_TY_BOOL) x64_mov_mem8_load_z_disp(b, X64_RAX, X64_RCX, disp);
                    else if (t == IR_TY_I16) x64_mov_mem16_load_s(b, X64_RAX, X64_RCX, disp);
                    else if (t == IR_TY_U16) x64_mov_mem16_load_z(b, X64_RAX, X64_RCX, disp);
                    else if (t == IR_TY_I32) x64_mov_mem32_load_s(b, X64_RAX, X64_RCX, disp);
                    else if (t == IR_TY_U32 || t == IR_TY_F32) x64_mov_mem32_load_z(b, X64_RAX, X64_RCX, disp);
                    else x64_mov_mem_load(b, X64_RAX, X64_RCX, disp);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }

                case IR_STORE:
                case IR_VSTORE: {
                    emit_load_op(c, fn, &ins->dest, X64_RCX);
                    int32_t disp = 0;
                    if (ins->src1.kind == OP_IMM_I64 &&
                        ins->src1.as.imm_i64 >= INT32_MIN && ins->src1.as.imm_i64 <= INT32_MAX) {
                        disp = (int32_t)ins->src1.as.imm_i64;
                    } else if (ins->src1.kind != OP_NONE) {
                        emit_load_op(c, fn, &ins->src1, X64_RDX);
                        x64_add_rr(b, X64_RCX, X64_RDX);
                    }
                    emit_load_op(c, fn, &ins->src2, X64_RAX);
                    IRType t = ins->src2.type;
                    if (t == IR_TY_I8 || t == IR_TY_U8 || t == IR_TY_BOOL) x64_mov_mem8_store_disp(b, X64_RCX, disp, X64_RAX);
                    else if (t == IR_TY_I16 || t == IR_TY_U16) x64_mov_mem16_store(b, X64_RCX, disp, X64_RAX);
                    else if (t == IR_TY_I32 || t == IR_TY_U32 || t == IR_TY_F32) x64_mov_mem32_store(b, X64_RCX, disp, X64_RAX);
                    else x64_mov_mem_store(b, X64_RCX, disp, X64_RAX);
                    break;
                }

                case IR_GLOBAL_ADDR: {
                    size_t gid = (size_t)ins->src1.as.imm_i64;
                    if (gid < c->mod->global_count) {
                        emit_lea_data_off(c, X64_RAX, c->global_data_offs[gid]);
                    } else {
                        x64_xor_rr32(b, X64_RAX, X64_RAX);
                    }
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }
                case IR_GLOBAL_GET: {
                    size_t gid = (size_t)ins->src1.as.imm_i64;
                    if (gid < c->mod->global_count) {
                        emit_load_data64(c, X64_RAX, c->global_data_offs[gid]);
                    } else {
                        x64_xor_rr32(b, X64_RAX, X64_RAX);
                    }
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }
                case IR_GLOBAL_SET: {
                    size_t gid = (size_t)ins->src1.as.imm_i64;
                    emit_load_op(c, fn, &ins->src2, X64_RAX);
                    if (gid < c->mod->global_count) {
                        emit_store_data64(c, c->global_data_offs[gid], X64_RAX);
                    }
                    break;
                }

                case IR_FN_ADDR: {
                    uint32_t flbl = find_func_label(c, ins->call_target);
                    if (flbl == UINT32_MAX) flbl = map_rt_call_label(c, ins->call_target);
                    if (flbl != UINT32_MAX) x64_lea_lbl(b, X64_RAX, flbl);
                    else x64_xor_rr32(b, X64_RAX, X64_RAX);
                    emit_store_op(c, fn, &ins->dest, X64_RAX);
                    break;
                }

                case IR_ARG:
                    if (pending_argc < 64) pending_args[pending_argc++] = ins->src1;
                    break;

                case IR_CALL:
                case IR_CALL_INDIRECT: {
                    int argc = ins->call_argc;
                    if (argc > pending_argc) argc = pending_argc;
                    int start_idx = pending_argc - argc;
                    /* Win64: args 4+ go at [rsp + 32 + 8*(i-4)] */
                    for (int ai = argc - 1; ai >= 4; ai--) {
                        emit_load_op(c, fn, &pending_args[start_idx + ai], X64_RAX);
                        emit_store_rsp(b, 32 + 8 * (ai - 4), X64_RAX);
                    }
                    /* Load indirect target into R10 if needed */
                    if (ins->opcode == IR_CALL_INDIRECT) {
                        emit_load_op(c, fn, &ins->src1, X64_R10);
                    }
                    /* Win64: args 0..3 go into RCX/RDX/R8/R9 or XMM0..3 */
                    for (int ai = 0; ai < argc && ai < 4; ai++) {
                        const IROperand *aop = &pending_args[start_idx + ai];
                        emit_load_op(c, fn, aop, w_int_regs[ai]);
                        if (aop->type == IR_TY_F32) {
                            x64_movd_xmm_r(b, w_xmm_regs[ai], w_int_regs[ai]);
                        } else if (aop->type == IR_TY_F64) {
                            emit_mov_xmm_r(b, w_xmm_regs[ai], w_int_regs[ai]);
                        }
                    }
                    pending_argc = start_idx;

                    if (ins->opcode == IR_CALL_INDIRECT) {
                        x64_call_reg(b, X64_R10);
                    } else {
                        uint32_t target_lbl = find_func_label(c, ins->call_target);
                        if (target_lbl == UINT32_MAX) target_lbl = map_rt_call_label(c, ins->call_target);
                        if (target_lbl != UINT32_MAX) {
                            x64_call_lbl(b, target_lbl);
                        } else if (ins->call_target && strcmp(ins->call_target, "__ak_exit") == 0) {
                            emit_call_iat(c, c->dll_k32, c->i_ExitProcess);
                        } else if (ins->call_target && strcmp(ins->call_target, "aksum_rt_str_ptr") == 0) {
                            x64_mov_rr(b, X64_RAX, X64_RCX);
                        } else {
                            diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                                     "PE32+ Win64 backend: unresolved call target '%s'",
                                     ins->call_target ? ins->call_target : "<null>");
                            free(bb_lbls);
                            return false;
                        }
                    }
                    if (ins->dest.kind != OP_NONE) {
                        if (ins->dest.type == IR_TY_F32) x64_movd_r_xmm(b, X64_RAX, X64_XMM0);
                        else if (ins->dest.type == IR_TY_F64) emit_mov_r_xmm(b, X64_RAX, X64_XMM0);
                        emit_store_op(c, fn, &ins->dest, X64_RAX);
                    }
                    break;
                }

                case IR_PRINT_VAL:
                    switch (ins->src1.type) {
                        case IR_TY_F32:
                            emit_load_op(c, fn, &ins->src1, X64_RAX);
                            x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
                            x64_cvtss2sd(b, X64_XMM0, X64_XMM0);
                            x64_call_lbl(b, c->lbl_print_f64);
                            break;
                        case IR_TY_F64:
                            emit_load_op(c, fn, &ins->src1, X64_RAX);
                            emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
                            x64_call_lbl(b, c->lbl_print_f64);
                            break;
                        case IR_TY_U64:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            x64_call_lbl(b, c->lbl_print_u64);
                            break;
                        case IR_TY_BOOL:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            x64_call_lbl(b, c->lbl_print_bool);
                            break;
                        case IR_TY_CHAR:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            x64_call_lbl(b, c->lbl_print_char);
                            break;
                        case IR_TY_STR:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            x64_call_lbl(b, c->lbl_print_cstr);
                            break;
                        case IR_TY_PTR:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            x64_call_lbl(b, c->lbl_print_ptr);
                            break;
                        case IR_TY_ARRAY:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            x64_call_lbl(b, c->lbl_print_array);
                            break;
                        default:
                            emit_load_op(c, fn, &ins->src1, X64_RCX);
                            if (is_unsigned_type(ins->src1.type)) x64_call_lbl(b, c->lbl_print_u64);
                            else x64_call_lbl(b, c->lbl_print_i64);
                            break;
                    }
                    break;
                case IR_PRINT_SPACE: x64_call_lbl(b, c->lbl_print_space); break;
                case IR_PRINT_NL:    x64_call_lbl(b, c->lbl_print_nl);    break;

                case IR_JMP:
                    if (ins->target_bb < fn->block_count) x64_jmp_lbl(b, bb_lbls[ins->target_bb]);
                    break;
                case IR_BR:
                    emit_load_op(c, fn, &ins->src1, X64_RAX);
                    x64_test_rr(b, X64_RAX, X64_RAX);
                    if (ins->target_bb < fn->block_count) x64_jcc_lbl(b, X64_CC_NE, bb_lbls[ins->target_bb]);
                    if (ins->false_bb < fn->block_count)  x64_jmp_lbl(b, bb_lbls[ins->false_bb]);
                    break;
                case IR_RET:
                    if (ins->src1.kind != OP_NONE) {
                        emit_load_op(c, fn, &ins->src1, X64_RAX);
                        if (fn->return_type == IR_TY_F32) x64_movd_xmm_r(b, X64_XMM0, X64_RAX);
                        else if (fn->return_type == IR_TY_F64) emit_mov_xmm_r(b, X64_XMM0, X64_RAX);
                    } else {
                        x64_xor_rr32(b, X64_RAX, X64_RAX);
                    }
                    x64_lea_rbp(b, X64_RSP, -32);
                    x64_pop(b, X64_R14);
                    x64_pop(b, X64_R13);
                    x64_pop(b, X64_R12);
                    x64_pop(b, X64_RBX);
                    x64_pop(b, X64_RBP);
                    x64_ret(b);
                    break;

                case IR_HW_OP:
                    break;
            }
        }
    }

    /* Fallthrough safe return */
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_lea_rbp(b, X64_RSP, -32);
    x64_pop(b, X64_R14);
    x64_pop(b, X64_R13);
    x64_pop(b, X64_R12);
    x64_pop(b, X64_RBX);
    x64_pop(b, X64_RBP);
    x64_ret(b);

    free(bb_lbls);
    return true;
}

static void init_imports(PeCtx *c) {
    c->dll_k32 = pe64_add_dll(&c->pe, "KERNEL32.dll");
    c->i_ExitProcess             = pe64_add_import(&c->pe, c->dll_k32, "ExitProcess");
    c->i_GetStdHandle            = pe64_add_import(&c->pe, c->dll_k32, "GetStdHandle");
    c->i_WriteFile               = pe64_add_import(&c->pe, c->dll_k32, "WriteFile");
    c->i_ReadFile                = pe64_add_import(&c->pe, c->dll_k32, "ReadFile");
    c->i_SetConsoleOutputCP      = pe64_add_import(&c->pe, c->dll_k32, "SetConsoleOutputCP");
    c->i_SetConsoleCP            = pe64_add_import(&c->pe, c->dll_k32, "SetConsoleCP");
    c->i_GetProcessHeap          = pe64_add_import(&c->pe, c->dll_k32, "GetProcessHeap");
    c->i_HeapAlloc               = pe64_add_import(&c->pe, c->dll_k32, "HeapAlloc");
    c->i_HeapReAlloc             = pe64_add_import(&c->pe, c->dll_k32, "HeapReAlloc");
    c->i_HeapFree                = pe64_add_import(&c->pe, c->dll_k32, "HeapFree");
    c->i_CreateFileW             = pe64_add_import(&c->pe, c->dll_k32, "CreateFileW");
    c->i_GetFileSizeEx           = pe64_add_import(&c->pe, c->dll_k32, "GetFileSizeEx");
    c->i_CloseHandle             = pe64_add_import(&c->pe, c->dll_k32, "CloseHandle");
    c->i_MultiByteToWideChar     = pe64_add_import(&c->pe, c->dll_k32, "MultiByteToWideChar");
    c->i_WideCharToMultiByte     = pe64_add_import(&c->pe, c->dll_k32, "WideCharToMultiByte");
    c->i_GetCommandLineW         = pe64_add_import(&c->pe, c->dll_k32, "GetCommandLineW");
    c->i_GetEnvironmentVariableW = pe64_add_import(&c->pe, c->dll_k32, "GetEnvironmentVariableW");
    c->i_CreateThread            = pe64_add_import(&c->pe, c->dll_k32, "CreateThread");
    c->i_WaitForSingleObject     = pe64_add_import(&c->pe, c->dll_k32, "WaitForSingleObject");
    c->i_GetExitCodeThread       = pe64_add_import(&c->pe, c->dll_k32, "GetExitCodeThread");
    c->i_GetTickCount64          = pe64_add_import(&c->pe, c->dll_k32, "GetTickCount64");
    c->i_Sleep                   = pe64_add_import(&c->pe, c->dll_k32, "Sleep");

    c->dll_crt = pe64_add_dll(&c->pe, "msvcrt.dll");
    c->i_strlen   = pe64_add_import(&c->pe, c->dll_crt, "strlen");
    c->i_strcmp   = pe64_add_import(&c->pe, c->dll_crt, "strcmp");
    c->i_memcpy   = pe64_add_import(&c->pe, c->dll_crt, "memcpy");
    c->i_memset   = pe64_add_import(&c->pe, c->dll_crt, "memset");
    c->i_snprintf = pe64_add_import(&c->pe, c->dll_crt, "_snprintf");
    c->i_sqrt     = pe64_add_import(&c->pe, c->dll_crt, "sqrt");
}

static void init_labels(PeCtx *c) {
    X64Buf *b = &c->code;
    c->lbl_print_cstr        = x64_new_label(b);
    c->lbl_print_i64         = x64_new_label(b);
    c->lbl_print_u64         = x64_new_label(b);
    c->lbl_print_f64         = x64_new_label(b);
    c->lbl_print_bool        = x64_new_label(b);
    c->lbl_print_char        = x64_new_label(b);
    c->lbl_print_space       = x64_new_label(b);
    c->lbl_print_nl          = x64_new_label(b);
    c->lbl_print_ptr         = x64_new_label(b);
    c->lbl_alloc             = x64_new_label(b);
    c->lbl_free              = x64_new_label(b);
    c->lbl_mem_alloc_count   = x64_new_label(b);
    c->lbl_mem_free_count    = x64_new_label(b);
    c->lbl_mem_live_bytes    = x64_new_label(b);
    c->lbl_mem_peak_bytes    = x64_new_label(b);
    c->lbl_str_concat        = x64_new_label(b);
    c->lbl_str_len           = x64_new_label(b);
    c->lbl_str_byte_len      = x64_new_label(b);
    c->lbl_str_char_at       = x64_new_label(b);
    c->lbl_str_eq            = x64_new_label(b);
    c->lbl_i64_to_str        = x64_new_label(b);
    c->lbl_f64_to_str        = x64_new_label(b);
    c->lbl_ptr_to_str        = x64_new_label(b);
    c->lbl_array_new         = x64_new_label(b);
    c->lbl_array_push        = x64_new_label(b);
    c->lbl_array_get         = x64_new_label(b);
    c->lbl_array_set         = x64_new_label(b);
    c->lbl_array_len         = x64_new_label(b);
    c->lbl_struct_new        = x64_new_label(b);
    c->lbl_struct_get        = x64_new_label(b);
    c->lbl_struct_set        = x64_new_label(b);
    c->lbl_file_read         = x64_new_label(b);
    c->lbl_file_write        = x64_new_label(b);
    c->lbl_read_line         = x64_new_label(b);
    c->lbl_env               = x64_new_label(b);
    c->lbl_init_args         = x64_new_label(b);
    c->lbl_argc              = x64_new_label(b);
    c->lbl_argv              = x64_new_label(b);
    c->lbl_sqrt              = x64_new_label(b);
    c->lbl_abs               = x64_new_label(b);
    c->lbl_min               = x64_new_label(b);
    c->lbl_max               = x64_new_label(b);
    c->lbl_memcpy            = x64_new_label(b);
    c->lbl_div_check         = x64_new_label(b);
    c->lbl_mem_read8         = x64_new_label(b);
    c->lbl_mem_read64        = x64_new_label(b);
    c->lbl_mem_write8        = x64_new_label(b);
    c->lbl_mem_write64       = x64_new_label(b);
    c->lbl_atomic_load       = x64_new_label(b);
    c->lbl_atomic_store      = x64_new_label(b);
    c->lbl_atomic_add        = x64_new_label(b);
    c->lbl_atomic_cas        = x64_new_label(b);
    c->lbl_thread_spawn      = x64_new_label(b);
    c->lbl_thread_join       = x64_new_label(b);
    c->lbl_thread_trampoline = x64_new_label(b);
    c->lbl_to_geez_num       = x64_new_label(b);
    c->lbl_f_to_i            = x64_new_label(b);
    c->lbl_i_to_f            = x64_new_label(b);
    c->lbl_print_array       = x64_new_label(b);
}

static void pe_ctx_free(PeCtx *c) {
    pe64_free(&c->pe);
    x64_buf_free(&c->code);
    bv_free(&c->rdata);
    bv_free(&c->data);
    free(c->iat_fixups);
    for (size_t i = 0; i < c->sym_count; i++) free(c->sym_fixups[i].sym_name);
    free(c->sym_fixups);
    free(c->str_ro_offs);
    free(c->global_data_offs);
    free(c->fn_labels);
}

bool codegen_pe64_emit_exe(const IRModule *mod, const char *out_path, DiagList *diags) {
    if (!mod || !out_path) return false;

    PeCtx c;
    memset(&c, 0, sizeof(c));
    c.mod = mod;
    pe64_init(&c.pe);
    x64_buf_init(&c.code);
    bv_init(&c.rdata);
    bv_init(&c.data);
    init_imports(&c);
    init_labels(&c);

    /* Allocate .data runtime slots */
    c.d_self_ptr     = bv_append(&c.data, NULL, 8, 8); /* DIR64 reloc target */
    c.d_stdout       = bv_append(&c.data, NULL, 8, 8);
    c.d_stdin        = bv_append(&c.data, NULL, 8, 8);
    c.d_stderr       = bv_append(&c.data, NULL, 8, 8);
    c.d_heap         = bv_append(&c.data, NULL, 8, 8);
    c.d_alloc_count  = bv_append(&c.data, NULL, 8, 8);
    c.d_free_count   = bv_append(&c.data, NULL, 8, 8);
    c.d_live_bytes   = bv_append(&c.data, NULL, 8, 8);
    c.d_peak_bytes   = bv_append(&c.data, NULL, 8, 8);
    c.d_argc         = bv_append(&c.data, NULL, 8, 8);
    c.d_argv         = bv_append(&c.data, NULL, 8, 8);
    c.d_cmdline_utf8 = bv_append(&c.data, NULL, 8, 8);
    c.d_tmp_written  = bv_append(&c.data, NULL, 8, 8);
    c.d_tmp_buf      = bv_append(&c.data, NULL, 256, 16);

    /* Allocate module globals in .data */
    c.global_data_offs = (uint32_t *)ak_calloc(mod->global_count ? mod->global_count : 1, sizeof(uint32_t));
    for (size_t i = 0; i < mod->global_count; i++) {
        const IRGlobal *g = &mod->globals[i];
        size_t sz = g->byte_size ? g->byte_size : 8;
        size_t al = g->align_bytes ? g->align_bytes : 8;
        c.global_data_offs[i] = bv_append(&c.data, g->init_bytes, sz, al);
    }

    /* Populate .rdata constants & module string table */
    c.r_nl           = bv_add_cstr(&c.rdata, "\n");
    c.r_space        = bv_add_cstr(&c.rdata, " ");
    c.r_true         = bv_add_cstr(&c.rdata, "true");
    c.r_false        = bv_add_cstr(&c.rdata, "false");
    c.r_empty        = bv_add_cstr(&c.rdata, "");
    c.r_fmt_i64      = bv_add_cstr(&c.rdata, "%I64d");
    c.r_fmt_u64      = bv_add_cstr(&c.rdata, "%I64u");
    c.r_fmt_f64      = bv_add_cstr(&c.rdata, "%g");
    c.r_fmt_ptr      = bv_add_cstr(&c.rdata, "0x%I64x");
    c.r_div_zero_msg = bv_add_cstr(&c.rdata, "aksum runtime error: division by zero\n");

    c.str_ro_offs = (uint32_t *)ak_calloc(mod->string_count ? mod->string_count : 1, sizeof(uint32_t));
    for (size_t i = 0; i < mod->string_count; i++) {
        c.str_ro_offs[i] = bv_add_cstr(&c.rdata, mod->strings[i]);
    }

    /* Allocate labels for all module functions */
    c.fn_count = mod->function_count;
    c.fn_labels = (uint32_t *)ak_calloc(mod->function_count ? mod->function_count : 1, sizeof(uint32_t));
    uint32_t entry_fn_lbl = UINT32_MAX;
    for (size_t i = 0; i < mod->function_count; i++) {
        c.fn_labels[i] = x64_new_label(&c.code);
        const IRFunction *f = &mod->functions[i];
        if (f->is_entry ||
            (f->asm_name && strcmp(f->asm_name, "aksum_entry") == 0) ||
            (f->export_name && strcmp(f->export_name, "aksum_entry") == 0) ||
            (f->name && strcmp(f->name, "main") == 0)) {
            entry_fn_lbl = c.fn_labels[i];
        }
    }
    if (entry_fn_lbl == UINT32_MAX && mod->function_count > 0) {
        entry_fn_lbl = c.fn_labels[0];
    }

    /* Emit Windows x64 entry stub (_start) at offset 0 of .text */
    c.pe.entry_text_off = (uint32_t)c.code.len;
    /* Windows loader enters with RSP % 16 == 8; align to 16 and reserve 32B shadow space + 8B */
    x64_sub_ri32(&c.code, X64_RSP, 40);
    /* Enable UTF-8 console output & input for Ge'ez / Unicode */
    x64_mov_imm32(&c.code, X64_RCX, 65001);
    emit_call_iat(&c, c.dll_k32, c.i_SetConsoleOutputCP);
    x64_mov_imm32(&c.code, X64_RCX, 65001);
    emit_call_iat(&c, c.dll_k32, c.i_SetConsoleCP);
    /* STD handles */
    x64_mov_imm32(&c.code, X64_RCX, -11); /* STD_OUTPUT_HANDLE */
    emit_call_iat(&c, c.dll_k32, c.i_GetStdHandle);
    emit_store_data64(&c, c.d_stdout, X64_RAX);
    x64_mov_imm32(&c.code, X64_RCX, -10); /* STD_INPUT_HANDLE */
    emit_call_iat(&c, c.dll_k32, c.i_GetStdHandle);
    emit_store_data64(&c, c.d_stdin, X64_RAX);
    x64_mov_imm32(&c.code, X64_RCX, -12); /* STD_ERROR_HANDLE */
    emit_call_iat(&c, c.dll_k32, c.i_GetStdHandle);
    emit_store_data64(&c, c.d_stderr, X64_RAX);
    /* Process heap */
    emit_call_iat(&c, c.dll_k32, c.i_GetProcessHeap);
    emit_store_data64(&c, c.d_heap, X64_RAX);
    /* UTF-8 argv from GetCommandLineW */
    x64_call_lbl(&c.code, c.lbl_init_args);
    /* Call user entry/main */
    if (entry_fn_lbl != UINT32_MAX) {
        x64_call_lbl(&c.code, entry_fn_lbl);
        x64_mov_rr(&c.code, X64_RCX, X64_RAX);
    } else {
        x64_xor_rr32(&c.code, X64_RCX, X64_RCX);
    }
    emit_call_iat(&c, c.dll_k32, c.i_ExitProcess);

    /* Emit Win64 runtime helper functions */
    emit_rt_print_cstr(&c);
    emit_rt_alloc(&c);
    emit_rt_free(&c);
    emit_rt_i64_to_str(&c);
    emit_rt_f64_to_str(&c);
    emit_rt_ptr_to_str(&c);
    emit_rt_print_numeric(&c);
    emit_rt_str_helpers_clean(&c);
    emit_rt_agg_helpers(&c);
    emit_rt_win32_io_and_misc(&c);

    /* Compile all module functions */
    for (size_t i = 0; i < mod->function_count; i++) {
        if (!compile_function(&c, i, diags)) {
            pe_ctx_free(&c);
            return false;
        }
    }

    /* Patch internal relative branch/call labels */
    if (!x64_patch_local_labels(&c.code)) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "PE32+ Win64 backend: unresolved internal branch/call label");
        pe_ctx_free(&c);
        return false;
    }

    /* Finalize PE32+ section RVAs, .idata, and .reloc */
    c.pe.text      = c.code.code;
    c.pe.text_len  = c.code.len;
    c.pe.rdata     = c.rdata.buf;
    c.pe.rdata_len = c.rdata.len;
    c.pe.data      = c.data.buf;
    c.pe.data_len  = c.data.len;

    /* Reserve real DIR64 base relocation entry for d_self_ptr (filled after layout) */
    uint32_t approx_data_rva = 0;
    (void)approx_data_rva;
    /* First compute layout so we know exact data_rva, then add DIR64 reloc & rebuild .reloc */
    pe64_finalize_layout(&c.pe, diags);
    {
        uint64_t abs_self = PE64_IMAGE_BASE + (uint64_t)c.pe.data_rva + (uint64_t)c.d_self_ptr;
        memcpy(c.data.buf + c.d_self_ptr, &abs_self, 8);
        pe64_add_reloc_dir64(&c.pe, c.pe.data_rva + c.d_self_ptr);
        /* Also emit DIR64 relocations for any IRGlobalReloc entries */
        for (size_t gi = 0; gi < mod->global_count; gi++) {
            const IRGlobal *g = &mod->globals[gi];
            for (size_t ri = 0; ri < g->reloc_count; ri++) {
                uint32_t tgoff = find_global_data_off(&c, g->relocs[ri].sym_name);
                if (tgoff != UINT32_MAX) {
                    uint32_t slot_off = c.global_data_offs[gi] + (uint32_t)g->relocs[ri].byte_offset;
                    if (slot_off + 8 <= c.data.len) {
                        uint64_t abs_addr = PE64_IMAGE_BASE + (uint64_t)c.pe.data_rva +
                                            (uint64_t)tgoff + (uint64_t)g->relocs[ri].addend;
                        memcpy(c.data.buf + slot_off, &abs_addr, 8);
                        pe64_add_reloc_dir64(&c.pe, c.pe.data_rva + slot_off);
                    }
                }
            }
        }
        pe64_finalize_layout(&c.pe, diags);
    }

    /* Patch RIP-relative IAT calls */
    for (size_t i = 0; i < c.iat_count; i++) {
        uint32_t slot_rva = pe64_iat_slot_rva(&c.pe, c.iat_fixups[i].dll_idx, c.iat_fixups[i].fn_idx);
        uint32_t next_rva = c.pe.text_rva + (uint32_t)c.iat_fixups[i].disp_off + 4u;
        int32_t disp = (int32_t)((int64_t)slot_rva - (int64_t)next_rva);
        memcpy(c.code.code + c.iat_fixups[i].disp_off, &disp, 4);
    }

    /* Patch RIP-relative .data and .rdata references */
    for (size_t i = 0; i < c.sym_count; i++) {
        uint32_t target_rva = 0;
        if (c.sym_fixups[i].kind == PE_SYM_DATA_OFF) {
            target_rva = c.pe.data_rva + c.sym_fixups[i].target_idx;
        } else if (c.sym_fixups[i].kind == PE_SYM_RODATA_OFF) {
            target_rva = c.pe.rdata_rva + c.sym_fixups[i].target_idx;
        }
        uint32_t next_rva = c.pe.text_rva + (uint32_t)c.sym_fixups[i].disp_off + 4u;
        int32_t disp = (int32_t)((int64_t)target_rva - (int64_t)next_rva);
        memcpy(c.code.code + c.sym_fixups[i].disp_off, &disp, 4);
    }

    c.pe.text = c.code.code;
    c.pe.data = c.data.buf;
    c.pe.rdata = c.rdata.buf;
    bool ok = pe64_write_file(&c.pe, out_path, diags);
    pe_ctx_free(&c);
    return ok;
}
