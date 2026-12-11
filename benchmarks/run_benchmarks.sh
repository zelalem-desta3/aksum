#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
AKSUM="${ROOT}/c-compiler/build/aksum"
STD="${ROOT}/lib/std"
RUNS="${AKSUM_BENCH_RUNS:-5}"
TMP="$(mktemp -d /tmp/ak_bench_XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

measure_cmd_ms() {
  python3 - "$1" <<'PY'
import shlex, subprocess, sys, time
cmd = shlex.split(sys.argv[1])
t0 = time.perf_counter()
subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
print(f"{(time.perf_counter() - t0) * 1000.0:.2f}")
PY
}

measure_bin_stats() {
  local bin="$1"
  local runs="$2"
  python3 - "$bin" "$runs" <<'PY'
import math, resource, statistics, subprocess, sys, time
bin_path = sys.argv[1]
runs = int(sys.argv[2])

# Warmup
p = subprocess.run([bin_path], capture_output=True, text=True, check=True)
expected_out = p.stdout.strip()

times = []
for _ in range(runs):
    t0 = time.perf_counter()
    r = subprocess.run([bin_path], capture_output=True, text=True, check=True)
    dt = (time.perf_counter() - t0) * 1000.0
    if r.stdout.strip() != expected_out:
        raise RuntimeError(f"Output drift inside runs: {r.stdout.strip()} vs {expected_out}")
    times.append(dt)

times.sort()
med = statistics.median(times)
p95_idx = min(len(times) - 1, max(0, math.ceil(0.95 * len(times)) - 1))
p95 = times[p95_idx]
rss_kb = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
print(f"{med:.2f}|{p95:.2f}|{rss_kb}|{expected_out}")
PY
}

echo "AKSUM 2.1 Benchmark Suite (warmup=1, runs=${RUNS}, arch=$(uname -m))"
echo "| Benchmark | Compile -O2 (ms) | AKSUM -O0 Med (ms) | AKSUM -O2 Med / p95 (ms) | AKSUM -O3 Med (ms) | GCC -O2 Med (ms) | Peak RSS (KB) | AKSUM -O2 Size | GCC -O2 Size | Match |"
echo "|-----------|------------------|--------------------|--------------------------|--------------------|------------------|---------------|----------------|--------------|-------|"

gate_failures=0

for name in bench_int bench_float bench_vec bench_io; do
  ak_src="${ROOT}/benchmarks/${name}.ak"
  c_src="${ROOT}/benchmarks/${name}.c"

  t_compile=$(python3 - "$AKSUM" "$STD" "$ak_src" "${TMP}/${name}_ak2" <<'PY'
import subprocess, sys, time
ak, std, src, out = sys.argv[1:5]
t0 = time.perf_counter()
subprocess.run([ak, "build", "-O2", "--std-dir", std, src, "-o", out], check=True, stdout=subprocess.DEVNULL)
print(f"{(time.perf_counter() - t0) * 1000.0:.2f}")
PY
)
  "$AKSUM" build -O0 --std-dir "$STD" "$ak_src" -o "${TMP}/${name}_ak0" >/dev/null
  "$AKSUM" build -O3 --std-dir "$STD" "$ak_src" -o "${TMP}/${name}_ak3" >/dev/null
  gcc -O2 "$c_src" -o "${TMP}/${name}_c2"

  IFS='|' read -r med_ak0 _p95_ak0 _rss0 o_ak0 <<<"$(measure_bin_stats "${TMP}/${name}_ak0" "$RUNS")"
  IFS='|' read -r med_ak2 p95_ak2 rss_ak2 o_ak2 <<<"$(measure_bin_stats "${TMP}/${name}_ak2" "$RUNS")"
  IFS='|' read -r med_ak3 _p95_ak3 _rss3 o_ak3 <<<"$(measure_bin_stats "${TMP}/${name}_ak3" "$RUNS")"
  IFS='|' read -r med_c2  _p95_c2  _rssc o_c2  <<<"$(measure_bin_stats "${TMP}/${name}_c2" "$RUNS")"

  sz_ak2=$(stat -c%s "${TMP}/${name}_ak2")
  sz_c2=$(stat -c%s "${TMP}/${name}_c2")

  match="PASS"
  if [[ "$o_ak0" != "$o_c2" || "$o_ak2" != "$o_c2" || "$o_ak3" != "$o_c2" ]]; then
    match="FAIL(${o_ak2}!=${o_c2})"
    gate_failures=$((gate_failures + 1))
  fi
  if python3 -c "import sys; sys.exit(0 if float('${t_compile}') <= 2000.0 else 1)"; then :; else
    match="REGRESS_COMPILE"
    gate_failures=$((gate_failures + 1))
  fi

  echo "| ${name} | ${t_compile} | ${med_ak0} | ${med_ak2} / ${p95_ak2} | ${med_ak3} | ${med_c2} | ${rss_ak2} | ${sz_ak2} B | ${sz_c2} B | ${match} (${o_ak2}) |"
done

# Incremental cache hit latency check on apps/01_task_cli copy
cp -a "${ROOT}/apps/01_task_cli" "${TMP}/inc_proj"
rm -rf "${TMP}/inc_proj/.aksum/cache" "${TMP}/inc_proj/target"
cold_ms=$(python3 - "${AKSUM}" "${TMP}/inc_proj" <<'PY'
import subprocess, sys, time
ak, wd = sys.argv[1:3]
t0 = time.perf_counter()
subprocess.run([ak, "build"], cwd=wd, check=True, stdout=subprocess.DEVNULL)
print(f"{(time.perf_counter() - t0) * 1000.0:.2f}")
PY
)
cached_ms=$(python3 - "${AKSUM}" "${TMP}/inc_proj" <<'PY'
import subprocess, sys, time
ak, wd = sys.argv[1:3]
t0 = time.perf_counter()
subprocess.run([ak, "build"], cwd=wd, check=True, stdout=subprocess.DEVNULL)
print(f"{(time.perf_counter() - t0) * 1000.0:.2f}")
PY
)
echo ""
echo "Incremental Cache Check (01_task_cli): cold=${cold_ms} ms, cached=${cached_ms} ms"
if ! python3 -c "import sys; sys.exit(0 if float('${cached_ms}') <= 500.0 else 1)"; then
  echo "Regression gate failed: cached build ${cached_ms} ms > 500 ms" >&2
  gate_failures=$((gate_failures + 1))
fi

if [ "$gate_failures" -ne 0 ]; then
  echo "BENCHMARK REGRESSION GATES FAILED ($gate_failures)" >&2
  exit 1
fi
echo "All benchmark regression gates PASSED."
