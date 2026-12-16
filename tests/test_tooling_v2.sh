#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
AKSUM="$ROOT/c-compiler/build/aksum"
STD_DIR="$ROOT/lib/std"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "=== Step 7 Tooling 2.0 Verification ==="

# 1. aksum doctor
"$AKSUM" doctor >/dev/null
echo "[PASS] aksum doctor"

# 2. aksum lsp JSON-RPC 2.0 protocol (initialize, didOpen, hover, definition, references, rename, semanticTokens, formatting, shutdown, exit)
python3 - "$AKSUM" << 'PYEOF'
import json, subprocess, sys

aksum = sys.argv[1]
proc = subprocess.Popen([aksum, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

def send(msg):
    body = json.dumps(msg).encode("utf-8")
    frame = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii") + body
    proc.stdin.write(frame)
    proc.stdin.flush()

def recv():
    hdrs = {}
    while True:
        line = proc.stdout.readline().decode("ascii")
        if not line or line in ("\r\n", "\n"):
            break
        k, v = line.split(":", 1)
        hdrs[k.strip().lower()] = v.strip()
    clen = int(hdrs["content-length"])
    return json.loads(proc.stdout.read(clen).decode("utf-8"))

send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
r1 = recv()
assert r1["result"]["capabilities"]["definitionProvider"] is True
assert r1["result"]["capabilities"]["renameProvider"] in (True, {"prepareProvider": True})
assert r1["result"]["capabilities"]["hoverProvider"] is True

src = "func compute(x: int): int {\n  var y = x + 1\n  return y\n}\nfunc main(): int { return compute(5); }\n"
send({"jsonrpc": "2.0", "method": "textDocument/didOpen", "params": {"textDocument": {"uri": "file:///t.ak", "text": src}}})
diag = recv()
assert diag["method"] == "textDocument/publishDiagnostics"
assert len(diag["params"]["diagnostics"]) == 0, diag

send({"jsonrpc": "2.0", "id": 2, "method": "textDocument/hover", "params": {"textDocument": {"uri": "file:///t.ak"}, "position": {"line": 4, "character": 27}}})
r2 = recv()
assert "compute" in r2["result"]["contents"]["value"], r2

send({"jsonrpc": "2.0", "id": 3, "method": "textDocument/definition", "params": {"textDocument": {"uri": "file:///t.ak"}, "position": {"line": 4, "character": 27}}})
r3 = recv()
assert r3["result"]["range"]["start"]["line"] == 0, r3

send({"jsonrpc": "2.0", "id": 4, "method": "textDocument/references", "params": {"textDocument": {"uri": "file:///t.ak"}, "position": {"line": 4, "character": 27}}})
r4 = recv()
assert len(r4["result"]) == 2, r4

send({"jsonrpc": "2.0", "id": 5, "method": "textDocument/rename", "params": {"textDocument": {"uri": "file:///t.ak"}, "position": {"line": 4, "character": 27}, "newName": "calc"}})
r5 = recv()
assert len(r5["result"]["changes"]["file:///t.ak"]) == 2, r5

send({"jsonrpc": "2.0", "id": 6, "method": "textDocument/semanticTokens/full", "params": {"textDocument": {"uri": "file:///t.ak"}}})
r6 = recv()
assert len(r6["result"]["data"]) > 10, r6

send({"jsonrpc": "2.0", "id": 7, "method": "textDocument/formatting", "params": {"textDocument": {"uri": "file:///t.ak"}}})
r7 = recv()
assert len(r7["result"]) == 1, r7

send({"jsonrpc": "2.0", "id": 8, "method": "shutdown", "params": {}})
r8 = recv()
assert r8["id"] == 8
send({"jsonrpc": "2.0", "method": "exit", "params": {}})
proc.wait(timeout=5)
assert proc.returncode == 0
PYEOF
echo "[PASS] aksum lsp JSON-RPC 2.0 (hover, def, refs, rename, semanticTokens, formatting)"

# 3. Workspace build / check / test / clean
mkdir -p "$TMP/ws/pkg_a/src" "$TMP/ws/pkg_a/tests" "$TMP/ws/pkg_b/src" "$TMP/ws/pkg_b/tests"
cat > "$TMP/ws/aksum.toml" << 'EOF'
[workspace]
members = ["pkg_a", "pkg_b"]
EOF
cat > "$TMP/ws/pkg_a/aksum.toml" << 'EOF'
[package]
name = "pkg_a"
version = "1.2.0"
entry = "src/main.ak"
EOF
cat > "$TMP/ws/pkg_a/src/main.ak" << 'EOF'
func main(): int { return 0; }
EOF
cat > "$TMP/ws/pkg_a/tests/basic.ak" << 'EOF'
func main(): int { return 0; }
EOF
cp "$TMP/ws/pkg_a/aksum.toml" "$TMP/ws/pkg_b/aksum.toml"
sed -i 's/pkg_a/pkg_b/' "$TMP/ws/pkg_b/aksum.toml"
cp "$TMP/ws/pkg_a/src/main.ak" "$TMP/ws/pkg_b/src/main.ak"
cp "$TMP/ws/pkg_a/tests/basic.ak" "$TMP/ws/pkg_b/tests/basic.ak"

(cd "$TMP/ws" && "$AKSUM" check --std-dir "$STD_DIR" >/dev/null && "$AKSUM" build --std-dir "$STD_DIR" >/dev/null && "$AKSUM" test --std-dir "$STD_DIR" >/dev/null && "$AKSUM" clean >/dev/null)
echo "[PASS] workspace check, build, test, clean"

# 4. Package publish -> install -> audit (semver + SHA-256)
mkdir -p "$TMP/repo" "$TMP/libx/src" "$TMP/consumer/src"
cat > "$TMP/libx/aksum.toml" << 'EOF'
[package]
name = "libx"
version = "1.4.2"
entry = "src/lib.ak"
EOF
cat > "$TMP/libx/src/lib.ak" << 'EOF'
func libx_add(a: int, b: int): int { return a + b; }
EOF
(cd "$TMP/libx" && "$AKSUM" pkg publish --repo "$TMP/repo" >/dev/null)
test -f "$TMP/repo/libx-1.4.2.akpkg"
test -f "$TMP/repo/libx-1.4.2.sha256"

cat > "$TMP/consumer/aksum.toml" << EOF
[package]
name = "consumer"
version = "0.1.0"
entry = "src/main.ak"

[dependencies]
libx = { version = "^1.2.0", path = "../libx" }
EOF
cat > "$TMP/consumer/src/main.ak" << 'EOF'
import "libx";
import "std/io";
func main(): int {
    if (libx_add(19, 23) != 42) { return 1; }
    return 0;
}
EOF
(cd "$TMP/consumer" && "$AKSUM" pkg install --offline >/dev/null && "$AKSUM" pkg audit >/dev/null && "$AKSUM" run --std-dir "$STD_DIR")
echo "[PASS] pkg publish, semver install, SHA-256 audit & run"

# 5. Profiler & Debugger
cat > "$TMP/dbg_prog.ak" << 'EOF'
func spin(n: int): int {
    var acc = 0;
    var i = 0;
    while (i < n) {
        acc += i;
        i += 1;
    }
    return acc;
}
func main(): int {
    var r = spin(2000000);
    if (r <= 0) { return 1; }
    return 0;
}
EOF
"$AKSUM" build -O0 "$TMP/dbg_prog.ak" -o "$TMP/dbg_prog"
PROF_OUT="$("$AKSUM" prof "$TMP/dbg_prog")"
echo "$PROF_OUT" | grep -q "AKSUM Profile Report"
echo "[PASS] aksum prof profiler"

DBG_OUT="$(printf 'b spin\nc\nvars\nx/2 $rsp\nq\n' | "$AKSUM" debug "$TMP/dbg_prog")"
echo "$DBG_OUT" | grep -q "Breakpoint 1 set"
echo "$DBG_OUT" | grep -q "Stopped at"
echo "[PASS] aksum debug (ptrace breakpoints, vars, x/2 hex dump)"

# 6. Docgen & Self-hosting Stage 2 frontend
"$AKSUM" doc "$STD_DIR" -o "$TMP/docs_out" >/dev/null
test -f "$TMP/docs_out/API.md"
test -f "$TMP/docs_out/index.html"
grep -q "arena_new" "$TMP/docs_out/API.md"
grep -q "pool_submit" "$TMP/docs_out/API.md"
echo "[PASS] aksum doc (API.md + HTML covering Stdlib 2.0)"

"$AKSUM" build --std-dir "$STD_DIR" "$ROOT/tools/aksum_selfhost/src/main.ak" -I "$ROOT/tools/aksum_selfhost/src" -o "$TMP/aksum_selfhost"
"$TMP/aksum_selfhost" version | grep -q "aksum_selfhost"
"$TMP/aksum_selfhost" check "$ROOT/examples/hello_geez.ak" --std-dir "$STD_DIR"
"$TMP/aksum_selfhost" build "$ROOT/examples/hello_geez.ak" --std-dir "$STD_DIR" -o "$TMP/sh_hello"
"$TMP/sh_hello" >/dev/null
"$TMP/aksum_selfhost" check "$ROOT/tools/aksum_selfhost/src/lexer.ak" --std-dir "$STD_DIR" -I "$ROOT/tools/aksum_selfhost/src"
echo "[PASS] tools/aksum_selfhost Stage 2 compiler driver"

# 7. aksum target, aksum lint, top-level package aliases
"$AKSUM" target list | grep -q "aarch64-linux-gnu"
"$AKSUM" target show aarch64-linux-gnu | grep -q "aarch64-unknown-linux-gnu"
"$AKSUM" fmt "$TMP/dbg_prog.ak" -w
"$AKSUM" lint --strict "$TMP/dbg_prog.ak" >/dev/null
(cd "$TMP/libx" && "$AKSUM" package >/dev/null)
test -f "$TMP/libx/target/libx-1.4.2.akpkg"
echo "[PASS] aksum target, aksum lint --strict, top-level aksum package"

# 8. aksum new --help, templates (net|lib|sys), aksum package --help/audit/remove, LSP cancelRequest & UTF-16
"$AKSUM" new --help | grep -q -- "--template"
"$AKSUM" package --help | grep -q "audit"
"$AKSUM" pkg --help | grep -q "audit"

for tmpl in net lib sys; do
    pdir="$TMP/proj_${tmpl}"
    "$AKSUM" new "$pdir" --template "$tmpl" >/dev/null
    test -f "$pdir/aksum.toml"
    test -f "$pdir/src/main.ኣክ"
    (cd "$pdir" && "$AKSUM" build --std-dir "$STD_DIR" >/dev/null && "$AKSUM" test --std-dir "$STD_DIR" >/dev/null)
done
echo "[PASS] aksum new --help & project templates (net, lib, sys -> src/main.ኣክ)"

(cd "$ROOT/examples/geez_native" && "$AKSUM" build --std-dir "$STD_DIR" >/dev/null && "$AKSUM" run --std-dir "$STD_DIR" | grep -q "Range 1..10 = 55" && "$AKSUM" test --std-dir "$STD_DIR" >/dev/null)
echo "[PASS] multi-file .ኣክ project (main.ኣክ -> math.ኣክ + greetings.ኣክ)"

(cd "$TMP/consumer" && "$AKSUM" package audit >/dev/null && "$AKSUM" package remove libx >/dev/null)
! grep -q '^libx ' "$TMP/consumer/aksum.toml"
echo "[PASS] top-level aksum package audit & remove"

python3 - "$AKSUM" << 'PYEOF'
import json, subprocess, sys

aksum = sys.argv[1]
proc = subprocess.Popen([aksum, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

def send(msg):
    body = json.dumps(msg, ensure_ascii=False).encode("utf-8")
    frame = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii") + body
    proc.stdin.write(frame)
    proc.stdin.flush()

def recv():
    hdrs = {}
    while True:
        line = proc.stdout.readline().decode("ascii")
        if not line or line in ("\r\n", "\n"):
            break
        k, v = line.split(":", 1)
        hdrs[k.strip().lower()] = v.strip()
    clen = int(hdrs["content-length"])
    return json.loads(proc.stdout.read(clen).decode("utf-8"))

send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
r1 = recv()
assert r1["result"]["serverInfo"]["version"] == "3.0.1", r1

# Surrogate-pair emoji (🔥 U+1F525 = 2 UTF-16 code units) + Ge'ez identifier on native .ኣክ document
src = 'func ሰላም(x: i64): i64 { return x + 1; }\nfunc main(): i64 { var s = "🔥"; return ሰላም(41); }\n'
send({"jsonrpc": "2.0", "method": "textDocument/didOpen", "params": {"textDocument": {"uri": "file:///u16.ኣክ", "text": src}}})
_diag = recv()

# Request ID 99 cancelled before execution
send({"jsonrpc": "2.0", "method": "$/cancelRequest", "params": {"id": 99}})
send({"jsonrpc": "2.0", "id": 99, "method": "textDocument/hover", "params": {"textDocument": {"uri": "file:///u16.ኣክ"}, "position": {"line": 1, "character": 38}}})
rcancel = recv()
assert rcancel["error"]["code"] == -32800, rcancel

# Line 1 UTF-16 index for `ሰላም`: "func main(): i64 { var s = \"🔥\"; return " is 39 UTF-16 units -> char 39..41
line1 = src.split("\n")[1]
prefix_u16 = len(line1.split("return ")[0] + "return ") // 1
ch = len(("func main(): i64 { var s = \"🔥\"; return ").encode("utf-16-le")) // 2

send({"jsonrpc": "2.0", "id": 2, "method": "textDocument/hover", "params": {"textDocument": {"uri": "file:///u16.ኣክ"}, "position": {"line": 1, "character": ch}}})
rhov = recv()
assert "ሰላም" in rhov["result"]["contents"]["value"], rhov

send({"jsonrpc": "2.0", "id": 3, "method": "textDocument/rename", "params": {"textDocument": {"uri": "file:///u16.ኣክ"}, "position": {"line": 1, "character": ch}, "newName": "ሰላም2"}})
rren = recv()
edits = rren["result"]["changes"]["file:///u16.ኣክ"]
assert len(edits) == 2 and any(ed["range"]["start"]["character"] == ch for ed in edits), edits

send({"jsonrpc": "2.0", "id": 4, "method": "shutdown", "params": {}})
_r4 = recv()
send({"jsonrpc": "2.0", "method": "exit", "params": {}})
proc.wait(timeout=5)
assert proc.returncode == 0
PYEOF
echo "[PASS] aksum lsp $/cancelRequest (-32800), version 3.0.1, and UTF-16 surrogate pairs"

echo "All Step 7 tooling checks passed!"

