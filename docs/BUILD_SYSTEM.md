# AKSUM Build System & `aksum.toml`

AKSUM manages projects declaratively via `aksum.toml`.

## Project Layout

```text
myapp/
  aksum.toml
  aksum.lock            # Generated when dependencies are added/installed
  src/
    main.ኣክ            # Binary entry point (or src/lib.ኣክ for libraries; .ak supported as legacy alias)
  tests/
    basic_test.ኣክ      # Discovered by `aksum test` (`*_test.ኣክ` / `*_test.ak`)
  .aksum/
    cache/build.cache   # Versioned (cache_v=2) SHA-256 + mtime incremental cache
    pkgs/<name>/        # Installed offline dependencies
    keys/               # Package signing keys & trust store (trusted.db)
  target/
    debug/<name>        # Built with --debug / -O0
    release/<name>      # Built with --release / -O2 (default)
```

## `aksum.toml` Schema

```toml
[package]
name = "myapp"
version = "0.1.0"
entry = "src/main.ኣክ"
lib = "src/lib.ኣክ"
description = "AKSUM Native project"
license = "MIT"

[build]
opt_level = 2
target = "x86_64-linux"
freestanding = false    # Set true for no-libc / _start freestanding binaries

[test]
dir = "tests"

[dependencies]
mathlib = { version = "1.0.0", path = "../mathlib/target/mathlib-1.0.0.akpkg", sha256 = "..." }
```

## Incremental Build Cache (`cache_v=2`)

`aksum build` stores a structured `cache_v=2` record in `.aksum/cache/build.cache` tracking:
- Entry point, output path, optimization level/size flags, `freestanding` mode, and `AKSUM_VERSION_STR`.
- Deterministic sorted SHA-256 digests (`hash` + `cfg_hash`) and max mtime across `entry`, `src/`, `aksum.toml`, `.aksum/pkgs/`, the active standard library (`--std-dir` / resolved `lib/std/`), and any `-I` import directories.
- Corrupt, truncated, or mismatched cache files safely fall back to a clean rebuild. Pass `-f` / `--force` to bypass cache checks, or run `aksum clean` to purge `target/` and `.aksum/cache/`.
