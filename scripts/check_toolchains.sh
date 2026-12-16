#!/usr/bin/env bash
set -euo pipefail

JSON_MODE=0
OUT_PATH=""
while [ $# -gt 0 ]; do
  case "$1" in
    --json) JSON_MODE=1; shift ;;
    --out) OUT_PATH="$2"; shift 2 ;;
    *) echo "Usage: $0 [--json] [--out <file.json>]" >&2; exit 1 ;;
  esac
done

python3 - "$JSON_MODE" "$OUT_PATH" <<'PY'
import json, os, platform, shutil, subprocess, sys

json_mode = sys.argv[1] == "1"
out_path = sys.argv[2]

TOOLS = [
    ("gcc", ["gcc", "--version"], "required", "C11 host compiler"),
    ("ar", ["ar", "--version"], "required", "Static archive tool"),
    ("ld", ["ld", "--version"], "required", "System linker"),
    ("readelf", ["readelf", "--version"], "required", "ELF binary verifier"),
    ("strip", ["strip", "--version"], "required", "Symbol stripper"),
    ("node", ["node", "--version"], "required", "Node.js runtime & WASI runner"),
    ("npm", ["npm", "--version"], "required", "NPM CLI"),
    ("python3", ["python3", "--version"], "required", "Python test/packaging helper"),
    ("openssl", ["openssl", "version"], "required", "OpenSSL CLI & crypto verification"),
    ("git", ["git", "--version"], "required", "Git VCS"),
    ("bun", ["bun", "--version"], "optional", "Bun JS runtime"),
    ("clang", ["clang", "--version"], "optional", "LLVM C/IR compiler"),
    ("llc", ["llc", "--version"], "optional", "LLVM static compiler"),
    ("lli", ["lli", "--version"], "optional", "LLVM IR interpreter"),
    ("llvm-config", ["llvm-config", "--version"], "optional", "LLVM toolchain config"),
    ("qemu-aarch64", ["qemu-aarch64", "--version"], "optional", "ARM64 user-mode emulator"),
    ("aarch64-linux-gnu-gcc", ["aarch64-linux-gnu-gcc", "--version"], "optional", "ARM64 GNU cross compiler"),
    ("gdb", ["gdb", "--version"], "optional", "GNU Debugger"),
    ("wasmtime", ["wasmtime", "--version"], "optional", "Standalone WASI runtime"),
    ("wasmer", ["wasmer", "--version"], "optional", "Standalone WASI runtime"),
]

results = []
required_missing = []
for name, cmd, tier, purpose in TOOLS:
    exe = shutil.which(name)
    if not exe:
        results.append({"tool": name, "available": False, "path": None, "version": None, "tier": tier, "purpose": purpose})
        if tier == "required":
            required_missing.append(name)
        continue
    try:
        out = subprocess.check_output(cmd, stderr=subprocess.STDOUT, text=True, timeout=3)
        ver = out.strip().splitlines()[0] if out.strip() else "unknown"
    except Exception:
        ver = "unknown"
    results.append({"tool": name, "available": True, "path": exe, "version": ver, "tier": tier, "purpose": purpose})

display_val = os.environ.get("DISPLAY", "").strip()
wayland_val = os.environ.get("WAYLAND_DISPLAY", "").strip()
gui_display_available = bool(display_val or wayland_val)
git_meta_present = os.path.isdir(".git")

payload = {
    "host": {"os": platform.system().lower(), "arch": platform.machine(), "kernel": platform.release()},
    "requiredMissing": required_missing,
    "guiDisplayAvailable": gui_display_available,
    "displayEnv": display_val or None,
    "gitMetadataPresent": git_meta_present,
    "tools": results,
}

if out_path:
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(payload, f, indent=2)
        f.write("\n")

if json_mode:
    print(json.dumps(payload, indent=2))
else:
    print(f"AKSUM 3.0.1 Toolchain Qualification ({payload['host']['os']}/{payload['host']['arch']}):")
    for r in results:
        tag = "AVAILABLE" if r["available"] else "MISSING  "
        det = f"{r['path']} ({r['version']})" if r["available"] else r["purpose"]
        print(f"  [{tag}] {r['tool']:22s} [{r['tier']:8s}] {det}")
    print(f"  X11/Wayland Display : {'AVAILABLE (' + (display_val or wayland_val) + ')' if gui_display_available else 'UNAVAILABLE (headless)'}")
    print(f"  Git Metadata (.git) : {'PRESENT' if git_meta_present else 'ABSENT in workspace'}")

sys.exit(1 if required_missing else 0)
PY
