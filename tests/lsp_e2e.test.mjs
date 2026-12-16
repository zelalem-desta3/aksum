import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';

const ROOT_DIR = process.cwd();
const AKSUM_BIN = path.resolve(ROOT_DIR, 'c-compiler/build/aksum');
const STD_DIR = path.resolve(ROOT_DIR, 'lib/std');

class LspClient {
  constructor(cwd) {
    this.buffer = Buffer.alloc(0);
    this.pending = new Map();
    this.diagnostics = [];
    this.nextId = 1;
    this.proc = spawn(AKSUM_BIN, ['lsp'], {
      cwd,
      stdio: ['pipe', 'pipe', 'pipe'],
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR },
    });
    this.proc.stdout.on('data', (chunk) => this.onData(chunk));
    this.proc.on('exit', () => {
      for (const p of this.pending.values()) p.reject(new Error('LSP exited unexpectedly'));
      this.pending.clear();
    });
  }

  onData(chunk) {
    this.buffer = Buffer.concat([this.buffer, chunk]);
    for (;;) {
      const sep = this.buffer.indexOf('\r\n\r\n');
      if (sep === -1) break;
      const hdr = this.buffer.subarray(0, sep).toString('ascii');
      const m = /Content-Length:\s*(\d+)/i.exec(hdr);
      if (!m) {
        this.buffer = this.buffer.subarray(sep + 4);
        continue;
      }
      const clen = Number(m[1]);
      const start = sep + 4;
      if (this.buffer.length < start + clen) break;
      const body = this.buffer.subarray(start, start + clen).toString('utf8');
      this.buffer = this.buffer.subarray(start + clen);
      const msg = JSON.parse(body);
      if (msg.method === 'textDocument/publishDiagnostics' && msg.params) {
        this.diagnostics.push(msg.params);
      } else if (typeof msg.id === 'number') {
        const w = this.pending.get(msg.id);
        if (w) {
          this.pending.delete(msg.id);
          w.resolve(msg);
        }
      }
    }
  }

  sendRaw(obj) {
    const bytes = Buffer.from(JSON.stringify(obj), 'utf8');
    const hdr = Buffer.from(`Content-Length: ${bytes.length}\r\n\r\n`, 'ascii');
    this.proc.stdin.write(Buffer.concat([hdr, bytes]));
  }

  request(method, params = {}) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`LSP timeout for ${method}`));
      }, 4000);
      this.pending.set(id, {
        resolve: (v) => {
          clearTimeout(timer);
          resolve(v);
        },
        reject: (e) => {
          clearTimeout(timer);
          reject(e);
        },
      });
      this.sendRaw({ jsonrpc: '2.0', id, method, params });
    });
  }

  async close() {
    await this.request('shutdown', {});
    const exitCode = await new Promise((resolve) => {
      this.proc.once('exit', (code) => resolve(code ?? 0));
      this.sendRaw({ jsonrpc: '2.0', method: 'exit', params: {} });
    });
    return exitCode;
  }
}

