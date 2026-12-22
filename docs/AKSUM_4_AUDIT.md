# AKSUM 4.0 — Mandatory Repository Audit & Stabilization Report

## 1. Repository & Environment State
- **Workspace Root:** `/app/applet`
- **Version Baseline:** `aksum 3.0.1` (`c-compiler/src/main.c`)
- **Git State:** `.git` metadata is not present in `/app/applet` (`git status` reports `fatal: not a git repository`), indicating an imported workspace snapshot rather than a live Git clone.
- **Host Toolchain Inventory (verified directly on host):**
  - **Present:** `gcc`, `cc`, `as`, `ld`, `objdump`, `readelf`, `openssl` (`/usr/bin/openssl`), `python3`, `node`
  - **Missing External Tools:** `clang`, `llc`, `gdb`, `qemu-system-x86_64`, `ovmf`, `xorriso`, `limine`, `sqlite3` CLI, `psql` CLI, `pkg-config`
  - **Missing C `-dev` Headers:** `/usr/include` does not contain `openssl/ssl.h`, `sqlite3.h`, `libpq-fe.h`, or `libssh2.h`
  - **Present Shared Libraries (accessible via `dlopen`/`dlsym` + `__ak_ccall`):**
    - `libssl.so.3` & `libcrypto.so.3` (OpenSSL 3)
    - `libsqlite3.so.0` (SQLite 3)
    - `libssh2.so.1` (libssh2)
    - `libz.so.1` & `libzstd.so.1`

---

## 2. Architecture & Syntax Inventory

### Compiler (`c-compiler/`)
35 C11 modules under `c-compiler/src/`:
- **Frontend:** `token.c`, `lexer.c`, `utf8.c`, `source.c`, `parser.c`, `ast.c`, `symtab.c`, `semantic.c`, `module.c`, `diag.c`
- **Middle-end / IR / Optimizer:** `ir.c`, `ir_verify.c`, `ir_opt.c`
- **Backends:** `codegen_elf64.c`, `codegen_x86_64.c`, `x86_64_enc.c`, `rt_x86_64.c`, `elf64.c`, `elf_obj.c`, `linker.c`, `codegen_arm64.c`, `arm64_enc.c`, `codegen_wasm.c`, `codegen_llvm.c`
- **Tooling:** `fmt.c`, `docgen.c`, `pkg.c`, `project.c`, `debugger.c`, `dap.c`, `lsp.c`, `os_cmd.c`, `toolchain.c`, `sha256.c`, `main.c`

### Bilingual Keyword & Syntax Support (`c-compiler/src/token.c`)
- **English:** `func`/`fn`, `var`/`let`, `const`, `struct`, `enum`, `union`, `trait`, `impl`, `match`, `if`, `else`, `for`, `in`, `while`, `switch`, `case`, `default`, `break`, `continue`, `return`, `defer`, `import`, `async`, `await`, `unsafe`, `pub`, `private`, `type`, `true`, `false`, `void`
- **Ge'ez (Ethiopic UTF-8 NFC + Ethiopic numerals `፩`..`፻`):** `ተግባር`, `ለውጥ`, `ቋሚ`, `መዋቅር`, `መረጃ`, `ጥምረት`, `ከሆነ`, `ሌላ`, `ለ`, `ውስጥ`, `እስከ`, `ወደ`, `ጉዳይ`, `ነባሪ`, `ሰብስብ`, `ቀጥል`, `ተመለስ`, `አስተናግድ`, `ጨምር`, `አይነት`, `እውነት`, `ሐሰት`, `ባዶ`, `ዋና`, `አትም`, `አንብብ`, `ርዝመት`
- **File Extensions:** `.ኣክ`, `.ak`, `.aks`, `.aksum`, `.አክ`

### Standard Library (`lib/std/` — 24 existing modules)
`arena.ak`, `async.ak`, `bytes.ak`, `cli.ak`, `collections.ak`, `compress.ak`, `core.ak`, `crypto.ak`, `csv.ak`, `db.ak`, `fs.ak`, `gui.ak`, `http.ak`, `io.ak`, `json.ak`, `log.ak`, `math.ak`, `net.ak`, `process.ak`, `rand.ak`, `str.ak`, `sync.ak`, `test.ak`, `time.ak`.

