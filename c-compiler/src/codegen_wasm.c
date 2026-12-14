#define _POSIX_C_SOURCE 200809L
#include "codegen_wasm.h"
#include "mem.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ==================== WebAssembly 1.0 Binary Constants ==================== */

#define WASM_TY_I32     0x7Fu
#define WASM_TY_I64     0x7Eu
#define WASM_TY_F32     0x7Du
#define WASM_TY_F64     0x7Cu
#define WASM_TY_FUNCREF 0x70u
#define WASM_TY_VOID    0x40u

#define OP_UNREACHABLE    0x00u
#define OP_NOP            0x01u
#define OP_BLOCK          0x02u
#define OP_LOOP           0x03u
#define OP_IF             0x04u
#define OP_ELSE           0x05u
#define OP_END            0x0Bu
#define OP_BR             0x0Cu
#define OP_BR_IF          0x0Du
#define OP_BR_TABLE       0x0Eu
#define OP_RETURN         0x0Fu
#define OP_CALL           0x10u
#define OP_CALL_INDIRECT  0x11u
#define OP_DROP           0x1Au
#define OP_SELECT         0x1Bu

#define OP_LOCAL_GET      0x20u
#define OP_LOCAL_SET      0x21u
#define OP_LOCAL_TEE      0x22u
#define OP_GLOBAL_GET     0x23u
#define OP_GLOBAL_SET     0x24u

#define OP_I32_LOAD       0x28u
#define OP_I64_LOAD       0x29u
#define OP_I32_LOAD8_U    0x2Du
#define OP_I64_LOAD8_S    0x30u
#define OP_I64_LOAD8_U    0x31u
#define OP_I64_LOAD16_S   0x32u
#define OP_I64_LOAD16_U   0x33u
#define OP_I64_LOAD32_S   0x34u
#define OP_I64_LOAD32_U   0x35u
#define OP_I32_STORE      0x36u
#define OP_I64_STORE      0x37u
#define OP_I32_STORE8     0x3Au
#define OP_I64_STORE8     0x3Cu
#define OP_I64_STORE16    0x3Du
#define OP_I64_STORE32    0x3Eu
#define OP_MEMORY_SIZE    0x3Fu
#define OP_MEMORY_GROW    0x40u

#define OP_I32_CONST      0x41u
#define OP_I64_CONST      0x42u
#define OP_F32_CONST      0x43u
#define OP_F64_CONST      0x44u

#define OP_I32_EQZ        0x45u
#define OP_I32_EQ         0x46u
#define OP_I32_NE         0x47u
#define OP_I32_LT_S       0x48u
#define OP_I32_LT_U       0x49u
#define OP_I32_GT_S       0x4Au
#define OP_I32_GT_U       0x4Bu
#define OP_I32_LE_S       0x4Cu
#define OP_I32_LE_U       0x4Du
#define OP_I32_GE_S       0x4Eu
#define OP_I32_GE_U       0x4Fu

#define OP_I64_EQZ        0x50u
#define OP_I64_EQ         0x51u
#define OP_I64_NE         0x52u
#define OP_I64_LT_S       0x53u
#define OP_I64_LT_U       0x54u
#define OP_I64_GT_S       0x55u
#define OP_I64_GT_U       0x56u
#define OP_I64_LE_S       0x57u
#define OP_I64_LE_U       0x58u
#define OP_I64_GE_S       0x59u
#define OP_I64_GE_U       0x5Au

#define OP_F32_EQ         0x5Bu
#define OP_F32_NE         0x5Cu
#define OP_F32_LT         0x5Du
#define OP_F32_GT         0x5Eu
#define OP_F32_LE         0x5Fu
#define OP_F32_GE         0x60u

#define OP_F64_EQ         0x61u
#define OP_F64_NE         0x62u
#define OP_F64_LT         0x63u
#define OP_F64_GT         0x64u
#define OP_F64_LE         0x65u
#define OP_F64_GE         0x66u

#define OP_I32_ADD        0x6Au
#define OP_I32_SUB        0x6Bu
#define OP_I32_MUL        0x6Cu
#define OP_I32_DIV_S      0x6Du
#define OP_I32_DIV_U      0x6Eu
#define OP_I32_REM_S      0x6Fu
#define OP_I32_REM_U      0x70u
#define OP_I32_AND        0x71u
#define OP_I32_OR         0x72u
#define OP_I32_XOR        0x73u
#define OP_I32_SHL        0x74u
#define OP_I32_SHR_S      0x75u
#define OP_I32_SHR_U      0x76u

#define OP_I64_ADD        0x7Cu
#define OP_I64_SUB        0x7Du
#define OP_I64_MUL        0x7Eu
#define OP_I64_DIV_S      0x7Fu
#define OP_I64_DIV_U      0x80u
#define OP_I64_REM_S      0x81u
#define OP_I64_REM_U      0x82u
#define OP_I64_AND        0x83u
#define OP_I64_OR         0x84u
#define OP_I64_XOR        0x85u
#define OP_I64_SHL        0x86u
#define OP_I64_SHR_S      0x87u
#define OP_I64_SHR_U      0x88u

#define OP_F32_NEG        0x8Cu
#define OP_F32_ADD        0x92u
#define OP_F32_SUB        0x93u
#define OP_F32_MUL        0x94u
#define OP_F32_DIV        0x95u

#define OP_F64_ABS        0x99u
#define OP_F64_NEG        0x9Au
#define OP_F64_FLOOR      0x9Cu
#define OP_F64_SQRT       0x9Fu
#define OP_F64_ADD        0xA0u
#define OP_F64_SUB        0xA1u
#define OP_F64_MUL        0xA2u
#define OP_F64_DIV        0xA3u

#define OP_I32_WRAP_I64        0xA7u
#define OP_I64_EXTEND_I32_S    0xACu
#define OP_I64_EXTEND_I32_U    0xADu
#define OP_I64_TRUNC_F32_S     0xAEu
#define OP_I64_TRUNC_F32_U     0xAFu
#define OP_I64_TRUNC_F64_S     0xB0u
#define OP_I64_TRUNC_F64_U     0xB1u
#define OP_F32_CONVERT_I64_S   0xB4u
#define OP_F32_CONVERT_I64_U   0xB5u
#define OP_F32_DEMOTE_F64      0xB6u
#define OP_F64_CONVERT_I64_S   0xB9u
#define OP_F64_CONVERT_I64_U   0xBAu
#define OP_F64_PROMOTE_F32     0xBBu
#define OP_I32_REINTERPRET_F32 0xBCu
#define OP_I64_REINTERPRET_F64 0xBDu
#define OP_F32_REINTERPRET_I32 0xBEu
#define OP_F64_REINTERPRET_I64 0xBFu

/* Fixed memory addresses inside page 0 */
#define MEM_IOV_PTR       64u
#define MEM_IOV_LEN       68u
#define MEM_NWRITTEN      72u
#define MEM_ARGC          76u
#define MEM_ARGV_PTRS     80u
#define MEM_ARGV_BUFSZ    84u
#define MEM_READ_BYTE     88u
#define MEM_FMT_SCRATCH   96u  /* 128 bytes: 96..223 */
#define MEM_RODATA_BASE   1024u
#define STACK_SIZE_BYTES  65536u

/* Fixed global indices */
#define GLB_HEAP_PTR      0u /* mut i32 */
#define GLB_SP            1u /* mut i32 */
#define GLB_LIVE_BYTES    2u /* mut i64 */
#define GLB_PEAK_BYTES    3u /* mut i64 */
#define GLB_ALLOC_COUNT   4u /* mut i64 */
#define GLB_FREE_COUNT    5u /* mut i64 */
#define GLB_ARGS_INITED   6u /* mut i32 */
#define GLB_USER_BASE     7u

/* ==================== Dynamic Byte Buffer ==================== */

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
} WBuf;

