# AKSUM Build System & `aksum.toml`

AKSUM manages projects declaratively via `aksum.toml`.

## Project Layout

```text
myapp/
  aksum.toml
  aksum.lock            # Generated when dependencies are added/installed
  src/
    main.ak             # Binary entry point (or src/lib.ak for libraries)
  tests/
    basic_test.ak       # Discovered by `aksum test`
  .aksum/
    cache/build.cache   # Incremental timestamp/profile cache
    pkgs/<name>/        # Installed offline dependencies
  target/
    debug/<name>        # Built with --debug / -O0
    release/<name>      # Built with --release / -O2 (default)
```

## `aksum.toml` Schema

```toml
[package]
name = "myapp"
version = "0.1.0"
entry = "src/main.ak"
lib = "src/lib.ak"
description = "AKSUM Native project"
license = "MIT"

[build]
opt_level = 2
target = "x86_64-linux"

[test]
dir = "tests"

[dependencies]
mathlib = { version = "1.0.0", path = "../mathlib/target/mathlib-1.0.0.akpkg", sha256 = "..." }
```

## Incremental Build Cache

`aksum build` records the entry path, output path, optimization level/size flags, and maximum mtime across `src/`, `aksum.toml`, and `.aksum/pkgs/` in `.aksum/cache/build.cache`. Re-running `aksum build` without edits prints `Up-to-date: ...` and skips recompilation. Pass `-f` / `--force` to force a full rebuild, or run `aksum clean` to purge `target/` and `.aksum/cache/`.
