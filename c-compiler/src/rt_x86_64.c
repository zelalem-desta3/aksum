#include "rt_x86_64.h"
#include "mem.h"
#include <stdlib.h>
#include <string.h>

/* .bss layout offsets */
#define BSS_ARENA_HEAD  0u
#define BSS_LARGE_HEAD  8u
#define BSS_ARGC        16u
#define BSS_ARGV        24u
#define BSS_ALLOC_LOCK  32u
#define BSS_SCRATCH     40u
#define BSS_ENVP        160u
#define BSS_LIVE_BYTES  168u
#define BSS_PEAK_BYTES  176u
#define BSS_ALLOC_COUNT 184u
#define BSS_FREE_COUNT  192u
#define BSS_FREED_RING  208u
#define BSS_FREED_SLOTS 512u
#define BSS_TOTAL_SIZE  (208u + BSS_FREED_SLOTS * 8u)

uint32_t rodata_add_bytes(RodataBuf *r, const void *data, size_t n) {
    uint32_t off = (uint32_t)r->len;
    if (r->len + n > r->cap) {
        size_t nc = r->cap == 0 ? 512 : r->cap * 2;
        while (nc < r->len + n) nc *= 2;
        r->buf = (uint8_t *)ak_realloc(r->buf, nc);
        r->cap = nc;
    }
    if (n > 0) memcpy(r->buf + r->len, data, n);
    r->len += n;
    return off;
}

uint32_t rodata_add_cstr(RodataBuf *r, const char *s) {
    const char *str = s ? s : "";
    return rodata_add_bytes(r, str, strlen(str) + 1);
}

void rodata_free(RodataBuf *r) {
    if (!r) return;
    free(r->buf);
    memset(r, 0, sizeof(*r));
}

/* Helper: emit Linux syscall6 inline assuming args already in rdi,rsi,rdx,r10,r8,r9 and nr in rax */
static void emit_sys_mmap(X64Buf *b) {
    /* rdi=addr, rsi=len, rdx=prot, r10=flags, r8=fd, r9=off */
    x64_mov_imm32(b, X64_RAX, 9);
    x64_syscall(b);
}

static void emit_sys_munmap(X64Buf *b) {
    /* rdi=addr, rsi=len */
    x64_mov_imm32(b, X64_RAX, 11);
    x64_syscall(b);
}

static void emit_sys_write(X64Buf *b) {
    /* rdi=fd, rsi=buf, rdx=len */
    x64_mov_imm32(b, X64_RAX, 1);
    x64_syscall(b);
}

static void emit_sys_exit(X64Buf *b) {
    /* rdi=code */
    x64_mov_imm32(b, X64_RAX, 231); /* exit_group */
    x64_syscall(b);
}

static void emit_spin_lock(X64Buf *b, uint32_t lock_off) {
    uint32_t l_try = x64_new_label(b);
    uint32_t l_got = x64_new_label(b);
    x64_lea_data(b, X64_RCX, lock_off);
    x64_bind_label(b, l_try);
    x64_mov_imm32(b, X64_RAX, 1);
    x64_lock_xchg(b, X64_RCX, X64_RAX);
    x64_cmp_ri32(b, X64_RAX, 0);
    x64_jcc_lbl(b, X64_CC_E, l_got);
    x64_pause(b);
    x64_jmp_lbl(b, l_try);
    x64_bind_label(b, l_got);
}

static void emit_spin_unlock(X64Buf *b, uint32_t lock_off) {
    x64_lea_data(b, X64_RCX, lock_off);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_lock_xchg(b, X64_RCX, X64_RAX);
}

static void emit_write_fd_cstr(X64Buf *b, int32_t fd, X64Reg str_reg, uint32_t lbl_strlen) {
    x64_push(b, str_reg);
    x64_mov_rr(b, X64_RDI, str_reg);
    x64_call_lbl(b, lbl_strlen);
    x64_mov_rr(b, X64_RDX, X64_RAX);
    x64_pop(b, X64_RSI);
    x64_mov_imm32(b, X64_RDI, fd);
    emit_sys_write(b);
}

void rt_x86_64_emit(X64Buf *b, RodataBuf *ro, RTLabels *rt, uint32_t entry_fn_label, bool has_entry) {
    rt_x86_64_emit_ex(b, ro, rt, entry_fn_label, has_entry, true, false);
}