### Operating System (`os/`) & Studio (`server.ts`, `src-web/`)
- **OS (`os/`):** Multi-module bare-metal kernel (`boot`, `arch`, `mm`, `sched`, `sys`, `fs`, `drivers`, `net`, `gui`, 15 Ring-3 ELF64 userspace programs under `os/userspace/`), compiling to `target/aksum-kernel.elf` (367,104 bytes) and `target/aksum-os.iso` (421,888 bytes).
- **Studio (`server.ts`, `src-web/`):** Express + React/Vite web IDE with file management, build/run/test, formatting, linting, LSP proxy, DAP debugger, package management, and interactive shell endpoints.

---

## 3. Baseline Bugs Found & Fixed During Phase 1

1. **False `double free detected` on OS-recycled large `mmap` addresses (`c-compiler/src/rt_x86_64.c`)**
   - **Symptom:** `tests/stdlib_stability.ak` aborted immediately after `core_pid` (`env_has` followed by `env_get`, each allocating 65,536 bytes via `mmap`/`munmap`), and `tests/test_tooling_v2.sh` aborted during `aksum_selfhost check lexer.ak`.
   - **Root Cause:** `aksum_free` recorded freed pointers in `BSS_FREED_RING` and `munmap`ped blocks >16KB; subsequent `aksum_alloc` calls received the same virtual address back from the Linux kernel, but `aksum_alloc` did not clear recycled pointers from `BSS_FREED_RING`.
   - **Fix:** Scrubbed newly allocated pointers from `BSS_FREED_RING` using tombstone `1` before releasing `BSS_ALLOC_LOCK` in `aksum_alloc`, and allowed `aksum_free` to reuse tombstone slots. Verified zero false positives while preserving real double-free and UAF detection.

2. **Missing epoll callback reactor & task/timer API (`lib/std/async.ak` vs `tests/async_epoll_v23.ak`)**
   - **Symptom:** `tests/async_epoll_v23.ak` failed compilation with `Undeclared function 'async_reactor_new'` and related `async_watch_*`, `async_timer_after`, `async_spawn_task`, `ASYNC_*` symbols.
   - **Fix:** Implemented the full `async_reactor_*` epoll + `timerfd` + cooperative task polling + cancellation token + deadline timeout + `max_pending` backpressure API in `lib/std/async.ak` alongside the existing `async_loop_*` API, using direct `fn_ptr` invocation via `__ak_ccall` for zero heap leaks.

---

## 4. Verified Baseline Test Matrix (Post-Stabilization)

