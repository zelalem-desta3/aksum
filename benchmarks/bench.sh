#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
AKSUM="$ROOT_DIR/c-compiler/build/aksum"
STD="$ROOT_DIR/lib/std"
TMP_DIR="$(mktemp -d /tmp/aksum_bench_XXXXXX)"
trap 'rm -rf "$TMP_DIR"' EXIT

measure_ms() {
    python3 - "$@" <<'PY'
import subprocess, sys, time
cmd = sys.argv[1:]
t0 = time.perf_counter()
res = subprocess.run(cmd, capture_output=True, text=True, check=True)
dt = (time.perf_counter() - t0) * 1000.0
out = res.stdout.strip().splitlines()[-1] if res.stdout.strip() else ""
print(f"{dt:.1f}ms|{out}")
PY
}

echo "=== AKSUM 2.0 Performance Benchmarks (x86_64 Linux) ==="
for name in fib sieve; do
    ak_src="$ROOT_DIR/benchmarks/${name}.ak"
    c_src="$ROOT_DIR/benchmarks/${name}.c"

    "$AKSUM" build "$ak_src" --std-dir "$STD" -O0 -o "$TMP_DIR/${name}_ak_o0"
    "$AKSUM" build "$ak_src" --std-dir "$STD" -O2 -o "$TMP_DIR/${name}_ak_o2"
    "$AKSUM" build "$ak_src" --std-dir "$STD" -O3 -o "$TMP_DIR/${name}_ak_o3"

    r_o0=$(measure_ms "$TMP_DIR/${name}_ak_o0")
    r_o2=$(measure_ms "$TMP_DIR/${name}_ak_o2")
    r_o3=$(measure_ms "$TMP_DIR/${name}_ak_o3")

    echo "Benchmark: $name"
    echo "  AKSUM -O0 : ${r_o0%%|*}  (output: ${r_o0##*|})"
    echo "  AKSUM -O2 : ${r_o2%%|*}  (output: ${r_o2##*|})"
    echo "  AKSUM -O3 : ${r_o3%%|*}  (output: ${r_o3##*|})"

    if [ "${r_o0##*|}" != "${r_o2##*|}" ] || [ "${r_o2##*|}" != "${r_o3##*|}" ]; then
        echo "ERROR: output mismatch across optimization levels!" >&2
        exit 1
    fi

    if command -v gcc >/dev/null 2>&1; then
        gcc -O2 "$c_src" -o "$TMP_DIR/${name}_gcc_o2"
        r_c=$(measure_ms "$TMP_DIR/${name}_gcc_o2")
        echo "  GCC   -O2 : ${r_c%%|*}  (output: ${r_c##*|})"
        if [ "${r_o2##*|}" != "${r_c##*|}" ]; then
            echo "ERROR: AKSUM vs GCC output mismatch!" >&2
            exit 1
        fi
    fi
done