test('LSP end-to-end JSON-RPC lifecycle, incremental edits, UTF-16, and error handling', async () => {
  const wsDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ak_lsp_e2e_'));
  try {
    const modPath = path.join(wsDir, 'helper.ak');
    const mainPath = path.join(wsDir, 'main.ak');
    fs.writeFileSync(modPath, 'pub func helper_calc(v: i64) -> i64 { return v * 3 }\n', 'utf8');
    const initialMain =
      'import "./helper.ak"\n' +
      'func compute_it(n: i64) -> i64 { return helper_calc(n) }\n' +
      'func main() -> i32 { var tag = "🔥"; return compute_it(4) as i32 }\n';
    fs.writeFileSync(mainPath, initialMain, 'utf8');

    const lsp = new LspClient(wsDir);
    const initResp = await lsp.request('initialize', { rootUri: `file://${wsDir}` });
    assert.equal(initResp.result.serverInfo.name, 'aksum-lsp');
    assert.equal(initResp.result.serverInfo.version, '3.0.1');
    assert.equal(initResp.result.capabilities.positionEncoding, 'utf-16');
    lsp.sendRaw({ jsonrpc: '2.0', method: 'initialized', params: {} });

    const uri = `file://${mainPath}`;
    lsp.sendRaw({
      jsonrpc: '2.0',
      method: 'textDocument/didOpen',
      params: { textDocument: { uri, languageId: 'aksum', version: 1, text: initialMain } },
    });

    // Hover over compute_it call after surrogate pair 🔥
    const line2Prefix = 'func main() -> i32 { var tag = "🔥"; return ';
    const chUtf16 = Buffer.from(line2Prefix, 'utf16le').length / 2;
    const hover = await lsp.request('textDocument/hover', {
      textDocument: { uri },
      position: { line: 2, character: chUtf16 },
    });
    assert.match(hover.result.contents.value, /func compute_it/);

    // Definition jumps to line 1
    const def = await lsp.request('textDocument/definition', {
      textDocument: { uri },
      position: { line: 2, character: chUtf16 },
    });
    assert.equal(def.result.uri, uri);
    assert.equal(def.result.range.start.line, 1);

    // Cross-file definition into helper.ak
    const hDef = await lsp.request('textDocument/definition', {
      textDocument: { uri },
      position: { line: 1, character: 42 },
    });
    assert.equal(hDef.result.uri, `file://${modPath}`);

    // Incremental didChange replacing compute_it -> run_calc on line 1
    const symBefore = await lsp.request('textDocument/documentSymbol', { textDocument: { uri } });
    assert.ok(symBefore.result.some((s) => s.name === 'compute_it'));

    lsp.sendRaw({
      jsonrpc: '2.0',
      method: 'textDocument/didChange',
      params: {
        textDocument: { uri, version: 2 },
        contentChanges: [
          { range: { start: { line: 1, character: 5 }, end: { line: 1, character: 15 } }, text: 'run_calc' },
        ],
      },
    });
    const symAfter = await lsp.request('textDocument/documentSymbol', { textDocument: { uri } });
    assert.ok(symAfter.result.some((s) => s.name === 'run_calc'));

    // Completion, formatting, signatureHelp, rename
    const comp = await lsp.request('textDocument/completion', {
      textDocument: { uri },
      position: { line: 1, character: 42 },
    });
    assert.ok(Array.isArray(comp.result) && comp.result.some((c) => c.label === 'helper_calc'));

    const fmt = await lsp.request('textDocument/formatting', { textDocument: { uri } });
    assert.ok(Array.isArray(fmt.result));

    const sig = await lsp.request('textDocument/signatureHelp', {
      textDocument: { uri },
      position: { line: 1, character: 52 },
    });
    assert.ok(Array.isArray(sig.result.signatures));

    const ren = await lsp.request('textDocument/rename', {
      textDocument: { uri },
      position: { line: 1, character: 7 },
      newName: 'run_value',
    });
    assert.ok(ren.result.changes[uri].length >= 1);

    // Cancel & error codes
    lsp.sendRaw({ jsonrpc: '2.0', method: '$/cancelRequest', params: { id: 999 } });
    const badMethod = await lsp.request('nonexistent/request', {});
    assert.equal(badMethod.error.code, -32601);

    const badParams = await lsp.request('textDocument/hover', {});
    assert.equal(badParams.error.code, -32602);

    lsp.sendRaw({ jsonrpc: '2.0', method: 'textDocument/didClose', params: { textDocument: { uri } } });
    const rc = await lsp.close();
    assert.equal(rc, 0);
  } finally {
    fs.rmSync(wsDir, { recursive: true, force: true });
  }
});

test('VS Code extension package manifest declares valid 3.0.1 targets and commands', () => {
  const vsPkg = JSON.parse(fs.readFileSync(path.resolve(ROOT_DIR, 'editors/vscode/package.json'), 'utf8'));
  assert.equal(vsPkg.version, '3.0.1');
  const targets = vsPkg.contributes.configuration.properties['aksum.target'].enum;
  for (const t of ['x86_64-linux-gnu', 'aarch64-linux-gnu', 'wasm32-wasi', 'wasm32']) {
    assert.ok(targets.includes(t), `Missing target ${t}`);
  }
  assert.ok(fs.existsSync(path.resolve(ROOT_DIR, 'editors/vscode/src/extension.ts')));
});

