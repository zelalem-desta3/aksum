#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
AKSUM="${ROOT}/c-compiler/build/aksum"
STD="${ROOT}/lib/std"
RUNS="${AKSUM_BENCH_RUNS:-5}"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/ak_bench_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

measure_cmd_med_ms() {
  local runs="$1"
  shift
  python3 - "$runs" "$@" <<'PY'
import statistics, subprocess, sys, time
runs = int(sys.argv[1])
cmd = sys.argv[2:]
subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
times = []
for _ in range(runs):
    t0 = time.perf_counter()
    subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    times.append((time.perf_counter() - t0) * 1000.0)
print(f"{statistics.median(times):.2f}")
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

echo "AKSUM 3.0.1 Benchmark Suite (warmup=1, runs=${RUNS}, arch=$(uname -m))"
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

# Compiler pipeline stages on benchmarks/bench_int.ak
comp_startup_ms=$(measure_cmd_med_ms "$RUNS" "$AKSUM" version)
comp_check_ms=$(measure_cmd_med_ms "$RUNS" "$AKSUM" check --std-dir "$STD" "${ROOT}/benchmarks/bench_int.ak")
comp_obj_o2_ms=$(measure_cmd_med_ms "$RUNS" "$AKSUM" build -c -O2 --std-dir "$STD" "${ROOT}/benchmarks/bench_int.ak" -o "${TMP}/bench_int.o")
comp_link_o2_ms=$(measure_cmd_med_ms "$RUNS" "$AKSUM" build -O2 --std-dir "$STD" "${ROOT}/benchmarks/bench_int.ak" -o "${TMP}/bench_int_link")

# Startup & size check on examples/hello_geez.ak
"$AKSUM" build -O2 --std-dir "$STD" "${ROOT}/examples/hello_geez.ak" -o "${TMP}/hello_geez" >/dev/null
IFS='|' read -r hello_med hello_p95 hello_rss _hello_out <<<"$(measure_bin_stats "${TMP}/hello_geez" "$RUNS")"
hello_sz=$(stat -c%s "${TMP}/hello_geez")

# LSP initialize + hover latency check
lsp_ms=$(python3 - "$AKSUM" "$STD" "${ROOT}" <<'PY'
import json, os, subprocess, sys, time
ak, std, root = sys.argv[1:4]
env = os.environ.copy()
env["AKSUM_STD_DIR"] = std
def frame(obj):
    b = json.dumps(obj).encode("utf-8")
    return f"Content-Length: {len(b)}\r\n\r\n".encode("ascii") + b

payload = (
    frame({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"rootUri": f"file://{root}"}})
    + frame({"jsonrpc": "2.0", "method": "initialized", "params": {}})
    + frame({"jsonrpc": "2.0", "method": "textDocument/didOpen", "params": {"textDocument": {"uri": "file:///bench.ak", "languageId": "aksum", "version": 1, "text": "func add1(x: i64) -> i64 { return x + 1 }\nfunc main() -> i32 { return add1(2) as i32 }\n"}}})
    + frame({"jsonrpc": "2.0", "id": 2, "method": "textDocument/hover", "params": {"textDocument": {"uri": "file:///bench.ak"}, "position": {"line": 1, "character": 29}}})
    + frame({"jsonrpc": "2.0", "id": 3, "method": "shutdown", "params": {}})
    + frame({"jsonrpc": "2.0", "method": "exit", "params": {}})
)
t0 = time.perf_counter()
subprocess.run([ak, "lsp"], input=payload, capture_output=True, check=True, env=env)
print(f"{(time.perf_counter() - t0) * 1000.0:.2f}")
PY
)

# Studio Vite bundle build latency (written into TMP so dist/AKSUM is untouched)
studio_ms=$(python3 - "$ROOT" "${TMP}/studio_dist" <<'PY'
import subprocess, sys, time
root, outdir = sys.argv[1:3]
t0 = time.perf_counter()
subprocess.run(["npx", "vite", "build", "--outDir", outdir], cwd=root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
print(f"{(time.perf_counter() - t0) * 1000.0:.2f}")
PY
)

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
echo "Compiler Pipeline (bench_int.ak)     : startup=${comp_startup_ms} ms, check(lex+parse+sema)=${comp_check_ms} ms, obj(-c -O2)=${comp_obj_o2_ms} ms, full_link(-O2)=${comp_link_o2_ms} ms"
echo "Startup Check (hello_geez -O2)       : med=${hello_med} ms, p95=${hello_p95} ms, rss=${hello_rss} KB, size=${hello_sz} B"
echo "LSP Session Latency (init+hover+exit): ${lsp_ms} ms"
echo "Studio Vite Build Latency            : ${studio_ms} ms"
echo "Incremental Cache Check (01_task_cli): cold=${cold_ms} ms, cached=${cached_ms} ms"

if ! python3 -c "import sys; sys.exit(0 if float('${cached_ms}') <= 500.0 else 1)"; then
  echo "Regression gate failed: cached build ${cached_ms} ms > 500 ms" >&2
  gate_failures=$((gate_failures + 1))
fi
if ! python3 -c "import sys; sys.exit(0 if float('${lsp_ms}') <= 2000.0 else 1)"; then
  echo "Regression gate failed: LSP roundtrip ${lsp_ms} ms > 2000 ms" >&2
  gate_failures=$((gate_failures + 1))
fi

if [ "$gate_failures" -ne 0 ]; then
  echo "BENCHMARK REGRESSION GATES FAILED ($gate_failures)" >&2
  exit 1
fi
echo "All benchmark regression gates PASSED."
