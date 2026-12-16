import assert from 'node:assert/strict';
import fs from 'node:fs';
import { WASI } from 'node:wasi';

const mode = process.argv[2];
const wasmPath = process.argv[3];
if (!mode || !wasmPath) {
  console.error('Usage: node host.mjs <wasi|exports> <module.wasm>');
  process.exit(1);
}

const bytes = fs.readFileSync(wasmPath);
assert.equal(WebAssembly.validate(bytes), true, 'Invalid WebAssembly module');

if (mode === 'wasi') {
  const mod = await WebAssembly.compile(bytes);
  const wasi = new WASI({ version: 'preview1', args: [wasmPath], returnOnExit: true });
  const inst = await WebAssembly.instantiate(mod, wasi.getImportObject());
  const rc = wasi.start(inst);
  assert.equal(rc, 0, `Expected WASI exit 0, got ${rc}`);
} else if (mode === 'exports') {
  const { instance } = await WebAssembly.instantiate(bytes, {});
  const ex = instance.exports;
  assert.equal(ex.ak_fib(12), 144);
  assert.equal(ex.ak_gcd(144, 60), 12);
  assert.equal(typeof ex.ak_checksum(7n, 10), 'bigint');
  console.log(`wasm32 exports OK: ak_fib(12)=${ex.ak_fib(12)} ak_gcd=${ex.ak_gcd(144, 60)} ak_checksum=${ex.ak_checksum(7n, 10)}`);
} else {
  throw new Error(`Unknown mode: ${mode}`);
}
