// Browser-equivalent host verification for examples/wasm/05_browser_module.wasm (zero WASI imports)
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

const wasmPath = process.argv[2] || path.resolve('05_browser_module.wasm');
const bytes = fs.readFileSync(wasmPath);

assert.equal(WebAssembly.validate(bytes), true, '05_browser_module.wasm must validate');
const mod = await WebAssembly.compile(bytes);
const imports = WebAssembly.Module.imports(mod);
assert.equal(imports.length, 0, `Standalone browser module must have 0 imports, got ${imports.length}`);

// Instantiate cleanly with empty import object {} — identical to browser instantiateStreaming
const inst = await WebAssembly.instantiate(mod, {});
const ex = inst.exports;

assert.equal(typeof ex.step_particle, 'function');
assert.equal(typeof ex.mix_color, 'function');
assert.equal(typeof ex.calc_checksum, 'function');
assert.equal(typeof ex.lerp_f64, 'function');

const p = ex.step_particle(10.0, 2.5, 4.0);
const m = ex.mix_color(100, 200, 128);
const c = ex.calc_checksum(17n, 5);
const l = ex.lerp_f64(0.0, 50.0, 0.25);

assert.equal(p, 20.0);
assert.equal(m, 150);
assert.equal(l, 12.5);

// Cross-check JS exact calculation for calc_checksum(17, 5)
let expected = 17n;
for (let i = 0n; i < 5n; i++) {
  expected = (expected * 31n + i + 7n) % 1000000007n;
}
assert.equal(c, expected);

console.log(`browser_host OK: particle=${p} mix=${m} checksum=${c} lerp=${l}`);
