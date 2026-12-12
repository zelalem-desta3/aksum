# Package Registry Security: Ed25519 Signing, Trust & Lockfile (`pkg.c`)

## Asymmetric Ed25519 Signatures (OpenSSL 3 `libcrypto.so.3`)

In AKSUM 2.2, `aksum pkg` defaults to **Ed25519** asymmetric signing via `dlopen("libcrypto.so.3")` (`EVP_PKEY_CTX_new_from_name`, `EVP_DigestSign`, `EVP_DigestVerify`) while preserving legacy `hmac-sha256` verification support for AKSUM 2.1 keys:

- `aksum pkg keygen <name>`: Generates an Ed25519 keypair:
  - Private key written to `<store>/keys/<name>.key` with mode `0600` (`key_v=2`, `alg=ed25519`, 32-byte raw private seed hex + `pub_hex` + SHA-256 `fingerprint`).
  - Public key written to `<store>/keys/<name>.pub` with mode `0644` (`pub_hex` + `fingerprint`, **zero private material**).
- `aksum pkg sign <pkg.akpkg> [key_name]`: Writes `<pkg.akpkg>.sig` (`sig_v=2`, `alg=ed25519`, `sha256`, `sig` = 64-byte hex Ed25519 signature over raw SHA-256 archive digest, plus embedded `pub` hex).
- `aksum pkg verify <pkg.akpkg>`: Verifies `alg=ed25519` signatures using trusted keys (`.pub` or `.key`, working even when the private `.key` is absent on consumer machines), and rejects revoked fingerprints or tampered archives/digests.
- `aksum pkg trust <name> [pub_file_or_hex]` & `aksum pkg revoke <name_or_fp>`: Manage trusted public keys (`trust_store.ini`) and revocation list (`revoked_keys.ini`).

## Trust-by-Default Installation & `aksum.lock` v2

- **Unsigned / Untrusted Rejection:** `aksum pkg add` and `aksum pkg install` require a valid trusted signature (`.akpkg.sig` verified against `trust_store.ini` and not in `revoked_keys.ini`) by default. Pass `--allow-unsigned` explicitly to override for local development.
- **Archive Safety:** Enforces `4096` entry cap, `64 MiB` single-file limit, `256 MiB` total extraction limit, path-traversal checks (`..`, leading `/`, backslash), and symlink parent `lstat` escape checks.
- **Lockfile v2 Integrity:** `aksum pkg add` / `aksum pkg install` write `aksum.lock` (`lock_version = 2`) recording `[pkg.<name>]`, `version`, `source`, and `sha256`. Subsequent `aksum pkg install` verifies unpacked dependency `.akpkg` digests against pinned `aksum.lock` entries before proceeding.

**Verification:** Exercised in `test_v21_cache_and_pkg_hardening` and `test_v22_ed25519_pkg_security_and_lockfile` (keypair gen without leaking `.key`, signature verification via `.pub` only, tampered `.akpkg` rejection, unsigned rejection, `--allow-unsigned` override, lockfile SHA-256 enforcement, and key revocation).
