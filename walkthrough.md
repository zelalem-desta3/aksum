# Security Summary

**Reviewed Files**: 12
**Issues Resolved**: 6

### Issues Resolved
| Area | File | Line | What Was Happening | Impact | Status | How It Was Fixed |
|---|---|---|---|---|---|---|
| ELF64 & Archive Bounds | `c-compiler/src/elf_obj.c` | 420 | Section header, string table, symbol table, relocation, and static archive member offsets/counts could wrap 64-bit bounds on crafted inputs. | High | Fixed | Added `elf_mul_ok`/`elf_range_ok`, NUL-termination checks with `memchr`, and strict caps (`AK_MAX_ELF_FILE_SIZE`, `AK_MAX_ELF_SECTIONS`, `AK_MAX_ELF_SYMS`, `AK_MAX_ELF_RELAS`, `AK_MAX_AR_MEMBERS`). |
| Linker Relocation Bounds | `c-compiler/src/linker.c` | 706 | Relocations could reference an out-of-range symbol index or patch past a section buffer boundary. | High | Fixed | Validated `r->sym_index < o->sym_count` and `r->offset + patch_width <= s->size` before reading symbols or writing patches. |
| Package Archive Extraction & Symlink Escape | `c-compiler/src/pkg.c` | 346 | Malicious `.akpkg` archives or symlinked destination parents under `.aksum/pkgs/` could extract oversized payloads or write outside the project directory. | High | Fixed | Enforced file count (`4096`), single-file (`64 MiB`), and total extract (`256 MiB`) limits, restricted tar types to regular files/directories, rejected traversal segments, and checked `lstat` on parent paths via `pkg_ensure_safe_dest_path` before removal/extraction. |
| Package Trust & Signature Verification | `c-compiler/src/pkg.c` | 732 | Archive dependencies needed cryptographic verification against trusted publisher keys and key revocation. | High | Fixed | Enforced signature verification by default (`--allow-unsigned` opt-in required for unsigned archives), verified Ed25519/HMAC-SHA256 signatures in `verify_pkg_archive_sig`, and enforced `trusted.db` revocation checks. |
| Debug Adapter ELF Parsing | `c-compiler/src/dap.c` | 286 | `dap_load_elf` performed unguarded `shoff + shnum * shentsize` addition, cast raw buffer pointers directly, and read `.shstrtab`/`.strtab` strings without checking NUL termination. | Medium | Fixed | Added 64 MiB file cap, overflow-safe range checks, `shentsize`/`sh_entsize` minimum checks, aligned `memcpy` reads, `.aksum_dbg` record limits, and `memchr` NUL-termination verification. |
| Runtime & Toolchain Hygiene | `c-compiler/src/lsp.c` | 27 | Fixed document arrays, nested JSON keys, and unescaped strings risked state drops or malformed JSON-RPC replies. | Medium | Fixed | Replaced fixed doc limits with dynamic storage, tracked top-level JSON fields separately from text contents, and escaped all emitted URIs/symbols with `json_escape_str`. |

### Safeguards Verified
| Area | File | How It's Protected |
|---|---|---|
| Package Manifest & Lockfile Integrity | `c-compiler/src/pkg.c` | Verifies SHA-256 digests against `aksum.toml` and `aksum.lock` before extraction (`install_from_source`) and rejects conflicting digests or revoked signer keys. |
| Language Server Input & Framing | `c-compiler/src/lsp.c` | Bounds `Content-Length` (`<= 16 MiB`), limits workspace scan depth (`<= 5`) and file size (`<= 4 MiB`), and cleans up closed buffers on `textDocument/didClose`. |
| Debug Adapter Process Control | `c-compiler/src/dap.c` | Caps framed requests (`<= 8 MiB`), escapes JSON output strings with `dap_json_escape`, and terminates child processes on `terminate`/`disconnect`. |
| Dependency Audit | `bun.lock` | `bun audit` checked 160 JavaScript/TypeScript packages with 0 known vulnerabilities. |

## PoC Verification

### Crafted Oversized Package Archive Bomb & Symlink Parent Escape

