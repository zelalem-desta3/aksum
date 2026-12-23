#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LINUX_AKSUM="${LINUX_AKSUM:-$ROOT/c-compiler/build-linux/aksum}"
WIN_AKSUM="${WIN_AKSUM:-$ROOT/c-compiler/build-win64/aksum.exe}"
OBJDUMP="${OBJDUMP:-x86_64-w64-mingw32-objdump}"
WINE="${WINE:-/usr/lib/wine/wine64}"

TMP="$(mktemp -d "${TMPDIR:-/tmp}/ak_winpe_XXXXXX")"
WP="$TMP/wp"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$WP" "$TMP/src" "$TMP/out"

PASS=0
FAIL=0

note_pass() { echo "[PASS] $1"; PASS=$((PASS + 1)); }
note_fail() { echo "[FAIL] $1"; FAIL=$((FAIL + 1)); }

run_wine() {
  WINEDEBUG=-all WINEPREFIX="$WP" "$WINE" "$@"
}

# Warm up Wine prefix silently
WINEDEBUG=-all WINEPREFIX="$WP" "$WINE" "$WIN_AKSUM" --version >/dev/null 2>&1 || true

check_pe_headers() {
  local exe="$1"
  local label="$2"
  local hdr
  hdr="$("$OBJDUMP" -f -p "$exe" 2>&1)"
  if echo "$hdr" | grep -q "file format pei-x86-64" &&
     echo "$hdr" | grep -q "Magic.*020b" &&
     echo "$hdr" | grep -q "Subsystem.*00000003" &&
     echo "$hdr" | grep -q "DllCharacteristics.*00000160" &&
     echo "$hdr" | grep -q "DLL Name: KERNEL32.dll" &&
     echo "$hdr" | grep -q "DLL Name: msvcrt.dll" &&
     echo "$hdr" | grep -q "_snprintf"; then
    note_pass "PE32+ headers/imports valid: $label"
  else
    note_fail "PE32+ headers/imports invalid: $label"
    echo "$hdr" | head -n 60
  fi

  local rel
  rel="$("$OBJDUMP" -s -j .reloc "$exe" 2>&1)"
  if echo "$rel" | grep -q "00a0"; then
    note_pass "PE32+ .reloc DIR64 present: $label"
  else
    note_fail "PE32+ .reloc DIR64 missing: $label"
    echo "$rel"
  fi
}

check_aksum_exe_static_imports() {
  local hdr
  hdr="$("$OBJDUMP" -p "$WIN_AKSUM" 2>&1)"
  local dlls
  dlls="$(echo "$hdr" | awk '/DLL Name:/{print $3}' | sort -u | tr '\n' ' ')"
  echo "aksum.exe DLL imports: $dlls"
  if echo "$dlls" | grep -qE "msys-|cygwin|libgcc|libstdc\+\+|libwinpthread"; then
    note_fail "aksum.exe unexpectedly depends on non-system DLLs: $dlls"
  else
    note_pass "aksum.exe depends only on built-in Windows DLLs ($dlls)"
  fi
}

compile_and_verify() {
  local name="$1"
  local src="$2"
  local expected_out="$3"
  local expected_rc="${4:-0}"
  local stdin_data="${5:-}"
  shift 5 || true
  local args=("$@")

  local exe_cross="$TMP/out/${name}_cross.exe"
  local exe_win="$TMP/out/${name}_win.exe"

  if ! "$LINUX_AKSUM" build --target x86_64-pc-windows-gnu "$src" -o "$exe_cross"; then
    note_fail "$name: Linux cross-compile failed"
    return
  fi

  local wsrc="Z:${src//\//\\}"
  local wout="Z:${exe_win//\//\\}"
  if ! run_wine "$WIN_AKSUM" build "$wsrc" -o "$wout" >/dev/null 2>&1; then
    note_fail "$name: native aksum.exe (Wine) compile failed"
    return
  fi

  local h1 h2
  h1="$(sha256sum "$exe_cross" | awk '{print $1}')"
  h2="$(sha256sum "$exe_win" | awk '{print $1}')"
  if [ "$h1" = "$h2" ]; then
    note_pass "$name: reproducible PE32+ ($h1)"
  else
    note_fail "$name: cross ($h1) vs win ($h2) SHA-256 mismatch"
  fi

  local out="" rc=0
  set +e
  if [ -n "$stdin_data" ]; then
    out="$(printf '%s' "$stdin_data" | run_wine "$exe_cross" "${args[@]}" 2>&1)"
    rc=$?
  else
    out="$(run_wine "$exe_cross" "${args[@]}" 2>&1)"
    rc=$?
  fi
  set -e
  out="$(printf '%s' "$out" | tr -d '\r')"

  if [ "$rc" -ne "$expected_rc" ]; then
    note_fail "$name: expected exit $expected_rc, got $rc (out='$out')"
    return
  fi
  if [ -n "$expected_out" ] && ! printf '%s' "$out" | grep -Fq "$expected_out"; then
    note_fail "$name: output missing '$expected_out' (got='$out')"
    return
  fi
  note_pass "$name: Wine execution OK (exit=$rc)"
}

