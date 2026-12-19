# Distributing AKSUM Applications

AKSUM separates **compiler/toolchain installation** from **distributing end-user applications** built with AKSUM.

## 1. Runtime Requirements by Application Kind

Inspect your project binary's requirements with `aksum package --app` or `readelf`:

| Program Kind | Target | Standalone? | Runtime Dependencies |
| :--- | :--- | :--- | :--- |
| Pure CLI / Math / File I/O | `x86_64-linux-gnu` | **Yes (100% static ELF64)** | Built-in Linux syscall runtime only (zero external runtime or C compiler needed) |
| Freestanding Kernel | `x86_64-none-elf` | **Yes** | Bare-metal / QEMU / UEFI bootloader |
| C FFI / Dynamic Libs | `x86_64-linux-gnu` | Dynamic ELF64 | Host `ld-linux-x86-64.so.2`, `libc.so.6`, `libm.so.6` |
| TLS Networking (`std/net`) / GUI (`std/gui`) | `x86_64-linux-gnu` | Dynamic ELF64 | Host `libssl.so.3`, `libcrypto.so.3`, `libfreetype.so.6`, `libharfbuzz.so.0`, `libX11.so.6` |
| WebAssembly WASI | `wasm32-wasi` | Requires host runtime | Host WASI preview1 runtime (`wasmtime`, `wasmer`, Node.js) |
| Cross-arch Linux ARM64 | `aarch64-linux-gnu` | ELF64 emitted | ARM64 Linux host or `qemu-aarch64` |

## 2. Packaging an Application Bundle

Inside an AKSUM project (`aksum.toml` with `[package]`):

```sh
aksum package --app
```

This compiles the project in `--release` mode, audits the binary's ELF `PT_INTERP`/`DT_NEEDED` dependencies, and generates:

- `target/<name>-<version>-<triple>.akbundle` (deterministic `ustar` archive)
- `target/<name>-<version>-<triple>.akbundle.sha256`
- `bundle-manifest.json` inside the bundle containing:
  - `applicationName`
  - `version`
  - `targetArchitecture`
  - `operatingSystem`
  - `runtimeRequirements` (`kind`, `selfContained`, `dynamicLinker`, `externalSystemLibraries`)
  - `includedLibraries`
  - `entryPoint`
  - `filePermissions`
  - `packageChecksum`

> **Note**: Bare `aksum package` (without `--app`) continues to produce `.akpkg` library packages for full backwards compatibility (`aksum package audit`, `aksum package remove`).

## 3. Verifying, Publishing, and Installing Bundles

Publish to a release directory (or HTTPS registry validation):

```sh
aksum publish --bundle target/hello-0.1.0-x86_64-linux-gnu.akbundle --repo ./releases
```

Install a bundle safely (SHA-256 verified, rejects path traversal/symlinks, never auto-executes binaries during install):

```sh
aksum install --bundle ./releases/hello-0.1.0-x86_64-linux-gnu.akbundle --prefix "$HOME/.local"
hello
```

Uninstall cleanly:

```sh
aksum uninstall --app hello --prefix "$HOME/.local" --yes
```