static void wb_free(WBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static void wb_reserve(WBuf *b, size_t extra) {
    if (b->len + extra <= b->cap) return;
    size_t nc = b->cap == 0 ? 256 : b->cap * 2;
    while (nc < b->len + extra) nc *= 2;
    b->data = (uint8_t *)ak_realloc(b->data, nc);
    b->cap = nc;
}

static void wb_u8(WBuf *b, uint8_t v) {
    wb_reserve(b, 1);
    b->data[b->len++] = v;
}

static void wb_bytes(WBuf *b, const void *p, size_t n) {
    if (n == 0) return;
    wb_reserve(b, n);
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void wb_uleb(WBuf *b, uint64_t v) {
    do {
        uint8_t byte = (uint8_t)(v & 0x7Fu);
        v >>= 7;
        if (v != 0) byte |= 0x80u;
        wb_u8(b, byte);
    } while (v != 0);
}

static void wb_sleb(WBuf *b, int64_t v) {
    bool more = true;
    while (more) {
        uint8_t byte = (uint8_t)(v & 0x7F);
        v >>= 7;
        if ((v == 0 && (byte & 0x40) == 0) || (v == -1 && (byte & 0x40) != 0)) {
            more = false;
        } else {
            byte |= 0x80u;
        }
        wb_u8(b, byte);
    }
}

static void wb_f64(WBuf *b, double v) {
    uint64_t bits = 0;
    memcpy(&bits, &v, 8);
    wb_reserve(b, 8);
    for (int i = 0; i < 8; i++) {
        b->data[b->len++] = (uint8_t)((bits >> (i * 8)) & 0xFFu);
    }
}

static void wb_str(WBuf *b, const char *s) {
    size_t n = s ? strlen(s) : 0;
    wb_uleb(b, (uint64_t)n);
    if (n > 0) wb_bytes(b, s, n);
}

static void wb_section(WBuf *out, uint8_t id, const WBuf *sec) {
    wb_u8(out, id);
    wb_uleb(out, (uint64_t)sec->len);
    wb_bytes(out, sec->data, sec->len);
}

/* Emit common WASM instructions cleanly */
static void em_i32(WBuf *b, int32_t v) { wb_u8(b, OP_I32_CONST); wb_sleb(b, v); }
static void em_i64(WBuf *b, int64_t v) { wb_u8(b, OP_I64_CONST); wb_sleb(b, v); }
static void em_f64(WBuf *b, double v)  { wb_u8(b, OP_F64_CONST); wb_f64(b, v); }
static void em_lget(WBuf *b, uint32_t i) { wb_u8(b, OP_LOCAL_GET); wb_uleb(b, i); }
static void em_lset(WBuf *b, uint32_t i) { wb_u8(b, OP_LOCAL_SET); wb_uleb(b, i); }
static void em_ltee(WBuf *b, uint32_t i) { wb_u8(b, OP_LOCAL_TEE); wb_uleb(b, i); }
static void em_gget(WBuf *b, uint32_t i) { wb_u8(b, OP_GLOBAL_GET); wb_uleb(b, i); }
static void em_gset(WBuf *b, uint32_t i) { wb_u8(b, OP_GLOBAL_SET); wb_uleb(b, i); }
static void em_call(WBuf *b, uint32_t i) { wb_u8(b, OP_CALL); wb_uleb(b, i); }
static void em_memop(WBuf *b, uint8_t op, uint32_t align_log2, uint32_t off) {
    wb_u8(b, op);
    wb_uleb(b, align_log2);
    wb_uleb(b, off);
}

/* ==================== Type Registry & Rodata Pool ==================== */

typedef struct {
    uint8_t *params;
    uint32_t param_count;
    uint8_t *results;
    uint32_t result_count;
} WTypeSig;

typedef struct {
    WTypeSig *items;
    uint32_t count;
    uint32_t cap;
} WTypeTable;

static uint32_t intern_type(WTypeTable *tt, const uint8_t *params, uint32_t pc,
                            const uint8_t *results, uint32_t rc) {
    for (uint32_t i = 0; i < tt->count; i++) {
        WTypeSig *s = &tt->items[i];
        if (s->param_count == pc && s->result_count == rc &&
            (pc == 0 || memcmp(s->params, params, pc) == 0) &&
            (rc == 0 || memcmp(s->results, results, rc) == 0)) {
            return i;
        }
    }
    if (tt->count == tt->cap) {
        tt->cap = tt->cap == 0 ? 16 : tt->cap * 2;
        tt->items = (WTypeSig *)ak_realloc(tt->items, tt->cap * sizeof(WTypeSig));
    }
    WTypeSig *s = &tt->items[tt->count];
    s->param_count = pc;
    s->result_count = rc;
    s->params = pc > 0 ? (uint8_t *)ak_malloc(pc) : NULL;
    if (pc > 0) memcpy(s->params, params, pc);
    s->results = rc > 0 ? (uint8_t *)ak_malloc(rc) : NULL;
    if (rc > 0) memcpy(s->results, results, rc);
    return tt->count++;
}

static uint32_t intern_i64_sig(WTypeTable *tt, int param_count) {
    if (param_count < 0) param_count = 0;
    uint8_t *ps = param_count > 0 ? (uint8_t *)ak_malloc((size_t)param_count) : NULL;
    for (int i = 0; i < param_count; i++) ps[i] = WASM_TY_I64;
    uint8_t res = WASM_TY_I64;
    uint32_t tid = intern_type(tt, ps, (uint32_t)param_count, &res, 1);
    free(ps);
    return tid;
}

static void type_table_free(WTypeTable *tt) {
    for (uint32_t i = 0; i < tt->count; i++) {
        free(tt->items[i].params);
        free(tt->items[i].results);
    }
    free(tt->items);
}

typedef struct {
    WBuf buf;
} RodataPool;

static uint32_t rodata_add_bytes(RodataPool *rp, const void *data, size_t len) {
    uint32_t addr = MEM_RODATA_BASE + (uint32_t)rp->buf.len;
    wb_bytes(&rp->buf, data, len);
    return addr;
}

static uint32_t rodata_add_cstr(RodataPool *rp, const char *s) {
    const char *src = s ? s : "";
    return rodata_add_bytes(rp, src, strlen(src) + 1);
}

/* ==================== Function Directory & Compilation State ==================== */

typedef struct {
    uint32_t type_idx;
    char *name;
    WBuf code; /* full body bytes (including local decls + final 0x0B) */
} WDefinedFn;

typedef struct {
    char *mod_name;
    char *field_name;
    uint32_t type_idx;
    char *debug_name;
} WImportFn;

typedef struct {
    char *name;
    uint8_t kind; /* 0x00=func, 0x02=mem */
    uint32_t index;
} WExport;

typedef struct {
    const IRModule *mod;
    WasmEmitOpts opts;
    WTypeTable types;
    RodataPool rodata;

    WImportFn *imports;
    uint32_t import_count;
    uint32_t import_cap;

    WDefinedFn *defs;
    uint32_t def_count;
    uint32_t def_cap;

    WExport *exports;
    uint32_t export_count;
    uint32_t export_cap;

    /* Built-in rodata addresses */
    uint32_t ro_empty;
    uint32_t ro_true;
    uint32_t ro_false;
    uint32_t ro_comma_sp;
    uint32_t ro_lbrack;
    uint32_t ro_rbrack;
    uint32_t ro_space;
    uint32_t ro_nl;
    uint32_t ro_nan;
    uint32_t ro_inf;
    uint32_t ro_ninf;
    uint32_t ro_zero;
    uint32_t *mod_str_addrs;

    /* WASI import function indices (UINT32_MAX if standalone) */
    uint32_t imp_fd_write;
    uint32_t imp_fd_read;
    uint32_t imp_args_sizes_get;
    uint32_t imp_args_get;
    uint32_t imp_proc_exit;

    /* Extra external "env" imports referenced by IR_CALL */
    char **env_names;
    uint32_t *env_fn_idxs;
    int *env_argcs;
    uint32_t env_count;
    uint32_t env_cap;

    /* Internal runtime helper WASM function indices */
    uint32_t rt_alloc;
    uint32_t rt_free;
    uint32_t rt_memcpy;
    uint32_t rt_mem_live_bytes;
    uint32_t rt_mem_peak_bytes;
    uint32_t rt_mem_alloc_count;
    uint32_t rt_mem_free_count;
    uint32_t rt_div_check;
    uint32_t rt_str_byte_len;
    uint32_t rt_str_len;
    uint32_t rt_str_char_at;
    uint32_t rt_str_eq;
    uint32_t rt_str_concat;
    uint32_t rt_write_cstr;
    uint32_t rt_print_str;
    uint32_t rt_print_char;
    uint32_t rt_print_bool;
    uint32_t rt_print_space;
    uint32_t rt_print_nl;
    uint32_t rt_u64_to_str;
    uint32_t rt_i64_to_str;
    uint32_t rt_f64_to_str;
    uint32_t rt_bool_to_str;
    uint32_t rt_print_i64;
    uint32_t rt_print_u64;
    uint32_t rt_print_f64;
    uint32_t rt_array_new;
    uint32_t rt_array_push;
    uint32_t rt_array_get;
    uint32_t rt_array_set;
    uint32_t rt_array_len;
    uint32_t rt_print_array;
    uint32_t rt_struct_new;
    uint32_t rt_struct_get;
    uint32_t rt_struct_set;
    uint32_t rt_abs;
    uint32_t rt_min;
    uint32_t rt_max;
    uint32_t rt_sqrt;
    uint32_t rt_f_to_i;
    uint32_t rt_i_to_f;
    uint32_t rt_mem_read8;
    uint32_t rt_mem_write8;
    uint32_t rt_mem_read64;
    uint32_t rt_mem_write64;
    uint32_t rt_identity;
    uint32_t rt_argc;
    uint32_t rt_argv;
    uint32_t rt_read_line;

    /* User IR functions (aligned 1:1 with mod->functions) */
    uint32_t *user_fn_idxs;
} WasmCtx;

static uint32_t add_import(WasmCtx *c, const char *mod_name, const char *field_name,
                           uint32_t type_idx, const char *dbg_name) {
    if (c->import_count == c->import_cap) {
        c->import_cap = c->import_cap == 0 ? 16 : c->import_cap * 2;
        c->imports = (WImportFn *)ak_realloc(c->imports, c->import_cap * sizeof(WImportFn));
    }
    uint32_t idx = c->import_count++;
    c->imports[idx].mod_name = ak_strdup(mod_name);
    c->imports[idx].field_name = ak_strdup(field_name);
    c->imports[idx].type_idx = type_idx;
    c->imports[idx].debug_name = ak_strdup(dbg_name ? dbg_name : field_name);
    return idx;
}

static uint32_t reserve_def(WasmCtx *c, uint32_t type_idx, const char *name) {
    if (c->def_count == c->def_cap) {
        c->def_cap = c->def_cap == 0 ? 64 : c->def_cap * 2;
        c->defs = (WDefinedFn *)ak_realloc(c->defs, c->def_cap * sizeof(WDefinedFn));
    }
    uint32_t def_id = c->def_count++;
    memset(&c->defs[def_id], 0, sizeof(WDefinedFn));
    c->defs[def_id].type_idx = type_idx;
    c->defs[def_id].name = ak_strdup(name ? name : "fn");
    return c->import_count + def_id;
}

static void finish_def(WasmCtx *c, uint32_t fn_idx, const uint8_t *local_types,
                       uint32_t local_count, const WBuf *instrs) {
    uint32_t def_id = fn_idx - c->import_count;
    WBuf *out = &c->defs[def_id].code;
    /* Compress consecutive identical local types cleanly */
    uint32_t runs = 0;
    for (uint32_t i = 0; i < local_count;) {
        uint8_t t = local_types[i];
        uint32_t j = i + 1;
        while (j < local_count && local_types[j] == t) j++;
        runs++;
        i = j;
    }
    wb_uleb(out, runs);
    for (uint32_t i = 0; i < local_count;) {
        uint8_t t = local_types[i];
        uint32_t j = i + 1;
        while (j < local_count && local_types[j] == t) j++;
        wb_uleb(out, j - i);
        wb_u8(out, t);
        i = j;
    }
    wb_bytes(out, instrs->data, instrs->len);
    wb_u8(out, OP_END);
}

static void add_export(WasmCtx *c, const char *name, uint8_t kind, uint32_t index) {
    for (uint32_t i = 0; i < c->export_count; i++) {
        if (strcmp(c->exports[i].name, name) == 0) return;
    }
    if (c->export_count == c->export_cap) {
        c->export_cap = c->export_cap == 0 ? 16 : c->export_cap * 2;
        c->exports = (WExport *)ak_realloc(c->exports, c->export_cap * sizeof(WExport));
    }
    c->exports[c->export_count].name = ak_strdup(name);
    c->exports[c->export_count].kind = kind;
    c->exports[c->export_count].index = index;
    c->export_count++;
}

static int find_user_fn_idx(const IRModule *mod, const char *target) {
    if (!mod || !target) return -1;
    for (size_t i = 0; i < mod->function_count; i++) {
        const IRFunction *fn = &mod->functions[i];
        if ((fn->asm_name && strcmp(fn->asm_name, target) == 0) ||
            (fn->export_name && strcmp(fn->export_name, target) == 0) ||
            (fn->name && strcmp(fn->name, target) == 0)) {
            return (int)i;
        }
    }
    return -1;
}

static bool is_known_rt_name(const char *name) {
    return name && strncmp(name, "aksum_rt_", 9) == 0;
}

static void register_needed_env_imports(WasmCtx *c) {
    const IRModule *mod = c->mod;
    for (size_t f = 0; f < mod->function_count; f++) {
        const IRFunction *fn = &mod->functions[f];
        for (size_t bi = 0; bi < fn->block_count; bi++) {
            const IRBasicBlock *bb = &fn->blocks[bi];
            for (size_t k = 0; k < bb->inst_count; k++) {
                const IRInst *ins = &bb->insts[k];
                if (ins->opcode != IR_CALL || !ins->call_target) continue;
                if (is_known_rt_name(ins->call_target)) continue;
                if (find_user_fn_idx(mod, ins->call_target) >= 0) continue;
                bool seen = false;
                for (uint32_t e = 0; e < c->env_count; e++) {
                    if (strcmp(c->env_names[e], ins->call_target) == 0) {
                        seen = true;
                        break;
                    }
                }
                if (seen) continue;
                int argc = ins->call_argc;
                for (size_t x = 0; x < mod->extern_fn_count; x++) {
                    if (strcmp(mod->extern_fns[x].name, ins->call_target) == 0) {
                        argc = mod->extern_fns[x].param_count;
                        break;
                    }
                }
                if (c->env_count == c->env_cap) {
                    c->env_cap = c->env_cap == 0 ? 8 : c->env_cap * 2;
                    c->env_names = (char **)ak_realloc(c->env_names, c->env_cap * sizeof(char *));
                    c->env_fn_idxs = (uint32_t *)ak_realloc(c->env_fn_idxs, c->env_cap * sizeof(uint32_t));
                    c->env_argcs = (int *)ak_realloc(c->env_argcs, c->env_cap * sizeof(int));
                }
                uint32_t sig = intern_i64_sig(&c->types, argc);
                uint32_t idx = add_import(c, "env", ins->call_target, sig, ins->call_target);
                c->env_names[c->env_count] = ak_strdup(ins->call_target);
                c->env_fn_idxs[c->env_count] = idx;
                c->env_argcs[c->env_count] = argc;
                c->env_count++;
            }
        }
    }
}

/* ==================== Built-in Runtime Functions in WASM ==================== */

static void build_runtime_helpers(WasmCtx *c) {
    uint32_t sig0 = intern_i64_sig(&c->types, 0);
    uint32_t sig1 = intern_i64_sig(&c->types, 1);
    uint32_t sig2 = intern_i64_sig(&c->types, 2);
    uint32_t sig3 = intern_i64_sig(&c->types, 3);
    uint32_t sig4 = intern_i64_sig(&c->types, 4);
    uint32_t sig5 = intern_i64_sig(&c->types, 5);
    uint8_t p3_i32[3] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32};
    uint32_t sig_write_cstr = intern_type(&c->types, p3_i32, 3, NULL, 0);

    c->rt_alloc = reserve_def(c, sig1, "__ak_rt_alloc");
    c->rt_free = reserve_def(c, sig1, "__ak_rt_free");
    c->rt_memcpy = reserve_def(c, sig3, "__ak_rt_memcpy");
    c->rt_mem_live_bytes = reserve_def(c, sig0, "__ak_rt_mem_live_bytes");
    c->rt_mem_peak_bytes = reserve_def(c, sig0, "__ak_rt_mem_peak_bytes");
    c->rt_mem_alloc_count = reserve_def(c, sig0, "__ak_rt_mem_alloc_count");
    c->rt_mem_free_count = reserve_def(c, sig0, "__ak_rt_mem_free_count");
    c->rt_div_check = reserve_def(c, sig3, "__ak_rt_div_check");
    c->rt_str_byte_len = reserve_def(c, sig1, "__ak_rt_str_byte_len");
    c->rt_str_len = reserve_def(c, sig1, "__ak_rt_str_len");
    c->rt_str_char_at = reserve_def(c, sig2, "__ak_rt_str_char_at");
    c->rt_str_eq = reserve_def(c, sig2, "__ak_rt_str_eq");
    c->rt_str_concat = reserve_def(c, sig2, "__ak_rt_str_concat");
    c->rt_write_cstr = reserve_def(c, sig_write_cstr, "__ak_rt_write_cstr");
    c->rt_print_str = reserve_def(c, sig1, "__ak_rt_print_str");
    c->rt_print_char = reserve_def(c, sig1, "__ak_rt_print_char");
    c->rt_print_bool = reserve_def(c, sig1, "__ak_rt_print_bool");
    c->rt_print_space = reserve_def(c, sig0, "__ak_rt_print_space");
    c->rt_print_nl = reserve_def(c, sig0, "__ak_rt_print_nl");
    c->rt_u64_to_str = reserve_def(c, sig1, "__ak_rt_u64_to_str");
    c->rt_i64_to_str = reserve_def(c, sig1, "__ak_rt_i64_to_str");
    c->rt_f64_to_str = reserve_def(c, sig1, "__ak_rt_f64_to_str");
    c->rt_bool_to_str = reserve_def(c, sig1, "__ak_rt_bool_to_str");
    c->rt_print_i64 = reserve_def(c, sig1, "__ak_rt_print_i64");
    c->rt_print_u64 = reserve_def(c, sig1, "__ak_rt_print_u64");
    c->rt_print_f64 = reserve_def(c, sig1, "__ak_rt_print_f64");
    c->rt_array_new = reserve_def(c, sig2, "__ak_rt_array_new");
    c->rt_array_push = reserve_def(c, sig2, "__ak_rt_array_push");
    c->rt_array_get = reserve_def(c, sig4, "__ak_rt_array_get");
    c->rt_array_set = reserve_def(c, sig5, "__ak_rt_array_set");
    c->rt_array_len = reserve_def(c, sig1, "__ak_rt_array_len");
    c->rt_print_array = reserve_def(c, sig1, "__ak_rt_print_array");
    c->rt_struct_new = reserve_def(c, sig1, "__ak_rt_struct_new");
    c->rt_struct_get = reserve_def(c, sig2, "__ak_rt_struct_get");
    c->rt_struct_set = reserve_def(c, sig3, "__ak_rt_struct_set");
    c->rt_abs = reserve_def(c, sig1, "__ak_rt_abs");
    c->rt_min = reserve_def(c, sig2, "__ak_rt_min");
    c->rt_max = reserve_def(c, sig2, "__ak_rt_max");
    c->rt_sqrt = reserve_def(c, sig1, "__ak_rt_sqrt");
    c->rt_f_to_i = reserve_def(c, sig1, "__ak_rt_f_to_i");
    c->rt_i_to_f = reserve_def(c, sig1, "__ak_rt_i_to_f");
    c->rt_mem_read8 = reserve_def(c, sig2, "__ak_rt_mem_read8");
    c->rt_mem_write8 = reserve_def(c, sig3, "__ak_rt_mem_write8");
    c->rt_mem_read64 = reserve_def(c, sig2, "__ak_rt_mem_read64");
    c->rt_mem_write64 = reserve_def(c, sig3, "__ak_rt_mem_write64");
    c->rt_identity = reserve_def(c, sig1, "__ak_rt_identity");
    c->rt_argc = reserve_def(c, sig0, "__ak_rt_argc");
    c->rt_argv = reserve_def(c, sig1, "__ak_rt_argv");
    c->rt_read_line = reserve_def(c, sig0, "__ak_rt_read_line");

    /* 1. __ak_rt_alloc(size: i64) -> i64 */
    {
        WBuf b = {0};
        uint8_t lt[5] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32};
        /* local 1=req32, 2=base, 3=new_ptr, 4=cur_bytes, 5=iter */
        em_lget(&b, 0); em_i64(&b, 1); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 1); em_lset(&b, 0); wb_u8(&b, OP_END);
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 7); wb_u8(&b, OP_I32_ADD);
        em_i32(&b, -8); wb_u8(&b, OP_I32_AND); em_lset(&b, 1); /* aligned payload */

        em_gget(&b, GLB_HEAP_PTR); em_lset(&b, 2);
        em_lget(&b, 2); em_i32(&b, 16); wb_u8(&b, OP_I32_ADD); em_lget(&b, 1); wb_u8(&b, OP_I32_ADD);
        em_lset(&b, 3); /* new_ptr */

        wb_u8(&b, OP_MEMORY_SIZE); wb_u8(&b, 0); em_i32(&b, 16); wb_u8(&b, OP_I32_SHL); em_lset(&b, 4);
        em_lget(&b, 3); em_lget(&b, 4); wb_u8(&b, OP_I32_GT_U);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 3); em_lget(&b, 4); wb_u8(&b, OP_I32_SUB);
            em_i32(&b, 65535); wb_u8(&b, OP_I32_ADD); em_i32(&b, 16); wb_u8(&b, OP_I32_SHR_U);
            wb_u8(&b, OP_MEMORY_GROW); wb_u8(&b, 0);
            em_i32(&b, -1); wb_u8(&b, OP_I32_EQ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);

        em_lget(&b, 3); em_gset(&b, GLB_HEAP_PTR);
        /* Header: [0]=req32(i64), [8]=magic */
        em_lget(&b, 2); em_lget(&b, 1); wb_u8(&b, OP_I64_EXTEND_I32_U); em_memop(&b, OP_I64_STORE, 3, 0);
        em_lget(&b, 2); em_i64(&b, 0x414B5355LL); em_memop(&b, OP_I64_STORE, 3, 8);
        /* Stats */
        em_gget(&b, GLB_ALLOC_COUNT); em_i64(&b, 1); wb_u8(&b, OP_I64_ADD); em_gset(&b, GLB_ALLOC_COUNT);
        em_gget(&b, GLB_LIVE_BYTES); em_lget(&b, 1); wb_u8(&b, OP_I64_EXTEND_I32_U); wb_u8(&b, OP_I64_ADD);
        em_gset(&b, GLB_LIVE_BYTES);
        em_gget(&b, GLB_LIVE_BYTES); em_gget(&b, GLB_PEAK_BYTES); wb_u8(&b, OP_I64_GT_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_gget(&b, GLB_LIVE_BYTES); em_gset(&b, GLB_PEAK_BYTES); wb_u8(&b, OP_END);

        /* Zero-fill payload [base+16 .. new_ptr) by 8 bytes */
        em_lget(&b, 2); em_i32(&b, 16); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
        wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 5); em_lget(&b, 3); wb_u8(&b, OP_I32_GE_U); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
            em_lget(&b, 5); em_i64(&b, 0); em_memop(&b, OP_I64_STORE, 3, 0);
            em_lget(&b, 5); em_i32(&b, 8); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
            wb_u8(&b, OP_BR); wb_uleb(&b, 0);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);

        em_lget(&b, 2); em_i32(&b, 16); wb_u8(&b, OP_I32_ADD); wb_u8(&b, OP_I64_EXTEND_I32_U);
        finish_def(c, c->rt_alloc, lt, 5, &b);
        wb_free(&b);
    }

    /* 2. __ak_rt_free(ptr: i64) -> i64 */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I32, WASM_TY_I64};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 1);
        em_i32(&b, 32); wb_u8(&b, OP_I32_GT_U);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 1); em_i32(&b, 16); wb_u8(&b, OP_I32_SUB); em_lset(&b, 1);
            em_lget(&b, 1); em_memop(&b, OP_I64_LOAD, 3, 8);
            em_i64(&b, 0x414B5355LL); wb_u8(&b, OP_I64_EQ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 1); em_i64(&b, 0x44454144LL); em_memop(&b, OP_I64_STORE, 3, 8);
                em_lget(&b, 1); em_memop(&b, OP_I64_LOAD, 3, 0); em_lset(&b, 2);
                em_gget(&b, GLB_FREE_COUNT); em_i64(&b, 1); wb_u8(&b, OP_I64_ADD); em_gset(&b, GLB_FREE_COUNT);
                em_gget(&b, GLB_LIVE_BYTES); em_lget(&b, 2); wb_u8(&b, OP_I64_SUB);
                em_ltee(&b, 2); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
                wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 0); em_lset(&b, 2); wb_u8(&b, OP_END);
                em_lget(&b, 2); em_gset(&b, GLB_LIVE_BYTES);
            wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_i64(&b, 0);
        finish_def(c, c->rt_free, lt, 2, &b);
        wb_free(&b);
    }

    /* 3. __ak_rt_memcpy(dst, src, n) -> dst */
    {
        WBuf b = {0};
        uint8_t lt[4] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 3);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 4);
        em_lget(&b, 2); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 5);
        em_i32(&b, 0); em_lset(&b, 6);
        em_lget(&b, 3); em_i32(&b, 0); wb_u8(&b, OP_I32_NE);
        em_lget(&b, 4); em_i32(&b, 0); wb_u8(&b, OP_I32_NE);
        wb_u8(&b, OP_I32_AND);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 6); em_lget(&b, 5); wb_u8(&b, OP_I32_GE_S); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 3); em_lget(&b, 6); wb_u8(&b, OP_I32_ADD);
                em_lget(&b, 4); em_lget(&b, 6); wb_u8(&b, OP_I32_ADD);
                em_memop(&b, OP_I32_LOAD8_U, 0, 0);
                em_memop(&b, OP_I32_STORE8, 0, 0);
                em_lget(&b, 6); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 6);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_lget(&b, 0);
        finish_def(c, c->rt_memcpy, lt, 4, &b);
        wb_free(&b);
    }

    /* 4..7 Memory counters */
    {
        WBuf b = {0};
        em_gget(&b, GLB_LIVE_BYTES); finish_def(c, c->rt_mem_live_bytes, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_gget(&b, GLB_PEAK_BYTES); finish_def(c, c->rt_mem_peak_bytes, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_gget(&b, GLB_ALLOC_COUNT); finish_def(c, c->rt_mem_alloc_count, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_gget(&b, GLB_FREE_COUNT); finish_def(c, c->rt_mem_free_count, NULL, 0, &b); wb_free(&b);
    }

    /* 8. __ak_rt_div_check(divisor, line, col) -> 0 (trap if 0) */
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_i64(&b, 0);
        finish_def(c, c->rt_div_check, NULL, 0, &b);
        wb_free(&b);
    }

    /* 9. __ak_rt_str_byte_len(s: i64) -> i64 */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I32, WASM_TY_I32}; /* 1=p, 2=cnt */
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 1);
        wb_u8(&b, OP_I32_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 0); wb_u8(&b, OP_RETURN); wb_u8(&b, OP_END);
        em_i32(&b, 0); em_lset(&b, 2);
        wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 1); em_lget(&b, 2); wb_u8(&b, OP_I32_ADD);
            em_memop(&b, OP_I32_LOAD8_U, 0, 0);
            wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
            em_lget(&b, 2); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 2);
            wb_u8(&b, OP_BR); wb_uleb(&b, 0);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_lget(&b, 2); wb_u8(&b, OP_I64_EXTEND_I32_U);
        finish_def(c, c->rt_str_byte_len, lt, 2, &b);
        wb_free(&b);
    }

    /* 10. __ak_rt_str_len(s: i64) -> UTF-8 codepoint count (i64) */
    {
        WBuf b = {0};
        uint8_t lt[3] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32}; /* 1=p, 2=cnt, 3=ch */
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 1);
        wb_u8(&b, OP_I32_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 0); wb_u8(&b, OP_RETURN); wb_u8(&b, OP_END);
        em_i32(&b, 0); em_lset(&b, 2);
        wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 1); em_memop(&b, OP_I32_LOAD8_U, 0, 0); em_ltee(&b, 3);
            wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
            em_lget(&b, 3); em_i32(&b, 0xC0); wb_u8(&b, OP_I32_AND);
            em_i32(&b, 0x80); wb_u8(&b, OP_I32_NE);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 2); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 2);
            wb_u8(&b, OP_END);
            em_lget(&b, 1); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 1);
            wb_u8(&b, OP_BR); wb_uleb(&b, 0);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_lget(&b, 2); wb_u8(&b, OP_I64_EXTEND_I32_U);
        finish_def(c, c->rt_str_len, lt, 3, &b);
        wb_free(&b);
    }

    /* 11. __ak_rt_str_char_at(s: i64, idx: i64) -> i64 */
    {
        WBuf b = {0};
        uint8_t lt[6] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32};
        /* 2=p, 3=cur_cp, 4=adv, 5=b0, 6=out32, 7=k */
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 2);
        wb_u8(&b, OP_I32_EQZ);
        em_lget(&b, 1); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_I32_OR);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);

        em_i32(&b, 0); em_lset(&b, 3);
        wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 2); em_memop(&b, OP_I32_LOAD8_U, 0, 0); em_ltee(&b, 5);
            wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
            /* Compute UTF-8 codepoint byte width into local 4 */
            em_i32(&b, 1); em_lset(&b, 4);
            em_lget(&b, 5); em_i32(&b, 0xE0); wb_u8(&b, OP_I32_AND); em_i32(&b, 0xC0); wb_u8(&b, OP_I32_EQ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i32(&b, 2); em_lset(&b, 4);
            wb_u8(&b, OP_ELSE);
                em_lget(&b, 5); em_i32(&b, 0xF0); wb_u8(&b, OP_I32_AND); em_i32(&b, 0xE0); wb_u8(&b, OP_I32_EQ);
                wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i32(&b, 3); em_lset(&b, 4);
                wb_u8(&b, OP_ELSE);
                    em_lget(&b, 5); em_i32(&b, 0xF8); wb_u8(&b, OP_I32_AND); em_i32(&b, 0xF0); wb_u8(&b, OP_I32_EQ);
                    wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i32(&b, 4); em_lset(&b, 4); wb_u8(&b, OP_END);
                wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);

            em_lget(&b, 3); wb_u8(&b, OP_I64_EXTEND_I32_S); em_lget(&b, 1); wb_u8(&b, OP_I64_EQ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 4); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); wb_u8(&b, OP_I64_EXTEND_I32_U);
                em_call(&b, c->rt_alloc);
                wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 6);
                em_i32(&b, 0); em_lset(&b, 7);
                wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
                wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                    em_lget(&b, 7); em_lget(&b, 4); wb_u8(&b, OP_I32_GE_S); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                    em_lget(&b, 2); em_lget(&b, 7); wb_u8(&b, OP_I32_ADD);
                    em_memop(&b, OP_I32_LOAD8_U, 0, 0); em_ltee(&b, 5);
                    wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                    em_lget(&b, 6); em_lget(&b, 7); wb_u8(&b, OP_I32_ADD);
                    em_lget(&b, 5); em_memop(&b, OP_I32_STORE8, 0, 0);
                    em_lget(&b, 7); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 7);
                    wb_u8(&b, OP_BR); wb_uleb(&b, 0);
                wb_u8(&b, OP_END);
                wb_u8(&b, OP_END);
                em_lget(&b, 6); wb_u8(&b, OP_I64_EXTEND_I32_U); wb_u8(&b, OP_RETURN);
            wb_u8(&b, OP_END);

            em_lget(&b, 2); em_lget(&b, 4); wb_u8(&b, OP_I32_ADD); em_lset(&b, 2);
            em_lget(&b, 3); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 3);
            wb_u8(&b, OP_BR); wb_uleb(&b, 0);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_UNREACHABLE);
        finish_def(c, c->rt_str_char_at, lt, 6, &b);
        wb_free(&b);
    }

    /* 12. __ak_rt_str_eq(a, b) -> 0|1 */
    {
        WBuf b = {0};
        uint8_t lt[4] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32}; /* 2=pa,3=pb,4=ca,5=cb */
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 2);
        wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i32(&b, (int32_t)c->ro_empty); em_lset(&b, 2); wb_u8(&b, OP_END);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 3);
        wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i32(&b, (int32_t)c->ro_empty); em_lset(&b, 3); wb_u8(&b, OP_END);
        wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 2); em_memop(&b, OP_I32_LOAD8_U, 0, 0); em_lset(&b, 4);
            em_lget(&b, 3); em_memop(&b, OP_I32_LOAD8_U, 0, 0); em_lset(&b, 5);
            em_lget(&b, 4); em_lget(&b, 5); wb_u8(&b, OP_I32_NE);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 0); wb_u8(&b, OP_RETURN); wb_u8(&b, OP_END);
            em_lget(&b, 4); wb_u8(&b, OP_I32_EQZ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 1); wb_u8(&b, OP_RETURN); wb_u8(&b, OP_END);
            em_lget(&b, 2); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 2);
            em_lget(&b, 3); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 3);
            wb_u8(&b, OP_BR); wb_uleb(&b, 0);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_i64(&b, 1);
        finish_def(c, c->rt_str_eq, lt, 4, &b);
        wb_free(&b);
    }

    /* 13. __ak_rt_str_concat(a, b) -> ptr */
    {
        WBuf b = {0};
        uint8_t lt[3] = {WASM_TY_I64, WASM_TY_I64, WASM_TY_I64}; /* 2=la, 3=lb, 4=out */
        em_lget(&b, 0); em_call(&b, c->rt_str_byte_len); em_lset(&b, 2);
        em_lget(&b, 1); em_call(&b, c->rt_str_byte_len); em_lset(&b, 3);
        em_lget(&b, 2); em_lget(&b, 3); wb_u8(&b, OP_I64_ADD); em_i64(&b, 1); wb_u8(&b, OP_I64_ADD);
        em_call(&b, c->rt_alloc); em_lset(&b, 4);
        em_lget(&b, 4); em_lget(&b, 0); em_lget(&b, 2); em_call(&b, c->rt_memcpy); wb_u8(&b, OP_DROP);
        em_lget(&b, 4); em_lget(&b, 2); wb_u8(&b, OP_I64_ADD); em_lget(&b, 1); em_lget(&b, 3);
        em_call(&b, c->rt_memcpy); wb_u8(&b, OP_DROP);
        em_lget(&b, 4);
        finish_def(c, c->rt_str_concat, lt, 3, &b);
        wb_free(&b);
    }

    /* 14. __ak_rt_write_cstr(fd: i32, ptr: i32, len: i32) -> () */
    {
        WBuf b = {0};
        if (c->opts.mode == WASM_TARGET_WASI) {
            em_lget(&b, 2); em_i32(&b, 0); wb_u8(&b, OP_I32_GT_S);
            em_lget(&b, 1); em_i32(&b, 0); wb_u8(&b, OP_I32_NE);
            wb_u8(&b, OP_I32_AND);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_i32(&b, MEM_IOV_PTR); em_lget(&b, 1); em_memop(&b, OP_I32_STORE, 2, 0);
                em_i32(&b, MEM_IOV_LEN); em_lget(&b, 2); em_memop(&b, OP_I32_STORE, 2, 0);
                em_lget(&b, 0);
                em_i32(&b, MEM_IOV_PTR);
                em_i32(&b, 1);
                em_i32(&b, MEM_NWRITTEN);
                em_call(&b, c->imp_fd_write);
                wb_u8(&b, OP_DROP);
            wb_u8(&b, OP_END);
        }
        finish_def(c, c->rt_write_cstr, NULL, 0, &b);
        wb_free(&b);
    }

    /* 15. __ak_rt_print_str(s: i64) -> 0 */
    {
        WBuf b = {0};
        em_i32(&b, 1);
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64);
        em_lget(&b, 0); em_call(&b, c->rt_str_byte_len); wb_u8(&b, OP_I32_WRAP_I64);
        em_call(&b, c->rt_write_cstr);
        em_i64(&b, 0);
        finish_def(c, c->rt_print_str, NULL, 0, &b);
        wb_free(&b);
    }

    /* 16..19 print_char / print_bool / print_space / print_nl */
    {
        WBuf b = {0};
        em_lget(&b, 0); em_call(&b, c->rt_print_str);
        finish_def(c, c->rt_print_char, NULL, 0, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_false); em_i32(&b, 5); em_call(&b, c->rt_write_cstr);
        wb_u8(&b, OP_ELSE);
            em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_true); em_i32(&b, 4); em_call(&b, c->rt_write_cstr);
        wb_u8(&b, OP_END);
        em_i64(&b, 0);
        finish_def(c, c->rt_print_bool, NULL, 0, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_space); em_i32(&b, 1); em_call(&b, c->rt_write_cstr);
        em_i64(&b, 0);
        finish_def(c, c->rt_print_space, NULL, 0, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_nl); em_i32(&b, 1); em_call(&b, c->rt_write_cstr);
        em_i64(&b, 0);
        finish_def(c, c->rt_print_nl, NULL, 0, &b);
        wb_free(&b);
    }

    /* 20. __ak_rt_u64_to_str(v: i64) -> cstr */
    {
        WBuf b = {0};
        uint8_t lt[3] = {WASM_TY_I32, WASM_TY_I64, WASM_TY_I64}; /* 1=pos32, 2=out64, 3=len64 */
        em_i32(&b, MEM_FMT_SCRATCH + 31); em_lset(&b, 1);
        em_lget(&b, 1); em_i32(&b, 0); em_memop(&b, OP_I32_STORE8, 0, 0);
        em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 1); em_i32(&b, 1); wb_u8(&b, OP_I32_SUB); em_ltee(&b, 1);
            em_i32(&b, '0'); em_memop(&b, OP_I32_STORE8, 0, 0);
        wb_u8(&b, OP_ELSE);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 1); em_i32(&b, 1); wb_u8(&b, OP_I32_SUB); em_ltee(&b, 1);
                em_lget(&b, 0); em_i64(&b, 10); wb_u8(&b, OP_I64_REM_U); wb_u8(&b, OP_I32_WRAP_I64);
                em_i32(&b, '0'); wb_u8(&b, OP_I32_ADD);
                em_memop(&b, OP_I32_STORE8, 0, 0);
                em_lget(&b, 0); em_i64(&b, 10); wb_u8(&b, OP_I64_DIV_U); em_lset(&b, 0);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_i32(&b, MEM_FMT_SCRATCH + 32); em_lget(&b, 1); wb_u8(&b, OP_I32_SUB); wb_u8(&b, OP_I64_EXTEND_I32_U);
        em_ltee(&b, 3);
        em_call(&b, c->rt_alloc); em_lset(&b, 2);
        em_lget(&b, 2); em_lget(&b, 1); wb_u8(&b, OP_I64_EXTEND_I32_U); em_lget(&b, 3);
        em_call(&b, c->rt_memcpy);
        finish_def(c, c->rt_u64_to_str, lt, 3, &b);
        wb_free(&b);
    }

    /* 21. __ak_rt_i64_to_str(v: i64) -> cstr */
    {
        WBuf b = {0};
        uint8_t lt[4] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I64, WASM_TY_I64};
        /* 1=pos32, 2=neg32, 3=out64, 4=len64; param 0 becomes unsigned magnitude */
        em_i32(&b, 0); em_lset(&b, 2);
        em_lget(&b, 0); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_i32(&b, 1); em_lset(&b, 2);
            em_i64(&b, 0); em_lget(&b, 0); wb_u8(&b, OP_I64_SUB); em_lset(&b, 0); /* works for INT64_MIN in u64! */
        wb_u8(&b, OP_END);

        em_i32(&b, MEM_FMT_SCRATCH + 31); em_lset(&b, 1);
        em_lget(&b, 1); em_i32(&b, 0); em_memop(&b, OP_I32_STORE8, 0, 0);
        em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 1); em_i32(&b, 1); wb_u8(&b, OP_I32_SUB); em_ltee(&b, 1);
            em_i32(&b, '0'); em_memop(&b, OP_I32_STORE8, 0, 0);
        wb_u8(&b, OP_ELSE);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 1); em_i32(&b, 1); wb_u8(&b, OP_I32_SUB); em_ltee(&b, 1);
                em_lget(&b, 0); em_i64(&b, 10); wb_u8(&b, OP_I64_REM_U); wb_u8(&b, OP_I32_WRAP_I64);
                em_i32(&b, '0'); wb_u8(&b, OP_I32_ADD);
                em_memop(&b, OP_I32_STORE8, 0, 0);
                em_lget(&b, 0); em_i64(&b, 10); wb_u8(&b, OP_I64_DIV_U); em_lset(&b, 0);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_lget(&b, 2);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 1); em_i32(&b, 1); wb_u8(&b, OP_I32_SUB); em_ltee(&b, 1);
            em_i32(&b, '-'); em_memop(&b, OP_I32_STORE8, 0, 0);
        wb_u8(&b, OP_END);
        em_i32(&b, MEM_FMT_SCRATCH + 32); em_lget(&b, 1); wb_u8(&b, OP_I32_SUB); wb_u8(&b, OP_I64_EXTEND_I32_U);
        em_ltee(&b, 4);
        em_call(&b, c->rt_alloc); em_lset(&b, 3);
        em_lget(&b, 3); em_lget(&b, 1); wb_u8(&b, OP_I64_EXTEND_I32_U); em_lget(&b, 4);
        em_call(&b, c->rt_memcpy);
        finish_def(c, c->rt_i64_to_str, lt, 4, &b);
        wb_free(&b);
    }

    /* 22. __ak_rt_f64_to_str(bits: i64) -> cstr */
    {
        WBuf b = {0};
        /* locals: 1=x(f64), 2=ip(i64), 3=fint(i64), 4=neg(i32), 5=wp(i32),
                   6=exp(i32), 7=div10(i64), 8=ip_str(i64), 9=ip_len(i64), 10=out(i64) */
        uint8_t lt[10] = {
            WASM_TY_F64, WASM_TY_I64, WASM_TY_I64, WASM_TY_I32, WASM_TY_I32,
            WASM_TY_I32, WASM_TY_I64, WASM_TY_I64, WASM_TY_I64, WASM_TY_I64
        };
        em_lget(&b, 0); wb_u8(&b, OP_F64_REINTERPRET_I64); em_lset(&b, 1);
        /* NaN */
        em_lget(&b, 1); em_lget(&b, 1); wb_u8(&b, OP_F64_NE);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, c->ro_nan); wb_u8(&b, OP_RETURN); wb_u8(&b, OP_END);
        /* Sign bit check */
        em_lget(&b, 1); em_f64(&b, 0.0); wb_u8(&b, OP_F64_LT); em_lset(&b, 4);
        em_lget(&b, 1); wb_u8(&b, OP_F64_ABS); em_lset(&b, 1);
        /* 0.0 */
        em_lget(&b, 1); em_f64(&b, 0.0); wb_u8(&b, OP_F64_EQ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, c->ro_zero); wb_u8(&b, OP_RETURN); wb_u8(&b, OP_END);
        /* Inf */
        em_lget(&b, 1); em_f64(&b, 1.7976931348623157e308); wb_u8(&b, OP_F64_GT);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 4);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_I64); em_i64(&b, c->ro_ninf);
            wb_u8(&b, OP_ELSE); em_i64(&b, c->ro_inf); wb_u8(&b, OP_END);
            wb_u8(&b, OP_RETURN);
        wb_u8(&b, OP_END);

        /* Normalize extreme magnitudes to scientific notation if >= 1e15 or < 1e-4 */
        em_i32(&b, 0); em_lset(&b, 6);
        em_lget(&b, 1); em_f64(&b, 1e15); wb_u8(&b, OP_F64_GE);
        em_lget(&b, 1); em_f64(&b, 1e-4); wb_u8(&b, OP_F64_LT);
        wb_u8(&b, OP_I32_OR);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 1); em_f64(&b, 10.0); wb_u8(&b, OP_F64_LT); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 1); em_f64(&b, 10.0); wb_u8(&b, OP_F64_DIV); em_lset(&b, 1);
                em_lget(&b, 6); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 6);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 1); em_f64(&b, 1.0); wb_u8(&b, OP_F64_GE); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 1); em_f64(&b, 10.0); wb_u8(&b, OP_F64_MUL); em_lset(&b, 1);
                em_lget(&b, 6); em_i32(&b, 1); wb_u8(&b, OP_I32_SUB); em_lset(&b, 6);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);

        /* Integer & 9-digit fraction */
        em_lget(&b, 1); wb_u8(&b, OP_F64_FLOOR); wb_u8(&b, OP_I64_TRUNC_F64_S); em_lset(&b, 2);
        em_lget(&b, 1); em_lget(&b, 2); wb_u8(&b, OP_F64_CONVERT_I64_S); wb_u8(&b, OP_F64_SUB);
        em_f64(&b, 1000000000.0); wb_u8(&b, OP_F64_MUL);
        em_f64(&b, 0.5); wb_u8(&b, OP_F64_ADD);
        wb_u8(&b, OP_I64_TRUNC_F64_S); em_lset(&b, 3);
        em_lget(&b, 3); em_i64(&b, 1000000000LL); wb_u8(&b, OP_I64_GE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 2); em_i64(&b, 1); wb_u8(&b, OP_I64_ADD); em_lset(&b, 2);
            em_lget(&b, 3); em_i64(&b, 1000000000LL); wb_u8(&b, OP_I64_SUB); em_lset(&b, 3);
        wb_u8(&b, OP_END);

        /* Assemble at MEM_FMT_SCRATCH */
        em_i32(&b, MEM_FMT_SCRATCH); em_lset(&b, 5);
        em_lget(&b, 4);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 5); em_i32(&b, '-'); em_memop(&b, OP_I32_STORE8, 0, 0);
            em_lget(&b, 5); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
        wb_u8(&b, OP_END);

        em_lget(&b, 2); em_call(&b, c->rt_i64_to_str); em_ltee(&b, 8);
        em_call(&b, c->rt_str_byte_len); em_lset(&b, 9);
        em_lget(&b, 5); wb_u8(&b, OP_I64_EXTEND_I32_U); em_lget(&b, 8); em_lget(&b, 9);
        em_call(&b, c->rt_memcpy); wb_u8(&b, OP_DROP);
        em_lget(&b, 5); em_lget(&b, 9); wb_u8(&b, OP_I32_WRAP_I64); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);

        /* Trim trailing 0s from 9-digit fraction if > 0 */
        em_lget(&b, 3); em_i64(&b, 0); wb_u8(&b, OP_I64_GT_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 5); em_i32(&b, '.'); em_memop(&b, OP_I32_STORE8, 0, 0);
            em_lget(&b, 5); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
            em_i64(&b, 100000000LL); em_lset(&b, 7);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 3); wb_u8(&b, OP_I64_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 7); wb_u8(&b, OP_I64_EQZ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 5);
                em_lget(&b, 3); em_lget(&b, 7); wb_u8(&b, OP_I64_DIV_S); wb_u8(&b, OP_I32_WRAP_I64);
                em_i32(&b, '0'); wb_u8(&b, OP_I32_ADD);
                em_memop(&b, OP_I32_STORE8, 0, 0);
                em_lget(&b, 5); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
                em_lget(&b, 3); em_lget(&b, 7); wb_u8(&b, OP_I64_REM_S); em_lset(&b, 3);
                em_lget(&b, 7); em_i64(&b, 10); wb_u8(&b, OP_I64_DIV_S); em_lset(&b, 7);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);

        /* Optional exponent suffix if exp != 0 */
        em_lget(&b, 6); em_i32(&b, 0); wb_u8(&b, OP_I32_NE);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 5); em_i32(&b, 'e'); em_memop(&b, OP_I32_STORE8, 0, 0);
            em_lget(&b, 5); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
            em_lget(&b, 6); em_i32(&b, 0); wb_u8(&b, OP_I32_GE_S);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_lget(&b, 5); em_i32(&b, '+'); em_memop(&b, OP_I32_STORE8, 0, 0);
                em_lget(&b, 5); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
            wb_u8(&b, OP_END);
            em_lget(&b, 6); wb_u8(&b, OP_I64_EXTEND_I32_S);
            em_call(&b, c->rt_i64_to_str); em_ltee(&b, 8);
            em_call(&b, c->rt_str_byte_len); em_lset(&b, 9);
            em_lget(&b, 5); wb_u8(&b, OP_I64_EXTEND_I32_U); em_lget(&b, 8); em_lget(&b, 9);
            em_call(&b, c->rt_memcpy); wb_u8(&b, OP_DROP);
            em_lget(&b, 5); em_lget(&b, 9); wb_u8(&b, OP_I32_WRAP_I64); wb_u8(&b, OP_I32_ADD); em_lset(&b, 5);
        wb_u8(&b, OP_END);

        em_lget(&b, 5); em_i32(&b, 0); em_memop(&b, OP_I32_STORE8, 0, 0);
        em_lget(&b, 5); em_i32(&b, MEM_FMT_SCRATCH - 1); wb_u8(&b, OP_I32_SUB); wb_u8(&b, OP_I64_EXTEND_I32_U);
        em_ltee(&b, 9);
        em_call(&b, c->rt_alloc); em_lset(&b, 10);
        em_lget(&b, 10); em_i64(&b, MEM_FMT_SCRATCH); em_lget(&b, 9);
        em_call(&b, c->rt_memcpy);
        finish_def(c, c->rt_f64_to_str, lt, 10, &b);
        wb_free(&b);
    }

    /* 23..26 bool_to_str / print_i64 / print_u64 / print_f64 */
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I64_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_I64); em_i64(&b, c->ro_false);
        wb_u8(&b, OP_ELSE); em_i64(&b, c->ro_true); wb_u8(&b, OP_END);
        finish_def(c, c->rt_bool_to_str, NULL, 0, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); em_call(&b, c->rt_i64_to_str); em_call(&b, c->rt_print_str);
        finish_def(c, c->rt_print_i64, NULL, 0, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); em_call(&b, c->rt_u64_to_str); em_call(&b, c->rt_print_str);
        finish_def(c, c->rt_print_u64, NULL, 0, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); em_call(&b, c->rt_f64_to_str); em_call(&b, c->rt_print_str);
        finish_def(c, c->rt_print_f64, NULL, 0, &b);
        wb_free(&b);
    }

    /* 27. __ak_rt_array_new(cap, elem_kind) -> ptr (AksumArray: [items, len, cap, elem_kind]) */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I64, WASM_TY_I64}; /* 2=arr, 3=items */
        em_lget(&b, 0); em_i64(&b, 4); wb_u8(&b, OP_I64_LE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 4); em_lset(&b, 0); wb_u8(&b, OP_END);
        em_i64(&b, 32); em_call(&b, c->rt_alloc); em_lset(&b, 2);
        em_lget(&b, 0); em_i64(&b, 8); wb_u8(&b, OP_I64_MUL); em_call(&b, c->rt_alloc); em_lset(&b, 3);
        em_lget(&b, 2); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 3); em_memop(&b, OP_I64_STORE, 3, 0);
        em_lget(&b, 2); wb_u8(&b, OP_I32_WRAP_I64); em_i64(&b, 0); em_memop(&b, OP_I64_STORE, 3, 8);
        em_lget(&b, 2); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 0); em_memop(&b, OP_I64_STORE, 3, 16);
        em_lget(&b, 2); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 1); em_memop(&b, OP_I64_STORE, 3, 24);
        em_lget(&b, 2);
        finish_def(c, c->rt_array_new, lt, 2, &b);
        wb_free(&b);
    }

    /* 28. __ak_rt_array_push(arr, val) -> 0 */
    {
        WBuf b = {0};
        uint8_t lt[5] = {WASM_TY_I32, WASM_TY_I64, WASM_TY_I64, WASM_TY_I64, WASM_TY_I64};
        /* 2=a32, 3=len, 4=cap, 5=items, 6=new_items */
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 2);
        wb_u8(&b, OP_I32_EQZ); wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 2); em_memop(&b, OP_I64_LOAD, 3, 8); em_lset(&b, 3);
        em_lget(&b, 2); em_memop(&b, OP_I64_LOAD, 3, 16); em_lset(&b, 4);
        em_lget(&b, 2); em_memop(&b, OP_I64_LOAD, 3, 0); em_lset(&b, 5);
        em_lget(&b, 3); em_lget(&b, 4); wb_u8(&b, OP_I64_GE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 4); em_i64(&b, 0); wb_u8(&b, OP_I64_GT_S);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_I64); em_lget(&b, 4); em_i64(&b, 2); wb_u8(&b, OP_I64_MUL);
            wb_u8(&b, OP_ELSE); em_i64(&b, 4); wb_u8(&b, OP_END);
            em_lset(&b, 4);
            em_lget(&b, 4); em_i64(&b, 8); wb_u8(&b, OP_I64_MUL); em_call(&b, c->rt_alloc); em_lset(&b, 6);
            em_lget(&b, 6); em_lget(&b, 5); em_lget(&b, 3); em_i64(&b, 8); wb_u8(&b, OP_I64_MUL);
            em_call(&b, c->rt_memcpy); wb_u8(&b, OP_DROP);
            em_lget(&b, 5); em_call(&b, c->rt_free); wb_u8(&b, OP_DROP);
            em_lget(&b, 6); em_lset(&b, 5);
            em_lget(&b, 2); em_lget(&b, 5); em_memop(&b, OP_I64_STORE, 3, 0);
            em_lget(&b, 2); em_lget(&b, 4); em_memop(&b, OP_I64_STORE, 3, 16);
        wb_u8(&b, OP_END);
        em_lget(&b, 5); wb_u8(&b, OP_I32_WRAP_I64);
        em_lget(&b, 3); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 8); wb_u8(&b, OP_I32_MUL); wb_u8(&b, OP_I32_ADD);
        em_lget(&b, 1); em_memop(&b, OP_I64_STORE, 3, 0);
        em_lget(&b, 2); em_lget(&b, 3); em_i64(&b, 1); wb_u8(&b, OP_I64_ADD); em_memop(&b, OP_I64_STORE, 3, 8);
        em_i64(&b, 0);
        finish_def(c, c->rt_array_push, lt, 5, &b);
        wb_free(&b);
    }

    /* 29. __ak_rt_array_get(arr, idx, line, col) -> val */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I32, WASM_TY_I64};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 4);
        wb_u8(&b, OP_I32_EQZ);
        em_lget(&b, 1); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_I32_OR);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 4); em_memop(&b, OP_I64_LOAD, 3, 8); em_lset(&b, 5);
        em_lget(&b, 1); em_lget(&b, 5); wb_u8(&b, OP_I64_GE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 4); em_memop(&b, OP_I64_LOAD, 3, 0); wb_u8(&b, OP_I32_WRAP_I64);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 8); wb_u8(&b, OP_I32_MUL); wb_u8(&b, OP_I32_ADD);
        em_memop(&b, OP_I64_LOAD, 3, 0);
        finish_def(c, c->rt_array_get, lt, 2, &b);
        wb_free(&b);
    }

    /* 30. __ak_rt_array_set(arr, idx, val, line, col) -> 0 */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I32, WASM_TY_I64};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 5);
        wb_u8(&b, OP_I32_EQZ);
        em_lget(&b, 1); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_I32_OR);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 5); em_memop(&b, OP_I64_LOAD, 3, 8); em_lset(&b, 6);
        em_lget(&b, 1); em_lget(&b, 6); wb_u8(&b, OP_I64_GE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 5); em_memop(&b, OP_I64_LOAD, 3, 0); wb_u8(&b, OP_I32_WRAP_I64);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 8); wb_u8(&b, OP_I32_MUL); wb_u8(&b, OP_I32_ADD);
        em_lget(&b, 2); em_memop(&b, OP_I64_STORE, 3, 0);
        em_i64(&b, 0);
        finish_def(c, c->rt_array_set, lt, 2, &b);
        wb_free(&b);
    }

    /* 31. __ak_rt_array_len(arr) -> len */
    {
        WBuf b = {0};
        uint8_t lt[1] = {WASM_TY_I32};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 1);
        wb_u8(&b, OP_I32_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_I64); em_i64(&b, 0);
        wb_u8(&b, OP_ELSE); em_lget(&b, 1); em_memop(&b, OP_I64_LOAD, 3, 8); wb_u8(&b, OP_END);
        finish_def(c, c->rt_array_len, lt, 1, &b);
        wb_free(&b);
    }

    /* 32. __ak_rt_print_array(arr) -> 0 */
    {
        WBuf b = {0};
        uint8_t lt[6] = {WASM_TY_I32, WASM_TY_I64, WASM_TY_I64, WASM_TY_I64, WASM_TY_I32, WASM_TY_I64};
        /* 1=a32, 2=len, 3=kind, 4=i, 5=items32, 6=val */
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 1);
        wb_u8(&b, OP_I32_EQZ);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
            em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_lbrack); em_i32(&b, 1); em_call(&b, c->rt_write_cstr);
            em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_rbrack); em_i32(&b, 1); em_call(&b, c->rt_write_cstr);
            em_i64(&b, 0); wb_u8(&b, OP_RETURN);
        wb_u8(&b, OP_END);
        em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_lbrack); em_i32(&b, 1); em_call(&b, c->rt_write_cstr);
        em_lget(&b, 1); em_memop(&b, OP_I64_LOAD, 3, 8); em_lset(&b, 2);
        em_lget(&b, 1); em_memop(&b, OP_I64_LOAD, 3, 24); em_lset(&b, 3);
        em_lget(&b, 1); em_memop(&b, OP_I64_LOAD, 3, 0); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 5);
        em_i64(&b, 0); em_lset(&b, 4);
        wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
            em_lget(&b, 4); em_lget(&b, 2); wb_u8(&b, OP_I64_GE_S); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
            em_lget(&b, 4); em_i64(&b, 0); wb_u8(&b, OP_I64_GT_S);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_comma_sp); em_i32(&b, 2); em_call(&b, c->rt_write_cstr);
            wb_u8(&b, OP_END);
            em_lget(&b, 5); em_lget(&b, 4); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 8); wb_u8(&b, OP_I32_MUL);
            wb_u8(&b, OP_I32_ADD); em_memop(&b, OP_I64_LOAD, 3, 0); em_lset(&b, 6);
            /* dispatch by elem_kind: 1=F64, 2=BOOL, 3=STR, 4=ARRAY, else I64 */
            em_lget(&b, 3); em_i64(&b, 3); wb_u8(&b, OP_I64_EQ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_lget(&b, 6); em_call(&b, c->rt_print_str); wb_u8(&b, OP_DROP);
            wb_u8(&b, OP_ELSE);
                em_lget(&b, 3); em_i64(&b, 2); wb_u8(&b, OP_I64_EQ);
                wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_lget(&b, 6); em_call(&b, c->rt_print_bool); wb_u8(&b, OP_DROP);
                wb_u8(&b, OP_ELSE);
                    em_lget(&b, 3); em_i64(&b, 1); wb_u8(&b, OP_I64_EQ);
                    wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_lget(&b, 6); em_call(&b, c->rt_print_f64); wb_u8(&b, OP_DROP);
                    wb_u8(&b, OP_ELSE);
                        em_lget(&b, 3); em_i64(&b, 4); wb_u8(&b, OP_I64_EQ);
                        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_lget(&b, 6); em_call(&b, c->rt_print_array); wb_u8(&b, OP_DROP);
                        wb_u8(&b, OP_ELSE); em_lget(&b, 6); em_call(&b, c->rt_print_i64); wb_u8(&b, OP_DROP);
                        wb_u8(&b, OP_END);
                    wb_u8(&b, OP_END);
                wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
            em_lget(&b, 4); em_i64(&b, 1); wb_u8(&b, OP_I64_ADD); em_lset(&b, 4);
            wb_u8(&b, OP_BR); wb_uleb(&b, 0);
        wb_u8(&b, OP_END);
        wb_u8(&b, OP_END);
        em_i32(&b, 1); em_i32(&b, (int32_t)c->ro_rbrack); em_i32(&b, 1); em_call(&b, c->rt_write_cstr);
        em_i64(&b, 0);
        finish_def(c, c->rt_print_array, lt, 6, &b);
        wb_free(&b);
    }

    /* 33. __ak_rt_struct_new(field_count) -> ptr ([fields_ptr, field_count]) */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I64, WASM_TY_I64};
        em_lget(&b, 0); em_i64(&b, 1); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); em_i64(&b, 1); em_lset(&b, 0); wb_u8(&b, OP_END);
        em_i64(&b, 16); em_call(&b, c->rt_alloc); em_lset(&b, 1);
        em_lget(&b, 0); em_i64(&b, 8); wb_u8(&b, OP_I64_MUL); em_call(&b, c->rt_alloc); em_lset(&b, 2);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 2); em_memop(&b, OP_I64_STORE, 3, 0);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 0); em_memop(&b, OP_I64_STORE, 3, 8);
        em_lget(&b, 1);
        finish_def(c, c->rt_struct_new, lt, 2, &b);
        wb_free(&b);
    }

    /* 34. __ak_rt_struct_get(st, idx) -> val */
    {
        WBuf b = {0};
        uint8_t lt[1] = {WASM_TY_I32};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 2);
        wb_u8(&b, OP_I32_EQZ);
        em_lget(&b, 1); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_I32_OR);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 1); em_lget(&b, 2); em_memop(&b, OP_I64_LOAD, 3, 8); wb_u8(&b, OP_I64_GE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 2); em_memop(&b, OP_I64_LOAD, 3, 0); wb_u8(&b, OP_I32_WRAP_I64);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 8); wb_u8(&b, OP_I32_MUL); wb_u8(&b, OP_I32_ADD);
        em_memop(&b, OP_I64_LOAD, 3, 0);
        finish_def(c, c->rt_struct_get, lt, 1, &b);
        wb_free(&b);
    }

    /* 35. __ak_rt_struct_set(st, idx, val) -> 0 */
    {
        WBuf b = {0};
        uint8_t lt[1] = {WASM_TY_I32};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_ltee(&b, 3);
        wb_u8(&b, OP_I32_EQZ);
        em_lget(&b, 1); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_I32_OR);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 1); em_lget(&b, 3); em_memop(&b, OP_I64_LOAD, 3, 8); wb_u8(&b, OP_I64_GE_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID); wb_u8(&b, OP_UNREACHABLE); wb_u8(&b, OP_END);
        em_lget(&b, 3); em_memop(&b, OP_I64_LOAD, 3, 0); wb_u8(&b, OP_I32_WRAP_I64);
        em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 8); wb_u8(&b, OP_I32_MUL); wb_u8(&b, OP_I32_ADD);
        em_lget(&b, 2); em_memop(&b, OP_I64_STORE, 3, 0);
        em_i64(&b, 0);
        finish_def(c, c->rt_struct_set, lt, 1, &b);
        wb_free(&b);
    }

    /* 36..41 abs, min, max, sqrt, f_to_i, i_to_f */
    {
        WBuf b = {0};
        em_lget(&b, 0); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_I64); em_i64(&b, 0); em_lget(&b, 0); wb_u8(&b, OP_I64_SUB);
        wb_u8(&b, OP_ELSE); em_lget(&b, 0); wb_u8(&b, OP_END);
        finish_def(c, c->rt_abs, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); em_lget(&b, 1); em_lget(&b, 0); em_lget(&b, 1); wb_u8(&b, OP_I64_LT_S);
        wb_u8(&b, OP_SELECT);
        finish_def(c, c->rt_min, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); em_lget(&b, 1); em_lget(&b, 0); em_lget(&b, 1); wb_u8(&b, OP_I64_GT_S);
        wb_u8(&b, OP_SELECT);
        finish_def(c, c->rt_max, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_F64_REINTERPRET_I64); wb_u8(&b, OP_F64_SQRT);
        wb_u8(&b, OP_I64_REINTERPRET_F64);
        finish_def(c, c->rt_sqrt, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_F64_REINTERPRET_I64); wb_u8(&b, OP_I64_TRUNC_F64_S);
        finish_def(c, c->rt_f_to_i, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_F64_CONVERT_I64_S); wb_u8(&b, OP_I64_REINTERPRET_F64);
        finish_def(c, c->rt_i_to_f, NULL, 0, &b); wb_free(&b);
    }

    /* 42..46 mem_read8, mem_write8, mem_read64, mem_write64, identity */
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64);
        wb_u8(&b, OP_I32_ADD); em_memop(&b, OP_I64_LOAD8_U, 0, 0);
        finish_def(c, c->rt_mem_read8, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64);
        wb_u8(&b, OP_I32_ADD); em_lget(&b, 2); em_memop(&b, OP_I64_STORE8, 0, 0);
        em_i64(&b, 0);
        finish_def(c, c->rt_mem_write8, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64);
        wb_u8(&b, OP_I32_ADD); em_memop(&b, OP_I64_LOAD, 3, 0);
        finish_def(c, c->rt_mem_read64, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_lget(&b, 1); wb_u8(&b, OP_I32_WRAP_I64);
        wb_u8(&b, OP_I32_ADD); em_lget(&b, 2); em_memop(&b, OP_I64_STORE, 3, 0);
        em_i64(&b, 0);
        finish_def(c, c->rt_mem_write64, NULL, 0, &b); wb_free(&b);
    }
    {
        WBuf b = {0};
        em_lget(&b, 0);
        finish_def(c, c->rt_identity, NULL, 0, &b); wb_free(&b);
    }

    /* 47..48 argc() and argv(idx) */
    {
        WBuf b = {0};
        uint8_t lt[2] = {WASM_TY_I32, WASM_TY_I32}; /* 0=ptrs, 1=buf */
        if (c->opts.mode == WASM_TARGET_WASI) {
            em_gget(&b, GLB_ARGS_INITED); wb_u8(&b, OP_I32_EQZ);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                em_i32(&b, 1); em_gset(&b, GLB_ARGS_INITED);
                em_i32(&b, MEM_ARGC); em_i32(&b, MEM_ARGV_BUFSZ);
                em_call(&b, c->imp_args_sizes_get); wb_u8(&b, OP_DROP);
                em_i32(&b, MEM_ARGC); em_memop(&b, OP_I32_LOAD, 2, 0);
                em_i32(&b, 0); wb_u8(&b, OP_I32_GT_S);
                wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                    em_i32(&b, MEM_ARGC); em_memop(&b, OP_I32_LOAD, 2, 0);
                    em_i32(&b, 4); wb_u8(&b, OP_I32_MUL); wb_u8(&b, OP_I64_EXTEND_I32_U);
                    em_call(&b, c->rt_alloc); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 0);
                    em_i32(&b, MEM_ARGV_BUFSZ); em_memop(&b, OP_I32_LOAD, 2, 0);
                    wb_u8(&b, OP_I64_EXTEND_I32_U);
                    em_call(&b, c->rt_alloc); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 1);
                    em_i32(&b, MEM_ARGV_PTRS); em_lget(&b, 0); em_memop(&b, OP_I32_STORE, 2, 0);
                    em_lget(&b, 0); em_lget(&b, 1);
                    em_call(&b, c->imp_args_get); wb_u8(&b, OP_DROP);
                wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
            em_i32(&b, MEM_ARGC); em_memop(&b, OP_I64_LOAD32_S, 2, 0);
        } else {
            em_i64(&b, 0);
        }
        finish_def(c, c->rt_argc, lt, 2, &b);
        wb_free(&b);
    }
    {
        WBuf b = {0};
        if (c->opts.mode == WASM_TARGET_WASI) {
            em_call(&b, c->rt_argc); wb_u8(&b, OP_DROP);
            em_lget(&b, 0); em_i64(&b, 0); wb_u8(&b, OP_I64_LT_S);
            em_lget(&b, 0); em_i32(&b, MEM_ARGC); em_memop(&b, OP_I64_LOAD32_S, 2, 0); wb_u8(&b, OP_I64_GE_S);
            wb_u8(&b, OP_I32_OR);
            wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_I64);
                em_i64(&b, c->ro_empty);
            wb_u8(&b, OP_ELSE);
                em_i32(&b, MEM_ARGV_PTRS); em_memop(&b, OP_I32_LOAD, 2, 0);
                em_lget(&b, 0); wb_u8(&b, OP_I32_WRAP_I64); em_i32(&b, 4); wb_u8(&b, OP_I32_MUL);
                wb_u8(&b, OP_I32_ADD); em_memop(&b, OP_I64_LOAD32_U, 2, 0);
            wb_u8(&b, OP_END);
        } else {
            em_i64(&b, c->ro_empty);
        }
        finish_def(c, c->rt_argv, NULL, 0, &b);
        wb_free(&b);
    }

    /* 49. __ak_rt_read_line() -> cstr */
    {
        WBuf b = {0};
        if (c->opts.mode == WASM_TARGET_WASI) {
            uint8_t lt[5] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I64};
            /* 0=buf32, 1=cap, 2=len, 3=ch, 4=newbuf */
            em_i32(&b, 128); em_lset(&b, 1);
            em_i64(&b, 128); em_call(&b, c->rt_alloc); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 0);
            em_i32(&b, 0); em_lset(&b, 2);
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
            wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
                em_i32(&b, MEM_IOV_PTR); em_i32(&b, MEM_READ_BYTE); em_memop(&b, OP_I32_STORE, 2, 0);
                em_i32(&b, MEM_IOV_LEN); em_i32(&b, 1); em_memop(&b, OP_I32_STORE, 2, 0);
                em_i32(&b, 0); em_i32(&b, MEM_IOV_PTR); em_i32(&b, 1); em_i32(&b, MEM_NWRITTEN);
                em_call(&b, c->imp_fd_read); em_i32(&b, 0); wb_u8(&b, OP_I32_NE);
                /* break if err != 0 || nread == 0 */
                em_i32(&b, MEM_NWRITTEN); em_memop(&b, OP_I32_LOAD, 2, 0); wb_u8(&b, OP_I32_EQZ);
                wb_u8(&b, OP_I32_OR); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_i32(&b, MEM_READ_BYTE); em_memop(&b, OP_I32_LOAD8_U, 0, 0); em_ltee(&b, 3);
                em_i32(&b, '\n'); wb_u8(&b, OP_I32_EQ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 1);
                em_lget(&b, 3); em_i32(&b, '\r'); wb_u8(&b, OP_I32_EQ); wb_u8(&b, OP_BR_IF); wb_uleb(&b, 0);
                em_lget(&b, 2); em_i32(&b, 2); wb_u8(&b, OP_I32_ADD); em_lget(&b, 1); wb_u8(&b, OP_I32_GE_S);
                wb_u8(&b, OP_IF); wb_u8(&b, WASM_TY_VOID);
                    em_lget(&b, 1); em_i32(&b, 2); wb_u8(&b, OP_I32_MUL); em_lset(&b, 1);
                    em_lget(&b, 1); wb_u8(&b, OP_I64_EXTEND_I32_U); em_call(&b, c->rt_alloc); em_lset(&b, 4);
                    em_lget(&b, 4); em_lget(&b, 0); wb_u8(&b, OP_I64_EXTEND_I32_U);
                    em_lget(&b, 2); wb_u8(&b, OP_I64_EXTEND_I32_U);
                    em_call(&b, c->rt_memcpy); wb_u8(&b, OP_DROP);
                    em_lget(&b, 4); wb_u8(&b, OP_I32_WRAP_I64); em_lset(&b, 0);
                wb_u8(&b, OP_END);
                em_lget(&b, 0); em_lget(&b, 2); wb_u8(&b, OP_I32_ADD);
                em_lget(&b, 3); em_memop(&b, OP_I32_STORE8, 0, 0);
                em_lget(&b, 2); em_i32(&b, 1); wb_u8(&b, OP_I32_ADD); em_lset(&b, 2);
                wb_u8(&b, OP_BR); wb_uleb(&b, 0);
            wb_u8(&b, OP_END);
            wb_u8(&b, OP_END);
            em_lget(&b, 0); wb_u8(&b, OP_I64_EXTEND_I32_U);
            finish_def(c, c->rt_read_line, lt, 5, &b);
        } else {
            em_i64(&b, c->ro_empty);
            finish_def(c, c->rt_read_line, NULL, 0, &b);
        }
        wb_free(&b);
    }
}

