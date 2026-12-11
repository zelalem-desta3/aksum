# AKSUM 2.1 Standard Library Reference

The AKSUM standard library ships as 23 pure-AKSUM modules under `lib/std/`, resolved automatically via `import "std/<name>"` (with override support via `--std-dir <path>` or `AKSUM_STD_DIR`). All 23 modules are covered end-to-end by `tests/stdlib_stability.ak` and `tests/concurrency_stress.ak`.

## Module Overview

| Module | Stability | Core Capabilities |
| :--- | :--- | :--- |
| `std/core` | Stable | Process exit/panic, assertions, `argc`/`argv`, `getpid`, `env_get`/`env_has`, runtime memory counters (`mem_live_bytes`, `mem_peak_bytes`, `mem_alloc_count`, `mem_free_count`). |
| `std/io` | Stable | Raw Linux fd writes/reads (`io_write_fd`, `io_read_fd`), stdout/stderr helpers (`io_print`, `io_println`, `io_eprint`, `io_eprintln`), `io_read_line`. |
| `std/str` | Stable | UTF-8 character/byte lengths (`str_char_len`, `str_byte_len`), slicing, trimming, case conversion, replace, split/join, `sb_*` string builder, integer/float formatting & parsing. |
| `std/math` | Stable | Integer helpers (`math_abs_i`, `math_min_i`, `math_max_i`, `math_clamp_i`, `math_gcd`, `math_pow_i`) and floating-point ops (`math_sqrt`, `math_floor`, `math_ceil`, `math_round`, `math_pow_f`, `math_sin`, `math_cos`, `math_pi`, `math_e`). |
| `std/collections` | Stable | Dynamic vectors (`vec_*`, `svec_*`), open-addressed string hash maps (`smap_*`), integer hash sets (`iset_*`). |
| `std/arena` | Stable | Region/bump arena allocator (`arena_new`, `arena_alloc`, `arena_alloc_aligned`, `arena_strdup`, `arena_reset`, `arena_free`) and fixed-block slab pool (`pool_alloc_*`). |
| `std/bytes` | Stable | Growable byte buffers with little-endian and big-endian integer encode/decode (`bytes_push_u{8,16,32,64}_{le,be}`, `bytes_read_u{16,32}_{le,be}`, `bytes_to_hex`). |
| `std/fs` | Stable | POSIX stat/read/write/append/copy/rename/remove/mkdir/rmdir/list_dir (`fs_*`) and path manipulation (`path_join`, `path_basename`, `path_dirname`, `path_ext`). |
| `std/time` | Stable | Wall clock (`time_now_ms`), monotonic timers (`time_monotonic_ms`, `time_monotonic_us`), and `time_sleep_ms`. |
| `std/rand` | Stable | Deterministic PRNG (`rand_new`), OS-seeded PRNG (`rand_new_os`), range/float/bool/hex token generation. |
| `std/crypto` | Stable | FIPS 180-4 SHA-256 (`sha256_hex`, `sha256_bytes_hex`) and lowercase hex encoding (`hex_encode_str`). |
| `std/compress` | Stable | RLE/LZ77-style string compression (`lz_compress_str`, `lz_decompress_str`), `crc32_str`, `adler32_str`. |
| `std/json` | Stable | Recursive-descent JSON parser (`json_parse`, depth-bounded) and serializer (`json_stringify`), object/array builders and accessors. |
| `std/csv` | Stable | RFC 4180-compatible CSV parser (`csv_parse`, quoted fields/newlines) and serializer (`csv_stringify`). |
| `std/db` | Stable | File-backed JSON store with mutex synchronization, explicit transactions (`db_begin`/`db_commit`/`db_rollback`), KV API (`db_put`/`db_get`/`db_has`), relational table rows (`db_create_table`/`db_insert_row`/`db_select_where`/`db_delete_where`), and `db_pool_*`. |
| `std/cli` | Stable | Declarative CLI parser (`cli_app_new`, `cli_add_flag`, `cli_add_option`, `cli_add_cmd`, `cli_parse`, `cli_parse_args`, `cli_help_text`). Note: flag/option names are registered without leading dashes (`"verbose"`, `"out"`), and `cli_parse_args` accepts argument tokens excluding `argv[0]`. |
| `std/log` | Stable | Structured plain/JSON level-filtered logger (`logger_new`, `logger_set_level`, `logger_emit`, `log_info`/`warn`/`error`). |
| `std/gui` | Stable | Retained-mode TUI framebuffer (`gui_canvas_new`, `gui_draw_box`, `gui_draw_text`, `gui_draw_progress`, `gui_render_str`, `gui_present`) plus `gui_x11_display_available()` probe for X11 FFI apps. |
| `std/net` | Stable | Linux TCP sockets (`net_tcp_listen`, `net_tcp_accept`, `net_tcp_connect`, `net_poll_read`, `net_send`, `net_recv`), `http_parse_request` (returns an `smap` with `"method"`, `"target"`, `"path"`, `"query"`, `"body"`), and `http_response`. |
| `std/http` | Stable | Routing HTTP/1.1 server & testable dispatcher (`http_router_new`, `http_route`, `http_use`, `http_dispatch_raw`, `http_serve`, `http_ctx_*`). |
| `std/process` | Stable | Process inspection (`proc_pid`, `proc_ppid`), `proc_run`, `proc_shell`, `proc_shell_capture`. |
| `std/sync` | Stable | OS threads (`thread_spawn`, `thread_join`), atomics (`atomic_*`), futex mutexes (`mutex_*`), condvars + monotonic timed wait (`condvar_wait_timeout_ms`), cancel tokens, RW locks, wait groups, bounded MPMC channels (`chan_*` with `try_*` and timeout), and thread pool (`pool_*`). |
| `std/test` | Stable | Structured unit test assertions (`test_suite_begin`, `test_pass`, `test_fail`, `test_eq_i`, `test_eq_s`, `test_check`). |

## Memory Ownership & Error Conventions

- Heap-allocated handles (`vec_*`, `smap_*`, `iset_*`, `arena_*`, `bytes_*`, `json_*`, `csv_*`, `cli_*`, `logger_*`, `gui_canvas_*`, `rand_*`, `db_*`, `sync` primitives) provide explicit `*_free` / `*_close` / `*_shutdown` destructors.
- Parsers such as `json_parse` return `0` on malformed input; `fs_*` predicates return `bool`; `str_parse_int_ok` validates integers without panicking.
- `tests/stdlib_stability.ak` validates all 23 modules in a single clean run.
