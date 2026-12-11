# AKSUM Installation Guide

## Option 1: Distributable Bundle (`dist/AKSUM/`)

Build or extract `dist/aksum-2.1.0-linux-x86_64.tar.gz` (includes `SHA256SUMS`, `MANIFEST.json`, and `SBOM.spdx.json`), verify checksums, and install to any prefix (no root required when using `--prefix`):

```sh
cd dist/AKSUM
sha256sum -c SHA256SUMS
./install.sh --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
aksum doctor
```

When `aksum` runs from `<prefix>/bin/aksum`, it automatically locates its 23-module standard library at `<prefix>/lib/std` relative to `/proc/self/exe` (with `AKSUM_STD_DIR` or `--std-dir` available as overrides).

To uninstall:

```sh
./dist/AKSUM/uninstall.sh --prefix "$HOME/.local"
```

## Option 2: Build from Source (`c-compiler/`)

Requires a C11 compiler (`gcc` or `clang`) and `make` ONLY to bootstrap the `aksum` binary itself. Once built, `aksum` compiles, links, and executes pure AKSUM programs without external tools.

```sh
make -C c-compiler
make -C c-compiler test
make -C c-compiler dist
```