void rt_x86_64_emit_ex(X64Buf *b, RodataBuf *ro, RTLabels *rt, uint32_t entry_fn_label,
                       bool has_entry, bool emit_start, bool external_entry) {
    memset(rt, 0, sizeof(*rt));
    rt->bss_size = BSS_TOTAL_SIZE;

    /* Pre-allocate all runtime labels */
    rt->lbl_start = x64_new_label(b);
    rt->lbl_alloc = x64_new_label(b);
    rt->lbl_free = x64_new_label(b);
    rt->lbl_shutdown = x64_new_label(b);
    rt->lbl_syscall6 = x64_new_label(b);
    rt->lbl_ccall = x64_new_label(b);
    rt->lbl_mem_read8 = x64_new_label(b);
    rt->lbl_mem_write8 = x64_new_label(b);
    rt->lbl_mem_read64 = x64_new_label(b);
    rt->lbl_mem_write64 = x64_new_label(b);
    rt->lbl_str_ptr = x64_new_label(b);
    rt->lbl_ptr_to_str = x64_new_label(b);
    rt->lbl_str_byte_len = x64_new_label(b);
    rt->lbl_argc = x64_new_label(b);
    rt->lbl_argv = x64_new_label(b);
    rt->lbl_sqrt = x64_new_label(b);
    rt->lbl_f_to_i = x64_new_label(b);
    rt->lbl_i_to_f = x64_new_label(b);
    rt->lbl_f_to_str = x64_new_label(b);
    rt->lbl_thread_spawn = x64_new_label(b);
    rt->lbl_thread_join = x64_new_label(b);
    rt->lbl_atomic_load = x64_new_label(b);
    rt->lbl_atomic_store = x64_new_label(b);
    rt->lbl_atomic_add = x64_new_label(b);
    rt->lbl_atomic_cas = x64_new_label(b);
    rt->lbl_mem_live_bytes = x64_new_label(b);
    rt->lbl_mem_peak_bytes = x64_new_label(b);
    rt->lbl_mem_alloc_count = x64_new_label(b);
    rt->lbl_mem_free_count = x64_new_label(b);
    rt->lbl_panic_bt = x64_new_label(b);

    rt->lbl_div_check = x64_new_label(b);
    rt->lbl_print_i64 = x64_new_label(b);
    rt->lbl_print_u64 = x64_new_label(b);
    rt->lbl_print_f64 = x64_new_label(b);
    rt->lbl_print_str = x64_new_label(b);
    rt->lbl_print_bool = x64_new_label(b);
    rt->lbl_print_char = x64_new_label(b);
    rt->lbl_print_array = x64_new_label(b);
    rt->lbl_print_space = x64_new_label(b);
    rt->lbl_print_nl = x64_new_label(b);

    rt->lbl_i64_to_str = x64_new_label(b);
    rt->lbl_u64_to_str = x64_new_label(b);
    rt->lbl_f64_to_str = x64_new_label(b);
    rt->lbl_bool_to_str = x64_new_label(b);
    rt->lbl_str_concat = x64_new_label(b);
    rt->lbl_str_eq = x64_new_label(b);
    rt->lbl_str_len = x64_new_label(b);
    rt->lbl_str_char_at = x64_new_label(b);

    rt->lbl_array_new = x64_new_label(b);
    rt->lbl_array_push = x64_new_label(b);
    rt->lbl_array_get = x64_new_label(b);
    rt->lbl_array_set = x64_new_label(b);
    rt->lbl_array_len = x64_new_label(b);

    rt->lbl_struct_new = x64_new_label(b);
    rt->lbl_struct_get = x64_new_label(b);
    rt->lbl_struct_set = x64_new_label(b);

    rt->lbl_abs = x64_new_label(b);
    rt->lbl_min = x64_new_label(b);
    rt->lbl_max = x64_new_label(b);
    rt->lbl_to_geez_num = x64_new_label(b);
    rt->lbl_read_line = x64_new_label(b);
    rt->lbl_file_read = x64_new_label(b);
    rt->lbl_file_write = x64_new_label(b);

    rt->lbl_memcpy = x64_new_label(b);
    uint32_t lbl_panic_oom = x64_new_label(b);
    uint32_t lbl_evict_freed = x64_new_label(b);

    /* Static read-only strings */
    uint32_t ro_true = rodata_add_cstr(ro, "true");
    uint32_t ro_false = rodata_add_cstr(ro, "false");
    uint32_t ro_space = rodata_add_cstr(ro, " ");
    uint32_t ro_nl = rodata_add_cstr(ro, "\n");
    uint32_t ro_lbrack = rodata_add_cstr(ro, "[");
    uint32_t ro_rbrack = rodata_add_cstr(ro, "]");
    uint32_t ro_comma_sp = rodata_add_cstr(ro, ", ");
    uint32_t ro_empty = rodata_add_cstr(ro, "");
    uint32_t ro_zero = rodata_add_cstr(ro, "0");
    uint32_t ro_int_min = rodata_add_cstr(ro, "-9223372036854775808");
    uint32_t ro_nan = rodata_add_cstr(ro, "NaN");
    uint32_t ro_inf = rodata_add_cstr(ro, "Infinity");
    uint32_t ro_ninf = rodata_add_cstr(ro, "-Infinity");
    uint32_t ro_oom = rodata_add_cstr(ro, "aksum runtime error: out of memory\n");
    uint32_t ro_divz_1 = rodata_add_cstr(ro, "[");
    uint32_t ro_divz_2 = rodata_add_cstr(ro, ":");
    uint32_t ro_divz_3 = rodata_add_cstr(ro, "] ስህተት: በዜሮ መካፈል አይቻልም (Division by zero)\n");
    uint32_t ro_arr_oob = rodata_add_cstr(ro, "የድርድር ወሰን ስህተት: array index out of bounds\n");
    uint32_t ro_str_oob = rodata_add_cstr(ro, "የጽሑፍ ወሰን ስህተት: string index out of bounds\n");
    uint32_t ro_st_oob = rodata_add_cstr(ro, "የመዋቅር መስክ ወሰን ስህተት (Struct field out of bounds)\n");
    uint32_t ro_dbl_free = rodata_add_cstr(ro, "aksum runtime error: double free detected\n");
    uint32_t ro_uaf = rodata_add_cstr(ro, "aksum runtime error: use after free detected\n");
    uint32_t ro_mem_dbg_env = rodata_add_cstr(ro, "AKSUM_MEM_DEBUG=1");
    uint32_t ro_dbg_hdr = rodata_add_cstr(ro, "aksum mem debug: live_bytes=");
    uint32_t ro_dbg_peak = rodata_add_cstr(ro, " peak_bytes=");
    uint32_t ro_dbg_allocs = rodata_add_cstr(ro, " allocs=");
    uint32_t ro_dbg_frees = rodata_add_cstr(ro, " frees=");

    static const char *geez_units_str[10] = {"", "፩", "፪", "፫", "፬", "፭", "፮", "፯", "፰", "፱"};
    static const char *geez_tens_str[10]  = {"", "፲", "፳", "፴", "፵", "፶", "፷", "፸", "፹", "፺"};
    uint32_t ro_geez_u[10], ro_geez_t[10];
    for (int i = 0; i < 10; i++) {
        ro_geez_u[i] = rodata_add_cstr(ro, geez_units_str[i]);
        ro_geez_t[i] = rodata_add_cstr(ro, geez_tens_str[i]);
    }
    uint32_t ro_geez_100 = rodata_add_cstr(ro, "፻");

    /* ---------------- _start ---------------- */
    if (emit_start) {
        x64_bind_label(b, rt->lbl_start);
        /* Linux ABI on entry: rsp[0] = argc, rsp[8] = argv[0], envp = rsp + (argc + 2)*8 */
        x64_mov_mem_load(b, X64_RAX, X64_RSP, 0);
        x64_lea_data(b, X64_RCX, BSS_ARGC);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RAX);
        x64_mov_rr(b, X64_RDX, X64_RAX);
        x64_add_ri32(b, X64_RDX, 2);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDX);
        x64_add_rr(b, X64_RDX, X64_RSP);
        x64_lea_data(b, X64_RCX, BSS_ENVP);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_mov_rr(b, X64_RAX, X64_RSP);
        x64_add_ri32(b, X64_RAX, 8);
        x64_lea_data(b, X64_RCX, BSS_ARGV);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RAX);
        x64_xor_rr32(b, X64_RBP, X64_RBP);
        x64_and_ri32(b, X64_RSP, -16);
        if (external_entry) {
            x64_call_ext(b, "aksum_entry");
            x64_mov_rr(b, X64_R12, X64_RAX);
        } else if (has_entry) {
            x64_call_lbl(b, entry_fn_label);
            x64_mov_rr(b, X64_R12, X64_RAX);
        } else {
            x64_xor_rr32(b, X64_R12, X64_R12);
        }
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_rr(b, X64_RDI, X64_R12);
        emit_sys_exit(b);
    }

    /* ---------------- panic_bt(): print up to 16 RBP frames to fd=2 ---------------- */
    {
        x64_bind_label(b, rt->lbl_panic_bt);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 48);
        x64_push(b, X64_RBX);
        x64_push(b, X64_R12);
        x64_push(b, X64_R13);
        x64_push(b, X64_R14);

        x64_mov_rbp_load(b, X64_RBX, 0); /* caller's RBP */
        x64_xor_rr32(b, X64_R12, X64_R12); /* depth = 0 */

        uint32_t l_bt_loop = x64_new_label(b);
        uint32_t l_bt_done = x64_new_label(b);
        x64_bind_label(b, l_bt_loop);
        x64_cmp_ri32(b, X64_R12, 16);
        x64_jcc_lbl(b, X64_CC_GE, l_bt_done);
        x64_cmp_ri32(b, X64_RBX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_bt_done);
        x64_mov_rr(b, X64_RAX, X64_RBX);
        x64_and_ri32(b, X64_RAX, 7);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_bt_done);
        x64_mov_imm64(b, X64_RAX, 0x10000);
        x64_cmp_rr(b, X64_RBX, X64_RAX);
        x64_jcc_lbl(b, X64_CC_B, l_bt_done);

        x64_mov_mem_load(b, X64_R13, X64_RBX, 8); /* ret_addr */
        x64_cmp_ri32(b, X64_R13, 0);
        x64_jcc_lbl(b, X64_CC_E, l_bt_done);

        /* Write "  bt: 0x" at [rbp - 32] */
        x64_mov_imm64(b, X64_RAX, 0x7830203a74622020LL);
        x64_mov_rbp_store(b, -32, X64_RAX);

        x64_xor_rr32(b, X64_R14, X64_R14);
        uint32_t l_hx = x64_new_label(b);
        uint32_t l_hx_done = x64_new_label(b);
        x64_bind_label(b, l_hx);
        x64_cmp_ri32(b, X64_R14, 16);
        x64_jcc_lbl(b, X64_CC_GE, l_hx_done);
        x64_mov_imm32(b, X64_RCX, 15);
        x64_sub_rr(b, X64_RCX, X64_R14);
        x64_add_rr(b, X64_RCX, X64_RCX);
        x64_add_rr(b, X64_RCX, X64_RCX); /* (15 - i) * 4 */
        x64_mov_rr(b, X64_RAX, X64_R13);
        x64_shr_cl(b, X64_RAX);
        x64_and_ri32(b, X64_RAX, 15);
        uint32_t l_dig = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 10);
        x64_jcc_lbl(b, X64_CC_B, l_dig);
        x64_add_ri32(b, X64_RAX, 39);
        x64_bind_label(b, l_dig);
        x64_add_ri32(b, X64_RAX, 48);
        x64_lea_rbp(b, X64_RDI, -24);
        x64_add_rr(b, X64_RDI, X64_R14);
        x64_mov_mem8_store(b, X64_RDI, X64_RAX);
        x64_add_ri32(b, X64_R14, 1);
        x64_jmp_lbl(b, l_hx);
        x64_bind_label(b, l_hx_done);

        x64_lea_rbp(b, X64_RDI, -8);
        x64_mov_imm32(b, X64_RAX, '\n');
        x64_mov_mem8_store(b, X64_RDI, X64_RAX);

        x64_mov_imm32(b, X64_RDI, 2);
        x64_lea_rbp(b, X64_RSI, -32);
        x64_mov_imm32(b, X64_RDX, 25);
        emit_sys_write(b);

        x64_mov_mem_load(b, X64_RAX, X64_RBX, 0);
        x64_cmp_rr(b, X64_RAX, X64_RBX);
        x64_jcc_lbl(b, X64_CC_BE, l_bt_done);
        x64_mov_rr(b, X64_RBX, X64_RAX);
        x64_add_ri32(b, X64_R12, 1);
        x64_jmp_lbl(b, l_bt_loop);

        x64_bind_label(b, l_bt_done);
        x64_pop(b, X64_R14);
        x64_pop(b, X64_R13);
        x64_pop(b, X64_R12);
        x64_pop(b, X64_RBX);
        x64_leave(b);
        x64_ret(b);
    }

    /* ---------------- panic_oom ---------------- */
    x64_bind_label(b, lbl_panic_oom);
    x64_lea_rodata(b, X64_RAX, ro_oom);
    emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
    x64_call_lbl(b, rt->lbl_panic_bt);
    x64_call_lbl(b, rt->lbl_shutdown);
    x64_mov_imm32(b, X64_RDI, 1);
    emit_sys_exit(b);

    /* ---------------- memcpy(rdi=dst, rsi=src, rdx=n) ---------------- */
    {
        x64_bind_label(b, rt->lbl_memcpy);
        uint32_t l_loop = x64_new_label(b);
        uint32_t l_done = x64_new_label(b);
        x64_mov_rr(b, X64_RAX, X64_RDI);
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_bind_label(b, l_loop);
        x64_cmp_rr(b, X64_RCX, X64_RDX);
        x64_jcc_lbl(b, X64_CC_AE, l_done);
        x64_mov_rr(b, X64_R8, X64_RSI);
        x64_add_rr(b, X64_R8, X64_RCX);
        x64_mov_mem8_load_z(b, X64_R9, X64_R8);
        x64_mov_rr(b, X64_R8, X64_RDI);
        x64_add_rr(b, X64_R8, X64_RCX);
        x64_mov_mem8_store(b, X64_R8, X64_R9);
        x64_add_ri32(b, X64_RCX, 1);
        x64_jmp_lbl(b, l_loop);
        x64_bind_label(b, l_done);
        x64_ret(b);
    }

    /* ---------------- aksum_rt_str_byte_len(rdi=s) ---------------- */
    {
        x64_bind_label(b, rt->lbl_str_byte_len);
        uint32_t l_loop = x64_new_label(b);
        uint32_t l_done = x64_new_label(b);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_done);
        x64_bind_label(b, l_loop);
        x64_mov_rr(b, X64_RCX, X64_RDI);
        x64_add_rr(b, X64_RCX, X64_RAX);
        x64_mov_mem8_load_z(b, X64_RDX, X64_RCX);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_done);
        x64_add_ri32(b, X64_RAX, 1);
        x64_jmp_lbl(b, l_loop);
        x64_bind_label(b, l_done);
        x64_ret(b);
    }

    /* ---------------- aksum_alloc(rdi=size) ---------------- */
    {
        x64_bind_label(b, rt->lbl_alloc);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        /* size = (size + 15) & ~15; if (size <= 0) size = 16; */
        x64_cmp_ri32(b, X64_RDI, 0);
        uint32_t l_nz = x64_new_label(b);
        x64_jcc_lbl(b, X64_CC_G, l_nz);
        x64_mov_imm32(b, X64_RDI, 16);
        x64_bind_label(b, l_nz);
        x64_add_ri32(b, X64_RDI, 15);
        x64_and_ri32(b, X64_RDI, -16);
        x64_mov_rbp_store(b, -8, X64_RDI);

        emit_spin_lock(b, BSS_ALLOC_LOCK);

        uint32_t l_small = x64_new_label(b);
        uint32_t l_zero_ret = x64_new_label(b);
        uint32_t l_oom_unlock = x64_new_label(b);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_cmp_ri32(b, X64_RDI, 16384);
        x64_jcc_lbl(b, X64_CC_LE, l_small);

        /* Large mmap allocation: total = (32 + size + 4095) & ~4095 */
        x64_add_ri32(b, X64_RDI, 32 + 4095);
        x64_and_ri32(b, X64_RDI, -4096);
        x64_mov_rbp_store(b, -16, X64_RDI);
        x64_mov_rr(b, X64_RSI, X64_RDI);
        x64_xor_rr32(b, X64_RDI, X64_RDI);
        x64_mov_imm32(b, X64_RDX, 3);    /* PROT_READ|PROT_WRITE */
        x64_mov_imm32(b, X64_R10, 0x22); /* MAP_PRIVATE|MAP_ANONYMOUS */
        x64_mov_imm64(b, X64_R8, -1);
        x64_xor_rr32(b, X64_R9, X64_R9);
        emit_sys_mmap(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_oom_unlock);

        /* Link into g_large_head: [0]=next, [8]=map_size, [16]=req_size, [24]=AKLG */
        x64_lea_data(b, X64_RCX, BSS_LARGE_HEAD);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RDX);
        x64_mov_rbp_load(b, X64_RDX, -16);
        x64_mov_mem_store(b, X64_RAX, 8, X64_RDX);
        x64_mov_rbp_load(b, X64_RDX, -8);
        x64_mov_mem_store(b, X64_RAX, 16, X64_RDX);
        x64_mov_imm64(b, X64_RDX, 0x414B4C47); /* "AKLG" */
        x64_mov_mem_store(b, X64_RAX, 24, X64_RDX);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RAX);
        x64_add_ri32(b, X64_RAX, 32);
        x64_mov_rbp_store(b, -24, X64_RAX);
        x64_call_lbl(b, lbl_evict_freed);

        /* Update memory stats for large alloc */
        x64_lea_data(b, X64_RCX, BSS_ALLOC_COUNT);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_add_ri32(b, X64_RDX, 1);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_lea_data(b, X64_RCX, BSS_LIVE_BYTES);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_add_rr(b, X64_RDX, X64_RSI);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_lea_data(b, X64_RCX, BSS_PEAK_BYTES);
        x64_mov_mem_load(b, X64_RSI, X64_RCX, 0);
        uint32_t l_lg_npk = x64_new_label(b);
        x64_cmp_rr(b, X64_RDX, X64_RSI);
        x64_jcc_lbl(b, X64_CC_LE, l_lg_npk);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_bind_label(b, l_lg_npk);

        emit_spin_unlock(b, BSS_ALLOC_LOCK);
        x64_mov_rbp_load(b, X64_RAX, -24);
        x64_leave(b);
        x64_ret(b);

        /* Small allocation from 64KB arena with 16-byte header [0]=size, [8]=AKSM */
        x64_bind_label(b, l_small);
        uint32_t l_new_arena = x64_new_label(b);
        x64_lea_data(b, X64_RCX, BSS_ARENA_HEAD);
        x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_new_arena);
        x64_mov_mem_load(b, X64_RDX, X64_RAX, 16); /* used */
        x64_mov_rbp_load(b, X64_RSI, -8);          /* aligned size */
        x64_mov_rr(b, X64_R8, X64_RDX);
        x64_add_rr(b, X64_R8, X64_RSI);
        x64_add_ri32(b, X64_R8, 16);               /* + 16B header */
        x64_mov_mem_load(b, X64_R9, X64_RAX, 8);   /* arena_size */
        x64_cmp_rr(b, X64_R8, X64_R9);
        x64_jcc_lbl(b, X64_CC_A, l_new_arena);

        /* Fits in current arena */
        x64_mov_mem_store(b, X64_RAX, 16, X64_R8);
        x64_add_rr(b, X64_RAX, X64_RDX);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RSI);
        x64_mov_imm64(b, X64_RDX, 0x414B534D); /* "AKSM" */
        x64_mov_mem_store(b, X64_RAX, 8, X64_RDX);
        x64_add_ri32(b, X64_RAX, 16);
        x64_jmp_lbl(b, l_zero_ret);

        /* Allocate new 64KB arena */
        x64_bind_label(b, l_new_arena);
        x64_xor_rr32(b, X64_RDI, X64_RDI);
        x64_mov_imm32(b, X64_RSI, 65536);
        x64_mov_imm32(b, X64_RDX, 3);
        x64_mov_imm32(b, X64_R10, 0x22);
        x64_mov_imm64(b, X64_R8, -1);
        x64_xor_rr32(b, X64_R9, X64_R9);
        emit_sys_mmap(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_oom_unlock);

        x64_lea_data(b, X64_RCX, BSS_ARENA_HEAD);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RDX);
        x64_mov_imm32(b, X64_RDX, 65536);
        x64_mov_mem_store(b, X64_RAX, 8, X64_RDX);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rr(b, X64_RDX, X64_RSI);
        x64_add_ri32(b, X64_RDX, 48); /* 32B arena hdr + 16B block hdr + size */
        x64_mov_mem_store(b, X64_RAX, 16, X64_RDX);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RAX);
        x64_add_ri32(b, X64_RAX, 32);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RSI);
        x64_mov_imm64(b, X64_RDX, 0x414B534D);
        x64_mov_mem_store(b, X64_RAX, 8, X64_RDX);
        x64_add_ri32(b, X64_RAX, 16);

        /* Zero-initialize allocated bytes and update memory stats */
        x64_bind_label(b, l_zero_ret);
        x64_mov_rbp_store(b, -24, X64_RAX);
        x64_call_lbl(b, lbl_evict_freed);
        x64_mov_rbp_load(b, X64_RCX, -8);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        uint32_t l_zloop = x64_new_label(b);
        uint32_t l_zdone = x64_new_label(b);
        x64_bind_label(b, l_zloop);
        x64_cmp_rr(b, X64_RDX, X64_RCX);
        x64_jcc_lbl(b, X64_CC_AE, l_zdone);
        x64_xor_rr32(b, X64_R8, X64_R8);
        x64_mov_rr(b, X64_R9, X64_RAX);
        x64_add_rr(b, X64_R9, X64_RDX);
        x64_mov_mem_store(b, X64_R9, 0, X64_R8);
        x64_add_ri32(b, X64_RDX, 8);
        x64_jmp_lbl(b, l_zloop);
        x64_bind_label(b, l_zdone);

        x64_lea_data(b, X64_RCX, BSS_ALLOC_COUNT);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_add_ri32(b, X64_RDX, 1);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_lea_data(b, X64_RCX, BSS_LIVE_BYTES);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_add_rr(b, X64_RDX, X64_RSI);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_lea_data(b, X64_RCX, BSS_PEAK_BYTES);
        x64_mov_mem_load(b, X64_RSI, X64_RCX, 0);
        uint32_t l_sm_npk = x64_new_label(b);
        x64_cmp_rr(b, X64_RDX, X64_RSI);
        x64_jcc_lbl(b, X64_CC_LE, l_sm_npk);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_bind_label(b, l_sm_npk);

        emit_spin_unlock(b, BSS_ALLOC_LOCK);
        x64_mov_rbp_load(b, X64_RAX, -24);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_oom_unlock);
        emit_spin_unlock(b, BSS_ALLOC_LOCK);
        x64_jmp_lbl(b, lbl_panic_oom);
    }

    /* Internal helper: evict RAX from BSS_FREED_RING (replace with tombstone 1). Preserves RAX. */
    {
        x64_bind_label(b, lbl_evict_freed);
        x64_mov_rr(b, X64_R9, X64_RAX);
        x64_mov_imm32(b, X64_RCX, 4);
        x64_shr_cl(b, X64_R9);
        x64_lea_data(b, X64_R10, BSS_FREED_RING);
        x64_xor_rr32(b, X64_R11, X64_R11);
        uint32_t l_eloop = x64_new_label(b);
        uint32_t l_edone = x64_new_label(b);
        uint32_t l_enext = x64_new_label(b);
        x64_bind_label(b, l_eloop);
        x64_cmp_ri32(b, X64_R11, 8);
        x64_jcc_lbl(b, X64_CC_GE, l_edone);
        x64_mov_rr(b, X64_RDX, X64_R9);
        x64_add_rr(b, X64_RDX, X64_R11);
        x64_and_ri32(b, X64_RDX, (int32_t)(BSS_FREED_SLOTS - 1));
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDX);
        x64_add_rr(b, X64_RDX, X64_R10);
        x64_mov_mem_load(b, X64_RSI, X64_RDX, 0);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_edone);
        x64_cmp_rr(b, X64_RSI, X64_RAX);
        x64_jcc_lbl(b, X64_CC_NE, l_enext);
        x64_mov_imm32(b, X64_RSI, 1);
        x64_mov_mem_store(b, X64_RDX, 0, X64_RSI);
        x64_bind_label(b, l_enext);
        x64_add_ri32(b, X64_R11, 1);
        x64_jmp_lbl(b, l_eloop);
        x64_bind_label(b, l_edone);
        x64_ret(b);
    }

    /* Internal UAF check helper: checks RDI against BSS_FREED_RING (preserves RDI/RSI/RDX/R8) */
    uint32_t lbl_check_uaf = x64_new_label(b);
    {
        x64_bind_label(b, lbl_check_uaf);
        uint32_t l_ok = x64_new_label(b);
        uint32_t l_uaf = x64_new_label(b);
        uint32_t l_ploop = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 1);
        x64_jcc_lbl(b, X64_CC_BE, l_ok);
        /* Slot index = (rdi >> 4) & 511 */
        x64_mov_rr(b, X64_R9, X64_RDI);
        x64_mov_imm32(b, X64_RCX, 4);
        x64_shr_cl(b, X64_R9);
        x64_lea_data(b, X64_R10, BSS_FREED_RING);
        x64_xor_rr32(b, X64_R11, X64_R11); /* step = 0..7 */
        x64_bind_label(b, l_ploop);
        x64_cmp_ri32(b, X64_R11, 8);
        x64_jcc_lbl(b, X64_CC_GE, l_ok);
        x64_mov_rr(b, X64_RAX, X64_R9);
        x64_add_rr(b, X64_RAX, X64_R11);
        x64_and_ri32(b, X64_RAX, (int32_t)(BSS_FREED_SLOTS - 1));
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RAX);
        x64_add_rr(b, X64_RAX, X64_R10);
        x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_ok);
        x64_cmp_rr(b, X64_RAX, X64_RDI);
        x64_jcc_lbl(b, X64_CC_E, l_uaf);
        x64_add_ri32(b, X64_R11, 1);
        x64_jmp_lbl(b, l_ploop);

        x64_bind_label(b, l_ok);
        x64_ret(b);

        x64_bind_label(b, l_uaf);
        x64_lea_rodata(b, X64_RAX, ro_uaf);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    /* ---------------- aksum_free(rdi=ptr) ---------------- */
    {
        x64_bind_label(b, rt->lbl_free);
        uint32_t l_ret_fast = x64_new_label(b);
        uint32_t l_ret_unlock = x64_new_label(b);
        uint32_t l_dbl_free = x64_new_label(b);
        uint32_t l_chk_large = x64_new_label(b);
        uint32_t l_record_freed = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 1);
        x64_jcc_lbl(b, X64_CC_BE, l_ret_fast);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        x64_mov_rbp_store(b, -8, X64_RDI);
        emit_spin_lock(b, BSS_ALLOC_LOCK);
        x64_mov_rbp_load(b, X64_RDI, -8);

        /* Check BSS_FREED_RING BEFORE reading potentially unmapped headers */
        {
            x64_mov_rr(b, X64_R9, X64_RDI);
            x64_mov_imm32(b, X64_RCX, 4);
            x64_shr_cl(b, X64_R9);
            x64_lea_data(b, X64_R10, BSS_FREED_RING);
            x64_xor_rr32(b, X64_R11, X64_R11);
            uint32_t l_floop = x64_new_label(b), l_fdone = x64_new_label(b);
            x64_bind_label(b, l_floop);
            x64_cmp_ri32(b, X64_R11, 8);
            x64_jcc_lbl(b, X64_CC_GE, l_fdone);
            x64_mov_rr(b, X64_RAX, X64_R9);
            x64_add_rr(b, X64_RAX, X64_R11);
            x64_and_ri32(b, X64_RAX, (int32_t)(BSS_FREED_SLOTS - 1));
            x64_mov_imm32(b, X64_RCX, 3);
            x64_shl_cl(b, X64_RAX);
            x64_add_rr(b, X64_RAX, X64_R10);
            x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
            x64_cmp_ri32(b, X64_RAX, 0);
            x64_jcc_lbl(b, X64_CC_E, l_fdone);
            x64_cmp_rr(b, X64_RAX, X64_RDI);
            x64_jcc_lbl(b, X64_CC_E, l_dbl_free);
            x64_add_ri32(b, X64_R11, 1);
            x64_jmp_lbl(b, l_floop);
            x64_bind_label(b, l_fdone);
        }

        /* First check if RDI belongs to live BSS_LARGE_HEAD list (hdr+32 == RDI) */
        x64_lea_data(b, X64_RCX, BSS_LARGE_HEAD);
        uint32_t l_lwalk = x64_new_label(b);
        x64_bind_label(b, l_lwalk);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_chk_large);
        x64_mov_rr(b, X64_RAX, X64_RDX);
        x64_add_ri32(b, X64_RAX, 32);
        x64_cmp_rr(b, X64_RAX, X64_RDI);
        uint32_t l_lnext = x64_new_label(b);
        x64_jcc_lbl(b, X64_CC_NE, l_lnext);
        /* Found live large block: update counters, unlink, munmap, then record in freed ring */
        x64_mov_mem_load(b, X64_RSI, X64_RDX, 16); /* req_size */
        x64_mov_mem_load(b, X64_R8, X64_RDX, 8);   /* map_size */
        x64_mov_rbp_store(b, -16, X64_RDX);        /* hdr */
        x64_mov_rbp_store(b, -24, X64_R8);         /* map_size */
        x64_mov_mem_load(b, X64_RAX, X64_RDX, 0);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RAX);
        x64_lea_data(b, X64_RCX, BSS_FREE_COUNT);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_add_ri32(b, X64_RDX, 1);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_lea_data(b, X64_RCX, BSS_LIVE_BYTES);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_sub_rr(b, X64_RDX, X64_RSI);
        uint32_t l_lg_pos = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_GE, l_lg_pos);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_bind_label(b, l_lg_pos);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);
        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_mov_rbp_load(b, X64_RSI, -24);
        emit_sys_munmap(b);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_jmp_lbl(b, l_record_freed);
        x64_bind_label(b, l_lnext);
        x64_mov_rr(b, X64_RCX, X64_RDX);
        x64_jmp_lbl(b, l_lwalk);

        /* Otherwise check if RDI falls inside a live small arena before reading [rdi - 8] */
        x64_bind_label(b, l_chk_large);
        x64_lea_data(b, X64_RCX, BSS_ARENA_HEAD);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        uint32_t l_awalk = x64_new_label(b);
        uint32_t l_anext = x64_new_label(b);
        uint32_t l_in_arena = x64_new_label(b);
        x64_bind_label(b, l_awalk);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_ret_unlock);
        x64_mov_rr(b, X64_RAX, X64_RDX);
        x64_add_ri32(b, X64_RAX, 48); /* 32B arena hdr + 16B block hdr */
        x64_cmp_rr(b, X64_RDI, X64_RAX);
        x64_jcc_lbl(b, X64_CC_B, l_anext);
        x64_mov_mem_load(b, X64_RSI, X64_RDX, 16); /* arena used */
        x64_add_rr(b, X64_RSI, X64_RDX);
        x64_cmp_rr(b, X64_RDI, X64_RSI);
        x64_jcc_lbl(b, X64_CC_B, l_in_arena);
        x64_bind_label(b, l_anext);
        x64_mov_mem_load(b, X64_RDX, X64_RDX, 0);
        x64_jmp_lbl(b, l_awalk);

        x64_bind_label(b, l_in_arena);
        /* Verify 16B block header magic [rdi - 8] */
        x64_mov_mem_load(b, X64_RAX, X64_RDI, -8);
        x64_mov_imm64(b, X64_RCX, 0x46524545); /* "FREE" */
        x64_cmp_rr(b, X64_RAX, X64_RCX);
        x64_jcc_lbl(b, X64_CC_E, l_dbl_free);
        x64_mov_imm64(b, X64_RCX, 0x414B534D); /* "AKSM" */
        x64_cmp_rr(b, X64_RAX, X64_RCX);
        x64_jcc_lbl(b, X64_CC_NE, l_ret_unlock);

        /* Mark freed & update stats */
        x64_mov_imm64(b, X64_RCX, 0x46524545); /* "FREE" */
        x64_mov_mem_store(b, X64_RDI, -8, X64_RCX);
        x64_mov_mem_load(b, X64_RSI, X64_RDI, -16); /* req_size */

        x64_lea_data(b, X64_RCX, BSS_FREE_COUNT);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_add_ri32(b, X64_RDX, 1);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);

        x64_lea_data(b, X64_RCX, BSS_LIVE_BYTES);
        x64_mov_mem_load(b, X64_RDX, X64_RCX, 0);
        x64_sub_rr(b, X64_RDX, X64_RSI);
        uint32_t l_sm_pos = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_GE, l_sm_pos);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_bind_label(b, l_sm_pos);
        x64_mov_mem_store(b, X64_RCX, 0, X64_RDX);

        /* Record freed pointer RDI into BSS_FREED_RING */
        x64_bind_label(b, l_record_freed);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_rr(b, X64_R9, X64_RDI);
        x64_mov_imm32(b, X64_RCX, 4);
        x64_shr_cl(b, X64_R9);
        x64_lea_data(b, X64_R10, BSS_FREED_RING);
        x64_xor_rr32(b, X64_R11, X64_R11);
        uint32_t l_rloop = x64_new_label(b);
        uint32_t l_rfull = x64_new_label(b);
        x64_bind_label(b, l_rloop);
        x64_cmp_ri32(b, X64_R11, 8);
        x64_jcc_lbl(b, X64_CC_GE, l_rfull);
        x64_mov_rr(b, X64_RAX, X64_R9);
        x64_add_rr(b, X64_RAX, X64_R11);
        x64_and_ri32(b, X64_RAX, (int32_t)(BSS_FREED_SLOTS - 1));
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RAX);
        x64_add_rr(b, X64_RAX, X64_R10);
        x64_mov_mem_load(b, X64_RDX, X64_RAX, 0);
        x64_cmp_ri32(b, X64_RDX, 1);
        uint32_t l_rnext = x64_new_label(b);
        x64_jcc_lbl(b, X64_CC_A, l_rnext);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RDI);
        x64_jmp_lbl(b, l_ret_unlock);
        x64_bind_label(b, l_rnext);
        x64_add_ri32(b, X64_R11, 1);
        x64_jmp_lbl(b, l_rloop);

        x64_bind_label(b, l_rfull);
        x64_mov_rr(b, X64_RAX, X64_R9);
        x64_and_ri32(b, X64_RAX, (int32_t)(BSS_FREED_SLOTS - 1));
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RAX);
        x64_add_rr(b, X64_RAX, X64_R10);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RDI);

        x64_bind_label(b, l_ret_unlock);
        emit_spin_unlock(b, BSS_ALLOC_LOCK);
        x64_leave(b);
        x64_bind_label(b, l_ret_fast);
        x64_ret(b);

        x64_bind_label(b, l_dbl_free);
        emit_spin_unlock(b, BSS_ALLOC_LOCK);
        x64_lea_rodata(b, X64_RAX, ro_dbl_free);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    /* ---------------- aksum_rt_shutdown() ---------------- */
    {
        x64_bind_label(b, rt->lbl_shutdown);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 48);
        x64_push(b, X64_RBX);
        x64_push(b, X64_R12);

        /* Snapshot memory counters before optional leak debug report */
        x64_lea_data(b, X64_RAX, BSS_LIVE_BYTES);
        x64_mov_mem_load(b, X64_RCX, X64_RAX, 0);
        x64_mov_rbp_store(b, -8, X64_RCX);
        uint32_t l_no_dbg = x64_new_label(b);
        x64_cmp_ri32(b, X64_RCX, 0);
        x64_jcc_lbl(b, X64_CC_LE, l_no_dbg);

        x64_lea_data(b, X64_RAX, BSS_PEAK_BYTES);
        x64_mov_mem_load(b, X64_RCX, X64_RAX, 0);
        x64_mov_rbp_store(b, -16, X64_RCX);
        x64_lea_data(b, X64_RAX, BSS_ALLOC_COUNT);
        x64_mov_mem_load(b, X64_RCX, X64_RAX, 0);
        x64_mov_rbp_store(b, -24, X64_RCX);
        x64_lea_data(b, X64_RAX, BSS_FREE_COUNT);
        x64_mov_mem_load(b, X64_RCX, X64_RAX, 0);
        x64_mov_rbp_store(b, -32, X64_RCX);

        /* Scan envp for "AKSUM_MEM_DEBUG=1\0" (18 bytes) */
        x64_lea_data(b, X64_RAX, BSS_ENVP);
        x64_mov_mem_load(b, X64_RBX, X64_RAX, 0);
        x64_cmp_ri32(b, X64_RBX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_no_dbg);

        uint32_t l_env_loop = x64_new_label(b);
        uint32_t l_env_next = x64_new_label(b);
        uint32_t l_env_cmp = x64_new_label(b);
        uint32_t l_env_hit = x64_new_label(b);
        x64_bind_label(b, l_env_loop);
        x64_mov_mem_load(b, X64_RSI, X64_RBX, 0);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_no_dbg);
        x64_lea_rodata(b, X64_RDI, ro_mem_dbg_env);
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_bind_label(b, l_env_cmp);
        x64_cmp_ri32(b, X64_RCX, 18);
        x64_jcc_lbl(b, X64_CC_GE, l_env_hit);
        x64_mov_rr(b, X64_R8, X64_RSI);
        x64_add_rr(b, X64_R8, X64_RCX);
        x64_mov_mem8_load_z(b, X64_RAX, X64_R8);
        x64_mov_rr(b, X64_R9, X64_RDI);
        x64_add_rr(b, X64_R9, X64_RCX);
        x64_mov_mem8_load_z(b, X64_RDX, X64_R9);
        x64_cmp_rr(b, X64_RAX, X64_RDX);
        x64_jcc_lbl(b, X64_CC_NE, l_env_next);
        x64_add_ri32(b, X64_RCX, 1);
        x64_jmp_lbl(b, l_env_cmp);
        x64_bind_label(b, l_env_next);
        x64_add_ri32(b, X64_RBX, 8);
        x64_jmp_lbl(b, l_env_loop);

        x64_bind_label(b, l_env_hit);
        x64_lea_rodata(b, X64_RAX, ro_dbg_hdr);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_lea_rodata(b, X64_RAX, ro_dbg_peak);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_lea_rodata(b, X64_RAX, ro_dbg_allocs);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_mov_rbp_load(b, X64_RDI, -24);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_lea_rodata(b, X64_RAX, ro_dbg_frees);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_mov_rbp_load(b, X64_RDI, -32);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_lea_rodata(b, X64_RAX, ro_nl);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);

        x64_bind_label(b, l_no_dbg);
        /* Unmap large blocks */
        x64_lea_data(b, X64_RAX, BSS_LARGE_HEAD);
        x64_mov_mem_load(b, X64_RBX, X64_RAX, 0);
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RCX);
        uint32_t l_lg = x64_new_label(b);
        uint32_t l_lg_done = x64_new_label(b);
        x64_bind_label(b, l_lg);
        x64_cmp_ri32(b, X64_RBX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_lg_done);
        x64_mov_mem_load(b, X64_R12, X64_RBX, 0);
        x64_mov_mem_load(b, X64_RSI, X64_RBX, 8);
        x64_mov_rr(b, X64_RDI, X64_RBX);
        emit_sys_munmap(b);
        x64_mov_rr(b, X64_RBX, X64_R12);
        x64_jmp_lbl(b, l_lg);
        x64_bind_label(b, l_lg_done);

        /* Unmap arenas */
        x64_lea_data(b, X64_RAX, BSS_ARENA_HEAD);
        x64_mov_mem_load(b, X64_RBX, X64_RAX, 0);
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RCX);
        uint32_t l_ar = x64_new_label(b);
        uint32_t l_ar_done = x64_new_label(b);
        x64_bind_label(b, l_ar);
        x64_cmp_ri32(b, X64_RBX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_ar_done);
        x64_mov_mem_load(b, X64_R12, X64_RBX, 0);
        x64_mov_mem_load(b, X64_RSI, X64_RBX, 8);
        x64_mov_rr(b, X64_RDI, X64_RBX);
        emit_sys_munmap(b);
        x64_mov_rr(b, X64_RBX, X64_R12);
        x64_jmp_lbl(b, l_ar);
        x64_bind_label(b, l_ar_done);

        x64_pop(b, X64_R12);
        x64_pop(b, X64_RBX);
        x64_leave(b);
        x64_ret(b);
    }

    /* ---------------- Memory Diagnostic Counter Getters ---------------- */
    x64_bind_label(b, rt->lbl_mem_live_bytes);
    x64_lea_data(b, X64_RCX, BSS_LIVE_BYTES);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);

    x64_bind_label(b, rt->lbl_mem_peak_bytes);
    x64_lea_data(b, X64_RCX, BSS_PEAK_BYTES);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);

    x64_bind_label(b, rt->lbl_mem_alloc_count);
    x64_lea_data(b, X64_RCX, BSS_ALLOC_COUNT);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);

    x64_bind_label(b, rt->lbl_mem_free_count);
    x64_lea_data(b, X64_RCX, BSS_FREE_COUNT);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);

    /* ---------------- Low-level OS/Memory/Float Intrinsics ---------------- */
    /* aksum_syscall6(nr, a1, a2, a3, a4, a5, a6) */
    x64_bind_label(b, rt->lbl_syscall6);
    x64_push(b, X64_RBP);
    x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_mov_rr(b, X64_RAX, X64_RDI);
    x64_mov_rr(b, X64_RDI, X64_RSI);
    x64_mov_rr(b, X64_RSI, X64_RDX);
    x64_mov_rr(b, X64_RDX, X64_RCX);
    x64_mov_rr(b, X64_R10, X64_R8);
    x64_mov_rr(b, X64_R8, X64_R9);
    x64_mov_rbp_load(b, X64_R9, 16);
    x64_syscall(b);
    x64_leave(b);
    x64_ret(b);

    /* aksum_rt_ccall(fn_ptr, a0, a1, a2, a3, a4, a5) */
    {
        uint32_t l_null = x64_new_label(b);
        x64_bind_label(b, rt->lbl_ccall);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_null);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_mov_rr(b, X64_R11, X64_RDI);
        x64_mov_rbp_load(b, X64_R10, 16);
        x64_mov_rr(b, X64_RDI, X64_RSI);
        x64_mov_rr(b, X64_RSI, X64_RDX);
        x64_mov_rr(b, X64_RDX, X64_RCX);
        x64_mov_rr(b, X64_RCX, X64_R8);
        x64_mov_rr(b, X64_R8, X64_R9);
        x64_mov_rr(b, X64_R9, X64_R10);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_call_reg(b, X64_R11);
        x64_leave(b);
        x64_ret(b);
        x64_bind_label(b, l_null);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_ret(b);
    }

    /* __ak_mem_read8(rdi=ptr, rsi=off) */
    x64_bind_label(b, rt->lbl_mem_read8);
    x64_add_rr(b, X64_RDI, X64_RSI);
    x64_mov_mem8_load_z(b, X64_RAX, X64_RDI);
    x64_ret(b);

    /* __ak_mem_write8(rdi=ptr, rsi=off, rdx=val) */
    x64_bind_label(b, rt->lbl_mem_write8);
    x64_add_rr(b, X64_RDI, X64_RSI);
    x64_mov_mem8_store(b, X64_RDI, X64_RDX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_ret(b);

    /* __ak_mem_read64(rdi=ptr, rsi=off) */
    x64_bind_label(b, rt->lbl_mem_read64);
    x64_add_rr(b, X64_RDI, X64_RSI);
    x64_mov_mem_load(b, X64_RAX, X64_RDI, 0);
    x64_ret(b);

    /* __ak_mem_write64(rdi=ptr, rsi=off, rdx=val) */
    x64_bind_label(b, rt->lbl_mem_write64);
    x64_add_rr(b, X64_RDI, X64_RSI);
    x64_mov_mem_store(b, X64_RDI, 0, X64_RDX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_ret(b);

    /* __ak_str_ptr / __ak_ptr_to_str: identity */
    x64_bind_label(b, rt->lbl_str_ptr);
    x64_mov_rr(b, X64_RAX, X64_RDI);
    x64_ret(b);

    x64_bind_label(b, rt->lbl_ptr_to_str);
    x64_mov_rr(b, X64_RAX, X64_RDI);
    x64_ret(b);

    /* __ak_argc() */
    x64_bind_label(b, rt->lbl_argc);
    x64_lea_data(b, X64_RCX, BSS_ARGC);
    x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
    x64_ret(b);

    /* __ak_argv(rdi=idx) */
    {
        x64_bind_label(b, rt->lbl_argv);
        uint32_t l_oob = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_L, l_oob);
        x64_lea_data(b, X64_RCX, BSS_ARGC);
        x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
        x64_cmp_rr(b, X64_RDI, X64_RAX);
        x64_jcc_lbl(b, X64_CC_GE, l_oob);
        x64_lea_data(b, X64_RCX, BSS_ARGV);
        x64_mov_mem_load(b, X64_RAX, X64_RCX, 0);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDI); /* idx * 8 */
        x64_add_rr(b, X64_RAX, X64_RDI);
        x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
        x64_ret(b);
        x64_bind_label(b, l_oob);
        x64_lea_rodata(b, X64_RAX, ro_empty);
        x64_ret(b);
    }

    /* __ak_sqrt(rdi=f64_bits) -> rax f64_bits */
    x64_bind_label(b, rt->lbl_sqrt);
    x64_movq_xmm_r(b, X64_XMM0, X64_RDI);
    x64_sqrtsd(b, X64_XMM0, X64_XMM0);
    x64_movq_r_xmm(b, X64_RAX, X64_XMM0);
    x64_ret(b);

    /* __ak_f_to_i(rdi=f64_bits) -> rax i64 */
    x64_bind_label(b, rt->lbl_f_to_i);
    x64_movq_xmm_r(b, X64_XMM0, X64_RDI);
    x64_cvttsd2si(b, X64_RAX, X64_XMM0);
    x64_ret(b);

    /* __ak_i_to_f(rdi=i64) -> rax f64_bits */
    x64_bind_label(b, rt->lbl_i_to_f);
    x64_cvtsi2sd(b, X64_XMM0, X64_RDI);
    x64_movq_r_xmm(b, X64_RAX, X64_XMM0);
    x64_ret(b);

    /* aksum_rt_f_to_str(rdi=f64_bits) -> rax cstr */
    x64_bind_label(b, rt->lbl_f_to_str);
    x64_movq_xmm_r(b, X64_XMM0, X64_RDI);
    x64_jmp_lbl(b, rt->lbl_f64_to_str);

    /* ---------------- Threading & Atomics ---------------- */
    /* aksum_rt_thread_spawn(rdi=fn_ptr, rsi=arg) -> rax=ctl_handle */
    /* ctl layout at mmap_base: [0]=base, [8]=size, [16]=tid(uint32), [24]=ret_val */
    {
        x64_bind_label(b, rt->lbl_thread_spawn);
        x64_push(b, X64_RBX);
        x64_push(b, X64_R12);
        x64_push(b, X64_R13);
        x64_push(b, X64_R14);
        x64_mov_rr(b, X64_R12, X64_RDI); /* fn_ptr */
        x64_mov_rr(b, X64_R13, X64_RSI); /* arg */

        /* mmap 1MB stack + ctl header */
        x64_xor_rr32(b, X64_RDI, X64_RDI);
        x64_mov_imm32(b, X64_RSI, 1048576);
        x64_mov_imm32(b, X64_RDX, 3);       /* PROT_READ|PROT_WRITE */
        x64_mov_imm32(b, X64_R10, 0x20022); /* MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK */
        x64_mov_imm64(b, X64_R8, -1);
        x64_xor_rr32(b, X64_R9, X64_R9);
        emit_sys_mmap(b);
        uint32_t l_mmap_fail = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_mmap_fail);

        x64_mov_rr(b, X64_R14, X64_RAX); /* ctl */
        x64_mov_mem_store(b, X64_R14, 0, X64_R14);
        x64_mov_imm32(b, X64_RCX, 1048576);
        x64_mov_mem_store(b, X64_R14, 8, X64_RCX);
        x64_mov_imm32(b, X64_RCX, 1);
        x64_mov_mem_store(b, X64_R14, 16, X64_RCX);

        /* SYS_clone(flags, child_stack_top, &ctl->tid, &ctl->tid, 0) */
        x64_mov_imm32(b, X64_RDI, 0x01350F00);
        x64_mov_rr(b, X64_RSI, X64_R14);
        x64_add_ri32(b, X64_RSI, 1048576);
        x64_mov_rr(b, X64_RDX, X64_R14);
        x64_add_ri32(b, X64_RDX, 16);
        x64_mov_rr(b, X64_R10, X64_RDX);
        x64_xor_rr32(b, X64_R8, X64_R8);
        x64_mov_imm32(b, X64_RAX, 56); /* SYS_clone */
        x64_syscall(b);

        uint32_t l_parent = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_parent);

        /* Child thread */
        x64_xor_rr32(b, X64_RBP, X64_RBP);
        x64_mov_rr(b, X64_RDI, X64_R13);
        x64_call_reg(b, X64_R12);
        x64_mov_mem_store(b, X64_R14, 24, X64_RAX);
        x64_xor_rr32(b, X64_RDI, X64_RDI);
        x64_mov_imm32(b, X64_RAX, 60); /* SYS_exit (this thread only) */
        x64_syscall(b);

        x64_bind_label(b, l_parent);
        uint32_t l_clone_fail = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_clone_fail);
        x64_mov_rr(b, X64_RAX, X64_R14);
        x64_pop(b, X64_R14);
        x64_pop(b, X64_R13);
        x64_pop(b, X64_R12);
        x64_pop(b, X64_RBX);
        x64_ret(b);

        x64_bind_label(b, l_clone_fail);
        x64_mov_rr(b, X64_RDI, X64_R14);
        x64_mov_imm32(b, X64_RSI, 1048576);
        emit_sys_munmap(b);
        x64_bind_label(b, l_mmap_fail);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_pop(b, X64_R14);
        x64_pop(b, X64_R13);
        x64_pop(b, X64_R12);
        x64_pop(b, X64_RBX);
        x64_ret(b);
    }

    /* aksum_rt_thread_join(rdi=ctl_handle) -> rax=ret_val */
    {
        x64_bind_label(b, rt->lbl_thread_join);
        uint32_t l_null = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_null);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 16);
        x64_mov_rbp_store(b, -8, X64_RDI);

        uint32_t l_wait = x64_new_label(b);
        uint32_t l_done = x64_new_label(b);
        x64_bind_label(b, l_wait);
        x64_mov_rbp_load(b, X64_R8, -8);
        x64_mov_mem_load(b, X64_RDX, X64_R8, 16);
        x64_mov_imm64(b, X64_RCX, 0xFFFFFFFFLL);
        x64_and_rr(b, X64_RDX, X64_RCX);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_done);

        /* SYS_futex(&ctl->tid, FUTEX_WAIT=0, tid, 0, 0, 0) */
        x64_mov_rr(b, X64_RDI, X64_R8);
        x64_add_ri32(b, X64_RDI, 16);
        x64_xor_rr32(b, X64_RSI, X64_RSI);
        x64_xor_rr32(b, X64_R10, X64_R10);
        x64_xor_rr32(b, X64_R8, X64_R8);
        x64_xor_rr32(b, X64_R9, X64_R9);
        x64_mov_imm32(b, X64_RAX, 202);
        x64_syscall(b);
        x64_jmp_lbl(b, l_wait);

        x64_bind_label(b, l_done);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 24);
        x64_mov_rbp_store(b, -16, X64_RAX);
        x64_mov_mem_load(b, X64_RSI, X64_RDI, 8);
        emit_sys_munmap(b);
        x64_mov_rbp_load(b, X64_RAX, -16);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_null);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_ret(b);
    }

    /* aksum_rt_atomic_load(rdi=ptr) */
    x64_bind_label(b, rt->lbl_atomic_load);
    x64_mov_mem_load(b, X64_RAX, X64_RDI, 0);
    x64_ret(b);

    /* aksum_rt_atomic_store(rdi=ptr, rsi=val) */
    x64_bind_label(b, rt->lbl_atomic_store);
    x64_mov_rr(b, X64_RAX, X64_RSI);
    x64_lock_xchg(b, X64_RDI, X64_RAX);
    x64_xor_rr32(b, X64_RAX, X64_RAX);
    x64_ret(b);

    /* aksum_rt_atomic_add(rdi=ptr, rsi=delta) -> old_val */
    x64_bind_label(b, rt->lbl_atomic_add);
    x64_mov_rr(b, X64_RAX, X64_RSI);
    x64_lock_xadd(b, X64_RDI, X64_RAX);
    x64_ret(b);

    /* aksum_rt_atomic_cas(rdi=ptr, rsi=expected, rdx=desired) -> 1 if swapped else 0 */
    x64_bind_label(b, rt->lbl_atomic_cas);
    x64_mov_rr(b, X64_RAX, X64_RSI);
    x64_lock_cmpxchg(b, X64_RDI, X64_RDX);
    x64_setcc_al(b, X64_CC_E);
    x64_movzbq_r_al(b, X64_RAX);
    x64_ret(b);

    /* ---------------- i64_to_str(rdi=v) ---------------- */
    {
        x64_bind_label(b, rt->lbl_i64_to_str);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 64);

        uint32_t l_nz = x64_new_label(b);
        uint32_t l_not_min = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_nz);
        x64_mov_imm32(b, X64_RDI, 2);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_imm32(b, X64_RCX, '0');
        x64_mov_mem8_store(b, X64_RAX, X64_RCX);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_nz);
        x64_mov_imm64(b, X64_RCX, INT64_MIN);
        x64_cmp_rr(b, X64_RDI, X64_RCX);
        x64_jcc_lbl(b, X64_CC_NE, l_not_min);
        x64_mov_imm32(b, X64_RDI, 24);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_lea_rodata(b, X64_RSI, ro_int_min);
        x64_mov_imm32(b, X64_RDX, 21);
        x64_call_lbl(b, rt->lbl_memcpy);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_not_min);
        /* Track negative, convert digits backward in stack buffer [-40..-8] */
        x64_xor_rr32(b, X64_R8, X64_R8); /* neg=0 */
        uint32_t l_pos = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_GE, l_pos);
        x64_mov_imm32(b, X64_R8, 1);
        x64_neg(b, X64_RDI);
        x64_bind_label(b, l_pos);

        x64_mov_rr(b, X64_RAX, X64_RDI);
        x64_mov_rr(b, X64_RSI, X64_RBP);
        x64_sub_ri32(b, X64_RSI, 16); /* end pointer */
        x64_mov_imm32(b, X64_RCX, 0);
        x64_mov_mem8_store(b, X64_RSI, X64_RCX); /* NUL */
        x64_mov_imm32(b, X64_R9, 10);

        uint32_t l_dloop = x64_new_label(b);
        x64_bind_label(b, l_dloop);
        x64_sub_ri32(b, X64_RSI, 1);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_div_r(b, X64_R9);
        x64_add_ri32(b, X64_RDX, '0');
        x64_mov_mem8_store(b, X64_RSI, X64_RDX);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_dloop);

        uint32_t l_nosign = x64_new_label(b);
        x64_cmp_ri32(b, X64_R8, 0);
        x64_jcc_lbl(b, X64_CC_E, l_nosign);
        x64_sub_ri32(b, X64_RSI, 1);
        x64_mov_imm32(b, X64_RCX, '-');
        x64_mov_mem8_store(b, X64_RSI, X64_RCX);
        x64_bind_label(b, l_nosign);

        x64_mov_rr(b, X64_RDX, X64_RBP);
        x64_sub_ri32(b, X64_RDX, 15);
        x64_sub_rr(b, X64_RDX, X64_RSI); /* length incl NUL */
        x64_mov_rbp_store(b, -8, X64_RSI);
        x64_mov_rbp_store(b, -48, X64_RDX);
        x64_mov_rr(b, X64_RDI, X64_RDX);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RDX, -48);
        x64_call_lbl(b, rt->lbl_memcpy);
        x64_leave(b);
        x64_ret(b);
    }

    /* ---------------- u64_to_str(rdi=v) ---------------- */
    {
        x64_bind_label(b, rt->lbl_u64_to_str);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 64);

        uint32_t l_nz = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_nz);
        x64_mov_imm32(b, X64_RDI, 2);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_imm32(b, X64_RCX, '0');
        x64_mov_mem8_store(b, X64_RAX, X64_RCX);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_nz);
        x64_mov_rr(b, X64_RAX, X64_RDI);
        x64_mov_rr(b, X64_RSI, X64_RBP);
        x64_sub_ri32(b, X64_RSI, 16);
        x64_mov_imm32(b, X64_RCX, 0);
        x64_mov_mem8_store(b, X64_RSI, X64_RCX);
        x64_mov_imm32(b, X64_R9, 10);

        uint32_t l_dloop = x64_new_label(b);
        x64_bind_label(b, l_dloop);
        x64_sub_ri32(b, X64_RSI, 1);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_div_r(b, X64_R9);
        x64_add_ri32(b, X64_RDX, '0');
        x64_mov_mem8_store(b, X64_RSI, X64_RDX);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_dloop);

        x64_mov_rr(b, X64_RDX, X64_RBP);
        x64_sub_ri32(b, X64_RDX, 15);
        x64_sub_rr(b, X64_RDX, X64_RSI);
        x64_mov_rbp_store(b, -8, X64_RSI);
        x64_mov_rbp_store(b, -48, X64_RDX);
        x64_mov_rr(b, X64_RDI, X64_RDX);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RDX, -48);
        x64_call_lbl(b, rt->lbl_memcpy);
        x64_leave(b);
        x64_ret(b);
    }

    /* ---------------- f64_to_str(xmm0=val) ---------------- */
    {
        x64_bind_label(b, rt->lbl_f64_to_str);
        x64_push(b, X64_RBP);
        x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 64);

        /* Test (bits & 0x7FFFFFFFFFFFFFFF) == 0 */
        x64_movq_r_xmm(b, X64_RAX, X64_XMM0);
        x64_mov_imm64(b, X64_RDX, 0x7FFFFFFFFFFFFFFFLL);
        x64_and_rr(b, X64_RAX, X64_RDX);
        uint32_t l_fnz = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_fnz);
        x64_mov_imm32(b, X64_RDI, 2);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_imm32(b, X64_RCX, '0');
        x64_mov_mem8_store(b, X64_RAX, X64_RCX);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_fnz);
        /* Check Inf / NaN: exponent == 0x7FF0000000000000 */
        x64_mov_imm64(b, X64_RCX, 0x7FF0000000000000LL);
        x64_cmp_rr(b, X64_RAX, X64_RCX);
        uint32_t l_finite = x64_new_label(b);
        x64_jcc_lbl(b, X64_CC_B, l_finite);
        x64_jcc_lbl(b, X64_CC_E, x64_new_label(b)); /* handle below cleanly */
        /* If > 0x7FF0... => NaN */
        x64_lea_rodata(b, X64_RAX, ro_nan);
        x64_leave(b);
        x64_ret(b);
        /* Bind the E label for Inf */
        x64_bind_label(b, (uint32_t)(b->label_count - 1));
        x64_movq_r_xmm(b, X64_RAX, X64_XMM0);
        x64_cmp_ri32(b, X64_RAX, 0);
        uint32_t l_pinf = x64_new_label(b);
        x64_jcc_lbl(b, X64_CC_GE, l_pinf);
        x64_lea_rodata(b, X64_RAX, ro_ninf);
        x64_leave(b);
        x64_ret(b);
        x64_bind_label(b, l_pinf);
        x64_lea_rodata(b, X64_RAX, ro_inf);
        x64_leave(b);
        x64_ret(b);

        x64_bind_label(b, l_finite);
        /* Save sign bit in [-8] and abs(val) in xmm0 */
        x64_movq_r_xmm(b, X64_RCX, X64_XMM0);
        x64_xor_rr32(b, X64_R8, X64_R8);
        uint32_t l_fpos = x64_new_label(b);
        x64_cmp_ri32(b, X64_RCX, 0);
        x64_jcc_lbl(b, X64_CC_GE, l_fpos);
        x64_mov_imm32(b, X64_R8, 1);
        x64_bind_label(b, l_fpos);
        x64_mov_rbp_store(b, -8, X64_R8); /* is_neg */
        x64_movq_xmm_r(b, X64_XMM0, X64_RAX); /* abs(val) */

        /* int_part = cvttsd2si(xmm0), frac = xmm0 - cvtsi2sd(int_part) */
        x64_cvttsd2si(b, X64_RAX, X64_XMM0);
        x64_mov_rbp_store(b, -16, X64_RAX); /* int_part */
        x64_cvtsi2sd(b, X64_XMM1, X64_RAX);
        x64_subsd(b, X64_XMM0, X64_XMM1);
        /* scale = 1e12 */
        x64_mov_imm64(b, X64_RCX, 1000000000000LL);
        x64_cvtsi2sd(b, X64_XMM1, X64_RCX);
        x64_mulsd(b, X64_XMM0, X64_XMM1);
        /* + 0.5 */
        x64_mov_imm64(b, X64_RCX, 0x3FE0000000000000LL); /* 0.5 */
        x64_movq_xmm_r(b, X64_XMM1, X64_RCX);
        x64_addsd(b, X64_XMM0, X64_XMM1);
        x64_cvttsd2si(b, X64_RAX, X64_XMM0);
        x64_mov_imm64(b, X64_RCX, 1000000000000LL);
        uint32_t l_nocarry = x64_new_label(b);
        x64_cmp_rr(b, X64_RAX, X64_RCX);
        x64_jcc_lbl(b, X64_CC_L, l_nocarry);
        x64_sub_rr(b, X64_RAX, X64_RCX);
        x64_mov_rbp_load(b, X64_RDX, -16);
        x64_add_ri32(b, X64_RDX, 1);
        x64_mov_rbp_store(b, -16, X64_RDX);
        x64_bind_label(b, l_nocarry);
        x64_mov_rbp_store(b, -24, X64_RAX); /* frac_int */

        /* Format int_part via i64_to_str (negate if is_neg) */
        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_mov_rbp_load(b, X64_R8, -8);
        uint32_t l_ineg_done = x64_new_label(b);
        x64_cmp_ri32(b, X64_R8, 0);
        x64_jcc_lbl(b, X64_CC_E, l_ineg_done);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_ineg_done);
        x64_neg(b, X64_RDI);
        x64_bind_label(b, l_ineg_done);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        x64_mov_rbp_store(b, -32, X64_RAX); /* int_str */

        /* Check if frac_int == 0 */
        x64_mov_rbp_load(b, X64_RCX, -24);
        uint32_t l_has_frac = x64_new_label(b);
        x64_cmp_ri32(b, X64_RCX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_has_frac);
        /* Return int_str (with '-' if -0.xxx? int_part=0 handled below if frac>0) */
        x64_leave(b);
        x64_ret(b);

        /* Has fraction: allocate 48 bytes, build result */
        x64_bind_label(b, l_has_frac);
        x64_mov_imm32(b, X64_RDI, 48);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -40, X64_RAX); /* out_buf */
        x64_mov_rr(b, X64_RDI, X64_RAX);
        /* If is_neg && int_part == 0, prepend '-' */
        x64_mov_rbp_load(b, X64_R8, -8);
        x64_mov_rbp_load(b, X64_R9, -16);
        uint32_t l_no_minus_zero = x64_new_label(b);
        x64_cmp_ri32(b, X64_R8, 0);
        x64_jcc_lbl(b, X64_CC_E, l_no_minus_zero);
        x64_cmp_ri32(b, X64_R9, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_no_minus_zero);
        x64_mov_imm32(b, X64_RCX, '-');
        x64_mov_mem8_store(b, X64_RDI, X64_RCX);
        x64_add_ri32(b, X64_RDI, 1);
        x64_bind_label(b, l_no_minus_zero);
        x64_mov_rbp_store(b, -48, X64_RDI); /* write cursor */

        x64_mov_rbp_load(b, X64_RDI, -32);
        x64_call_lbl(b, rt->lbl_str_byte_len);
        x64_mov_rbp_store(b, -56, X64_RAX); /* int_len */
        x64_mov_rr(b, X64_RDX, X64_RAX);
        x64_mov_rbp_load(b, X64_RDI, -48);
        x64_mov_rbp_load(b, X64_RSI, -32);
        x64_call_lbl(b, rt->lbl_memcpy);

        x64_mov_rbp_load(b, X64_RDI, -48);
        x64_mov_rbp_load(b, X64_RAX, -56);
        x64_add_rr(b, X64_RDI, X64_RAX);
        x64_mov_imm32(b, X64_RCX, '.');
        x64_mov_mem8_store(b, X64_RDI, X64_RCX);
        x64_add_ri32(b, X64_RDI, 1);

        /* Write 12 digits of frac_int forward from [rdi + 11] down to [rdi] */
        x64_mov_rbp_load(b, X64_RAX, -24);
        x64_mov_imm32(b, X64_RCX, 11);
        x64_mov_imm32(b, X64_R9, 10);
        uint32_t l_floop = x64_new_label(b);
        x64_bind_label(b, l_floop);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_div_r(b, X64_R9);
        x64_add_ri32(b, X64_RDX, '0');
        x64_mov_rr(b, X64_R8, X64_RDI);
        x64_add_rr(b, X64_R8, X64_RCX);
        x64_mov_mem8_store(b, X64_R8, X64_RDX);
        x64_sub_ri32(b, X64_RCX, 1);
        x64_cmp_ri32(b, X64_RCX, 0);
        x64_jcc_lbl(b, X64_CC_GE, l_floop);

        /* Strip trailing '0's from end (rdi + 11 down to rdi + 1) */
        x64_add_ri32(b, X64_RDI, 11);
        uint32_t l_trim = x64_new_label(b);
        uint32_t l_trim_done = x64_new_label(b);
        x64_bind_label(b, l_trim);
        x64_mov_mem8_load_z(b, X64_RCX, X64_RDI);
        x64_cmp_ri32(b, X64_RCX, '0');
        x64_jcc_lbl(b, X64_CC_NE, l_trim_done);
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_mem8_store(b, X64_RDI, X64_RCX);
        x64_sub_ri32(b, X64_RDI, 1);
        x64_jmp_lbl(b, l_trim);
        x64_bind_label(b, l_trim_done);

        x64_mov_rbp_load(b, X64_RAX, -40);
        x64_leave(b);
        x64_ret(b);
    }

    /* ---------------- bool_to_str(rdi=b) ---------------- */
    {
        x64_bind_label(b, rt->lbl_bool_to_str);
        uint32_t l_f = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_f);
        x64_lea_rodata(b, X64_RAX, ro_true);
        x64_ret(b);
        x64_bind_label(b, l_f);
        x64_lea_rodata(b, X64_RAX, ro_false);
        x64_ret(b);
    }

    /* ---------------- print helpers ---------------- */
    x64_bind_label(b, rt->lbl_print_str);
    x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
    uint32_t l_ps_null = x64_new_label(b);
    x64_cmp_ri32(b, X64_RDI, 0);
    x64_jcc_lbl(b, X64_CC_E, l_ps_null);
    emit_write_fd_cstr(b, 1, X64_RDI, rt->lbl_str_byte_len);
    x64_bind_label(b, l_ps_null);
    x64_leave(b); x64_ret(b);

    x64_bind_label(b, rt->lbl_print_char);
    x64_jmp_lbl(b, rt->lbl_print_str);

    x64_bind_label(b, rt->lbl_print_space);
    x64_lea_rodata(b, X64_RDI, ro_space);
    x64_jmp_lbl(b, rt->lbl_print_str);

    x64_bind_label(b, rt->lbl_print_nl);
    x64_lea_rodata(b, X64_RDI, ro_nl);
    x64_jmp_lbl(b, rt->lbl_print_str);

    x64_bind_label(b, rt->lbl_print_bool);
    x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_call_lbl(b, rt->lbl_bool_to_str);
    x64_mov_rr(b, X64_RDI, X64_RAX);
    x64_call_lbl(b, rt->lbl_print_str);
    x64_leave(b); x64_ret(b);

    x64_bind_label(b, rt->lbl_print_i64);
    x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_call_lbl(b, rt->lbl_i64_to_str);
    x64_mov_rr(b, X64_RDI, X64_RAX);
    x64_call_lbl(b, rt->lbl_print_str);
    x64_leave(b); x64_ret(b);

    x64_bind_label(b, rt->lbl_print_u64);
    x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_call_lbl(b, rt->lbl_u64_to_str);
    x64_mov_rr(b, X64_RDI, X64_RAX);
    x64_call_lbl(b, rt->lbl_print_str);
    x64_leave(b); x64_ret(b);

    x64_bind_label(b, rt->lbl_print_f64);
    x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
    x64_call_lbl(b, rt->lbl_f64_to_str);
    x64_mov_rr(b, X64_RDI, X64_RAX);
    x64_call_lbl(b, rt->lbl_print_str);
    x64_leave(b); x64_ret(b);

    /* ---------------- div_check(rdi=divisor, rsi=line, rdx=col) ---------------- */
    {
        x64_bind_label(b, rt->lbl_div_check);
        uint32_t l_ok = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_ok);

        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        x64_mov_rbp_store(b, -8, X64_RSI);  /* line */
        x64_mov_rbp_store(b, -16, X64_RDX); /* col */
        x64_lea_rodata(b, X64_RAX, ro_divz_1);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_lea_rodata(b, X64_RAX, ro_divz_2);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_call_lbl(b, rt->lbl_i64_to_str);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_lea_rodata(b, X64_RAX, ro_divz_3);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);

        x64_bind_label(b, l_ok);
        x64_ret(b);
    }

    /* ---------------- str_concat(rdi=a, rsi=b) ---------------- */
    {
        x64_bind_label(b, rt->lbl_str_concat);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 48);
        uint32_t l_aok = x64_new_label(b), l_bok = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_aok);
        x64_lea_rodata(b, X64_RDI, ro_empty);
        x64_bind_label(b, l_aok);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_bok);
        x64_lea_rodata(b, X64_RSI, ro_empty);
        x64_bind_label(b, l_bok);
        x64_mov_rbp_store(b, -8, X64_RDI);
        x64_mov_rbp_store(b, -16, X64_RSI);

        x64_call_lbl(b, rt->lbl_str_byte_len);
        x64_mov_rbp_store(b, -24, X64_RAX); /* la */
        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_call_lbl(b, rt->lbl_str_byte_len);
        x64_mov_rbp_store(b, -32, X64_RAX); /* lb */

        x64_mov_rbp_load(b, X64_RDI, -24);
        x64_add_rr(b, X64_RDI, X64_RAX);
        x64_add_ri32(b, X64_RDI, 1);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -40, X64_RAX); /* out */

        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RDX, -24);
        x64_call_lbl(b, rt->lbl_memcpy);

        x64_mov_rbp_load(b, X64_RDI, -40);
        x64_mov_rbp_load(b, X64_RCX, -24);
        x64_add_rr(b, X64_RDI, X64_RCX);
        x64_mov_rbp_load(b, X64_RSI, -16);
        x64_mov_rbp_load(b, X64_RDX, -32);
        x64_add_ri32(b, X64_RDX, 1);
        x64_call_lbl(b, rt->lbl_memcpy);

        x64_mov_rbp_load(b, X64_RAX, -40);
        x64_leave(b); x64_ret(b);
    }

    /* ---------------- str_eq(rdi=a, rsi=b) ---------------- */
    {
        x64_bind_label(b, rt->lbl_str_eq);
        uint32_t l_aok = x64_new_label(b), l_bok = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_aok);
        x64_lea_rodata(b, X64_RDI, ro_empty);
        x64_bind_label(b, l_aok);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_bok);
        x64_lea_rodata(b, X64_RSI, ro_empty);
        x64_bind_label(b, l_bok);

        uint32_t l_loop = x64_new_label(b);
        uint32_t l_eq = x64_new_label(b);
        uint32_t l_neq = x64_new_label(b);
        x64_bind_label(b, l_loop);
        x64_mov_mem8_load_z(b, X64_RAX, X64_RDI);
        x64_mov_mem8_load_z(b, X64_RCX, X64_RSI);
        x64_cmp_rr(b, X64_RAX, X64_RCX);
        x64_jcc_lbl(b, X64_CC_NE, l_neq);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_eq);
        x64_add_ri32(b, X64_RDI, 1);
        x64_add_ri32(b, X64_RSI, 1);
        x64_jmp_lbl(b, l_loop);
        x64_bind_label(b, l_eq);
        x64_mov_imm32(b, X64_RAX, 1);
        x64_ret(b);
        x64_bind_label(b, l_neq);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_ret(b);
    }

    /* ---------------- str_len(rdi=s) (UTF-8 codepoint count) ---------------- */
    {
        x64_bind_label(b, rt->lbl_str_len);
        uint32_t l_loop = x64_new_label(b), l_done = x64_new_label(b), l_cont = x64_new_label(b);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_done);
        x64_bind_label(b, l_loop);
        x64_mov_mem8_load_z(b, X64_RCX, X64_RDI);
        x64_cmp_ri32(b, X64_RCX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_done);
        /* Count byte unless (b & 0xC0) == 0x80 (continuation byte) */
        x64_and_ri32(b, X64_RCX, 0xC0);
        x64_cmp_ri32(b, X64_RCX, 0x80);
        x64_jcc_lbl(b, X64_CC_E, l_cont);
        x64_add_ri32(b, X64_RAX, 1);
        x64_bind_label(b, l_cont);
        x64_add_ri32(b, X64_RDI, 1);
        x64_jmp_lbl(b, l_loop);
        x64_bind_label(b, l_done);
        x64_ret(b);
    }

    /* ---------------- str_char_at(rdi=s, rsi=idx) ---------------- */
    {
        x64_bind_label(b, rt->lbl_str_char_at);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        uint32_t l_oob = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_oob);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_L, l_oob);

        /* Advance to codepoint idx */
        x64_xor_rr32(b, X64_RCX, X64_RCX); /* cur_idx */
        uint32_t l_find = x64_new_label(b), l_found = x64_new_label(b);
        x64_bind_label(b, l_find);
        x64_mov_mem8_load_z(b, X64_RAX, X64_RDI);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_oob);
        x64_cmp_rr(b, X64_RCX, X64_RSI);
        x64_jcc_lbl(b, X64_CC_E, l_found);
        /* Skip leading + continuation bytes */
        x64_add_ri32(b, X64_RDI, 1);
        uint32_t l_skip = x64_new_label(b), l_skip_done = x64_new_label(b);
        x64_bind_label(b, l_skip);
        x64_mov_mem8_load_z(b, X64_RDX, X64_RDI);
        x64_and_ri32(b, X64_RDX, 0xC0);
        x64_cmp_ri32(b, X64_RDX, 0x80);
        x64_jcc_lbl(b, X64_CC_NE, l_skip_done);
        x64_add_ri32(b, X64_RDI, 1);
        x64_jmp_lbl(b, l_skip);
        x64_bind_label(b, l_skip_done);
        x64_add_ri32(b, X64_RCX, 1);
        x64_jmp_lbl(b, l_find);

        x64_bind_label(b, l_found);
        /* Measure byte length of this single codepoint */
        x64_mov_rbp_store(b, -8, X64_RDI);
        x64_mov_imm32(b, X64_RCX, 1);
        uint32_t l_clen = x64_new_label(b), l_clen_done = x64_new_label(b);
        x64_bind_label(b, l_clen);
        x64_mov_rr(b, X64_R8, X64_RDI);
        x64_add_rr(b, X64_R8, X64_RCX);
        x64_mov_mem8_load_z(b, X64_RDX, X64_R8);
        x64_and_ri32(b, X64_RDX, 0xC0);
        x64_cmp_ri32(b, X64_RDX, 0x80);
        x64_jcc_lbl(b, X64_CC_NE, l_clen_done);
        x64_add_ri32(b, X64_RCX, 1);
        x64_jmp_lbl(b, l_clen);
        x64_bind_label(b, l_clen_done);

        x64_mov_rbp_store(b, -16, X64_RCX);
        x64_mov_rr(b, X64_RDI, X64_RCX);
        x64_add_ri32(b, X64_RDI, 1);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RDX, -16);
        x64_call_lbl(b, rt->lbl_memcpy);
        x64_leave(b); x64_ret(b);

        x64_bind_label(b, l_oob);
        x64_lea_rodata(b, X64_RAX, ro_str_oob);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    /* ---------------- Array operations (AksumArray: items(0), len(8), cap(16), elem_kind(24)) ---------------- */
    {
        /* array_new(rdi=cap, rsi=elem_kind) */
        x64_bind_label(b, rt->lbl_array_new);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        uint32_t l_capok = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 4);
        x64_jcc_lbl(b, X64_CC_G, l_capok);
        x64_mov_imm32(b, X64_RDI, 4);
        x64_bind_label(b, l_capok);
        x64_mov_rbp_store(b, -8, X64_RDI);  /* cap */
        x64_mov_rbp_store(b, -16, X64_RSI); /* elem_kind */

        x64_mov_imm32(b, X64_RDI, 32);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -24, X64_RAX); /* arr */

        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDI); /* cap * 8 */
        x64_call_lbl(b, rt->lbl_alloc);

        x64_mov_rbp_load(b, X64_RDX, -24);
        x64_mov_mem_store(b, X64_RDX, 0, X64_RAX);
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_mem_store(b, X64_RDX, 8, X64_RCX);
        x64_mov_rbp_load(b, X64_RCX, -8);
        x64_mov_mem_store(b, X64_RDX, 16, X64_RCX);
        x64_mov_rbp_load(b, X64_RCX, -16);
        x64_mov_mem_store(b, X64_RDX, 24, X64_RCX);
        x64_mov_rr(b, X64_RAX, X64_RDX);
        x64_leave(b); x64_ret(b);
    }

    {
        /* array_push(rdi=arr, rsi=val) */
        x64_bind_label(b, rt->lbl_array_push);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        x64_mov_rbp_store(b, -8, X64_RDI);
        x64_mov_rbp_store(b, -16, X64_RSI);

        x64_mov_mem_load(b, X64_RAX, X64_RDI, 8);  /* len */
        x64_mov_mem_load(b, X64_RCX, X64_RDI, 16); /* cap */
        uint32_t l_fit = x64_new_label(b);
        x64_cmp_rr(b, X64_RAX, X64_RCX);
        x64_jcc_lbl(b, X64_CC_L, l_fit);

        /* Grow capacity: new_cap = cap * 2 */
        x64_add_rr(b, X64_RCX, X64_RCX);
        x64_mov_rbp_store(b, -24, X64_RCX);
        x64_mov_rr(b, X64_RDI, X64_RCX);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDI);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -32, X64_RAX); /* new_items */

        x64_mov_rbp_load(b, X64_R8, -8);    /* arr */
        x64_mov_mem_load(b, X64_RSI, X64_R8, 0);  /* old_items */
        x64_mov_mem_load(b, X64_RDX, X64_R8, 8);  /* len */
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDX);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_call_lbl(b, rt->lbl_memcpy);

        x64_mov_rbp_load(b, X64_R8, -8);
        x64_mov_mem_load(b, X64_RDI, X64_R8, 0);
        x64_call_lbl(b, rt->lbl_free);

        x64_mov_rbp_load(b, X64_R8, -8);
        x64_mov_rbp_load(b, X64_RAX, -32);
        x64_mov_mem_store(b, X64_R8, 0, X64_RAX);
        x64_mov_rbp_load(b, X64_RCX, -24);
        x64_mov_mem_store(b, X64_R8, 16, X64_RCX);

        x64_bind_label(b, l_fit);
        x64_mov_rbp_load(b, X64_R8, -8);
        x64_mov_mem_load(b, X64_RAX, X64_R8, 0); /* items */
        x64_mov_mem_load(b, X64_RDX, X64_R8, 8); /* len */
        x64_mov_rr(b, X64_R9, X64_RDX);
        x64_add_ri32(b, X64_R9, 1);
        x64_mov_mem_store(b, X64_R8, 8, X64_R9);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDX);
        x64_add_rr(b, X64_RAX, X64_RDX);
        x64_mov_rbp_load(b, X64_RSI, -16);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RSI);
        x64_leave(b); x64_ret(b);
    }

    /* array_get(rdi=arr, rsi=idx, rdx=line, rcx=col) */
    {
        x64_bind_label(b, rt->lbl_array_get);
        uint32_t l_oob = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_oob);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_L, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 8);
        x64_cmp_rr(b, X64_RSI, X64_RAX);
        x64_jcc_lbl(b, X64_CC_GE, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 0);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RSI);
        x64_add_rr(b, X64_RAX, X64_RSI);
        x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
        x64_ret(b);

        x64_bind_label(b, l_oob);
        x64_lea_rodata(b, X64_RAX, ro_arr_oob);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    /* array_set(rdi=arr, rsi=idx, rdx=val, rcx=line, r8=col) */
    {
        x64_bind_label(b, rt->lbl_array_set);
        uint32_t l_oob = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_oob);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_L, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 8);
        x64_cmp_rr(b, X64_RSI, X64_RAX);
        x64_jcc_lbl(b, X64_CC_GE, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 0);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RSI);
        x64_add_rr(b, X64_RAX, X64_RSI);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RDX);
        x64_ret(b);

        x64_bind_label(b, l_oob);
        x64_lea_rodata(b, X64_RAX, ro_arr_oob);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    /* array_len(rdi=arr) */
    {
        x64_bind_label(b, rt->lbl_array_len);
        uint32_t l_null = x64_new_label(b);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_null);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 8);
        x64_bind_label(b, l_null);
        x64_ret(b);
    }

    /* print_array(rdi=arr) */
    {
        x64_bind_label(b, rt->lbl_print_array);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 48);
        x64_mov_rbp_store(b, -8, X64_RDI);

        x64_lea_rodata(b, X64_RDI, ro_lbrack);
        x64_call_lbl(b, rt->lbl_print_str);

        x64_mov_rbp_load(b, X64_RAX, -8);
        uint32_t l_done = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_done);

        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_rbp_store(b, -16, X64_RCX); /* i = 0 */

        uint32_t l_loop = x64_new_label(b);
        x64_bind_label(b, l_loop);
        x64_mov_rbp_load(b, X64_RAX, -8);
        x64_mov_mem_load(b, X64_RDX, X64_RAX, 8); /* len */
        x64_mov_rbp_load(b, X64_RCX, -16);        /* i */
        x64_cmp_rr(b, X64_RCX, X64_RDX);
        x64_jcc_lbl(b, X64_CC_GE, l_done);

        uint32_t l_nocomma = x64_new_label(b);
        x64_cmp_ri32(b, X64_RCX, 0);
        x64_jcc_lbl(b, X64_CC_E, l_nocomma);
        x64_lea_rodata(b, X64_RDI, ro_comma_sp);
        x64_call_lbl(b, rt->lbl_print_str);
        x64_bind_label(b, l_nocomma);

        x64_mov_rbp_load(b, X64_RAX, -8);
        x64_mov_mem_load(b, X64_R8, X64_RAX, 0);  /* items */
        x64_mov_rbp_load(b, X64_RCX, -16);
        x64_mov_imm32(b, X64_RSI, 3);
        /* shl needs CL! Save RCX into RDX first */
        x64_mov_rr(b, X64_RDX, X64_RCX);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDX);
        x64_add_rr(b, X64_R8, X64_RDX);
        x64_mov_mem_load(b, X64_RDI, X64_R8, 0);  /* val */
        x64_mov_mem_load(b, X64_R9, X64_RAX, 24); /* elem_kind */

        uint32_t l_k_str = x64_new_label(b), l_k_bool = x64_new_label(b),
                 l_k_f64 = x64_new_label(b), l_k_arr = x64_new_label(b),
                 l_next = x64_new_label(b);
        x64_cmp_ri32(b, X64_R9, 3); x64_jcc_lbl(b, X64_CC_E, l_k_str);
        x64_cmp_ri32(b, X64_R9, 2); x64_jcc_lbl(b, X64_CC_E, l_k_bool);
        x64_cmp_ri32(b, X64_R9, 1); x64_jcc_lbl(b, X64_CC_E, l_k_f64);
        x64_cmp_ri32(b, X64_R9, 4); x64_jcc_lbl(b, X64_CC_E, l_k_arr);
        x64_call_lbl(b, rt->lbl_print_i64);
        x64_jmp_lbl(b, l_next);

        x64_bind_label(b, l_k_str); x64_call_lbl(b, rt->lbl_print_str); x64_jmp_lbl(b, l_next);
        x64_bind_label(b, l_k_bool); x64_call_lbl(b, rt->lbl_print_bool); x64_jmp_lbl(b, l_next);
        x64_bind_label(b, l_k_f64); x64_movq_xmm_r(b, X64_XMM0, X64_RDI); x64_call_lbl(b, rt->lbl_print_f64); x64_jmp_lbl(b, l_next);
        x64_bind_label(b, l_k_arr); x64_call_lbl(b, rt->lbl_print_array);

        x64_bind_label(b, l_next);
        x64_mov_rbp_load(b, X64_RCX, -16);
        x64_add_ri32(b, X64_RCX, 1);
        x64_mov_rbp_store(b, -16, X64_RCX);
        x64_jmp_lbl(b, l_loop);

        x64_bind_label(b, l_done);
        x64_lea_rodata(b, X64_RDI, ro_rbrack);
        x64_call_lbl(b, rt->lbl_print_str);
        x64_leave(b); x64_ret(b);
    }

    /* ---------------- Struct operations (AksumStruct: fields(0), field_count(8)) ---------------- */
    {
        x64_bind_label(b, rt->lbl_struct_new);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 16);
        uint32_t l_cntok = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 1);
        x64_jcc_lbl(b, X64_CC_GE, l_cntok);
        x64_mov_imm32(b, X64_RDI, 1);
        x64_bind_label(b, l_cntok);
        x64_mov_rbp_store(b, -8, X64_RDI);
        x64_mov_imm32(b, X64_RDI, 16);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -16, X64_RAX);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_imm32(b, X64_RCX, 3);
        x64_shl_cl(b, X64_RDI);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_load(b, X64_RDX, -16);
        x64_mov_mem_store(b, X64_RDX, 0, X64_RAX);
        x64_mov_rbp_load(b, X64_RCX, -8);
        x64_mov_mem_store(b, X64_RDX, 8, X64_RCX);
        x64_mov_rr(b, X64_RAX, X64_RDX);
        x64_leave(b); x64_ret(b);
    }

    {
        x64_bind_label(b, rt->lbl_struct_get);
        uint32_t l_oob = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0); x64_jcc_lbl(b, X64_CC_E, l_oob);
        x64_cmp_ri32(b, X64_RSI, 0); x64_jcc_lbl(b, X64_CC_L, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 8);
        x64_cmp_rr(b, X64_RSI, X64_RAX); x64_jcc_lbl(b, X64_CC_GE, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 0);
        x64_mov_imm32(b, X64_RCX, 3); x64_shl_cl(b, X64_RSI);
        x64_add_rr(b, X64_RAX, X64_RSI);
        x64_mov_mem_load(b, X64_RAX, X64_RAX, 0);
        x64_ret(b);
        x64_bind_label(b, l_oob);
        x64_lea_rodata(b, X64_RAX, ro_st_oob);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    {
        x64_bind_label(b, rt->lbl_struct_set);
        uint32_t l_oob = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0); x64_jcc_lbl(b, X64_CC_E, l_oob);
        x64_cmp_ri32(b, X64_RSI, 0); x64_jcc_lbl(b, X64_CC_L, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 8);
        x64_cmp_rr(b, X64_RSI, X64_RAX); x64_jcc_lbl(b, X64_CC_GE, l_oob);
        x64_mov_mem_load(b, X64_RAX, X64_RDI, 0);
        x64_mov_imm32(b, X64_RCX, 3); x64_shl_cl(b, X64_RSI);
        x64_add_rr(b, X64_RAX, X64_RSI);
        x64_mov_mem_store(b, X64_RAX, 0, X64_RDX);
        x64_ret(b);
        x64_bind_label(b, l_oob);
        x64_lea_rodata(b, X64_RAX, ro_st_oob);
        emit_write_fd_cstr(b, 2, X64_RAX, rt->lbl_str_byte_len);
        x64_call_lbl(b, rt->lbl_panic_bt);
        x64_call_lbl(b, rt->lbl_shutdown);
        x64_mov_imm32(b, X64_RDI, 1);
        emit_sys_exit(b);
    }

    /* ---------------- abs / min / max ---------------- */
    x64_bind_label(b, rt->lbl_abs);
    x64_mov_rr(b, X64_RAX, X64_RDI);
    uint32_t l_abs_done = x64_new_label(b);
    x64_cmp_ri32(b, X64_RAX, 0);
    x64_jcc_lbl(b, X64_CC_GE, l_abs_done);
    x64_neg(b, X64_RAX);
    x64_bind_label(b, l_abs_done);
    x64_ret(b);

    x64_bind_label(b, rt->lbl_min);
    x64_mov_rr(b, X64_RAX, X64_RDI);
    uint32_t l_min_done = x64_new_label(b);
    x64_cmp_rr(b, X64_RDI, X64_RSI);
    x64_jcc_lbl(b, X64_CC_LE, l_min_done);
    x64_mov_rr(b, X64_RAX, X64_RSI);
    x64_bind_label(b, l_min_done);
    x64_ret(b);

    x64_bind_label(b, rt->lbl_max);
    x64_mov_rr(b, X64_RAX, X64_RDI);
    uint32_t l_max_done = x64_new_label(b);
    x64_cmp_rr(b, X64_RDI, X64_RSI);
    x64_jcc_lbl(b, X64_CC_GE, l_max_done);
    x64_mov_rr(b, X64_RAX, X64_RSI);
    x64_bind_label(b, l_max_done);
    x64_ret(b);

    /* ---------------- to_geez_num(rdi=n) ---------------- */
    {
        /* Helper two-digit Geezer: appends tens[v/10] + units[v%10] onto str in [-24] */
        uint32_t lbl_two = x64_new_label(b);
        x64_bind_label(b, lbl_two);
        /* rdi = acc_str, rsi = v (0..99) -> returns new acc_str */
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        x64_mov_rbp_store(b, -8, X64_RDI);
        x64_mov_rr(b, X64_RAX, X64_RSI);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_mov_imm32(b, X64_RCX, 10);
        x64_div_r(b, X64_RCX); /* rax=tens, rdx=units */
        x64_mov_rbp_store(b, -16, X64_RDX); /* units */
        /* Lookup tens rodata string via branch cascade */
        uint32_t l_t_done = x64_new_label(b);
        x64_lea_rodata(b, X64_RSI, ro_empty);
        for (int i = 1; i < 10; i++) {
            uint32_t l_next = x64_new_label(b);
            x64_cmp_ri32(b, X64_RAX, i);
            x64_jcc_lbl(b, X64_CC_NE, l_next);
            x64_lea_rodata(b, X64_RSI, ro_geez_t[i]);
            x64_jmp_lbl(b, l_t_done);
            x64_bind_label(b, l_next);
        }
        x64_bind_label(b, l_t_done);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_call_lbl(b, rt->lbl_str_concat);
        x64_mov_rbp_store(b, -8, X64_RAX);

        x64_mov_rbp_load(b, X64_RAX, -16);
        uint32_t l_u_done = x64_new_label(b);
        x64_lea_rodata(b, X64_RSI, ro_empty);
        for (int i = 1; i < 10; i++) {
            uint32_t l_next = x64_new_label(b);
            x64_cmp_ri32(b, X64_RAX, i);
            x64_jcc_lbl(b, X64_CC_NE, l_next);
            x64_lea_rodata(b, X64_RSI, ro_geez_u[i]);
            x64_jmp_lbl(b, l_u_done);
            x64_bind_label(b, l_next);
        }
        x64_bind_label(b, l_u_done);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_call_lbl(b, rt->lbl_str_concat);
        x64_leave(b); x64_ret(b);

        x64_bind_label(b, rt->lbl_to_geez_num);
        uint32_t l_fallback = x64_new_label(b), l_in_range = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_LE, l_fallback);
        x64_cmp_ri32(b, X64_RDI, 10000);
        x64_jcc_lbl(b, X64_CC_L, l_in_range);
        x64_bind_label(b, l_fallback);
        x64_jmp_lbl(b, rt->lbl_i64_to_str);

        x64_bind_label(b, l_in_range);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        x64_mov_rbp_store(b, -8, X64_RDI);
        x64_lea_rodata(b, X64_RAX, ro_empty);
        x64_mov_rbp_store(b, -16, X64_RAX); /* out */

        uint32_t l_ge100 = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 100);
        x64_jcc_lbl(b, X64_CC_GE, l_ge100);
        x64_mov_rr(b, X64_RSI, X64_RDI);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_call_lbl(b, lbl_two);
        x64_leave(b); x64_ret(b);

        x64_bind_label(b, l_ge100);
        x64_mov_rbp_load(b, X64_RAX, -8);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_mov_imm32(b, X64_RCX, 100);
        x64_div_r(b, X64_RCX); /* rax=h, rdx=rem */
        x64_mov_rbp_store(b, -24, X64_RDX); /* rem */
        uint32_t l_skip_h = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 1);
        x64_jcc_lbl(b, X64_CC_LE, l_skip_h);
        x64_mov_rr(b, X64_RSI, X64_RAX);
        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_call_lbl(b, lbl_two);
        x64_mov_rbp_store(b, -16, X64_RAX);
        x64_bind_label(b, l_skip_h);

        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_lea_rodata(b, X64_RSI, ro_geez_100);
        x64_call_lbl(b, rt->lbl_str_concat);
        x64_mov_rbp_store(b, -16, X64_RAX);

        x64_mov_rbp_load(b, X64_RSI, -24);
        uint32_t l_gdone = x64_new_label(b);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_gdone);
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_call_lbl(b, lbl_two);
        x64_bind_label(b, l_gdone);
        x64_leave(b); x64_ret(b);
    }

    /* ---------------- read_line() ---------------- */
    {
        x64_bind_label(b, rt->lbl_read_line);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        x64_mov_imm32(b, X64_RDI, 4096);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -8, X64_RAX);  /* buf */
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_rbp_store(b, -16, X64_RCX); /* len */

        uint32_t l_rloop = x64_new_label(b), l_rdone = x64_new_label(b);
        x64_bind_label(b, l_rloop);
        x64_mov_rbp_load(b, X64_RCX, -16);
        x64_cmp_ri32(b, X64_RCX, 4094);
        x64_jcc_lbl(b, X64_CC_GE, l_rdone);
        x64_xor_rr32(b, X64_RDI, X64_RDI); /* fd=0 */
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_add_rr(b, X64_RSI, X64_RCX);
        x64_mov_imm32(b, X64_RDX, 1);
        x64_xor_rr32(b, X64_RAX, X64_RAX); /* sys_read=0 */
        x64_syscall(b);
        x64_cmp_ri32(b, X64_RAX, 1);
        x64_jcc_lbl(b, X64_CC_NE, l_rdone);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RCX, -16);
        x64_add_rr(b, X64_RSI, X64_RCX);
        x64_mov_mem8_load_z(b, X64_RAX, X64_RSI);
        x64_cmp_ri32(b, X64_RAX, '\n');
        x64_jcc_lbl(b, X64_CC_E, l_rdone);
        x64_add_ri32(b, X64_RCX, 1);
        x64_mov_rbp_store(b, -16, X64_RCX);
        x64_jmp_lbl(b, l_rloop);

        x64_bind_label(b, l_rdone);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RCX, -16);
        x64_add_rr(b, X64_RSI, X64_RCX);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_mov_mem8_store(b, X64_RSI, X64_RAX);
        x64_mov_rbp_load(b, X64_RAX, -8);
        x64_leave(b); x64_ret(b);
    }

    /* ---------------- file_read(rdi=path) ---------------- */
    {
        x64_bind_label(b, rt->lbl_file_read);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 192);
        uint32_t l_fail = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_fail);

        /* sys_openat(AT_FDCWD=-100, path, O_RDONLY=0, 0) */
        x64_mov_rr(b, X64_RSI, X64_RDI);
        x64_mov_imm64(b, X64_RDI, -100);
        x64_xor_rr32(b, X64_RDX, X64_RDX);
        x64_xor_rr32(b, X64_R10, X64_R10);
        x64_mov_imm32(b, X64_RAX, 257);
        x64_syscall(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_fail);
        x64_mov_rbp_store(b, -8, X64_RAX); /* fd */

        /* sys_fstat(fd, statbuf=[rbp-192]) -> verify S_ISREG and 0 <= st_size <= 64MiB */
        x64_mov_rr(b, X64_RDI, X64_RAX);
        x64_lea_rbp(b, X64_RSI, -192);
        x64_mov_imm32(b, X64_RAX, 5);
        x64_syscall(b);
        uint32_t l_close_fail = x64_new_label(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_close_fail);

        /* Linux x86-64 struct stat: st_mode @ +24 (uint32), st_size @ +48 (int64) */
        x64_lea_rbp(b, X64_RSI, -192);
        x64_mov_mem32_load_z(b, X64_RAX, X64_RSI, 24);
        x64_and_ri32(b, X64_RAX, 0xF000);
        x64_cmp_ri32(b, X64_RAX, 0x8000); /* S_IFREG */
        x64_jcc_lbl(b, X64_CC_NE, l_close_fail);

        x64_mov_mem_load(b, X64_RAX, X64_RSI, 48);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_close_fail);
        x64_cmp_ri32(b, X64_RAX, 64 * 1024 * 1024);
        x64_jcc_lbl(b, X64_CC_G, l_close_fail);
        x64_mov_rbp_store(b, -16, X64_RAX); /* sz */

        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_add_ri32(b, X64_RDI, 1);
        x64_call_lbl(b, rt->lbl_alloc);
        x64_mov_rbp_store(b, -24, X64_RAX); /* buf */

        /* Read loop */
        x64_xor_rr32(b, X64_RCX, X64_RCX);
        x64_mov_rbp_store(b, -32, X64_RCX); /* total_read */
        uint32_t l_rdl = x64_new_label(b), l_rdl_done = x64_new_label(b);
        x64_bind_label(b, l_rdl);
        x64_mov_rbp_load(b, X64_RDX, -16);
        x64_mov_rbp_load(b, X64_RCX, -32);
        x64_sub_rr(b, X64_RDX, X64_RCX);
        x64_cmp_ri32(b, X64_RDX, 0);
        x64_jcc_lbl(b, X64_CC_LE, l_rdl_done);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_rbp_load(b, X64_RSI, -24);
        x64_add_rr(b, X64_RSI, X64_RCX);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_syscall(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_LE, l_rdl_done);
        x64_mov_rbp_load(b, X64_RCX, -32);
        x64_add_rr(b, X64_RCX, X64_RAX);
        x64_mov_rbp_store(b, -32, X64_RCX);
        x64_jmp_lbl(b, l_rdl);

        x64_bind_label(b, l_rdl_done);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_imm32(b, X64_RAX, 3); /* close */
        x64_syscall(b);
        x64_mov_rbp_load(b, X64_RAX, -24);
        x64_leave(b); x64_ret(b);

        x64_bind_label(b, l_close_fail);
        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_mov_imm32(b, X64_RAX, 3);
        x64_syscall(b);
        x64_bind_label(b, l_fail);
        x64_lea_rodata(b, X64_RAX, ro_empty);
        x64_leave(b); x64_ret(b);
    }

    /* ---------------- file_write(rdi=path, rsi=content) ---------------- */
    {
        x64_bind_label(b, rt->lbl_file_write);
        x64_push(b, X64_RBP); x64_mov_rr(b, X64_RBP, X64_RSP);
        x64_sub_ri32(b, X64_RSP, 32);
        uint32_t l_fail = x64_new_label(b);
        x64_cmp_ri32(b, X64_RDI, 0);
        x64_jcc_lbl(b, X64_CC_E, l_fail);
        uint32_t l_cok = x64_new_label(b);
        x64_cmp_ri32(b, X64_RSI, 0);
        x64_jcc_lbl(b, X64_CC_NE, l_cok);
        x64_lea_rodata(b, X64_RSI, ro_empty);
        x64_bind_label(b, l_cok);
        x64_mov_rbp_store(b, -8, X64_RSI);

        /* sys_openat(-100, path, O_WRONLY|O_CREAT|O_TRUNC = 1|64|512 = 577, 0644 = 420) */
        x64_mov_rr(b, X64_RSI, X64_RDI);
        x64_mov_imm64(b, X64_RDI, -100);
        x64_mov_imm32(b, X64_RDX, 577);
        x64_mov_imm32(b, X64_R10, 420);
        x64_mov_imm32(b, X64_RAX, 257);
        x64_syscall(b);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_fail);
        x64_mov_rbp_store(b, -16, X64_RAX); /* fd */

        x64_mov_rbp_load(b, X64_RDI, -8);
        x64_call_lbl(b, rt->lbl_str_byte_len);
        x64_mov_rr(b, X64_RDX, X64_RAX);
        x64_mov_rbp_load(b, X64_RSI, -8);
        x64_mov_rbp_load(b, X64_RDI, -16);
        emit_sys_write(b);
        x64_mov_rbp_store(b, -24, X64_RAX);

        x64_mov_rbp_load(b, X64_RDI, -16);
        x64_mov_imm32(b, X64_RAX, 3);
        x64_syscall(b);

        x64_mov_rbp_load(b, X64_RAX, -24);
        x64_cmp_ri32(b, X64_RAX, 0);
        x64_jcc_lbl(b, X64_CC_L, l_fail);
        x64_mov_imm32(b, X64_RAX, 1);
        x64_leave(b); x64_ret(b);

        x64_bind_label(b, l_fail);
        x64_xor_rr32(b, X64_RAX, X64_RAX);
        x64_leave(b); x64_ret(b);
    }

    /* Silence unused rodata warning if ro_zero unused */
    (void)ro_zero;
}

