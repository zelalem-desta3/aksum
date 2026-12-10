# AKSUM Offline Package Manager (`aksum pkg`)

AKSUM packages use a self-contained POSIX `ustar` archive format (`.akpkg`) implemented directly in C11 (`c-compiler/src/pkg.c`) with zero external `tar` or shell calls, paired with RFC 6234 SHA-256 verification and `aksum.lock`.

## Commands

- `aksum pkg init`: Scaffold a library package (`aksum.toml` + `src/lib.ak`).
- `aksum pkg build [-o <file.akpkg>]`: Package source files (excluding `target/`, `.aksum/`, `.git/`) deterministically into `target/<name>-<version>.akpkg` and print its SHA-256 digest.
- `aksum pkg add <name_or_path> [--path <dir_or_akpkg>] [--repo <dir>]`: Verify and extract/copy the dependency into `.aksum/pkgs/<name>/`, update `aksum.toml`, and regenerate `aksum.lock`.
- `aksum pkg install [--offline] [--repo <dir>]`: Re-verify SHA-256 digests and populate `.aksum/pkgs/` from local archives, directories, or cached `.aksum/pkgs/`.
- `aksum pkg update [--repo <dir>]`: Refresh dependencies and update `aksum.lock` SHA-256 pins.
- `aksum pkg list`: List declared dependencies, installation status, source, and SHA-256 prefix.
- `aksum pkg info <name>`: Display metadata and deterministic directory SHA-256 for an installed package.
- `aksum pkg remove <name>`: Remove dependency from `aksum.toml`, `aksum.lock`, and `.aksum/pkgs/<name>/`.

## Importing Packages

Once installed under `.aksum/pkgs/<name>/`, import directly in AKSUM code:

```aksum
import "mathlib";
```

Submodules inside a package can also be imported via `import "mathlib/submod";`.
