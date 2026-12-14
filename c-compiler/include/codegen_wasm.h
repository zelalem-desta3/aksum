#ifndef AKSUM_CODEGEN_WASM_H
#define AKSUM_CODEGEN_WASM_H

#include "diag.h"
#include "ir.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    WASM_TARGET_WASI = 0,       /* wasm32-wasi (wasi_snapshot_preview1 imports, _start export) */
    WASM_TARGET_STANDALONE = 1  /* wasm32 (zero-import standalone library/browser module) */
} WasmTargetMode;

typedef struct {
    WasmTargetMode mode;
    int opt_level;
    bool opt_size;
    bool emit_name_section;
    uint32_t initial_pages;
} WasmEmitOpts;

/* Emit a WebAssembly 1.0 binary (.wasm) buffer in memory. Caller frees *out_bytes. */
bool codegen_wasm_emit_bytes(const IRModule *mod,
                             const WasmEmitOpts *opts,
                             uint8_t **out_bytes,
                             size_t *out_len,
                             DiagList *diags);

/* Emit a WebAssembly 1.0 binary (.wasm) directly to disk. */
bool codegen_wasm_emit_file(const IRModule *mod,
                            const WasmEmitOpts *opts,
                            const char *out_path,
                            DiagList *diags);

/* Structural validator for emitted WebAssembly 1.0 binary modules. */
bool codegen_wasm_validate_bytes(const uint8_t *bytes, size_t len, DiagList *diags);

#endif