/* ==================== User IR Function Lowering ==================== */

typedef struct {
    const IRFunction *fn;
    bool has_addr_of;
    uint32_t var_base;
    uint32_t temp_base;
    uint32_t loc_pc;     /* i32 */
    uint32_t loc_fp;     /* i32 */
    uint32_t loc_old_sp; /* i32 */
    uint32_t loc_s0;     /* i64 */
    uint32_t loc_s1;     /* i64 */
    uint32_t loc_s2;     /* i64 */
    uint32_t loc_f0;     /* f64 */
    uint32_t loc_f1;     /* f64 */
} FnFrame;

static int op_slot_index(const FnFrame *fr, const IROperand *op) {
    if (op->kind == OP_VAR) {
        int s = op->as.var.slot_id;
        return (s >= 0 && s < fr->fn->local_count) ? s : 0;
    }
    if (op->kind == OP_TEMP) {
        int t = op->as.temp_id;
        return fr->fn->local_count + ((t >= 0 && t < fr->fn->temp_count) ? t : 0);
    }
    return 0;
}

static void emit_load_op(WBuf *b, const WasmCtx *c, const FnFrame *fr, const IROperand *op) {
    switch (op->kind) {
        case OP_NONE:
            em_i64(b, 0);
            break;
        case OP_IMM_I64:
            em_i64(b, op->as.imm_i64);
            break;
        case OP_IMM_F64:
            if (op->type == IR_TY_F32) {
                float fv = (float)op->as.imm_f64;
                uint32_t fb = 0;
                memcpy(&fb, &fv, 4);
                em_i64(b, (int64_t)(uint64_t)fb);
            } else {
                int64_t db = 0;
                memcpy(&db, &op->as.imm_f64, 8);
                em_i64(b, db);
            }
            break;
        case OP_IMM_STR: {
            uint32_t addr = (op->as.str_id < c->mod->string_count)
                                ? c->mod_str_addrs[op->as.str_id]
                                : c->ro_empty;
            em_i64(b, (int64_t)addr);
            break;
        }
        case OP_VAR:
        case OP_TEMP: {
            int slot = op_slot_index(fr, op);
            if (fr->has_addr_of) {
                em_lget(b, fr->loc_fp);
                em_memop(b, OP_I64_LOAD, 3, (uint32_t)(slot * 8));
            } else {
                em_lget(b, (op->kind == OP_VAR ? fr->var_base + (uint32_t)op->as.var.slot_id
                                               : fr->temp_base + (uint32_t)op->as.temp_id));
            }
            break;
        }
    }
}

