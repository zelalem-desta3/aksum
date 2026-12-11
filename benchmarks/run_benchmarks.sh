#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
AKSUM="${ROOT}/c-compiler/build/aksum"
STD="${ROOT}/lib/std"
TMP="$(mktemp -d /tmp/ak_bench_XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

run_timed_ms() {
  local bin="$1"
  python3 - "$bin" <<'PY'
import subprocess, sys, time
t0 = time.perf_counter()
p = subprocess.run([sys.argv[1]], capture_output=True, text=True, check=True)
dt = (time.perf_counter() - t0) * 1000.0
print(f"{dt:.2f}|{p.stdout.strip()}")
PY
}

echo "| Benchmark | AKSUM -O0 (ms) | AKSUM -O2 (ms) | AKSUM -O3 (ms) | GCC -O0 (ms) | GCC -O2 (ms) | AKSUM -O2 Size | GCC -O2 Size | Output Match |"
echo "|-----------|----------------|----------------|----------------|--------------|--------------|----------------|--------------|--------------|"

for name in bench_int bench_float bench_vec bench_io; do
  ak_src="${ROOT}/benchmarks/${name}.ak"
  c_src="${ROOT}/benchmarks/${name}.c"
  "$AKSUM" build -O0 --std-dir "$STD" "$ak_src" -o "${TMP}/${name}_ak0" >/dev/null
  "$AKSUM" build -O2 --std-dir "$STD" "$ak_src" -o "${TMP}/${name}_ak2" >/dev/null
  "$AKSUM" build -O3 --std-dir "$STD" "$ak_src" -o "${TMP}/${name}_ak3" >/dev/null
  gcc -O0 "$c_src" -o "${TMP}/${name}_c0"
  gcc -O2 "$c_src" -o "${TMP}/${name}_c2"

  IFS='|' read -r t_ak0 o_ak0 <<<"$(run_timed_ms "${TMP}/${name}_ak0")"
  IFS='|' read -r t_ak2 o_ak2 <<<"$(run_timed_ms "${TMP}/${name}_ak2")"
  IFS='|' read -r t_ak3 o_ak3 <<<"$(run_timed_ms "${TMP}/${name}_ak3")"
  IFS='|' read -r t_c0  o_c0  <<<"$(run_timed_ms "${TMP}/${name}_c0")"
  IFS='|' read -r t_c2  o_c2  <<<"$(run_timed_ms "${TMP}/${name}_c2")"

  sz_ak2=$(stat -c%s "${TMP}/${name}_ak2")
  sz_c2=$(stat -c%s "${TMP}/${name}_c2")

  match="PASS"
  if [[ "$o_ak0" != "$o_c2" || "$o_ak2" != "$o_c2" || "$o_ak3" != "$o_c2" ]]; then
    match="FAIL(${o_ak2}!=${o_c2})"
  fi

  echo "| ${name} | ${t_ak0} | ${t_ak2} | ${t_ak3} | ${t_c0} | ${t_c2} | ${sz_ak2} B | ${sz_c2} B | ${match} (${o_ak2}) |"
done
