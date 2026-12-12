# AKSUM Technical Debt & Remaining Work

## Resolved in AKSUM 1.0, 2.0 & 2.1
- [x] Unicode NFC normalization, combining-mark column tracking, and invalid UTF-8/surrogate diagnostics (Web + C11).
- [x] Ethiopic numerals (`፩`–`፼`) and Ge'ez punctuation (`።`, `፣`, `፤`, `፥`, `፡`).
- [x] Full parser/semantic/runtime support for `for`, `for..in`, `switch`, `match`, `struct` (`@repr(C)`/`@packed`), `enum`, tagged unions, `Option`/`Result`, tuples, generics + monomorphization, `trait`/`impl`, closures, `async`/`await`, `defer`, RAII `Drop`, lexical borrow/move checking, and `unsafe` raw pointers.
- [x] Overflow-safe ELF64 parsing/linking, pre/post pass IR verification, runtime double-free poison traps & `AKSUM_MEM_DEBUG=1`, `cache_v=2`, `.akpkg` bomb/symlink/HMAC protections, and E2E hardened debugger/profiler/LSP.
- [x] Deterministic Stage 2 == Stage 3 native self-hosting bootstrap fixpoint (`tools/aksum_selfhost/`).
- [x] C unit/E2E suite (`30/30` under `-O2` and `ASan+UBSan`), `scripts/ci_verify.sh`, and Web Workbench conformance (`11/11`).

## Open Architecture Debt -> Scheduled in AKSUM 2.2
1. **SSA Phi-Nodes, XMM Register Allocation & LLVM Backend Option:** Replace flat-var CFG lowering with SSA + cross-inst XMM register allocation / `--emit-llvm` optional LLVM target pipeline (`bench_float` currently lags GCC `-O2`).
2. **DWARF Debug Info & DAP Server:** Emit standard `.debug_info`/`.debug_abbrev`/`.debug_line`/`.debug_str` and implement Debug Adapter Protocol (`aksum dap`).
3. **AArch64 Backend:** Implement native AArch64 encoder/ELF64 foundation and execute full target test suite once QEMU/ARM64 hardware CI is attached.
4. **Networking, TLS & IPv6:** Add IPv6 sockets, `poll`/`epoll` non-blocking I/O, and OpenSSL TLS 1.2/1.3 verification.
5. **Workspace LSP & Ed25519 Package Trust:** Upgrade LSP to workspace indexing/cross-file references and `.akpkg` signing to asymmetric Ed25519 trust-by-default verification.
6. **Ethiopic Typography:** Integrate HarfBuzz/FreeType shaping tests for fidels, combining marks, and punctuation.