/* Expects value (i64) already on stack; stores it to dest */
static void emit_store_op(WBuf *b, const FnFrame *fr, const IROperand *dest) {
    if (dest->kind != OP_VAR && dest->kind != OP_TEMP) {
        wb_u8(b, OP_DROP);
        return;
    }
    if (fr->has_addr_of) {
        em_lset(b, fr->loc_s2);
        em_lget(b, fr->loc_fp);
        em_lget(b, fr->loc_s2);
        em_memop(b, OP_I64_STORE, 3, (uint32_t)(op_slot_index(fr, dest) * 8));
    } else if (dest->kind == OP_VAR) {
        int sid = dest->as.var.slot_id;
        if (sid >= 0 && sid < fr->fn->local_count) em_lset(b, fr->var_base + (uint32_t)sid);
        else wb_u8(b, OP_DROP);
    } else {
        int tid = dest->as.temp_id;
        if (tid >= 0 && tid < fr->fn->temp_count) em_lset(b, fr->temp_base + (uint32_t)tid);
        else wb_u8(b, OP_DROP);
    }
}

static bool ir_is_unsigned_int_ty(IRType t) {
    return t == IR_TY_U8 || t == IR_TY_U16 || t == IR_TY_U32 || t == IR_TY_U64 || t == IR_TY_BOOL;
}