echo "=== Gate 1: aksum.exe PE32+ & DLL Audit ==="
check_aksum_exe_static_imports

# 1. Ge'ez filename, Unicode output, exit code
cat > "$TMP/src/ሰላም.ኣክ" << 'EOF'
ተግባር ዋና(): int {
    አትም("ሰላም ዓለም! AKSUM PE32+")
    ተመለስ 42
}
EOF
compile_and_verify "geez_hello" "$TMP/src/ሰላም.ኣክ" "ሰላም ዓለም! AKSUM PE32+" 42
check_pe_headers "$TMP/out/geez_hello_cross.exe" "geez_hello_cross.exe"

# 2. Win64 ABI: 7 integer args (4 regs + 3 stack above 32B shadow space) + deep recursion
cat > "$TMP/src/abi_args_rec.ኣክ" << 'EOF'
ተግባር ድምር7(ሀ: int, b: int, c: int, d: int, e: int, f: int, g: int): int {
    ተመለስ ሀ * 1 + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7
}

ተግባር ፋክት(num: int): int {
    ከሆነ num <= 1 {
        ተመለስ 1
    }
    ተመለስ num * ፋክት(num - 1)
}

ተግባር ዋና(): int {
    ለውጥ ኤ = ድምር7(1, 2, 3, 4, 5, 6, 7)
    ለውጥ ኤፍ = ፋክት(10)
    አትም("sum7=", ኤ, "fact10=", ኤፍ)
    ከሆነ ኤ == 140 && ኤፍ == 3628800 {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "abi_args_rec" "$TMP/src/abi_args_rec.ኣክ" "sum7= 140 fact10= 3628800" 0

# 3. Floating point (XMM0-XMM3 args, return, arithmetic, sqrt, casts)
cat > "$TMP/src/floats.ኣክ" << 'EOF'
ተግባር ቅልቅል(a: float, b: float, c: float, d: float): float {
    ተመለስ (a + b) * (c - d)
}

ተግባር ዋና(): int {
    ለውጥ r = ቅልቅል(1.5, 2.5, 10.0, 2.5)
    ለውጥ s = __ak_sqrt(81.0)
    አትም("r=", r, "sqrt=", s)
    ከሆነ r == 30.0 && s == 9.0 {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "floats" "$TMP/src/floats.ኣክ" "r= 30 sqrt= 9" 0

# 4. Strings (concat, Ge'ez UTF-8 len vs byte_len, char_at, eq)
cat > "$TMP/src/strings.ኣክ" << 'EOF'
ተግባር ዋና(): int {
    ለውጥ s1 = "ሰላም"
    ለውጥ s2 = " አክሱም"
    ለውጥ s3 = s1 + s2
    ለውጥ blen = __ak_str_byte_len(s1)
    ለውጥ clen = len(s1)
    ለውጥ ch0 = s1[0]
    ለውጥ ch2 = s1[2]
    አትም("cat=", s3, "blen=", blen, "clen=", clen, "ch0=", ch0, "ch2=", ch2)
    ከሆነ s3 == "ሰላም አክሱም" && blen == 9 && clen == 3 {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "strings" "$TMP/src/strings.ኣክ" "cat= ሰላም አክሱም blen= 9 clen= 3 ch0= ሰ ch2= ም" 0

# 5. Arrays (push past initial capacity, get, set, len) + Structs + Globals
cat > "$TMP/src/agg_globals.ኣክ" << 'EOF'
መዋቅር ነጥብ {
    x: int
    y: int
}

ለውጥ ቆጣሪ: int = 10

ተግባር ጨምር_ቆጣሪ(v: int): int {
    ቆጣሪ = ቆጣሪ + v
    ተመለስ ቆጣሪ
}

ተግባር ዋና(): int {
    ለውጥ arr = [1, 2, 3]
    ለውጥ i = 4
    while i <= 12 {
        push(arr, i)
        i = i + 1
    }
    arr[0] = 100
    ለውጥ p = ነጥብ { x: 7, y: 13 }
    p.x = 20
    ለውጥ g = ጨምር_ቆጣሪ(5)
    አትም("len=", len(arr), "a0=", arr[0], "a11=", arr[11], "px=", p.x, "py=", p.y, "g=", g)
    ከሆነ len(arr) == 12 && arr[0] == 100 && arr[11] == 12 && p.x == 20 && p.y == 13 && g == 15 {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "agg_globals" "$TMP/src/agg_globals.ኣክ" "len= 12 a0= 100 a11= 12 px= 20 py= 13 g= 15" 0

# 6. Function pointers & indirect call
cat > "$TMP/src/fn_ptr.ኣክ" << 'EOF'
ተግባር እጥፍ(x: int): int {
    ተመለስ x * 2
}

ተግባር ዋና(): int {
    ለውጥ f: fn(int) -> int = እጥፍ
    ለውጥ v = f(21)
    አትም("fp=", v)
    ከሆነ v == 42 {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "fn_ptr" "$TMP/src/fn_ptr.ኣክ" "fp= 42" 0

# 7. Division by zero runtime error -> exit 1
cat > "$TMP/src/div_zero.ኣክ" << 'EOF'
ተግባር ዋና(): int {
    ለውጥ d = 0
    ለውጥ r = 10 / d
    አትም(r)
    ተመለስ 0
}
EOF
compile_and_verify "div_zero" "$TMP/src/div_zero.ኣክ" "division by zero" 1

# 8. Unicode/Ge'ez filename file_write + file_read round-trip
cat > "$TMP/src/file_io.ኣክ" << EOF
ተግባር ዋና(): int {
    ለውጥ p = "Z:${TMP//\//\\\\}\\\\መረጃ_ፋይል.txt"
    ለውጥ ok = file_write(p, "ሰላም_ከፋይል_2026")
    ለውጥ data = file_read(p)
    አትም("ok=", ok, "data=", data)
    ከሆነ ok == 1 && data == "ሰላም_ከፋይል_2026" {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "file_io" "$TMP/src/file_io.ኣክ" "ok= 1 data= ሰላም_ከፋይል_2026" 0

# 9. stdin read_line
cat > "$TMP/src/stdin_io.ኣክ" << 'EOF'
ተግባር ዋና(): int {
    ለውጥ line = read_line()
    አትም("GOT:", line)
    ተመለስ 0
}
EOF
compile_and_verify "stdin_io" "$TMP/src/stdin_io.ኣክ" "GOT: ሰላም-ግቤት" 0 $'ሰላም-ግቤት\r\n'

# 10. CLI argc / argv with Unicode arg
cat > "$TMP/src/args_cli.ኣክ" << 'EOF'
ተግባር ዋና(): int {
    ለውጥ n = __ak_argc()
    ለውጥ a1 = __ak_argv(1)
    ለውጥ a2 = __ak_argv(2)
    አትም("argc=", n, "a1=", a1, "a2=", a2)
    ከሆነ n >= 3 && a1 == "ሰላም" && a2 == "123" {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "args_cli" "$TMP/src/args_cli.ኣክ" "a1= ሰላም a2= 123" 0 "" "ሰላም" "123"

# 11. Multi-file Ge'ez example (examples/geez_native/src/main.ኣክ)
compile_and_verify "geez_native_example" "$ROOT/examples/geez_native/src/main.ኣክ" "ሰላም አክሱም! | AKSUM Native (.ኣክ) | Range 1..10 = 55 | 5! = 120" 0

# 12. Win32 threads & atomics (shared heap cell)
cat > "$TMP/src/threads_atomics.ኣክ" << 'EOF'
ተግባር worker(cell: int): int {
    __ak_atomic_add(cell, 21)
    ተመለስ 10
}

ተግባር ዋና(): int {
    ለውጥ cell = __ak_alloc(8)
    __ak_atomic_store(cell, 0)
    ለውጥ t1 = __ak_thread_spawn(worker, cell)
    ለውጥ t2 = __ak_thread_spawn(worker, cell)
    ለውጥ r1 = __ak_thread_join(t1)
    ለውጥ r2 = __ak_thread_join(t2)
    ለውጥ total = __ak_atomic_load(cell)
    ለውጥ old = __ak_atomic_cas(cell, 42, 99)
    ለውጥ after = __ak_atomic_load(cell)
    __ak_free(cell)
    አትም("total=", total, "old=", old, "after=", after, "rsum=", r1 + r2)
    ከሆነ total == 42 && old == 42 && after == 99 && (r1 + r2) == 20 {
        ተመለስ 0
    }
    ተመለስ 1
}
EOF
compile_and_verify "threads_atomics" "$TMP/src/threads_atomics.ኣክ" "total= 42 old= 42 after= 99 rsum= 20" 0

echo ""
echo "========================================"
echo "Windows PE32+ Suite Summary: PASS=$PASS FAIL=$FAIL"
echo "========================================"
test "$FAIL" -eq 0