test('LSP E2E supports .ኣክ multi-file projects, Ge\'ez & English completions, bilingual hover, and UTF-16 diagnostics', async () => {
  const wsDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ak_lsp_geez_'));
  try {
    const mathPath = path.join(wsDir, 'math.ኣክ');
    const greetPath = path.join(wsDir, 'greetings.ኣክ');
    const mainPath = path.join(wsDir, 'main.ኣክ');
    fs.writeFileSync(
      mathPath,
      'pub ተግባር ድምር_ፈተና(ዋጋ: i64) -> i64 { ተመለስ ዋጋ + ፪፻፴፬ }\n',
      'utf8',
    );
    fs.writeFileSync(
      greetPath,
      'pub ተግባር ሰላምታ(ስም: str) -> str { ተመለስ "ሰላም " + ስም }\n',
      'utf8',
    );
    const validSrc =
      'ጨምር "./math.ኣክ"\n' +
      'ጨምር "./greetings.ኣክ"\n' +
      'ተግባር ዋና() -> i32 { ለውጥ ውጤት: i64 = ድምር_ፈተና(፳፭); አትም(ሰላምታ("አክሱም"), ውጤት); ተመለስ 0 }\n';
    fs.writeFileSync(mainPath, validSrc, 'utf8');

    const lsp = new LspClient(wsDir);
    await lsp.request('initialize', { rootUri: `file://${wsDir}` });
    lsp.sendRaw({ jsonrpc: '2.0', method: 'initialized', params: {} });

    const uri = `file://${mainPath}`;
    lsp.sendRaw({
      jsonrpc: '2.0',
      method: 'textDocument/didOpen',
      params: { textDocument: { uri, languageId: 'aksum', version: 1, text: validSrc } },
    });

    const comp = await lsp.request('textDocument/completion', {
      textDocument: { uri },
      position: { line: 2, character: 10 },
    });
    assert.ok(Array.isArray(comp.result));
    for (const lbl of ['ተግባር', 'ለውጥ', 'ከሆነ', 'ዋና', 'አትም', 'func', 'var', 'let', 'ድምር_ፈተና', 'ሰላምታ']) {
      assert.ok(comp.result.some((c) => c.label === lbl), `Missing completion item: ${lbl}`);
    }

    // Hover over Ge'ez keyword `ተግባር` on line 2 col 1
    const kwHover = await lsp.request('textDocument/hover', {
      textDocument: { uri },
      position: { line: 2, character: 1 },
    });
    assert.match(kwHover.result.contents.value, /func/);

    // Cross-file definition into math.ኣክ and greetings.ኣክ
    const line2 = validSrc.split('\n')[2];
    const mathCol = Buffer.from(line2.slice(0, line2.indexOf('ድምር_ፈተና')), 'utf16le').length / 2;
    const mathDef = await lsp.request('textDocument/definition', {
      textDocument: { uri },
      position: { line: 2, character: mathCol + 1 },
    });
    assert.equal(mathDef.result.uri, `file://${mathPath}`);

    const greetCol = Buffer.from(line2.slice(0, line2.indexOf('ሰላምታ')), 'utf16le').length / 2;
    const greetDef = await lsp.request('textDocument/definition', {
      textDocument: { uri },
      position: { line: 2, character: greetCol + 1 },
    });
    assert.equal(greetDef.result.uri, `file://${greetPath}`);

    // Formatting preserves Ge'ez syntax and .ኣክ imports
    const fmt = await lsp.request('textDocument/formatting', { textDocument: { uri } });
    assert.ok(Array.isArray(fmt.result) && fmt.result.length === 1);
    assert.match(fmt.result[0].newText, /ተግባር ዋና/);

    // Edit with bad Ethiopic sequence triggers diagnostic on .ኣክ file
    lsp.diagnostics.length = 0;
    lsp.sendRaw({
      jsonrpc: '2.0',
      method: 'textDocument/didChange',
      params: {
        textDocument: { uri, version: 2 },
        contentChanges: [{ text: 'ተግባር ዋና() -> i32 { ለውጥ ሀ = ፩፪; ተመለስ 0 }\n' }],
      },
    });
    await new Promise((r) => setTimeout(r, 150));
    const pub = lsp.diagnostics.find((d) => d.uri === uri);
    assert.ok(pub && pub.diagnostics.length >= 1);

    // Verify Ethiopic numeral hover in math.ኣክ directly
    const mathUri = `file://${mathPath}`;
    const mathSrc = fs.readFileSync(mathPath, 'utf8');
    lsp.sendRaw({
      jsonrpc: '2.0',
      method: 'textDocument/didOpen',
      params: { textDocument: { uri: mathUri, languageId: 'aksum', version: 1, text: mathSrc } },
    });
    const numCol = Buffer.from(mathSrc.slice(0, mathSrc.indexOf('፪፻፴፬')), 'utf16le').length / 2;
    const numHover = await lsp.request('textDocument/hover', {
      textDocument: { uri: mathUri },
      position: { line: 0, character: numCol + 1 },
    });
    assert.match(numHover.result.contents.value, /234/);

    const rc = await lsp.close();
    assert.equal(rc, 0);
  } finally {
    fs.rmSync(wsDir, { recursive: true, force: true });
  }
});