typedef struct {
    const char *name;
    size_t field_off;
} RTExportEntry;

static const RTExportEntry g_rt_exports[] = {
    {"aksum_rt_abs", offsetof(RTLabels, lbl_abs)},
    {"aksum_rt_min", offsetof(RTLabels, lbl_min)},
    {"aksum_rt_max", offsetof(RTLabels, lbl_max)},
    {"aksum_rt_to_geez_num", offsetof(RTLabels, lbl_to_geez_num)},
    {"aksum_rt_read_line", offsetof(RTLabels, lbl_read_line)},
    {"aksum_rt_file_read", offsetof(RTLabels, lbl_file_read)},
    {"aksum_rt_file_write", offsetof(RTLabels, lbl_file_write)},
    {"aksum_rt_str_len", offsetof(RTLabels, lbl_str_len)},
    {"aksum_rt_str_char_at", offsetof(RTLabels, lbl_str_char_at)},
    {"aksum_rt_array_len", offsetof(RTLabels, lbl_array_len)},
    {"aksum_rt_syscall6", offsetof(RTLabels, lbl_syscall6)},
    {"aksum_rt_ccall", offsetof(RTLabels, lbl_ccall)},
    {"aksum_rt_alloc", offsetof(RTLabels, lbl_alloc)},
    {"aksum_rt_free", offsetof(RTLabels, lbl_free)},
    {"aksum_rt_memcpy", offsetof(RTLabels, lbl_memcpy)},
    {"aksum_rt_mem_read8", offsetof(RTLabels, lbl_mem_read8)},
    {"aksum_rt_mem_write8", offsetof(RTLabels, lbl_mem_write8)},
    {"aksum_rt_mem_read64", offsetof(RTLabels, lbl_mem_read64)},
    {"aksum_rt_mem_write64", offsetof(RTLabels, lbl_mem_write64)},
    {"aksum_rt_str_ptr", offsetof(RTLabels, lbl_str_ptr)},
    {"aksum_rt_ptr_to_str", offsetof(RTLabels, lbl_ptr_to_str)},
    {"aksum_rt_str_byte_len", offsetof(RTLabels, lbl_str_byte_len)},
    {"aksum_rt_argc", offsetof(RTLabels, lbl_argc)},
    {"aksum_rt_argv", offsetof(RTLabels, lbl_argv)},
    {"aksum_rt_sqrt", offsetof(RTLabels, lbl_sqrt)},
    {"aksum_rt_f_to_i", offsetof(RTLabels, lbl_f_to_i)},
    {"aksum_rt_i_to_f", offsetof(RTLabels, lbl_i_to_f)},
    {"aksum_rt_i64_to_str", offsetof(RTLabels, lbl_i64_to_str)},
    {"aksum_rt_u64_to_str", offsetof(RTLabels, lbl_u64_to_str)},
    {"aksum_rt_f64_to_str", offsetof(RTLabels, lbl_f64_to_str)},
    {"aksum_rt_f_to_str", offsetof(RTLabels, lbl_f_to_str)},
    {"aksum_rt_str_concat", offsetof(RTLabels, lbl_str_concat)},
    {"aksum_rt_str_eq", offsetof(RTLabels, lbl_str_eq)},
    {"aksum_rt_thread_spawn", offsetof(RTLabels, lbl_thread_spawn)},
    {"aksum_rt_thread_join", offsetof(RTLabels, lbl_thread_join)},
    {"aksum_rt_atomic_load", offsetof(RTLabels, lbl_atomic_load)},
    {"aksum_rt_atomic_store", offsetof(RTLabels, lbl_atomic_store)},
    {"aksum_rt_atomic_add", offsetof(RTLabels, lbl_atomic_add)},
    {"aksum_rt_atomic_cas", offsetof(RTLabels, lbl_atomic_cas)},
    {"aksum_rt_mem_live_bytes", offsetof(RTLabels, lbl_mem_live_bytes)},
    {"aksum_rt_mem_peak_bytes", offsetof(RTLabels, lbl_mem_peak_bytes)},
    {"aksum_rt_mem_alloc_count", offsetof(RTLabels, lbl_mem_alloc_count)},
    {"aksum_rt_mem_free_count", offsetof(RTLabels, lbl_mem_free_count)},
    {"aksum_rt_div_check", offsetof(RTLabels, lbl_div_check)},
    {"aksum_rt_print_i64", offsetof(RTLabels, lbl_print_i64)},
    {"aksum_rt_print_u64", offsetof(RTLabels, lbl_print_u64)},
    {"aksum_rt_print_f64", offsetof(RTLabels, lbl_print_f64)},
    {"aksum_rt_print_str", offsetof(RTLabels, lbl_print_str)},
    {"aksum_rt_print_bool", offsetof(RTLabels, lbl_print_bool)},
    {"aksum_rt_print_char", offsetof(RTLabels, lbl_print_char)},
    {"aksum_rt_print_array", offsetof(RTLabels, lbl_print_array)},
    {"aksum_rt_print_space", offsetof(RTLabels, lbl_print_space)},
    {"aksum_rt_print_nl", offsetof(RTLabels, lbl_print_nl)},
    {"aksum_rt_bool_to_str", offsetof(RTLabels, lbl_bool_to_str)},
    {"aksum_rt_array_new", offsetof(RTLabels, lbl_array_new)},
    {"aksum_rt_array_push", offsetof(RTLabels, lbl_array_push)},
    {"aksum_rt_array_get", offsetof(RTLabels, lbl_array_get)},
    {"aksum_rt_array_set", offsetof(RTLabels, lbl_array_set)},
    {"aksum_rt_struct_new", offsetof(RTLabels, lbl_struct_new)},
    {"aksum_rt_struct_get", offsetof(RTLabels, lbl_struct_get)},
    {"aksum_rt_struct_set", offsetof(RTLabels, lbl_struct_set)}
};

uint32_t rt_x86_64_lookup(const RTLabels *rt, const char *name) {
    if (!rt || !name) return UINT32_MAX;
    size_t n = sizeof(g_rt_exports) / sizeof(g_rt_exports[0]);
    for (size_t i = 0; i < n; i++) {
        if (strcmp(name, g_rt_exports[i].name) == 0) {
            uint32_t lbl = 0;
            memcpy(&lbl, (const uint8_t *)rt + g_rt_exports[i].field_off, sizeof(uint32_t));
            return lbl;
        }
    }
    return UINT32_MAX;
}

size_t rt_x86_64_export_count(void) {
    return sizeof(g_rt_exports) / sizeof(g_rt_exports[0]);
}

const char *rt_x86_64_export_at(const RTLabels *rt, size_t idx, uint32_t *out_label) {
    size_t n = sizeof(g_rt_exports) / sizeof(g_rt_exports[0]);
    if (idx >= n) return NULL;
    if (out_label && rt) {
        memcpy(out_label, (const uint8_t *)rt + g_rt_exports[idx].field_off, sizeof(uint32_t));
    }
    return g_rt_exports[idx].name;
}
