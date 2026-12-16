# Security Summary

**Reviewed Files**: 14
**Issues Resolved**: 8

### Issues Resolved
| Area | File | Line | What Was Happening | Impact | Status | How It Was Fixed |
|---|---|---|---|---|---|---|
| Unbounded File Reads on Directories & Special Files | `c-compiler/runtime/runtime.c` | 506 | `aksum_rt_file_read` used `fseek`/`ftell` without verifying that the descriptor was a regular file or bounding size. | High | Fixed | Replaced with `fstat` checking `S_ISREG(st.st_mode)` and bounding reads to 256 MiB. |
| Standalone x86-64 File Read Lacked File-Type & Size Guard | `c-compiler/src/rt_x86_64.c` | 2157 | `lbl_file_read` sought directly with `lseek(fd, 0, SEEK_END)` without verifying a regular file or upper bound. | High | Fixed | Added Linux `sys_fstat` check enforcing `S_ISREG` (`0x8000`) and `0 <= st_size <= 64 MiB`. |
| Compiler Tooling File Loaders Missing `S_ISREG` / Bounds | `c-compiler/src/elf_obj.c`, `linker.c`, `dap.c`, `pkg.c`, `lsp.c` | 631 / 758 / 282 / 197 / 167 | Binary/script readers relied on seek-to-end size without rejecting directories/FIFOs or oversized reads. | Medium | Fixed | Enforced `fstat` regular-file verification and strict upper bounds across object, linker, DAP, package, and LSP loaders. |
| HTTP Response Header Injection & Unclamped Status | `lib/std/net.ak` | 1162 | `http_response` interpolated `status_text` and `content_type` directly and allowed out-of-range status codes. | High | Fixed | Added `_http_sanitize_header_val` to strip control/CR/LF bytes and clamped status codes to `100..599`. |
| Malformed HTTP Request Line & Unbounded Socket Recv | `lib/std/net.ak` | 1130 | `http_parse_request` accepted control characters in request lines/targets; `net_recv`/`net_tls_recv` lacked allocation caps. | High | Fixed | Added `_http_has_ctl` rejection for request lines/targets and capped `net_recv`/`net_tls_recv` at 64 MiB. |
| Cross-Origin Studio Mutations & Missing Optional Auth | `server.ts` | 980 | Studio mutating endpoints lacked origin/fetch-site enforcement, bearer auth option, and full error-path sanitization. | High | Fixed | Added `apiSecurityGuard` (`Sec-Fetch-Site` + `Origin` checks, timing-safe `AKSUM_STUDIO_TOKEN`, security headers) and `sanitizeErrorMessage`. |
| Broken Symlink Escape & Unthrottled Compiler Spawns | `server.ts` | 160 | `resolveConfinedPath` relied only on `existsSync`, and concurrent compiler endpoints lacked spawn limits. | Medium | Fixed | Switched to `lstatSync`-aware `pathOrLstatExists` symlink walk and enforced `MAX_CONCURRENT_CMDS = 6`. |
| Prototype-Key & Symlink Checks in Package Registry | `tools/pkg_registry/server.ts` | 93 | Package index and directory lookup did not guard reserved JS property names or symlinked package directories. | Medium | Fixed | Rejected `__proto__`, `constructor`, and `prototype` keys, added `lstatSync` symlink rejection, and tightened base64 payload checks. |

### Safeguards Verified
| Area | File | How It's Protected |
|---|---|---|
| Studio Terminal Allowlist | `server.ts` | Permits only bounded read/toolchain commands (`help`, `pwd`, `ls`, `cat`, `aksum`), validates `--target`/`--backend`, forbids `-o`/`--std-dir`, and confines file arguments inside `.studio_workspace`. |
| Package Signature & Hash Trust | `c-compiler/src/pkg.c` | Enforces SHA-256 checksums, Ed25519 signature verification, revoked/trusted key ring checks, and TOFU publisher continuity in `tools/pkg_registry/server.ts`. |
| WebAssembly Memory & Bounds | `c-compiler/src/codegen_wasm.c` | Emits bounded linear-memory modules (`wasm32` and `wasm32-wasi`) validated by `tests/wasm_e2e.test.mjs` and `WebAssembly.validate`. |
| Backtrace Frame Bound | `c-compiler/runtime/runtime.c` | Halts stack unwinding if frame pointer deltas exceed `0x1000000u` or drop monotonically, preventing out-of-bounds reads during crash diagnostics. |

---

## PoC Verification

### 1. HTTP CRLF / Control Character Injection & Allocation Bounds (`lib/std/net.ak`)

#### Summary
| Field | Value |
|---|---|
| Issue Type | HTTP Response Header Splitting & Malformed Request Line Acceptance |
| Impact | High |
| Affected File | `lib/std/net.ak:1162` |
| Test Scenario | `http_response(200, "OK\r\nX-Evil: 1", "text/plain\nSet-Cookie: bad", "hello")`, `http_response(9999, ...)`, `http_parse_request("GET /bad\x07path HTTP/1.1\r\n\r\n")`, and `net_recv(-1, 2147483647)` |

