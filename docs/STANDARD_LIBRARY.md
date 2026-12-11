# AKSUM 2.0 Standard Library (`lib/std/`)

All **23** standard library modules are written in pure AKSUM using standalone Linux syscall, memory, and atomic intrinsics (`__ak_syscall6`, `__ak_alloc`, `__ak_free`, `__ak_thread_spawn`, `__ak_thread_join`, `__ak_atomic_*`, etc.) with zero external C library dependencies.

Generated symbol reference (351 documented items): `docs/api/API.md` and `docs/api/index.html` (via `aksum doc lib/std -o docs/api`).

## Core Modules (`tests/std_tests.ak` — 56 / 56 PASS)

| Module | Import | Purpose |
| :--- | :--- | :--- |
| `core` | `import "std/core";` | `panic`, `assert_*`, `argc`/`argv`, `getpid`, `env_get`/`env_has`, `exit_proc` |
| `str` | `import "std/str";` | Byte/codepoint length, slicing, search (`str_find`), split/join, trim/case, `sb_*` string builder, int/float parsing |
| `collections` | `import "std/collections";` | Dynamic vectors (`vec_*`, `svec_*`), FNV-1a open-addressed hash maps (`smap_*`), integer sets (`iset_*`) |
| `math` | `import "std/math";` | Integer & IEEE-754 float math (`math_abs_*`, `math_min/max/clamp_i`, `math_gcd`, `math_pow_*`, `math_sqrt`, `math_floor/ceil/round`, `math_sin/cos`) |
| `io` | `import "std/io";` | `io_write_fd`, `io_print`, `io_println`, `io_eprint`, `io_eprintln`, `io_read_fd`, `io_read_line` |
| `fs` | `import "std/fs";` | `fs_exists`, `fs_is_dir/file`, `fs_file_size`, `fs_read/write/append_text`, `fs_mkdir/remove/rmdir/rename/copy`, `fs_list_dir`, `path_*` |
| `time` | `import "std/time";` | `time_now_ms`, `time_monotonic_ms`, `time_monotonic_us`, `time_sleep_ms` |
| `sync` | `import "std/sync";` | `thread_spawn`, `thread_join`, `atomic_*`, futex `mutex_*`, `rwlock_*`, `waitgroup_*`, bounded `chan_*`, `threadpool_*` |
| `crypto` | `import "std/crypto";` | Pure AKSUM RFC 6234 `sha256_hex`, `sha256_bytes_hex`, `hex_encode`, `hex_encode_str` |
| `json` | `import "std/json";` | Recursive-descent `json_parse`, escaped `json_stringify`, builders & object/array accessors, `json_free` |
| `csv` | `import "std/csv";` | RFC 4180 `csv_parse`, `csv_rows/cols/cell`, `csv_stringify`, `csv_free` |
| `net` | `import "std/net";` | BSD socket syscalls (`net_tcp_listen/accept/connect`, `net_poll_read`, `net_send/recv/recv_all`, `net_close`), HTTP/1.1 helpers |
| `test` | `import "std/test";` | `test_suite_begin`, `test_pass`, `test_fail`, `test_eq_i`, `test_eq_s`, `test_check` |

## New & Expanded AKSUM 2.0 Modules (`tests/std2_tests.ak` — 55 / 55 PASS)

| Module | Import | Purpose |
| :--- | :--- | :--- |
| `arena` | `import "std/arena";` | Bump/slab arena allocator (`arena_new`, `arena_alloc`, `arena_alloc_aligned`, `arena_strdup`, `arena_reset`, `arena_free`) & fixed `pool_*` |
| `bytes` | `import "std/bytes";` | Endian-aware binary buffer (`bytes_new`, `bytes_push_u8/u16_le/u32_be/u64_le`, `bytes_read_*`, `bytes_to_hex`, `bytes_to_str`) |
| `rand` | `import "std/rand";` | SplitMix64 + `SYS_getrandom` PRNG (`rng_new`, `rng_from_os`, `rng_u64`, `rng_range`, `rng_f64`, `rng_hex`) |
| `log` | `import "std/log";` | Structured leveled logger (`LOG_DEBUG..LOG_ERROR`, `log_new`, `log_set_level`, `log_debug/info/warn/error`) |
| `compress` | `import "std/compress";` | LZ-style lossless `compress_rle`/`decompress_rle`, RFC 1950 `adler32`, and IEEE `crc32` |
| `process` | `import "std/process";` | `proc_pid`, `proc_ppid`, `proc_shell`, `proc_shell_capture` (`fork`/`execve`/`pipe`/`wait4` over raw syscalls) |
| `cli` | `import "std/cli";` | Command-line parser (`cli_parse`, `cli_subcommand`, `cli_has_flag`, `cli_option`, `cli_pos_count/get`, `cli_help`) |
| `http` | `import "std/http";` | HTTP/1.1 router & middleware engine (`http_router_new/set_data/use/get/post/dispatch/serve`, `http_ctx_data/param/body`) |
| `db` | `import "std/db";` | Persistent KV + tabular relational store (`db_open`, `db_put/get`, `db_create_table/insert/select_where/delete_where`, `db_begin/commit/rollback`) |
| `gui` | `import "std/gui";` | ANSI TUI canvas & widgets (`gui_box`, `gui_text`, `gui_progress`, `gui_render`) plus X11 `extern "C"` FFI readiness (`apps/09_gui_app`) |