#### Summary
| Field | Value |
|---|---|
| Issue Type | Unsafe Archive Extraction & Symlink Path Escape |
| Impact | High |
| Affected File | `c-compiler/src/pkg.c:395`, `c-compiler/src/pkg.c:787` |
| Test Scenario | Installing a ustar `.akpkg` header declaring a 128 MiB payload (`01000000000` octal) or installing into `.aksum/pkgs` replaced by a symlink pointing outside the project |

#### How It Was Fixed
`extract_ustar_safe` rejects any entry claiming more than `PKG_MAX_SINGLE_FILE_BYTES` (64 MiB) or pushing total uncompressed output past `PKG_MAX_TOTAL_EXTRACT_BYTES` (256 MiB) before allocating or writing, and `install_from_source` calls `pkg_ensure_safe_dest_path(".", dst_dir, false)` prior to `project_rm_rf(dst_dir)`.

#### Step-by-Step Trace
| Step | What Happens in the Code | Outcome |
|---|---|---|
| 1 | `aksum pkg add bomb.akpkg` enters `cmd_pkg_add` (`c-compiler/src/pkg.c:800`) and invokes `install_from_source` (`c-compiler/src/pkg.c:688`). | Input enters package installer |
| 2 | Without a valid trusted signature (`allow_unsigned == false`), `verify_pkg_archive_sig` rejects untrusted archives at `c-compiler/src/pkg.c:737`. When extracting, `extract_ustar_safe` checks `fsize > PKG_MAX_SINGLE_FILE_BYTES` at `c-compiler/src/pkg.c:395`. | Blocked before payload extraction |
| 3 | On symlinked `.aksum/pkgs`, `pkg_ensure_safe_dest_path(".", dst_dir, false)` detects `S_ISLNK` via `lstat` at `c-compiler/src/pkg.c:159` and `c-compiler/src/pkg.c:787` before `project_rm_rf`. | **Handled Safely** |

#### Conclusion
**Fix Verified** — Oversized archive entries, unsigned untrusted archives, and symlinked destination paths are rejected before touching project files (`test_v21_cache_and_pkg_hardening` and `test_v22_ed25519_pkg_security_and_lockfile`).

---

### Crafted ELF64 Object with Wrapping Section Table & Out-of-Bounds Relocation

#### Summary
| Field | Value |
|---|---|
| Issue Type | Integer Wrap & Out-of-Bounds Read/Write in ELF64 Loader/Linker |
| Impact | High |
| Affected File | `c-compiler/src/elf_obj.c:427`, `c-compiler/src/linker.c:706`, `c-compiler/src/dap.c:286` |
| Test Scenario | Malformed `ET_REL` object with wrapping `sh_offset + sh_size` (`UINT64_MAX - 8 + 32`), truncated `.a` archive claiming `99999999` bytes, or relocation referencing out-of-bounds symbol/offset |

#### How It Was Fixed
Overflow-safe arithmetic (`elf_mul_ok`, `elf_range_ok`) validates header, string table, section, and archive ranges before reading; `aksum_link` validates every relocation's symbol index and byte patch range; and `dap_load_elf` mirrors these overflow and `memchr` NUL-termination checks.

#### Step-by-Step Trace
| Step | What Happens in the Code | Outcome |
|---|---|---|
| 1 | Crafted ELF bytes arrive at `elf_obj_read_rel_buf` (`c-compiler/src/elf_obj.c:397`) or `dap_load_elf` (`c-compiler/src/dap.c:265`). | Parser inspects headers |
| 2 | `elf_range_ok` (`c-compiler/src/elf_obj.c:428`, `c-compiler/src/elf_obj.c:473`) catches `sh_offset > total_len` and `sh_size > total_len - sh_offset` without integer wrap. | Out-of-bounds object rejected |
| 3 | During linking, `aksum_link` checks `r->sym_index >= o->sym_count` and `r->offset > s->size || patch_width > s->size - r->offset` (`c-compiler/src/linker.c:706`–`720`). | **Handled Safely** |

#### Conclusion
**Fix Verified** — Malformed ELF64 objects, truncated archives, and out-of-bounds relocations return clean diagnostics without out-of-bounds memory access under ASan and UBSan (`test_v21_elf_linker_security_hardening`).