/* Sign/zero-extend or mask an i64 on the stack to match IRType width */
static void emit_normalize_int_width(WBuf *b, IRType t) {
    switch (t) {
        case IR_TY_I8:
            em_i64(b, 56); wb_u8(b, OP_I64_SHL);
            em_i64(b, 56); wb_u8(b, OP_I64_SHR_S);
            break;
        case IR_TY_U8:
            em_i64(b, 0xFFLL); wb_u8(b, OP_I64_AND);
            break;
        case IR_TY_I16:
            em_i64(b, 48); wb_u8(b, OP_I64_SHL);
            em_i64(b, 48); wb_u8(b, OP_I64_SHR_S);
            break;
        case IR_TY_U16:
            em_i64(b, 0xFFFFLL); wb_u8(b, OP_I64_AND);
            break;
        case IR_TY_I32:
            em_i64(b, 32); wb_u8(b, OP_I64_SHL);
            em_i64(b, 32); wb_u8(b, OP_I64_SHR_S);
            break;
        case IR_TY_U32:
            em_i64(b, 0xFFFFFFFFLL); wb_u8(b, OP_I64_AND);
            break;
        case IR_TY_BOOL:
            em_i64(b, 0); wb_u8(b, OP_I64_NE); wb_u8(b, OP_I64_EXTEND_I32_U);
            break;
        default:
            break;
    }
}

static void emit_cast_inst(WBuf *b, IRType st, IRType dt) {
    if (st == dt) return;
    if (dt == IR_TY_BOOL) {
        if (st == IR_TY_F32) {
            wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32);
            wb_u8(b, OP_F32_CONST); wb_u8(b, 0); wb_u8(b, 0); wb_u8(b, 0); wb_u8(b, 0);
            wb_u8(b, OP_F32_NE); wb_u8(b, OP_I64_EXTEND_I32_U);
        } else if (st == IR_TY_F64) {
            wb_u8(b, OP_F64_REINTERPRET_I64); em_f64(b, 0.0);
            wb_u8(b, OP_F64_NE); wb_u8(b, OP_I64_EXTEND_I32_U);
        } else {
            em_i64(b, 0); wb_u8(b, OP_I64_NE); wb_u8(b, OP_I64_EXTEND_I32_U);
        }
        return;
    }
    if (dt == IR_TY_F32) {
        if (st == IR_TY_F64) {
            wb_u8(b, OP_F64_REINTERPRET_I64); wb_u8(b, OP_F32_DEMOTE_F64);
        } else if (ir_is_unsigned_int_ty(st)) {
            wb_u8(b, OP_F32_CONVERT_I64_U);
        } else {
            wb_u8(b, OP_F32_CONVERT_I64_S);
        }
        wb_u8(b, OP_I32_REINTERPRET_F32); wb_u8(b, OP_I64_EXTEND_I32_U);
        return;
    }
    if (dt == IR_TY_F64) {
        if (st == IR_TY_F32) {
            wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32); wb_u8(b, OP_F64_PROMOTE_F32);
        } else if (ir_is_unsigned_int_ty(st)) {
            wb_u8(b, OP_F64_CONVERT_I64_U);
        } else {
            wb_u8(b, OP_F64_CONVERT_I64_S);
        }
        wb_u8(b, OP_I64_REINTERPRET_F64);
        return;
    }
    /* Integer destination */
    if (st == IR_TY_F32) {
        wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32);
        wb_u8(b, dt == IR_TY_U64 ? OP_I64_TRUNC_F32_U : OP_I64_TRUNC_F32_S);
    } else if (st == IR_TY_F64) {
        wb_u8(b, OP_F64_REINTERPRET_I64);
        wb_u8(b, dt == IR_TY_U64 ? OP_I64_TRUNC_F64_U : OP_I64_TRUNC_F64_S);
    }
    emit_normalize_int_width(b, dt);
}

static void emit_rt_call_for_name(WBuf *b, WasmCtx *c, const char *name) {
    if (strcmp(name, "aksum_rt_alloc") == 0) em_call(b, c->rt_alloc);
    else if (strcmp(name, "aksum_rt_free") == 0) em_call(b, c->rt_free);
    else if (strcmp(name, "aksum_rt_memcpy") == 0) em_call(b, c->rt_memcpy);
    else if (strcmp(name, "aksum_rt_mem_live_bytes") == 0) em_call(b, c->rt_mem_live_bytes);
    else if (strcmp(name, "aksum_rt_mem_peak_bytes") == 0) em_call(b, c->rt_mem_peak_bytes);
    else if (strcmp(name, "aksum_rt_mem_alloc_count") == 0) em_call(b, c->rt_mem_alloc_count);
    else if (strcmp(name, "aksum_rt_mem_free_count") == 0) em_call(b, c->rt_mem_free_count);
    else if (strcmp(name, "aksum_rt_div_check") == 0) em_call(b, c->rt_div_check);
    else if (strcmp(name, "aksum_rt_str_len") == 0) em_call(b, c->rt_str_len);
    else if (strcmp(name, "aksum_rt_str_byte_len") == 0) em_call(b, c->rt_str_byte_len);
    else if (strcmp(name, "aksum_rt_str_char_at") == 0) em_call(b, c->rt_str_char_at);
    else if (strcmp(name, "aksum_rt_str_eq") == 0) em_call(b, c->rt_str_eq);
    else if (strcmp(name, "aksum_rt_str_concat") == 0) em_call(b, c->rt_str_concat);
    else if (strcmp(name, "aksum_rt_str_ptr") == 0) em_call(b, c->rt_identity);
    else if (strcmp(name, "aksum_rt_ptr_to_str") == 0) em_call(b, c->rt_identity);
    else if (strcmp(name, "aksum_rt_array_new") == 0) em_call(b, c->rt_array_new);
    else if (strcmp(name, "aksum_rt_array_push") == 0) em_call(b, c->rt_array_push);
    else if (strcmp(name, "aksum_rt_array_get") == 0) em_call(b, c->rt_array_get);
    else if (strcmp(name, "aksum_rt_array_set") == 0) em_call(b, c->rt_array_set);
    else if (strcmp(name, "aksum_rt_array_len") == 0) em_call(b, c->rt_array_len);
    else if (strcmp(name, "aksum_rt_struct_new") == 0) em_call(b, c->rt_struct_new);
    else if (strcmp(name, "aksum_rt_struct_get") == 0) em_call(b, c->rt_struct_get);
    else if (strcmp(name, "aksum_rt_struct_set") == 0) em_call(b, c->rt_struct_set);
    else if (strcmp(name, "aksum_rt_abs") == 0) em_call(b, c->rt_abs);
    else if (strcmp(name, "aksum_rt_min") == 0) em_call(b, c->rt_min);
    else if (strcmp(name, "aksum_rt_max") == 0) em_call(b, c->rt_max);
    else if (strcmp(name, "aksum_rt_sqrt") == 0) em_call(b, c->rt_sqrt);
    else if (strcmp(name, "aksum_rt_f_to_i") == 0) em_call(b, c->rt_f_to_i);
    else if (strcmp(name, "aksum_rt_i_to_f") == 0) em_call(b, c->rt_i_to_f);
    else if (strcmp(name, "aksum_rt_i64_to_str") == 0) em_call(b, c->rt_i64_to_str);
    else if (strcmp(name, "aksum_rt_u64_to_str") == 0) em_call(b, c->rt_u64_to_str);
    else if (strcmp(name, "aksum_rt_f64_to_str") == 0 || strcmp(name, "aksum_rt_f_to_str") == 0) em_call(b, c->rt_f64_to_str);
    else if (strcmp(name, "aksum_rt_bool_to_str") == 0) em_call(b, c->rt_bool_to_str);
    else if (strcmp(name, "aksum_rt_to_geez_num") == 0) em_call(b, c->rt_i64_to_str);
    else if (strcmp(name, "aksum_rt_mem_read8") == 0) em_call(b, c->rt_mem_read8);
    else if (strcmp(name, "aksum_rt_mem_write8") == 0) em_call(b, c->rt_mem_write8);
    else if (strcmp(name, "aksum_rt_mem_read64") == 0) em_call(b, c->rt_mem_read64);
    else if (strcmp(name, "aksum_rt_mem_write64") == 0) em_call(b, c->rt_mem_write64);
    else if (strcmp(name, "aksum_rt_argc") == 0) em_call(b, c->rt_argc);
    else if (strcmp(name, "aksum_rt_argv") == 0) em_call(b, c->rt_argv);
    else if (strcmp(name, "aksum_rt_read_line") == 0) em_call(b, c->rt_read_line);
    else if (strcmp(name, "aksum_rt_print_i64") == 0) em_call(b, c->rt_print_i64);
    else if (strcmp(name, "aksum_rt_print_u64") == 0) em_call(b, c->rt_print_u64);
    else if (strcmp(name, "aksum_rt_print_f64") == 0) em_call(b, c->rt_print_f64);
    else if (strcmp(name, "aksum_rt_print_str") == 0) em_call(b, c->rt_print_str);
    else if (strcmp(name, "aksum_rt_print_bool") == 0) em_call(b, c->rt_print_bool);
    else if (strcmp(name, "aksum_rt_print_char") == 0) em_call(b, c->rt_print_char);
    else if (strcmp(name, "aksum_rt_print_array") == 0) em_call(b, c->rt_print_array);
    else if (strcmp(name, "aksum_rt_print_space") == 0) em_call(b, c->rt_print_space);
    else if (strcmp(name, "aksum_rt_print_nl") == 0) em_call(b, c->rt_print_nl);
    else {
        /* Unsupported OS-only runtime helper (e.g. file_read/thread_spawn in wasm): drop args pushed & yield 0 */
        em_i64(b, 0);
    }
}

