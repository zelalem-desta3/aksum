# Demo E — Dual-Target WebAssembly (`demo_e_wasm`)

Builds both a standalone zero-import WebAssembly library module (`wasm32`) and a WASI CLI binary (`wasm32-wasi`), verifying exact parity against native x86-64 output.

```bash
aksum build --target wasm32-wasi src/main.ak -o target/demo_wasi.wasm
node host.mjs wasi target/demo_wasi.wasm
aksum build --target wasm32 src/main.ak -o target/demo_lib.wasm
node host.mjs exports target/demo_lib.wasm
aksum test
```