| Suite / Command | Result | Notes |
| :--- | :--- | :--- |
| `make -C c-compiler test test-san repro-check` | **PASS (46/46)** | `-O2`, ASan+UBSan, and deterministic build check |
| `./c-compiler/build/aksum run tests/conformance_v21.ak` | **PASS** | Generics, traits, RAII `Drop`, closures, enums, `@repr(C)`/`@packed`, Ge'ez |
| `./c-compiler/build/aksum run tests/stdlib_stability.ak` | **PASS** | All 23 core modules + negative cases (fixed double-free bug) |
| `./c-compiler/build/aksum run tests/std_tests.ak -- --hello` | **PASS (56/56)** | Core stdlib + threads/mutex + HTTP/JSON/CSV |
| `./c-compiler/build/aksum run tests/std2_tests.ak` | **PASS** | CLI, HTTP middleware, transactional DB, GUI canvas |
| `./c-compiler/build/aksum run tests/concurrency_stress.ak` | **PASS** | Threads, futex mutex, RwLock, WaitGroup, MPMC channels, ThreadPool |
| `./c-compiler/build/aksum run tests/async_runtime_v23.ak` | **PASS** | `async_loop_*` epoll TCP roundtrip |
| `./c-compiler/build/aksum run tests/async_epoll_v23.ak` | **PASS (35/35)** | Reactor, timerfd, cancel, timeout, zero leaks, IPv6 UDP, nonblock TLS + expired cert rejection |
| `./c-compiler/build/aksum run tests/net_tls_v22.ak` | **PASS** | OpenSSL 3 TLSv1.2+ SAN/CA verification & rejection tests |
| `./c-compiler/build/aksum run tests/ethiopic_typography_v22.ak` | **PASS** | FreeType + HarfBuzz Ethiopic shaping & NFC normalization |
| `./c-compiler/build/aksum run tests/gui_unicode_v23.ak` | **PASS** | Pixel framebuffer rasterization & PPM export |
| `node tests/lsp_e2e.test.mjs` | **PASS (3/3)** | JSON-RPC LSP with `.ኣክ` UTF-16 positions |
| `node tests/wasm_e2e.test.mjs` | **PASS (9/9)** | WASM32 / WASI codegen parity |
| `node tests/test_studio_e2e.mjs` | **PASS (3/3)** | Studio API auth, proxy security, `.ኣክ` workflow |
| `bash tests/test_tooling_v2.sh` | **PASS** | `doctor`, `lsp`, workspace, `pkg`, `prof`, `debug`, `doc`, `selfhost`, `fmt`, `lint` |
| `./c-compiler/build/aksum os test --dir os` | **PASS (7/7)** | Builds `aksum-kernel.elf` & `aksum-os.iso`; QEMU live boot skipped (host missing QEMU/OVMF/xorriso/Limine) |

---

## 5. Gap Analysis for AKSUM 4.0 Implementation Phases

1. **Compiler & Language (Phase 2):**
   - Add `@cfg(...)` conditional compilation & `const` compile-time expression validation; add comprehensive regression suites exercising `Result<T, E>` + `?` propagation, borrow/lifetime diagnostics, generics + trait bounds, AArch64 ELF emission checks, WASM, DWARF-4 debug metadata, and bilingual `.ኣክ`/`.ak` error localization.
2. **Runtime & Standard Library (Phases 3–4):**
   - `std/crypto`: Integrate OpenSSL `libcrypto.so.3` EVP (`SHA-512`, `HMAC-SHA256/512`, `RAND_bytes` CSPRNG, `PKCS5_PBKDF2_HMAC`, `AES-256-GCM` AEAD encrypt/decrypt, X.509 cert fingerprint).
   - `std/net` & `std/http`: Add UDP IPv4 socket helpers, socket `SO_RCVTIMEO`/`SO_SNDTIMEO`, ICMP Echo encoder/decoder + ping helper (with raw/dgram probe + privilege-safe loopback handling), HTTP/1.1 & HTTPS client, connection pooling, and RFC 6455 WebSocket client & server.
   - `std/sqlite`, `std/pg`, `std/ssh`, `std/config`, `std/vault`, `std/log`: Add SQLite3 binding (`libsqlite3.so.0`), PostgreSQL v3.0 wire-protocol client, SSH2 client (`libssh2.so.1` + command exec wrapper), JSON/INI/TOML/env config loader, AES-256-GCM encrypted credential vault, and properly escaped JSON structured logging.
3. **NOC Networking & AKSUM NOC Intelligence Engine (Phases 5–6):**
   - Build native AKSUM `noc/` package covering SNMPv2c/v3 (ASN.1/BER + USM), Syslog RFC 5424/3164, NetFlow v5/IPFIX, Huawei VRP/NETCONF/RESTCONF/SNMP device adapter + simulated Huawei/multi-vendor network lab, authorized target-range guardrails, EWMA/Z-score/regression anomaly & RCA engine, real trained statistical/ML classifier + dataset + evaluation harness, RBAC + TOTP MFA + hash-chained audit logs + rate limiting + tenant isolation.
4. **OS & Studio Integration (Phases 7–8):**
   - Advance & document `os/` subsystems accurately; upgrade `server.ts` + `src-web/` Studio IDE with AKSUM 4.0 language ergonomics, multi-file `.ኣክ` / NOC workspace execution, symbol search, terminal/debugger polish, and Studio tests.