static int rt_helper_expected_argc(const char *name) {
    if (strcmp(name, "aksum_rt_mem_live_bytes") == 0 ||
        strcmp(name, "aksum_rt_mem_peak_bytes") == 0 ||
        strcmp(name, "aksum_rt_mem_alloc_count") == 0 ||
        strcmp(name, "aksum_rt_mem_free_count") == 0 ||
        strcmp(name, "aksum_rt_argc") == 0 ||
        strcmp(name, "aksum_rt_read_line") == 0 ||
        strcmp(name, "aksum_rt_print_space") == 0 ||
        strcmp(name, "aksum_rt_print_nl") == 0) return 0;
    if (strcmp(name, "aksum_rt_memcpy") == 0 ||
        strcmp(name, "aksum_rt_div_check") == 0 ||
        strcmp(name, "aksum_rt_struct_set") == 0 ||
        strcmp(name, "aksum_rt_mem_write8") == 0 ||
        strcmp(name, "aksum_rt_mem_write64") == 0) return 3;
    if (strcmp(name, "aksum_rt_array_get") == 0) return 4;
    if (strcmp(name, "aksum_rt_array_set") == 0) return 5;
    if (strcmp(name, "aksum_rt_str_char_at") == 0 ||
        strcmp(name, "aksum_rt_str_eq") == 0 ||
        strcmp(name, "aksum_rt_str_concat") == 0 ||
        strcmp(name, "aksum_rt_array_new") == 0 ||
        strcmp(name, "aksum_rt_array_push") == 0 ||
        strcmp(name, "aksum_rt_struct_get") == 0 ||
        strcmp(name, "aksum_rt_min") == 0 ||
        strcmp(name, "aksum_rt_max") == 0 ||
        strcmp(name, "aksum_rt_mem_read8") == 0 ||
        strcmp(name, "aksum_rt_mem_read64") == 0) return 2;
    return 1;
}

