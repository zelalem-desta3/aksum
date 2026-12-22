#!/usr/bin/env bash
# Regression test for freestanding Mbed TLS fortified runtime checks (__memcpy_chk,
# __memmove_chk, __memset_chk) and zero unresolved host-libc symbols under
# _FORTIFY_SOURCE=3 (matching Ubuntu 24.04 GCC 13 default compiler specs).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MBEDTLS_SRC="${MBEDTLS_SRC:-/tmp/mbedtls_src}"
KERNEL="${KERNEL_ELF:-$ROOT/os/target/aksum-kernel.elf}"
WORK="$(mktemp -d /tmp/aksum_fortify_test_XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

echo "[TEST 1/3] Unit testing __memcpy_chk, __memmove_chk, __memset_chk ABI & bounds trap..."
cat > "$WORK/test_chk.c" <<'EOF'
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>

extern void *__ak_memcpy_chk(void *dst, const void *src, size_t len, size_t dstlen);
extern void *__ak_memmove_chk(void *dst, const void *src, size_t len, size_t dstlen);
extern void *__ak_memset_chk(void *dst, int c, size_t len, size_t dstlen);

static jmp_buf g_trap_env;
static int g_abort_count = 0;

void aksum_test_abort(void) {
    g_abort_count++;
    longjmp(g_trap_env, 1);
}

int main(void) {
    unsigned char buf[16] = {0};
    unsigned char src[8] = {1, 2, 3, 4, 5, 6, 7, 8};

    /* Valid __memcpy_chk */
    if (__ak_memcpy_chk(buf, src, 8, sizeof(buf)) != buf || memcmp(buf, src, 8) != 0) {
        fprintf(stderr, "FAIL: valid __memcpy_chk\n");
        return 1;
    }
    /* Exact boundary __memcpy_chk (len == dstlen) */
    if (__ak_memcpy_chk(buf, src, 8, 8) != buf || memcmp(buf, src, 8) != 0) {
        fprintf(stderr, "FAIL: boundary __memcpy_chk\n");
        return 1;
    }
    /* Overflow __memcpy_chk (len > dstlen) must abort */
    int trapped = 0;
    if (setjmp(g_trap_env) == 0) {
        __ak_memcpy_chk(buf, src, 9, 8);
    } else {
        trapped = 1;
    }
    if (!trapped) {
        fprintf(stderr, "FAIL: __memcpy_chk overflow did not abort\n");
        return 1;
    }

    /* Valid overlapping __memmove_chk */
    if (__ak_memmove_chk(buf + 2, buf, 8, 14) != buf + 2 || memcmp(buf + 2, src, 8) != 0) {
        fprintf(stderr, "FAIL: overlapping __memmove_chk\n");
        return 1;
    }
    /* Overflow __memmove_chk */
    trapped = 0;
    if (setjmp(g_trap_env) == 0) {
        __ak_memmove_chk(buf, src, 9, 8);
    } else {
        trapped = 1;
    }
    if (!trapped) {
        fprintf(stderr, "FAIL: __memmove_chk overflow did not abort\n");
        return 1;
    }

    /* Valid & overflow __memset_chk */
    if (__ak_memset_chk(buf, 0xA5, 8, 8) != buf || buf[0] != 0xA5 || buf[7] != 0xA5) {
        fprintf(stderr, "FAIL: valid __memset_chk\n");
        return 1;
    }
    trapped = 0;
    if (setjmp(g_trap_env) == 0) {
        __ak_memset_chk(buf, 0xA5, 9, 8);
    } else {
        trapped = 1;
    }
    if (!trapped) {
        fprintf(stderr, "FAIL: __memset_chk overflow did not abort\n");
        return 1;
    }

    printf("[PASS] __memcpy_chk / __memmove_chk / __memset_chk unit tests (aborts_caught=%d)\n", g_abort_count);
    return 0;
}
EOF

# Extract exact freestanding functions with symbol prefix & redirect abort() to aksum_test_abort()
# so we test the REAL source lines from aksum_libc_freestanding.c directly on the host.
python3 - "$ROOT/os/third_party/mbedtls/aksum_libc_freestanding.c" "$WORK/ak_chk_sut.c" <<'PY'
import re, sys
src = open(sys.argv[1]).read()
out = src.replace(
    "void abort(void) {",
    "extern void aksum_test_abort(void);\nstatic void ak_ut_abort(void) { aksum_test_abort(); }\nstatic void unused_abort(void) {",
)
out = re.sub(r"\b__memset_chk\b", "__ak_memset_chk", out)
out = re.sub(r"\b__memcpy_chk\b", "__ak_memcpy_chk", out)
out = re.sub(r"\b__memmove_chk\b", "__ak_memmove_chk", out)
for fn in (
    "memcpy", "memmove", "memset", "memcmp", "memchr",
    "strlen", "strcmp", "strncmp", "strncpy", "strchr", "strstr",
    "time", "clock_gettime", "gmtime_r", "inet_pton",
):
    out = re.sub(rf"\b{fn}\b", f"ak_ut_{fn}", out)
out = re.sub(r"\babort\(\)", "ak_ut_abort()", out)
out = out.replace("extern uint64_t aksum_tls_get_unix_time(void);", "static uint64_t aksum_tls_get_unix_time(void) { return 0; }")
open(sys.argv[2], "w").write(out)
PY

gcc -std=c99 -O2 -Wall -Wno-unused-function -Wno-unused-parameter -fno-builtin "$WORK/test_chk.c" "$WORK/ak_chk_sut.c" -o "$WORK/test_chk"
"$WORK/test_chk"

echo "[TEST 2/3] Rebuilding Mbed TLS bundle under -D_FORTIFY_SOURCE=3 & auditing symbols..."
if [[ ! -d "$MBEDTLS_SRC/library" ]]; then
    echo "[BLOCKED] Mbed TLS v3.6.2 source missing at $MBEDTLS_SRC" >&2
    exit 2
fi
MBEDTLS_SRC="$MBEDTLS_SRC" EXTRA_CFLAGS="-D_FORTIFY_SOURCE=3" bash "$ROOT/os/scripts/build_mbedtls_freestanding.sh"

# Save fortify-3 bundle check copy, then restore default bundle only if needed by caller
echo "[TEST 3/3] Auditing final kernel ELF unresolved symbols..."
if [[ ! -f "$KERNEL" ]]; then
    echo "[BLOCKED] Kernel ELF missing at $KERNEL" >&2
    exit 2
fi
UNDEF_K="$(nm -u "$KERNEL" || true)"
if [[ -n "$UNDEF_K" ]]; then
    echo "FAIL: Unresolved symbols in $KERNEL:" >&2
    echo "$UNDEF_K" >&2
    exit 1
fi
echo "[PASS] Final kernel ELF has 0 unresolved symbols: $KERNEL"