#### How It Was Fixed
Added `_http_sanitize_header_val` to strip all bytes `< 32` or `127` from HTTP status text and `Content-Type`, clamped status codes outside `100..599` to `500`, rejected control characters in `http_parse_request`, and capped socket receive buffers at 64 MiB.

#### Step-by-Step Trace
| Step | What Happens in the Code | Outcome |
|---|---|---|
| 1 | `test_v301_opt_parity_and_runtime_hardening` compiles and runs `net_sec.ak` linked against `lib/std/net.ak` | Inputs reach `http_response`, `http_parse_request`, and `net_recv` |
| 2 | `_http_sanitize_header_val` strips `\r` and `\n`; status `9999` clamps to `500`; `_http_has_ctl` returns `true` for `\x07` | Injected header lines are never emitted, `bad_req` returns `0`, and `net_recv(-1, 2147483647)` returns `""` |
| 3 | Executed in `c-compiler/build/test_compiler` and `c-compiler/build/test_compiler_san` | **Handled Safely (Exit code 0, ASan/UBSan clean)** |

#### Conclusion
**Fix Verified** - Neither CRLF header splitting, out-of-range HTTP status codes, control-byte request smuggling, nor unbounded receive allocation can occur.

---

### 2. Directory Read & Non-Regular File Guard (`c-compiler/runtime/runtime.c`, `c-compiler/src/rt_x86_64.c`)

#### Summary
| Field | Value |
|---|---|
| Issue Type | Unsafe Non-Regular File Size Calculation |
| Impact | High |
| Affected File | `c-compiler/runtime/runtime.c:506`, `c-compiler/src/rt_x86_64.c:2157` |
| Test Scenario | Calling `aksum_rt_file_read(tmp_dir)` and standalone ELF64 `file_read(tmp_dir)` on a directory path |

#### How It Was Fixed
Both the C runtime library and standalone x86-64 machine-code runtime inspect `fstat` mode bits (`S_ISREG` / `0x8000`) and enforce upper size bounds before allocating and reading.

#### Step-by-Step Trace
| Step | What Happens in the Code | Outcome |
|---|---|---|
| 1 | `fs_guard.ak` invokes `file_read(tmp_dir)` on a directory and `file_read(f_ok)` on `"safe-io"` | Enters `sys_fstat` guard in `lbl_file_read` (`rt_x86_64.c:2157`) |
| 2 | `(st_mode & 0xF000) != 0x8000` triggers cleanup and returns `""`; regular file proceeds cleanly | Directory returns empty string without oversized allocation |
| 3 | Verified across both `test_compiler` (`-O2`) and `test_compiler_san` (ASan/UBSan) | **Handled Safely (Exit code 0)** |

#### Conclusion
**Fix Verified** - Reading directories or special files cleanly returns an empty string without undefined seeks or large allocations.

---

### 3. Studio API Path Confinement, Cross-Origin Guard & Token Auth (`server.ts`)

#### Summary
| Field | Value |
|---|---|
| Issue Type | Workspace Symlink Escape, Cross-Site Request Forgery, and Unauthenticated Mutations |
| Impact | High |
| Affected File | `server.ts:160`, `server.ts:980` |
| Test Scenario | `GET /api/file?path=../../etc/passwd`, `GET /api/file?path=escape_link` (symlink to `/etc/passwd`), `POST /api/check` with `Origin: https://evil.example` and `Sec-Fetch-Site: cross-site`, disallowed terminal commands (`bash -c id`, `-o`, `--std-dir`), and mutating `POST /api/fmt` without/with `AKSUM_STUDIO_TOKEN` |

#### How It Was Fixed
`resolveConfinedPath` resolves existing ancestor links via `lstatSync` + `realpathSync` to reject workspace escapes even through broken symlinks, `apiSecurityGuard` blocks cross-origin/cross-site mutations and enforces timing-safe bearer auth when `AKSUM_STUDIO_TOKEN` is configured, and `/api/terminal` enforces an explicit flag/command allowlist.

#### Step-by-Step Trace
| Step | What Happens in the Code | Outcome |
|---|---|---|
| 1 | Requests arrive in `tests/test_studio_e2e.mjs` against live Studio instances (`PORT=3198`, `PORT=3199`) | Cross-origin (`https://evil.example`), `Sec-Fetch-Site: cross-site`, `../../etc/passwd`, symlink `/etc/passwd`, bad terminal flags, and unauthenticated `POST /api/fmt` tested |
| 2 | `apiSecurityGuard` returns HTTP `403` (cross-origin/cross-site) and `401` (missing/bad bearer token); `resolveConfinedPath` and terminal allowlist return HTTP `400` | Every unauthorized or escaping request is blocked before touching disk or compiler binaries |
| 3 | Valid Bearer token (`200`), workspace builds (`x86_64`, `wasm32-wasi`, `aarch64`), LSP, and run checks complete | **Handled Safely (`tests/test_studio_e2e.mjs` 2/2 PASS)** |

#### Conclusion
**Fix Verified** - Studio API workspace confinement, cross-origin protection, terminal allowlisting, and optional Bearer token authentication are active and verified end-to-end.
