# AKSUM 3.0.1 Installation Guide

AKSUM provides native installers, portable bundles, and source builds for Linux, Windows, and macOS.

## Documentation Index

1. [Getting Started](GETTING_STARTED.md)
2. [Linux Installation (`.deb`, RPM, Tarball)](LINUX_INSTALLATION.md)
3. [Windows Installation (`AKSUM-Setup-x64.exe`, ZIP)](WINDOWS_INSTALLATION.md)
4. [macOS Installation (`.pkg`, `.dmg`)](MACOS_INSTALLATION.md)
5. [Your First AKSUM Program](FIRST_AKSUM_PROGRAM.md)
6. [Building and Running Projects](BUILDING_AND_RUNNING.md)
7. [Application Distribution & Bundles](APPLICATION_DISTRIBUTION.md)
8. [Troubleshooting](TROUBLESHOOTING.md)
9. [Uninstalling AKSUM](UNINSTALLING.md)

## Quick Install (Linux Tarball)

```sh
tar -xzf aksum-3.0.1-linux-x86_64.tar.gz
cd AKSUM
sha256sum -c SHA256SUMS
./install.sh --prefix "$HOME/.local" --add-path
aksum setup
aksum doctor
```

When `aksum` runs from `<prefix>/bin/aksum` or `/usr/bin/aksum`, it automatically locates its 24-module standard library at `<prefix>/std`, `<prefix>/lib/std`, or `/usr/lib/aksum/std` (with `AKSUM_STD_DIR` or `--std-dir` available as overrides).

## Build from Source

Requires a C11 compiler (`gcc` or `clang`) and `make` only to build `aksum`:

```sh
make -C c-compiler
make -C c-compiler test
make -C c-compiler dist
```