static bool emit_basic_block(WBuf *b, WasmCtx *c, const FnFrame *fr, size_t bi,
                             IROperand **pending_args, int *pending_cnt, int *pending_cap,
                             DiagList *diags) {
    const IRFunction *fn = fr->fn;
    const IRBasicBlock *bb = &fn->blocks[bi];
    size_t N = fn->block_count;
    uint32_t dispatch_depth = (N > 1) ? (uint32_t)((N - 1) - bi) : 0;

    for (size_t k = 0; k < bb->inst_count; k++) {
        const IRInst *ins = &bb->insts[k];
        switch (ins->opcode) {
            case IR_PHI:
                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, ins->line, ins->column,
                         "Unexpected unresolved IR_PHI in WebAssembly backend");
                return false;

            case IR_MOV:
                emit_load_op(b, c, fr, &ins->src1);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_ADD: case IR_SUB: case IR_MUL:
            case IR_DIV: case IR_MOD: case IR_UDIV: case IR_UMOD:
            case IR_BIT_AND: case IR_BIT_OR: case IR_BIT_XOR:
            case IR_SHL: case IR_SHR: case IR_USHR: {
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                uint8_t wop = OP_I64_ADD;
                switch (ins->opcode) {
                    case IR_ADD: wop = OP_I64_ADD; break;
                    case IR_SUB: wop = OP_I64_SUB; break;
                    case IR_MUL: wop = OP_I64_MUL; break;
                    case IR_DIV: wop = OP_I64_DIV_S; break;
                    case IR_MOD: wop = OP_I64_REM_S; break;
                    case IR_UDIV: wop = OP_I64_DIV_U; break;
                    case IR_UMOD: wop = OP_I64_REM_U; break;
                    case IR_BIT_AND: wop = OP_I64_AND; break;
                    case IR_BIT_OR: wop = OP_I64_OR; break;
                    case IR_BIT_XOR: wop = OP_I64_XOR; break;
                    case IR_SHL: wop = OP_I64_SHL; break;
                    case IR_SHR: wop = OP_I64_SHR_S; break;
                    case IR_USHR: wop = OP_I64_SHR_U; break;
                    default: break;
                }
                wb_u8(b, wop);
                emit_normalize_int_width(b, ins->dest.type);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: {
                bool is32 = (ins->src1.type == IR_TY_F32 || ins->dest.type == IR_TY_F32);
                emit_load_op(b, c, fr, &ins->src1);
                if (is32) { wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32); }
                else wb_u8(b, OP_F64_REINTERPRET_I64);
                emit_load_op(b, c, fr, &ins->src2);
                if (is32) { wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32); }
                else wb_u8(b, OP_F64_REINTERPRET_I64);
                if (is32) {
                    wb_u8(b, ins->opcode == IR_FADD ? OP_F32_ADD :
                             ins->opcode == IR_FSUB ? OP_F32_SUB :
                             ins->opcode == IR_FMUL ? OP_F32_MUL : OP_F32_DIV);
                    wb_u8(b, OP_I32_REINTERPRET_F32);
                    wb_u8(b, OP_I64_EXTEND_I32_U);
                } else {
                    wb_u8(b, ins->opcode == IR_FADD ? OP_F64_ADD :
                             ins->opcode == IR_FSUB ? OP_F64_SUB :
                             ins->opcode == IR_FMUL ? OP_F64_MUL : OP_F64_DIV);
                    wb_u8(b, OP_I64_REINTERPRET_F64);
                }
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_EQ: case IR_NEQ: case IR_LT: case IR_LTE: case IR_GT: case IR_GTE:
            case IR_ULT: case IR_ULTE: case IR_UGT: case IR_UGTE: {
                if ((ins->opcode == IR_EQ || ins->opcode == IR_NEQ) &&
                    (ins->src1.type == IR_TY_STR || ins->src2.type == IR_TY_STR)) {
                    emit_load_op(b, c, fr, &ins->src1);
                    emit_load_op(b, c, fr, &ins->src2);
                    em_call(b, c->rt_str_eq);
                    if (ins->opcode == IR_NEQ) {
                        em_i64(b, 1);
                        wb_u8(b, OP_I64_XOR);
                    }
                    emit_store_op(b, fr, &ins->dest);
                    break;
                }
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                uint8_t cmp = OP_I64_EQ;
                switch (ins->opcode) {
                    case IR_EQ: cmp = OP_I64_EQ; break;
                    case IR_NEQ: cmp = OP_I64_NE; break;
                    case IR_LT: cmp = OP_I64_LT_S; break;
                    case IR_LTE: cmp = OP_I64_LE_S; break;
                    case IR_GT: cmp = OP_I64_GT_S; break;
                    case IR_GTE: cmp = OP_I64_GE_S; break;
                    case IR_ULT: cmp = OP_I64_LT_U; break;
                    case IR_ULTE: cmp = OP_I64_LE_U; break;
                    case IR_UGT: cmp = OP_I64_GT_U; break;
                    case IR_UGTE: cmp = OP_I64_GE_U; break;
                    default: break;
                }
                wb_u8(b, cmp);
                wb_u8(b, OP_I64_EXTEND_I32_U);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_FEQ: case IR_FNEQ: case IR_FLT: case IR_FLTE: case IR_FGT: case IR_FGTE: {
                bool is32 = (ins->src1.type == IR_TY_F32 && ins->src2.type == IR_TY_F32);
                emit_load_op(b, c, fr, &ins->src1);
                if (is32) { wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32); }
                else wb_u8(b, OP_F64_REINTERPRET_I64);
                emit_load_op(b, c, fr, &ins->src2);
                if (is32) { wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32); }
                else wb_u8(b, OP_F64_REINTERPRET_I64);
                uint8_t cmp = is32
                    ? (ins->opcode == IR_FEQ ? OP_F32_EQ :
                       ins->opcode == IR_FNEQ ? OP_F32_NE :
                       ins->opcode == IR_FLT ? OP_F32_LT :
                       ins->opcode == IR_FLTE ? OP_F32_LE :
                       ins->opcode == IR_FGT ? OP_F32_GT : OP_F32_GE)
                    : (ins->opcode == IR_FEQ ? OP_F64_EQ :
                       ins->opcode == IR_FNEQ ? OP_F64_NE :
                       ins->opcode == IR_FLT ? OP_F64_LT :
                       ins->opcode == IR_FLTE ? OP_F64_LE :
                       ins->opcode == IR_FGT ? OP_F64_GT : OP_F64_GE);
                wb_u8(b, cmp);
                wb_u8(b, OP_I64_EXTEND_I32_U);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_NEG:
                em_i64(b, 0);
                emit_load_op(b, c, fr, &ins->src1);
                wb_u8(b, OP_I64_SUB);
                emit_normalize_int_width(b, ins->dest.type);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_FNEG: {
                bool is32 = (ins->src1.type == IR_TY_F32 || ins->dest.type == IR_TY_F32);
                emit_load_op(b, c, fr, &ins->src1);
                if (is32) {
                    wb_u8(b, OP_I32_WRAP_I64); wb_u8(b, OP_F32_REINTERPRET_I32);
                    wb_u8(b, OP_F32_NEG);
                    wb_u8(b, OP_I32_REINTERPRET_F32); wb_u8(b, OP_I64_EXTEND_I32_U);
                } else {
                    wb_u8(b, OP_F64_REINTERPRET_I64);
                    wb_u8(b, OP_F64_NEG);
                    wb_u8(b, OP_I64_REINTERPRET_F64);
                }
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_NOT:
                emit_load_op(b, c, fr, &ins->src1);
                wb_u8(b, OP_I64_EQZ);
                wb_u8(b, OP_I64_EXTEND_I32_U);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_BIT_NOT:
                emit_load_op(b, c, fr, &ins->src1);
                em_i64(b, -1);
                wb_u8(b, OP_I64_XOR);
                emit_normalize_int_width(b, ins->dest.type);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_CAST:
                emit_load_op(b, c, fr, &ins->src1);
                emit_cast_inst(b, ins->src1.type, ins->dest.type);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_STR_CONCAT:
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_call(b, c->rt_str_concat);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_ARRAY_NEW:
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_call(b, c->rt_array_new);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_ARRAY_PUSH:
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_call(b, c->rt_array_push);
                wb_u8(b, OP_DROP);
                break;

            case IR_ARRAY_GET:
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_i64(b, (int64_t)ins->line);
                em_i64(b, (int64_t)ins->column);
                em_call(b, c->rt_array_get);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_ARRAY_SET:
                emit_load_op(b, c, fr, &ins->dest);
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_i64(b, (int64_t)ins->line);
                em_i64(b, (int64_t)ins->column);
                em_call(b, c->rt_array_set);
                wb_u8(b, OP_DROP);
                break;

            case IR_STRUCT_NEW:
                emit_load_op(b, c, fr, &ins->src1);
                em_call(b, c->rt_struct_new);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_STRUCT_GET:
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_call(b, c->rt_struct_get);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_STRUCT_SET:
                emit_load_op(b, c, fr, &ins->dest);
                emit_load_op(b, c, fr, &ins->src1);
                emit_load_op(b, c, fr, &ins->src2);
                em_call(b, c->rt_struct_set);
                wb_u8(b, OP_DROP);
                break;

            case IR_ADDR_OF:
                em_lget(b, fr->loc_fp);
                em_i32(b, op_slot_index(fr, &ins->src1) * 8);
                wb_u8(b, OP_I32_ADD);
                wb_u8(b, OP_I64_EXTEND_I32_U);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_LOAD: {
                emit_load_op(b, c, fr, &ins->src1);
                wb_u8(b, OP_I32_WRAP_I64);
                if (ins->src2.kind != OP_NONE) {
                    emit_load_op(b, c, fr, &ins->src2);
                    wb_u8(b, OP_I32_WRAP_I64);
                    wb_u8(b, OP_I32_ADD);
                }
                IRType dt = ins->dest.type;
                if (dt == IR_TY_I8) em_memop(b, OP_I64_LOAD8_S, 0, 0);
                else if (dt == IR_TY_U8 || dt == IR_TY_BOOL) em_memop(b, OP_I64_LOAD8_U, 0, 0);
                else if (dt == IR_TY_I16) em_memop(b, OP_I64_LOAD16_S, 1, 0);
                else if (dt == IR_TY_U16) em_memop(b, OP_I64_LOAD16_U, 1, 0);
                else if (dt == IR_TY_I32) em_memop(b, OP_I64_LOAD32_S, 2, 0);
                else if (dt == IR_TY_U32 || dt == IR_TY_F32) em_memop(b, OP_I64_LOAD32_U, 2, 0);
                else em_memop(b, OP_I64_LOAD, 3, 0);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_STORE: {
                emit_load_op(b, c, fr, &ins->dest);
                wb_u8(b, OP_I32_WRAP_I64);
                if (ins->src1.kind != OP_NONE) {
                    emit_load_op(b, c, fr, &ins->src1);
                    wb_u8(b, OP_I32_WRAP_I64);
                    wb_u8(b, OP_I32_ADD);
                }
                emit_load_op(b, c, fr, &ins->src2);
                IRType st = ins->src2.type;
                if (st == IR_TY_I8 || st == IR_TY_U8 || st == IR_TY_BOOL) em_memop(b, OP_I64_STORE8, 0, 0);
                else if (st == IR_TY_I16 || st == IR_TY_U16) em_memop(b, OP_I64_STORE16, 1, 0);
                else if (st == IR_TY_I32 || st == IR_TY_U32 || st == IR_TY_F32) em_memop(b, OP_I64_STORE32, 2, 0);
                else em_memop(b, OP_I64_STORE, 3, 0);
                break;
            }

            case IR_GLOBAL_GET: {
                int64_t gid = ins->src1.kind == OP_IMM_I64 ? ins->src1.as.imm_i64 : 0;
                if (gid >= 0 && (size_t)gid < c->mod->global_count) {
                    em_gget(b, GLB_USER_BASE + (uint32_t)gid);
                } else {
                    em_i64(b, 0);
                }
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_GLOBAL_SET: {
                int64_t gid = ins->src1.kind == OP_IMM_I64 ? ins->src1.as.imm_i64 : 0;
                if (gid >= 0 && (size_t)gid < c->mod->global_count) {
                    emit_load_op(b, c, fr, &ins->src2);
                    em_gset(b, GLB_USER_BASE + (uint32_t)gid);
                }
                break;
            }

            case IR_GLOBAL_ADDR:
                em_i64(b, 0);
                emit_store_op(b, fr, &ins->dest);
                break;

            case IR_STACK_ALLOC: {
                int64_t sz = (ins->src1.kind == OP_IMM_I64 && ins->src1.as.imm_i64 > 0)
                                 ? ins->src1.as.imm_i64 : 8;
                int64_t al = (ins->src2.kind == OP_IMM_I64 && ins->src2.as.imm_i64 > 16)
                                 ? ins->src2.as.imm_i64 : 16;
                uint32_t alloc_sz = (uint32_t)((sz + al - 1) & ~(al - 1));
                alloc_sz = (alloc_sz + 15u) & ~15u;
                em_gget(b, GLB_SP);
                em_i32(b, (int32_t)alloc_sz);
                wb_u8(b, OP_I32_ADD);
                em_gset(b, GLB_SP);
                em_gget(b, GLB_SP);
                em_i32(b, (int32_t)alloc_sz);
                wb_u8(b, OP_I32_SUB);
                wb_u8(b, OP_I64_EXTEND_I32_U);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_VLOAD: {
                emit_load_op(b, c, fr, &ins->src1);
                wb_u8(b, OP_I32_WRAP_I64);
                if (ins->src2.kind != OP_NONE) {
                    emit_load_op(b, c, fr, &ins->src2);
                    wb_u8(b, OP_I32_WRAP_I64);
                    wb_u8(b, OP_I32_ADD);
                }
                IRType dt = ins->dest.type;
                if (dt == IR_TY_I8) em_memop(b, OP_I64_LOAD8_S, 0, 0);
                else if (dt == IR_TY_U8 || dt == IR_TY_BOOL) em_memop(b, OP_I64_LOAD8_U, 0, 0);
                else if (dt == IR_TY_I16) em_memop(b, OP_I64_LOAD16_S, 1, 0);
                else if (dt == IR_TY_U16) em_memop(b, OP_I64_LOAD16_U, 1, 0);
                else if (dt == IR_TY_I32) em_memop(b, OP_I64_LOAD32_S, 2, 0);
                else if (dt == IR_TY_U32 || dt == IR_TY_F32) em_memop(b, OP_I64_LOAD32_U, 2, 0);
                else em_memop(b, OP_I64_LOAD, 3, 0);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_VSTORE: {
                emit_load_op(b, c, fr, &ins->dest);
                wb_u8(b, OP_I32_WRAP_I64);
                if (ins->src1.kind != OP_NONE) {
                    emit_load_op(b, c, fr, &ins->src1);
                    wb_u8(b, OP_I32_WRAP_I64);
                    wb_u8(b, OP_I32_ADD);
                }
                emit_load_op(b, c, fr, &ins->src2);
                IRType st = ins->src2.type;
                if (st == IR_TY_I8 || st == IR_TY_U8 || st == IR_TY_BOOL) em_memop(b, OP_I64_STORE8, 0, 0);
                else if (st == IR_TY_I16 || st == IR_TY_U16) em_memop(b, OP_I64_STORE16, 1, 0);
                else if (st == IR_TY_I32 || st == IR_TY_U32 || st == IR_TY_F32) em_memop(b, OP_I64_STORE32, 2, 0);
                else em_memop(b, OP_I64_STORE, 3, 0);
                break;
            }

            case IR_HW_OP: {
                int use_argc = ins->call_argc < *pending_cnt ? ins->call_argc : *pending_cnt;
                *pending_cnt -= use_argc;
                if (ins->dest.kind != OP_NONE) {
                    em_i64(b, 0);
                    emit_store_op(b, fr, &ins->dest);
                }
                break;
            }

            case IR_FN_ADDR: {
                int ui = find_user_fn_idx(c->mod, ins->call_target);
                em_i64(b, ui >= 0 ? (int64_t)(ui + 1) : 0);
                emit_store_op(b, fr, &ins->dest);
                break;
            }

            case IR_ARG:
                if (*pending_cnt == *pending_cap) {
                    *pending_cap = *pending_cap == 0 ? 16 : (*pending_cap) * 2;
                    *pending_args = (IROperand *)ak_realloc(*pending_args, (size_t)(*pending_cap) * sizeof(IROperand));
                }
                (*pending_args)[(*pending_cnt)++] = ins->src1;
                break;

            case IR_CALL:
            case IR_CALL_INDIRECT: {
                bool is_ind = (ins->opcode == IR_CALL_INDIRECT);
                int use_argc = ins->call_argc < *pending_cnt ? ins->call_argc : *pending_cnt;
                int start = *pending_cnt - use_argc;

                if (!is_ind && ins->call_target && is_known_rt_name(ins->call_target)) {
                    int expected = rt_helper_expected_argc(ins->call_target);
                    int push_n = use_argc < expected ? use_argc : expected;
                    for (int a = 0; a < push_n; a++) {
                        emit_load_op(b, c, fr, &(*pending_args)[start + a]);
                    }
                    for (int a = push_n; a < expected; a++) {
                        em_i64(b, 0);
                    }
                    emit_rt_call_for_name(b, c, ins->call_target);
                    *pending_cnt = start;
                    if (ins->dest.kind != OP_NONE) emit_store_op(b, fr, &ins->dest);
                    else wb_u8(b, OP_DROP);
                    break;
                }

                if (!is_ind) {
                    int ui = find_user_fn_idx(c->mod, ins->call_target);
                    if (ui >= 0) {
                        int expected = c->mod->functions[ui].param_count;
                        int push_n = use_argc < expected ? use_argc : expected;
                        for (int a = 0; a < push_n; a++) {
                            emit_load_op(b, c, fr, &(*pending_args)[start + a]);
                        }
                        for (int a = push_n; a < expected; a++) em_i64(b, 0);
                        em_call(b, c->user_fn_idxs[ui]);
                        *pending_cnt = start;
                        if (ins->dest.kind != OP_NONE) emit_store_op(b, fr, &ins->dest);
                        else wb_u8(b, OP_DROP);
                        break;
                    }
                    /* Check external env import */
                    bool found_env = false;
                    for (uint32_t e = 0; e < c->env_count; e++) {
                        if (strcmp(c->env_names[e], ins->call_target) == 0) {
                            int expected = c->env_argcs[e];
                            int push_n = use_argc < expected ? use_argc : expected;
                            for (int a = 0; a < push_n; a++) {
                                emit_load_op(b, c, fr, &(*pending_args)[start + a]);
                            }
                            for (int a = push_n; a < expected; a++) em_i64(b, 0);
                            em_call(b, c->env_fn_idxs[e]);
                            found_env = true;
                            break;
                        }
                    }
                    if (!found_env) em_i64(b, 0);
                    *pending_cnt = start;
                    if (ins->dest.kind != OP_NONE) emit_store_op(b, fr, &ins->dest);
                    else wb_u8(b, OP_DROP);
                    break;
                }

                /* Indirect call: table slot is in src1 (1..function_count) */
                for (int a = 0; a < use_argc; a++) {
                    emit_load_op(b, c, fr, &(*pending_args)[start + a]);
                }
                emit_load_op(b, c, fr, &ins->src1);
                wb_u8(b, OP_I32_WRAP_I64);
                uint32_t sig = intern_i64_sig(&c->types, use_argc);
                wb_u8(b, OP_CALL_INDIRECT);
                wb_uleb(b, sig);
                wb_u8(b, 0); /* table 0 */
                *pending_cnt = start;
                if (ins->dest.kind != OP_NONE) emit_store_op(b, fr, &ins->dest);
                else wb_u8(b, OP_DROP);
                break;
            }

            case IR_PRINT_VAL:
                emit_load_op(b, c, fr, &ins->src1);
                switch (ins->src1.type) {
                    case IR_TY_F32:
                        wb_u8(b, OP_I32_WRAP_I64);
                        wb_u8(b, OP_F32_REINTERPRET_I32);
                        wb_u8(b, OP_F64_PROMOTE_F32);
                        wb_u8(b, OP_I64_REINTERPRET_F64);
                        em_call(b, c->rt_print_f64);
                        break;
                    case IR_TY_F64: em_call(b, c->rt_print_f64); break;
                    case IR_TY_U8:
                        em_i64(b, 0xFFLL); wb_u8(b, OP_I64_AND);
                        em_call(b, c->rt_print_u64);
                        break;
                    case IR_TY_U16:
                        em_i64(b, 0xFFFFLL); wb_u8(b, OP_I64_AND);
                        em_call(b, c->rt_print_u64);
                        break;
                    case IR_TY_U32:
                        em_i64(b, 0xFFFFFFFFLL); wb_u8(b, OP_I64_AND);
                        em_call(b, c->rt_print_u64);
                        break;
                    case IR_TY_U64: em_call(b, c->rt_print_u64); break;
                    case IR_TY_BOOL: em_call(b, c->rt_print_bool); break;
                    case IR_TY_STR: em_call(b, c->rt_print_str); break;
                    case IR_TY_CHAR: em_call(b, c->rt_print_char); break;
                    case IR_TY_ARRAY: em_call(b, c->rt_print_array); break;
                    default: em_call(b, c->rt_print_i64); break;
                }
                wb_u8(b, OP_DROP);
                break;

            case IR_PRINT_SPACE:
                em_call(b, c->rt_print_space);
                wb_u8(b, OP_DROP);
                break;

            case IR_PRINT_NL:
                em_call(b, c->rt_print_nl);
                wb_u8(b, OP_DROP);
                break;

            case IR_JMP:
                if (N > 1) {
                    em_i32(b, (int32_t)ins->target_bb);
                    em_lset(b, fr->loc_pc);
                    wb_u8(b, OP_BR);
                    wb_uleb(b, dispatch_depth);
                }
                break;

            case IR_BR:
                if (N > 1) {
                    emit_load_op(b, c, fr, &ins->src1);
                    em_i64(b, 0);
                    wb_u8(b, OP_I64_NE);
                    wb_u8(b, OP_IF); wb_u8(b, WASM_TY_I32);
                        em_i32(b, (int32_t)ins->target_bb);
                    wb_u8(b, OP_ELSE);
                        em_i32(b, (int32_t)ins->false_bb);
                    wb_u8(b, OP_END);
                    em_lset(b, fr->loc_pc);
                    wb_u8(b, OP_BR);
                    wb_uleb(b, dispatch_depth);
                }
                break;

            case IR_RET:
                if (ins->src1.kind != OP_NONE) {
                    emit_load_op(b, c, fr, &ins->src1);
                } else {
                    em_i64(b, 0);
                }
                if (fr->has_addr_of) {
                    em_lget(b, fr->loc_old_sp);
                    em_gset(b, GLB_SP);
                }
                wb_u8(b, OP_RETURN);
                break;
        }
    }

    if (!bb->terminated) {
        if (bi + 1 < N) {
            em_i32(b, (int32_t)(bi + 1));
            em_lset(b, fr->loc_pc);
            wb_u8(b, OP_BR);
            wb_uleb(b, dispatch_depth);
        } else {
            if (fr->has_addr_of) {
                em_lget(b, fr->loc_old_sp);
                em_gset(b, GLB_SP);
            }
            em_i64(b, 0);
            wb_u8(b, OP_RETURN);
        }
    }
    return true;
}

static bool lower_user_function(WasmCtx *c, size_t fi, DiagList *diags) {
    const IRFunction *fn = &c->mod->functions[fi];
    FnFrame fr = {0};
    fr.fn = fn;

    for (size_t bi = 0; bi < fn->block_count && !fr.has_addr_of; bi++) {
        for (size_t k = 0; k < fn->blocks[bi].inst_count; k++) {
            if (fn->blocks[bi].insts[k].opcode == IR_ADDR_OF ||
                fn->blocks[bi].insts[k].opcode == IR_STACK_ALLOC) {
                fr.has_addr_of = true;
                break;
            }
        }
    }

    uint32_t pcnt = (uint32_t)(fn->param_count > 0 ? fn->param_count : 0);
    uint32_t lcnt = (uint32_t)(fn->local_count > 0 ? fn->local_count : 0);
    uint32_t tcnt = (uint32_t)(fn->temp_count > 0 ? fn->temp_count : 0);
    fr.var_base = pcnt;
    fr.temp_base = pcnt + lcnt;
    uint32_t scratch_base = pcnt + (fr.has_addr_of ? 0 : (lcnt + tcnt));
    fr.loc_pc = scratch_base + 0;
    fr.loc_fp = scratch_base + 1;
    fr.loc_old_sp = scratch_base + 2;
    fr.loc_s0 = scratch_base + 3;
    fr.loc_s1 = scratch_base + 4;
    fr.loc_s2 = scratch_base + 5;
    fr.loc_f0 = scratch_base + 6;
    fr.loc_f1 = scratch_base + 7;

    uint32_t decl_locals = (scratch_base - pcnt) + 8;
    uint8_t *lt = (uint8_t *)ak_malloc(decl_locals);
    for (uint32_t i = 0; i < (scratch_base - pcnt); i++) lt[i] = WASM_TY_I64;
    uint32_t sb = scratch_base - pcnt;
    lt[sb + 0] = WASM_TY_I32; /* pc */
    lt[sb + 1] = WASM_TY_I32; /* fp */
    lt[sb + 2] = WASM_TY_I32; /* old_sp */
    lt[sb + 3] = WASM_TY_I64;
    lt[sb + 4] = WASM_TY_I64;
    lt[sb + 5] = WASM_TY_I64;
    lt[sb + 6] = WASM_TY_F64;
    lt[sb + 7] = WASM_TY_F64;

    WBuf b = {0};
    if (fr.has_addr_of) {
        uint32_t frame_sz = ((lcnt + tcnt) * 8u + 15u) & ~15u;
        if (frame_sz < 16u) frame_sz = 16u;
        em_gget(&b, GLB_SP); em_ltee(&b, fr.loc_old_sp); em_lset(&b, fr.loc_fp);
        em_lget(&b, fr.loc_fp); em_i32(&b, (int32_t)frame_sz); wb_u8(&b, OP_I32_ADD);
        em_gset(&b, GLB_SP);
        for (uint32_t p = 0; p < pcnt; p++) {
            int ps = fn->param_slots ? fn->param_slots[p] : (int)p;
            if (ps >= 0 && (uint32_t)ps < lcnt) {
                em_lget(&b, fr.loc_fp);
                em_lget(&b, p);
                em_memop(&b, OP_I64_STORE, 3, (uint32_t)(ps * 8));
            }
        }
    } else {
        for (uint32_t p = 0; p < pcnt; p++) {
            int ps = fn->param_slots ? fn->param_slots[p] : (int)p;
            if (ps >= 0 && (uint32_t)ps < lcnt) {
                em_lget(&b, p);
                em_lset(&b, fr.var_base + (uint32_t)ps);
            }
        }
    }

    IROperand *pending_args = NULL;
    int pending_cnt = 0, pending_cap = 0;

    if (fn->block_count == 0) {
        if (fr.has_addr_of) { em_lget(&b, fr.loc_old_sp); em_gset(&b, GLB_SP); }
        em_i64(&b, 0);
        wb_u8(&b, OP_RETURN);
    } else if (fn->block_count == 1) {
        if (!emit_basic_block(&b, c, &fr, 0, &pending_args, &pending_cnt, &pending_cap, diags)) {
            free(pending_args); free(lt); wb_free(&b); return false;
        }
    } else {
        size_t N = fn->block_count;
        em_i32(&b, 0); em_lset(&b, fr.loc_pc);
        wb_u8(&b, OP_LOOP); wb_u8(&b, WASM_TY_VOID);
        for (size_t i = 0; i < N; i++) {
            wb_u8(&b, OP_BLOCK); wb_u8(&b, WASM_TY_VOID);
        }
        em_lget(&b, fr.loc_pc);
        wb_u8(&b, OP_BR_TABLE);
        wb_uleb(&b, (uint64_t)N);
        for (size_t i = 0; i < N; i++) wb_uleb(&b, (uint64_t)i);
        wb_uleb(&b, 0);
        for (size_t i = 0; i < N; i++) {
            wb_u8(&b, OP_END);
            pending_cnt = 0; /* basic blocks carry no cross-block arg stack */
            if (!emit_basic_block(&b, c, &fr, i, &pending_args, &pending_cnt, &pending_cap, diags)) {
                free(pending_args); free(lt); wb_free(&b); return false;
            }
        }
        wb_u8(&b, OP_END); /* end loop */
        em_i64(&b, 0);
    }

    free(pending_args);
    finish_def(c, c->user_fn_idxs[fi], lt, decl_locals, &b);
    free(lt);
    wb_free(&b);
    return true;
}

static uint8_t wasm_abi_valtype(IRType t) {
    switch (t) {
        case IR_TY_I64:
        case IR_TY_U64:
            return WASM_TY_I64;
        case IR_TY_F32:
            return WASM_TY_F32;
        case IR_TY_F64:
            return WASM_TY_F64;
        default:
            return WASM_TY_I32;
    }
}

static void emit_export_wrapper(WasmCtx *c, size_t fi, const char *export_name) {
    const IRFunction *fn = &c->mod->functions[fi];
    uint32_t pc = (uint32_t)(fn->param_count > 0 ? fn->param_count : 0);
    uint8_t *ptys = pc > 0 ? (uint8_t *)ak_malloc(pc) : NULL;
    for (uint32_t p = 0; p < pc; p++) {
        ptys[p] = wasm_abi_valtype(fn->param_types ? fn->param_types[p] : IR_TY_I64);
    }
    bool is_void = (fn->return_type == IR_TY_VOID);
    uint8_t rty = is_void ? 0 : wasm_abi_valtype(fn->return_type);
    uint32_t sig = intern_type(&c->types, ptys, pc, is_void ? NULL : &rty, is_void ? 0 : 1);
    free(ptys);

    char wname[256];
    snprintf(wname, sizeof(wname), "__export_%s", export_name);
    uint32_t widx = reserve_def(c, sig, wname);

    WBuf b = {0};
    for (uint32_t p = 0; p < pc; p++) {
        IRType pt = fn->param_types ? fn->param_types[p] : IR_TY_I64;
        em_lget(&b, p);
        if (pt == IR_TY_I64 || pt == IR_TY_U64) {
            /* already i64 */
        } else if (pt == IR_TY_F64) {
            wb_u8(&b, OP_I64_REINTERPRET_F64);
        } else if (pt == IR_TY_F32) {
            wb_u8(&b, OP_I32_REINTERPRET_F32);
            wb_u8(&b, OP_I64_EXTEND_I32_U);
        } else if (ir_is_unsigned_int_ty(pt) || pt == IR_TY_PTR || pt == IR_TY_STR ||
                   pt == IR_TY_CHAR || pt == IR_TY_ARRAY || pt == IR_TY_STRUCT) {
            wb_u8(&b, OP_I64_EXTEND_I32_U);
        } else {
            wb_u8(&b, OP_I64_EXTEND_I32_S);
        }
    }
    em_call(&b, c->user_fn_idxs[fi]);
    if (is_void) {
        wb_u8(&b, OP_DROP);
    } else {
        IRType rt = fn->return_type;
        if (rt == IR_TY_I64 || rt == IR_TY_U64) {
            /* already i64 */
        } else if (rt == IR_TY_F64) {
            wb_u8(&b, OP_F64_REINTERPRET_I64);
        } else if (rt == IR_TY_F32) {
            wb_u8(&b, OP_I32_WRAP_I64);
            wb_u8(&b, OP_F32_REINTERPRET_I32);
        } else {
            wb_u8(&b, OP_I32_WRAP_I64);
        }
    }
    finish_def(c, widx, NULL, 0, &b);
    wb_free(&b);
    add_export(c, export_name, 0x00, widx);
}

static void emit_wasi_start(WasmCtx *c, int entry_fi) {
    uint32_t sig_void = intern_type(&c->types, NULL, 0, NULL, 0);
    uint32_t sidx = reserve_def(c, sig_void, "_start");
    WBuf b = {0};
    if (entry_fi >= 0) {
        em_call(&b, c->user_fn_idxs[entry_fi]);
        wb_u8(&b, OP_I32_WRAP_I64);
    } else {
        em_i32(&b, 0);
    }
    if (c->opts.mode == WASM_TARGET_WASI && c->imp_proc_exit != UINT32_MAX) {
        em_call(&b, c->imp_proc_exit);
    } else {
        wb_u8(&b, OP_DROP);
    }
    finish_def(c, sidx, NULL, 0, &b);
    wb_free(&b);
    add_export(c, "_start", 0x00, sidx);
}

/* ==================== Module Assembly ==================== */

bool codegen_wasm_emit_bytes(const IRModule *mod,
                             const WasmEmitOpts *opts_in,
                             uint8_t **out_bytes,
                             size_t *out_len,
                             DiagList *diags) {
    if (!mod || !out_bytes || !out_len) return false;
    *out_bytes = NULL;
    *out_len = 0;

    WasmCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.mod = mod;
    if (opts_in) {
        ctx.opts = *opts_in;
    } else {
        ctx.opts.mode = WASM_TARGET_WASI;
        ctx.opts.opt_level = mod->opt_level;
        ctx.opts.opt_size = mod->opt_size;
        ctx.opts.emit_name_section = !mod->opt_size;
    }
    if (ctx.opts.initial_pages < 4) ctx.opts.initial_pages = 4;

    ctx.imp_fd_write = UINT32_MAX;
    ctx.imp_fd_read = UINT32_MAX;
    ctx.imp_args_sizes_get = UINT32_MAX;
    ctx.imp_args_get = UINT32_MAX;
    ctx.imp_proc_exit = UINT32_MAX;

    /* Populate read-only strings */
    ctx.ro_empty = rodata_add_cstr(&ctx.rodata, "");
    ctx.ro_true = rodata_add_cstr(&ctx.rodata, "true");
    ctx.ro_false = rodata_add_cstr(&ctx.rodata, "false");
    ctx.ro_comma_sp = rodata_add_cstr(&ctx.rodata, ", ");
    ctx.ro_lbrack = rodata_add_cstr(&ctx.rodata, "[");
    ctx.ro_rbrack = rodata_add_cstr(&ctx.rodata, "]");
    ctx.ro_space = rodata_add_cstr(&ctx.rodata, " ");
    ctx.ro_nl = rodata_add_cstr(&ctx.rodata, "\n");
    ctx.ro_nan = rodata_add_cstr(&ctx.rodata, "NaN");
    ctx.ro_inf = rodata_add_cstr(&ctx.rodata, "Inf");
    ctx.ro_ninf = rodata_add_cstr(&ctx.rodata, "-Inf");
    ctx.ro_zero = rodata_add_cstr(&ctx.rodata, "0");

    if (mod->string_count > 0) {
        ctx.mod_str_addrs = (uint32_t *)ak_malloc(mod->string_count * sizeof(uint32_t));
        for (size_t i = 0; i < mod->string_count; i++) {
            ctx.mod_str_addrs[i] = rodata_add_cstr(&ctx.rodata, mod->strings[i]);
        }
    }

    /* Register WASI imports if wasm32-wasi */
    if (ctx.opts.mode == WASM_TARGET_WASI) {
        uint8_t p4[4] = {WASM_TY_I32, WASM_TY_I32, WASM_TY_I32, WASM_TY_I32};
        uint8_t r1 = WASM_TY_I32;
        uint32_t sig_fd_rw = intern_type(&ctx.types, p4, 4, &r1, 1);
        uint32_t sig_args = intern_type(&ctx.types, p4, 2, &r1, 1);
        uint8_t p1 = WASM_TY_I32;
        uint32_t sig_exit = intern_type(&ctx.types, &p1, 1, NULL, 0);

        ctx.imp_fd_write = add_import(&ctx, "wasi_snapshot_preview1", "fd_write", sig_fd_rw, "wasi_fd_write");
        ctx.imp_fd_read = add_import(&ctx, "wasi_snapshot_preview1", "fd_read", sig_fd_rw, "wasi_fd_read");
        ctx.imp_args_sizes_get = add_import(&ctx, "wasi_snapshot_preview1", "args_sizes_get", sig_args, "wasi_args_sizes_get");
        ctx.imp_args_get = add_import(&ctx, "wasi_snapshot_preview1", "args_get", sig_args, "wasi_args_get");
        ctx.imp_proc_exit = add_import(&ctx, "wasi_snapshot_preview1", "proc_exit", sig_exit, "wasi_proc_exit");
    }

    register_needed_env_imports(&ctx);

    /* Reserve runtime helpers and user functions */
    build_runtime_helpers(&ctx);

    if (mod->function_count > 0) {
        ctx.user_fn_idxs = (uint32_t *)ak_malloc(mod->function_count * sizeof(uint32_t));
        for (size_t f = 0; f < mod->function_count; f++) {
            const IRFunction *fn = &mod->functions[f];
            uint32_t sig = intern_i64_sig(&ctx.types, fn->param_count);
            const char *fname = fn->asm_name ? fn->asm_name : (fn->name ? fn->name : "fn");
            ctx.user_fn_idxs[f] = reserve_def(&ctx, sig, fname);
        }
    }

    bool ok = true;
    for (size_t f = 0; f < mod->function_count; f++) {
        if (!lower_user_function(&ctx, f, diags)) {
            ok = false;
            break;
        }
    }

    int entry_fi = find_user_fn_idx(mod, "aksum_entry");
    if (ok) {
        for (size_t f = 0; f < mod->function_count; f++) {
            const IRFunction *fn = &mod->functions[f];
            if (fn->export_name && fn->export_name[0]) {
                emit_export_wrapper(&ctx, f, fn->export_name);
            }
        }
        if (ctx.opts.mode == WASM_TARGET_WASI) {
            emit_wasi_start(&ctx, entry_fi);
        } else if (entry_fi >= 0) {
            const IRFunction *efn = &mod->functions[entry_fi];
            if (!efn->export_name) {
                emit_export_wrapper(&ctx, (size_t)entry_fi, "main");
            }
        }
        add_export(&ctx, "memory", 0x02, 0);
    }

    if (ok) {
        uint32_t ro_end = MEM_RODATA_BASE + (uint32_t)ctx.rodata.buf.len;
        uint32_t stack_base = (ro_end + 15u) & ~15u;
        uint32_t heap_start = (stack_base + STACK_SIZE_BYTES + 15u) & ~15u;
        uint32_t min_pages = (heap_start + 65536u + 65535u) >> 16;
        if (min_pages < ctx.opts.initial_pages) min_pages = ctx.opts.initial_pages;

        WBuf out = {0};
        /* Magic + version */
        static const uint8_t hdr[8] = {0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00};
        wb_bytes(&out, hdr, 8);

        /* Section 1: Type */
        {
            WBuf s = {0};
            wb_uleb(&s, ctx.types.count);
            for (uint32_t i = 0; i < ctx.types.count; i++) {
                const WTypeSig *ts = &ctx.types.items[i];
                wb_u8(&s, 0x60);
                wb_uleb(&s, ts->param_count);
                wb_bytes(&s, ts->params, ts->param_count);
                wb_uleb(&s, ts->result_count);
                wb_bytes(&s, ts->results, ts->result_count);
            }
            wb_section(&out, 1, &s);
            wb_free(&s);
        }

        /* Section 2: Import */
        if (ctx.import_count > 0) {
            WBuf s = {0};
            wb_uleb(&s, ctx.import_count);
            for (uint32_t i = 0; i < ctx.import_count; i++) {
                wb_str(&s, ctx.imports[i].mod_name);
                wb_str(&s, ctx.imports[i].field_name);
                wb_u8(&s, 0x00);
                wb_uleb(&s, ctx.imports[i].type_idx);
            }
            wb_section(&out, 2, &s);
            wb_free(&s);
        }

        /* Section 3: Function */
        if (ctx.def_count > 0) {
            WBuf s = {0};
            wb_uleb(&s, ctx.def_count);
            for (uint32_t i = 0; i < ctx.def_count; i++) {
                wb_uleb(&s, ctx.defs[i].type_idx);
            }
            wb_section(&out, 3, &s);
            wb_free(&s);
        }

        /* Section 4: Table (indirect call table: slot 0 null, 1..N user functions) */
        if (mod->function_count > 0) {
            WBuf s = {0};
            uint32_t tsz = (uint32_t)mod->function_count + 1u;
            wb_uleb(&s, 1);
            wb_u8(&s, WASM_TY_FUNCREF);
            wb_u8(&s, 0x00);
            wb_uleb(&s, tsz);
            wb_section(&out, 4, &s);
            wb_free(&s);
        }

        /* Section 5: Memory */
        {
            WBuf s = {0};
            wb_uleb(&s, 1);
            wb_u8(&s, 0x00);
            wb_uleb(&s, min_pages);
            wb_section(&out, 5, &s);
            wb_free(&s);
        }

        /* Section 6: Global */
        {
            WBuf s = {0};
            uint32_t gcount = GLB_USER_BASE + (uint32_t)mod->global_count;
            wb_uleb(&s, gcount);
            /* 0: heap_ptr */
            wb_u8(&s, WASM_TY_I32); wb_u8(&s, 1); em_i32(&s, (int32_t)heap_start); wb_u8(&s, OP_END);
            /* 1: sp */
            wb_u8(&s, WASM_TY_I32); wb_u8(&s, 1); em_i32(&s, (int32_t)stack_base); wb_u8(&s, OP_END);
            /* 2..5: alloc stats */
            for (int gi = 0; gi < 4; gi++) {
                wb_u8(&s, WASM_TY_I64); wb_u8(&s, 1); em_i64(&s, 0); wb_u8(&s, OP_END);
            }
            /* 6: args_inited */
            wb_u8(&s, WASM_TY_I32); wb_u8(&s, 1); em_i32(&s, 0); wb_u8(&s, OP_END);
            /* User module globals */
            for (size_t gi = 0; gi < mod->global_count; gi++) {
                wb_u8(&s, WASM_TY_I64); wb_u8(&s, 1); em_i64(&s, 0); wb_u8(&s, OP_END);
            }
            wb_section(&out, 6, &s);
            wb_free(&s);
        }

        /* Section 7: Export */
        if (ctx.export_count > 0) {
            WBuf s = {0};
            wb_uleb(&s, ctx.export_count);
            for (uint32_t i = 0; i < ctx.export_count; i++) {
                wb_str(&s, ctx.exports[i].name);
                wb_u8(&s, ctx.exports[i].kind);
                wb_uleb(&s, ctx.exports[i].index);
            }
            wb_section(&out, 7, &s);
            wb_free(&s);
        }

        /* Section 9: Element (populate indirect table indices 1..function_count) */
        if (mod->function_count > 0) {
            WBuf s = {0};
            wb_uleb(&s, 1);
            wb_u8(&s, 0x00);
            em_i32(&s, 1);
            wb_u8(&s, OP_END);
            wb_uleb(&s, (uint64_t)mod->function_count);
            for (size_t f = 0; f < mod->function_count; f++) {
                wb_uleb(&s, ctx.user_fn_idxs[f]);
            }
            wb_section(&out, 9, &s);
            wb_free(&s);
        }

        /* Section 10: Code */
        if (ctx.def_count > 0) {
            WBuf s = {0};
            wb_uleb(&s, ctx.def_count);
            for (uint32_t i = 0; i < ctx.def_count; i++) {
                wb_uleb(&s, (uint64_t)ctx.defs[i].code.len);
                wb_bytes(&s, ctx.defs[i].code.data, ctx.defs[i].code.len);
            }
            wb_section(&out, 10, &s);
            wb_free(&s);
        }

        /* Section 11: Data */
        if (ctx.rodata.buf.len > 0) {
            WBuf s = {0};
            wb_uleb(&s, 1);
            wb_u8(&s, 0x00);
            em_i32(&s, (int32_t)MEM_RODATA_BASE);
            wb_u8(&s, OP_END);
            wb_uleb(&s, (uint64_t)ctx.rodata.buf.len);
            wb_bytes(&s, ctx.rodata.buf.data, ctx.rodata.buf.len);
            wb_section(&out, 11, &s);
            wb_free(&s);
        }

        /* Section 0: Custom "name" section (subsection 1 = function names) */
        if (ctx.opts.emit_name_section && !ctx.opts.opt_size) {
            WBuf sub = {0};
            uint32_t total_fns = ctx.import_count + ctx.def_count;
            wb_uleb(&sub, total_fns);
            for (uint32_t i = 0; i < ctx.import_count; i++) {
                wb_uleb(&sub, i);
                wb_str(&sub, ctx.imports[i].debug_name);
            }
            for (uint32_t i = 0; i < ctx.def_count; i++) {
                wb_uleb(&sub, ctx.import_count + i);
                wb_str(&sub, ctx.defs[i].name);
            }

            WBuf cust = {0};
            wb_str(&cust, "name");
            wb_u8(&cust, 0x01); /* function names subsection */
            wb_uleb(&cust, (uint64_t)sub.len);
            wb_bytes(&cust, sub.data, sub.len);
            wb_section(&out, 0, &cust);
            wb_free(&sub);
            wb_free(&cust);
        }

        if (!codegen_wasm_validate_bytes(out.data, out.len, diags)) {
            wb_free(&out);
            ok = false;
        } else {
            *out_bytes = out.data;
            *out_len = out.len;
        }
    }

    /* Cleanup */
    type_table_free(&ctx.types);
    wb_free(&ctx.rodata.buf);
    free(ctx.mod_str_addrs);
    free(ctx.user_fn_idxs);
    for (uint32_t i = 0; i < ctx.import_count; i++) {
        free(ctx.imports[i].mod_name);
        free(ctx.imports[i].field_name);
        free(ctx.imports[i].debug_name);
    }
    free(ctx.imports);
    for (uint32_t i = 0; i < ctx.def_count; i++) {
        free(ctx.defs[i].name);
        wb_free(&ctx.defs[i].code);
    }
    free(ctx.defs);
    for (uint32_t i = 0; i < ctx.export_count; i++) {
        free(ctx.exports[i].name);
    }
    free(ctx.exports);
    for (uint32_t i = 0; i < ctx.env_count; i++) {
        free(ctx.env_names[i]);
    }
    free(ctx.env_names);
    free(ctx.env_fn_idxs);
    free(ctx.env_argcs);

    return ok;
}

bool codegen_wasm_emit_file(const IRModule *mod,
                            const WasmEmitOpts *opts,
                            const char *out_path,
                            DiagList *diags) {
    if (!mod || !out_path) return false;
    uint8_t *bytes = NULL;
    size_t len = 0;
    if (!codegen_wasm_emit_bytes(mod, opts, &bytes, &len, diags)) return false;

    FILE *f = fopen(out_path, "wb");
    if (!f) {
        free(bytes);
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Cannot open WebAssembly output '%s'", out_path);
        return false;
    }
    bool wr = (fwrite(bytes, 1, len, f) == len);
    fclose(f);
    free(bytes);
    if (!wr) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0,
                 "Failed writing WebAssembly module '%s'", out_path);
        return false;
    }
    return true;
}

/* ==================== Structural WASM Binary Validator ==================== */

static bool read_uleb(const uint8_t *p, size_t len, size_t *pos, uint64_t *out) {
    uint64_t res = 0;
    unsigned shift = 0;
    while (*pos < len) {
        uint8_t byte = p[(*pos)++];
        if (shift >= 63 && byte > 1) return false;
        res |= (uint64_t)(byte & 0x7Fu) << shift;
        if ((byte & 0x80u) == 0) {
            *out = res;
            return true;
        }
        shift += 7;
    }
    return false;
}

bool codegen_wasm_validate_bytes(const uint8_t *bytes, size_t len, DiagList *diags) {
    if (!bytes || len < 8) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid WASM binary: truncated header");
        return false;
    }
    static const uint8_t magic[8] = {0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00};
    if (memcmp(bytes, magic, 8) != 0) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid WASM binary: bad magic/version");
        return false;
    }

    size_t pos = 8;
    uint8_t last_sec = 0;
    uint64_t type_count = 0, import_fn_count = 0, def_fn_count = 0, code_count = 0;

    while (pos < len) {
        uint8_t sec_id = bytes[pos++];
        uint64_t sec_len = 0;
        if (!read_uleb(bytes, len, &pos, &sec_len) || pos + sec_len > len) {
            diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid WASM binary: truncated section");
            return false;
        }
        if (sec_id != 0) {
            if (sec_id > 12 || sec_id <= last_sec) {
                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "Invalid WASM binary: section order (%u)", sec_id);
                return false;
            }
            last_sec = sec_id;
        }

        size_t sp = pos;
        size_t send = pos + (size_t)sec_len;
        if (sec_id == 1) {
            if (!read_uleb(bytes, send, &sp, &type_count)) return false;
        } else if (sec_id == 2) {
            uint64_t cnt = 0;
            if (!read_uleb(bytes, send, &sp, &cnt)) return false;
            for (uint64_t i = 0; i < cnt; i++) {
                uint64_t ml = 0, fl = 0;
                if (!read_uleb(bytes, send, &sp, &ml) || sp + ml > send) return false;
                sp += (size_t)ml;
                if (!read_uleb(bytes, send, &sp, &fl) || sp + fl > send) return false;
                sp += (size_t)fl;
                if (sp >= send) return false;
                uint8_t kind = bytes[sp++];
                uint64_t idx = 0;
                if (!read_uleb(bytes, send, &sp, &idx)) return false;
                if (kind == 0) {
                    if (idx >= type_count) {
                        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "WASM import bad type index");
                        return false;
                    }
                    import_fn_count++;
                }
            }
        } else if (sec_id == 3) {
            if (!read_uleb(bytes, send, &sp, &def_fn_count)) return false;
            for (uint64_t i = 0; i < def_fn_count; i++) {
                uint64_t tidx = 0;
                if (!read_uleb(bytes, send, &sp, &tidx) || tidx >= type_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "WASM function bad type index");
                    return false;
                }
            }
        } else if (sec_id == 10) {
            if (!read_uleb(bytes, send, &sp, &code_count) || code_count != def_fn_count) {
                diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "WASM code count mismatch");
                return false;
            }
        } else if (sec_id == 7) {
            uint64_t cnt = 0;
            if (!read_uleb(bytes, send, &sp, &cnt)) return false;
            for (uint64_t i = 0; i < cnt; i++) {
                uint64_t nl = 0, idx = 0;
                if (!read_uleb(bytes, send, &sp, &nl) || sp + nl >= send) return false;
                sp += (size_t)nl;
                uint8_t kind = bytes[sp++];
                if (!read_uleb(bytes, send, &sp, &idx)) return false;
                if (kind == 0 && idx >= import_fn_count + def_fn_count) {
                    diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "WASM export bad function index");
                    return false;
                }
            }
        }
        pos = send;
    }

    if (def_fn_count != code_count) {
        diag_add(diags, DIAG_ERROR, STAGE_CODEGEN, 0, 0, "WASM missing code section");
        return false;
    }
    return true;
}
