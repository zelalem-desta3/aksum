# AKSUM 2.1 Package Security Model

The AKSUM native package manager (`aksum pkg`) enforces offline-first, deterministic supply-chain security without relying on external tar/gpg tools.

## Archive Hardening (`.akpkg` ustar)

- **Path Normalization & Traversal Prevention**: Rejects empty paths, leading `/`, Windows backslashes `\`, `.` or `..` path segments, empty segments (`//`), and ASCII control bytes.
- **Symlink & Special-File Rejection**: Rejects symlinks (`'2'`), hard links (`'1'`), character/block devices (`'3'`/`'4'`), FIFOs (`'6'`), and non-regular/non-directory entry types.
- **Parent Component `lstat` Verification**: Walks every path segment under the extraction/install root with `lstat` and aborts immediately if any existing component is a symbolic link or non-directory.
- **Archive-Bomb Resource Caps**:
  - `PKG_MAX_ARCHIVE_FILES`: 4,096 files per package archive.
  - `PKG_MAX_SINGLE_FILE_BYTES`: 64 MiB maximum uncompressed single entry.
  - `PKG_MAX_TOTAL_EXTRACT_BYTES`: 256 MiB maximum total uncompressed payload per archive.
  - Strict integer overflow checks on ustar octal size parsing and 512-byte block padding.

## Cryptographic Integrity, Signing, and Revocation

- **Content Hashing & Lockfiles**: `aksum.toml` and `aksum.lock` pin FIPS 180-4 SHA-256 checksums for every `.akpkg` or deterministic package directory.
- **Key Management (`aksum pkg keygen`, `trust`, `revoke`)**:
  - Keys are generated from `/dev/urandom` (256-bit secret + SHA-256 fingerprint) into `.aksum/keys/<id>.key` (`0600` permissions) or `$AKSUM_PKG_KEYS_DIR`.
  - Trust policy is tracked in `.aksum/keys/trusted.db`.
- **HMAC-SHA256 Signing & Verification**:
  - `aksum pkg sign <file.akpkg> [--key <key>]` computes the archive SHA-256 and signs it with RFC 2104 HMAC-SHA256 (`<file.akpkg>.sig`).
  - `aksum pkg verify <file.akpkg>` validates archive SHA-256, checks `trusted.db` (rejecting unknown or revoked keys), and performs constant-time HMAC verification.

## Auditing & Dependency Inspection

- `aksum pkg audit` checks installed package presence, semver constraints, and SHA-256 integrity.
- `aksum pkg audit --json` emits a machine-readable JSON SBOM (`aksum-audit-1.0`).
- `aksum pkg graph` renders the resolved dependency tree with cycle detection.
