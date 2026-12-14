import { describe, it, after } from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const AKSUM = path.join(ROOT, 'c-compiler', 'build', 'aksum');
const TMP_DIR = fs.mkdtempSync(path.join(os.tmpdir(), 'aksum_wasm_e2e_'));

after(() => {
  fs.rmSync(TMP_DIR, { recursive: true, force: true });
});

const WASI_RUNNER_CODE = `
import { WASI } from 'node:wasi';
import fs from 'node:fs';
const wasmPath = process.argv[1];
const args = JSON.parse(process.argv[2] || '[]');
const bytes = fs.readFileSync(wasmPath);
const mod = await WebAssembly.compile(bytes);
const wasi = new WASI({ version: 'preview1', args, returnOnExit: true });
const inst = await WebAssembly.instantiate(mod, wasi.getImportObject());
const rc = wasi.start(inst);
process.exit(typeof rc === 'number' ? rc : 0);
`;

function compileTarget(srcRel, target, optLevel, outName) {
  const srcPath = path.join(ROOT, srcRel);
  const outPath = path.join(TMP_DIR, outName);
  execFileSync(AKSUM, ['build', '--target', target, `-${optLevel}`, srcPath, '-o', outPath], {
    cwd: ROOT,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  return outPath;
}

function runNative(binPath, args = []) {
  const res = spawnSync(binPath, args, { encoding: 'utf8' });
  assert.equal(res.error, undefined, `native exec error: ${res.error}`);
  return { stdout: res.stdout, status: res.status ?? 0 };
}

function runWasi(wasmPath, args = ['prog.wasm']) {
  const bytes = fs.readFileSync(wasmPath);
  assert.equal(WebAssembly.validate(bytes), true, `Invalid WASM binary: ${wasmPath}`);
  const res = spawnSync(
    process.execPath,
    ['--no-warnings', '--input-type=module', '-e', WASI_RUNNER_CODE, wasmPath, JSON.stringify(args)],
    { encoding: 'utf8' }
  );
  assert.equal(res.error, undefined, `wasi exec error: ${res.error}`);
  return { stdout: res.stdout, status: res.status ?? 0 };
}

const EXAMPLES = [
  {
    name: '01_hello_wasi',
    src: 'examples/wasm/01_hello_wasi.ak',
    expectedStatus: 0,
    expectedSubstr: 'ሰላም ለዓለም! AKSUM 3.0 WASM (chars=24)',
  },
  {
    name: '02_math_lib',
    src: 'examples/wasm/02_math_lib.ak',
    expectedStatus: 0,
    expectedSubstr: 'fib(10)= 55 gcd= 12 clamp= 100 hypot= 5 sum64= 10000023456',
  },
  {
    name: '03_json_parser',
    src: 'examples/wasm/03_json_parser.ak',
    expectedStatus: 0,
    expectedSubstr: 'json keys= 3 sum= 58 bools= 1',
  },
  {
    name: '04_http_handler',
    src: 'examples/wasm/04_http_handler.ak',
    expectedStatus: 0,
    expectedSubstr: 'HTTP/1.1 200 OK body= {"sum":42}',
  },
  {
    name: '05_browser_module',
    src: 'examples/wasm/05_browser_module.ak',
    expectedStatus: 0,
    expectedSubstr: 'particle= 20 mix= 150',
  },
  {
    name: '06_wasi_cli',
    src: 'examples/wasm/06_wasi_cli.ak',
    expectedStatus: 0,
    expectedSubstr: 'mode=default count=3 sum=42',
  },
];

describe('AKSUM 3.0 WebAssembly E2E & Native Parity Suite', () => {
  for (const ex of EXAMPLES) {
    it(`${ex.name}: exact Native (O0/O2) == wasm32-wasi (O0/O2) parity`, () => {
      const nat0 = compileTarget(ex.src, 'x86_64-linux-gnu', 'O0', `${ex.name}_nat_O0`);
      const nat2 = compileTarget(ex.src, 'x86_64-linux-gnu', 'O2', `${ex.name}_nat_O2`);
      const wasm0 = compileTarget(ex.src, 'wasm32-wasi', 'O0', `${ex.name}_O0.wasm`);
      const wasm2 = compileTarget(ex.src, 'wasm32-wasi', 'O2', `${ex.name}_O2.wasm`);

      const rNat0 = runNative(nat0);
      const rNat2 = runNative(nat2);
      const rWasm0 = runWasi(wasm0, [`${ex.name}.wasm`]);
      const rWasm2 = runWasi(wasm2, [`${ex.name}.wasm`]);

      assert.equal(rNat0.status, ex.expectedStatus, `${ex.name} native O0 exit code`);
      assert.equal(rNat2.status, ex.expectedStatus, `${ex.name} native O2 exit code`);
      assert.equal(rWasm0.status, ex.expectedStatus, `${ex.name} wasm O0 exit code`);
      assert.equal(rWasm2.status, ex.expectedStatus, `${ex.name} wasm O2 exit code`);

      assert.ok(rNat0.stdout.includes(ex.expectedSubstr), `${ex.name} output missing '${ex.expectedSubstr}': ${rNat0.stdout}`);
      assert.equal(rNat2.stdout, rNat0.stdout, `${ex.name} native O2 vs O0 stdout mismatch`);
      assert.equal(rWasm0.stdout, rNat0.stdout, `${ex.name} wasm O0 vs native stdout mismatch`);
      assert.equal(rWasm2.stdout, rNat0.stdout, `${ex.name} wasm O2 vs native stdout mismatch`);
    });
  }

  it('06_wasi_cli: argv parity across --sum, --greet (UTF-8), and unknown command', () => {
    const nat = compileTarget('examples/wasm/06_wasi_cli.ak', 'x86_64-linux-gnu', 'O2', 'cli_nat');
    const wasm = compileTarget('examples/wasm/06_wasi_cli.ak', 'wasm32-wasi', 'O2', 'cli.wasm');

    const cases = [
      { args: ['--sum', '10', '20', '-5', '17'], status: 0, expect: 'mode=sum total= 42' },
      { args: ['--greet', 'አክሱም'], status: 0, expect: 'ሰላም አክሱም' },
      { args: ['--bad'], status: 2, expect: 'unknown command: --bad' },
    ];

    for (const c of cases) {
      const rn = runNative(nat, c.args);
      const rw = runWasi(wasm, ['06_wasi_cli.wasm', ...c.args]);
      assert.equal(rn.status, c.status);
      assert.equal(rw.status, c.status);
      assert.equal(rw.stdout, rn.stdout);
      assert.ok(rw.stdout.includes(c.expect), `Expected '${c.expect}', got '${rw.stdout}'`);
    }
  });

  it('02_math_lib: standalone wasm32 zero-import instantiation and typed exports', async () => {
    for (const opt of ['O0', 'O2']) {
      const wasmPath = compileTarget('examples/wasm/02_math_lib.ak', 'wasm32', opt, `02_math_${opt}.wasm`);
      const bytes = fs.readFileSync(wasmPath);
      assert.equal(WebAssembly.validate(bytes), true);
      const mod = await WebAssembly.compile(bytes);
      assert.equal(WebAssembly.Module.imports(mod).length, 0, 'standalone wasm32 must have 0 imports');
      const inst = await WebAssembly.instantiate(mod, {});
      const ex = inst.exports;
      assert.equal(ex.fib(10), 55);
      assert.equal(ex.gcd(84, 36), 12);
      assert.equal(ex.clamp_i32(150, 0, 100), 100);
      assert.equal(ex.clamp_i32(-5, 0, 100), 0);
      assert.equal(ex.hypot2(3.0, 4.0), 5.0);
      assert.equal(ex.sum_i64(10000000000n, 23456n), 10000023456n);
    }
  });

  it('05_browser_module: standalone wasm32 + 05_browser_host.mjs', () => {
    const wasmPath = compileTarget('examples/wasm/05_browser_module.ak', 'wasm32', 'O2', '05_browser_module.wasm');
    const out = execFileSync(
      process.execPath,
      [path.join(ROOT, 'examples/wasm/05_browser_host.mjs'), wasmPath],
      { encoding: 'utf8' }
    );
    assert.ok(out.includes('browser_host OK:'), `Unexpected host output: ${out}`);
  });
});
