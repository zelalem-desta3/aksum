# AKSUM Standard Library (`lib/std/`)

All 13 standard library modules are written in pure AKSUM using the standalone syscall and atomic intrinsics (`__ak_syscall6`, `__ak_alloc`, `__ak_free`, `__ak_thread_spawn`, `__ak_thread_join`, `__ak_atomic_*`, etc.) with zero external C library dependencies.

Generated symbol reference (196 items): `docs/api/API.md` and `docs/api/index.html` (via `aksum doc lib/std -o docs/api`).

## Modules

| Module | Import | Purpose |
| :--- | :--- | :--- |
| `core` | `import "std/core";` | `panic`, `assert_*`, `argc`/`argv`, `getpid`, `env_get`/`env_has`, `exit_proc` |
| `str` | `import "std/str";` | Byte/codepoint length, slicing, search, split/join, trim/case, `sb_*` string builder, int/float parsing |
| `collections` | `import "std/collections";` | Dynamic vectors (`vec_*`, `svec_*`), FNV-1a open-addressed hash maps (`smap_*`), integer sets (`iset_*`) |
| `math` | `import "std/math";` | Integer & IEEE-754 float math (`math_abs_*`, `math_min/max/clamp_i`, `math_gcd`, `math_pow_*`, `math_sqrt`, `math_floor/ceil/round`, `math_sin/cos`) |
| `io` | `import "std/io";` | `io_write_fd`, `io_print`, `io_println`, `io_eprint`, `io_eprintln`, `io_read_fd`, `io_read_line` |
| `fs` | `import "std/fs";` | `fs_exists`, `fs_is_dir/file`, `fs_file_size`, `fs_read/write/append_text`, `fs_mkdir/remove/rmdir/rename/copy`, `fs_list_dir`, `path_*` |
| `time` | `import "std/time";` | `time_now_ms`, `time_monotonic_ms`, `time_monotonic_us`, `time_sleep_ms` |
| `sync` | `import "std/sync";` | `thread_spawn`, `thread_join`, `atomic_*`, Linux futex-backed `mutex_new`/`mutex_lock`/`mutex_unlock`/`mutex_free` |
| `crypto` | `import "std/crypto";` | Pure AKSUM RFC 6234 `sha256_hex`, `sha256_bytes_hex`, `hex_encode`, `hex_encode_str` |
| `json` | `import "std/json";` | Recursive-descent `json_parse`, escaped `json_stringify`, builders & object/array accessors, `json_free` |
| `csv` | `import "std/csv";` | RFC 4180 `csv_parse`, `csv_rows/cols/cell`, `csv_stringify`, `csv_free` |
| `net` | `import "std/net";` | BSD socket syscalls (`net_tcp_listen/accept/connect`, `net_poll_read`, `net_send/recv/recv_all`, `net_close`), HTTP/1.1 `http_parse_request` / `http_response` |
| `test` | `import "std/test";` | `test_suite_begin`, `test_pass`, `test_fail`, `test_eq_i`, `test_eq_s`, `test_check` |
