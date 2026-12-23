import express, { type NextFunction, type Request, type Response } from 'express';
import { execFile, spawn, type ChildProcess, type ChildProcessWithoutNullStreams } from 'node:child_process';
import { createHmac, randomBytes, randomUUID, timingSafeEqual } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { promisify } from 'node:util';

const execFileAsync = promisify(execFile);

const ROOT_DIR = process.cwd();
const WORKSPACE_ROOT = path.resolve(ROOT_DIR, '.studio_workspace');
function resolveAksumBin(): string {
  if (process.platform === 'win32') {
    const winCandidates = [
      path.resolve(ROOT_DIR, 'dist/windows-x64/aksum.exe'),
      path.resolve(ROOT_DIR, 'c-compiler/build-win64/aksum.exe'),
      path.resolve(ROOT_DIR, 'c-compiler/build/aksum.exe'),
    ];
    for (const candidate of winCandidates) {
      if (fs.existsSync(candidate)) return candidate;
    }
    return winCandidates[1];
  }
  return path.resolve(ROOT_DIR, 'c-compiler/build/aksum');
}

const AKSUM_BIN = resolveAksumBin();
const STD_DIR = path.resolve(ROOT_DIR, 'lib/std');
const PORT = Number(process.env.PORT || 3000);
const STUDIO_TOKEN = (process.env.AKSUM_STUDIO_TOKEN || '').trim();
const STUDIO_VERSION = '3.0.1';
const CSRF_SECRET = (process.env.AKSUM_CSRF_SECRET || '').trim() || randomBytes(32).toString('hex');
let activeCmdCount = 0;
const MAX_CONCURRENT_CMDS = 6;

interface TreeNode {
  name: string;
  path: string;
  type: 'file' | 'dir';
  children?: TreeNode[];
}

interface WorkspaceTestItem {
  path: string;
  name: string;
  projectDir: string;
}

interface GitFileEntry {
  path: string;
  status: string;
  staged: boolean;
}

const VALID_PROJECT_TEMPLATES = new Set(['cli', 'lib', 'net', 'gui', 'sys', 'shared']);
const WASI_EXEC_SCRIPT = `
import { WASI } from 'node:wasi';
import fs from 'node:fs';
const wasmPath = process.argv[1];
const bytes = fs.readFileSync(wasmPath);
const mod = await WebAssembly.compile(bytes);
const wasi = new WASI({ version: 'preview1', args: [wasmPath], returnOnExit: true });
const inst = await WebAssembly.instantiate(mod, wasi.getImportObject());
const rc = wasi.start(inst);
process.exit(typeof rc === 'number' ? rc : 0);
`;

function isAksumSourceFile(name: string): boolean {
  return (
    name.endsWith('.ኣክ') ||
    name.endsWith('.ak') ||
    name.endsWith('.aks') ||
    name.endsWith('.aksum') ||
    name.endsWith('.አክ')
  );
}

function hasAnyAkFile(dir: string): boolean {
  if (!fs.existsSync(dir)) return false;
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    if (ent.name === 'target' || ent.name === '.aksum' || ent.name === '.git' || ent.name === 'node_modules') {
      continue;
    }
    const full = path.join(dir, ent.name);
    if (ent.isFile() && isAksumSourceFile(ent.name)) return true;
    if (ent.isDirectory() && hasAnyAkFile(full)) return true;
  }
  return false;
}

function writeIfMissing(filePath: string, content: string): void {
  if (!fs.existsSync(filePath)) {
    fs.mkdirSync(path.dirname(filePath), { recursive: true });
    fs.writeFileSync(filePath, content, 'utf8');
  }
}

function ensureStarterWorkspace(): void {
  fs.mkdirSync(WORKSPACE_ROOT, { recursive: true });
  if (hasAnyAkFile(WORKSPACE_ROOT)) return;

  const starterDir = path.join(WORKSPACE_ROOT, 'geez_project');
  fs.mkdirSync(path.join(starterDir, 'src'), { recursive: true });
  fs.mkdirSync(path.join(starterDir, 'tests'), { recursive: true });

  writeIfMissing(
    path.join(starterDir, 'aksum.toml'),
    `[package]\nname = "geez_project"\nversion = "0.1.0"\nentry = "src/main.ኣክ"\n\n[test]\ndir = "tests"\n`,
  );

  writeIfMissing(
    path.join(starterDir, 'src/math.ኣክ'),
    `// Multi-module AKSUM math library
ተግባር ድምር_ክልል(ከ: int, መጨረሻ: int): int {
    ለውጥ ድምር = 0
    ለውጥ i = ከ
    እስከ i <= መጨረሻ {
        ድምር += i
        i += 1
    }
    ተመለስ ድምር
}

func factorial(n: int): int {
    if n <= 1 { return 1; }
    return n * factorial(n - 1);
}
`,
  );

  writeIfMissing(
    path.join(starterDir, 'src/greetings.ኣክ'),
    `// Multi-module AKSUM greetings helper
ተግባር ሰላምታ_ስጥ(ስም: str): str {
    ተመለስ "ሰላም " + ስም + "!"
}
`,
  );

  writeIfMissing(
    path.join(starterDir, 'src/main.ኣክ'),
    `// AKSUM 3.0 Multi-File Project
ጨምር "./math.ኣክ"
ጨምር "./greetings.ኣክ"

struct Summary {
    range_sum: int
    fact5: int
}

ተግባር ዋና(): int {
    var s = Summary {
        range_sum: ድምር_ክልል(1, 10),
        fact5: factorial(5)
    };
    አትም(ሰላምታ_ስጥ("አክሱም"), "| Range 1..10 =", s.range_sum, "| 5! =", s.fact5);
    ተመለስ 0
}
`,
  );

  writeIfMissing(
    path.join(starterDir, 'tests/math_test.ኣክ'),
    `import "../src/math.ኣክ"
import "std/test"

func main(): int {
    test_suite_begin("geez_project");
    test_eq_i("range_sum_1_to_10", ድምር_ክልል(1, 10), 55);
    test_eq_i("factorial_5", factorial(5), 120);
    return 0;
}
`,
  );

  const playgroundDir = path.join(WORKSPACE_ROOT, 'examples');
  fs.mkdirSync(playgroundDir, { recursive: true });
  writeIfMissing(
    path.join(playgroundDir, 'async_hello.ኣክ'),
    `// Minimal AKSUM standalone program
func compute(a: int, b: int): int {
    return a * 3 + b;
}

func main(): int {
    var result: int = compute(10, 12);
    println("compute(10, 12) =", result);
    return 0;
}
`,
  );
}

function pathOrLstatExists(p: string): boolean {
  try {
    fs.lstatSync(p);
    return true;
  } catch {
    return false;
  }
}

function resolveConfinedPath(relPath: string): string {
  if (typeof relPath !== 'string' || relPath.length === 0) {
    throw new Error('Path is required');
  }
  if (relPath.includes('\0') || relPath.includes('\\')) {
    throw new Error('Invalid characters in path');
  }
  const trimmed = relPath.replace(/^\/+/, '');
  const segments = trimmed.split('/').filter(Boolean);
  if (segments.some((s) => s === '.' || s === '..')) {
    throw new Error('Path traversal is not permitted');
  }
  const candidate = path.resolve(WORKSPACE_ROOT, ...segments);
  const wsReal = fs.realpathSync(WORKSPACE_ROOT);

  // Verify no intermediate/target symlink escapes WORKSPACE_ROOT
  let probe = candidate;
  const tail: string[] = [];
  while (!pathOrLstatExists(probe)) {
    const parent = path.dirname(probe);
    if (parent === probe) break;
    tail.unshift(path.basename(probe));
    probe = parent;
  }
  let realAncestor: string;
  try {
    realAncestor = fs.realpathSync(probe);
  } catch {
    throw new Error('Broken or inaccessible workspace path');
  }
  if (realAncestor !== wsReal && !realAncestor.startsWith(wsReal + path.sep)) {
    throw new Error('Resolved path escapes workspace root');
  }
  const full = path.join(realAncestor, ...tail);
  if (full !== wsReal && !full.startsWith(wsReal + path.sep)) {
    throw new Error('Path escapes workspace root');
  }
  return full;
}

function buildTree(dir: string, relBase = ''): TreeNode[] {
  const entries = fs.readdirSync(dir, { withFileTypes: true });
  entries.sort((a, b) => {
    if (a.isDirectory() !== b.isDirectory()) return a.isDirectory() ? -1 : 1;
    return a.name.localeCompare(b.name);
  });
  const nodes: TreeNode[] = [];
  for (const ent of entries) {
    if (ent.name === 'target' || ent.name === '.aksum' || ent.name === '.git' || ent.name === 'node_modules') {
      continue;
    }
    const rel = relBase ? `${relBase}/${ent.name}` : ent.name;
    const full = path.join(dir, ent.name);
    if (ent.isDirectory()) {
      nodes.push({
        name: ent.name,
        path: rel,
        type: 'dir',
        children: buildTree(full, rel),
      });
    } else if (ent.isFile()) {
      nodes.push({
        name: ent.name,
        path: rel,
        type: 'file',
      });
    }
  }
  return nodes;
}

function findProjectRootForFile(absFile: string): string {
  let cur = fs.statSync(absFile).isDirectory() ? absFile : path.dirname(absFile);
  while (cur.startsWith(WORKSPACE_ROOT)) {
    if (fs.existsSync(path.join(cur, 'aksum.toml'))) return cur;
    if (cur === WORKSPACE_ROOT) break;
    cur = path.dirname(cur);
  }
  return path.dirname(absFile);
}

let aksumBuildPromise: Promise<boolean> | null = null;

async function ensureAksumBuilt(): Promise<boolean> {
  if (fs.existsSync(AKSUM_BIN)) return true;
  if (process.platform === 'win32') return false;
  if (!aksumBuildPromise) {
    aksumBuildPromise = (async () => {
      try {
        const cDir = path.resolve(ROOT_DIR, 'c-compiler');
        if (!fs.existsSync(path.join(cDir, 'Makefile'))) return false;
        await execFileAsync('make', ['-C', cDir, 'all'], {
          timeout: 60000,
          maxBuffer: 2 * 1024 * 1024,
        });
        return fs.existsSync(AKSUM_BIN);
      } catch (err) {
        console.error('Failed to auto-build native aksum compiler:', sanitizeErrorMessage(err));
        return fs.existsSync(AKSUM_BIN);
      } finally {
        aksumBuildPromise = null;
      }
    })();
  }
  return aksumBuildPromise;
}

async function runAksumCmd(
  args: string[],
  cwd: string,
  timeoutMs = 8000,
): Promise<{ exitCode: number; stdout: string; stderr: string; durationMs: number }> {
  if (!fs.existsSync(AKSUM_BIN)) {
    await ensureAksumBuilt();
  }
  if (!fs.existsSync(AKSUM_BIN)) {
    return {
      exitCode: 127,
      stdout: '',
      stderr: 'Native AKSUM compiler binary is unavailable. Build c-compiler first.',
      durationMs: 0,
    };
  }
  if (activeCmdCount >= MAX_CONCURRENT_CMDS) {
    return {
      exitCode: 429,
      stdout: '',
      stderr: 'Server busy: too many concurrent compiler invocations.',
      durationMs: 0,
    };
  }
  activeCmdCount++;
  const t0 = Date.now();
  try {
    const { stdout, stderr } = await execFileAsync(AKSUM_BIN, args, {
      cwd,
      timeout: timeoutMs,
      maxBuffer: 512 * 1024,
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR, AKSUM_WORKSPACE_ROOT: WORKSPACE_ROOT },
    });
    return { exitCode: 0, stdout, stderr, durationMs: Date.now() - t0 };
  } catch (err: unknown) {
    const e = err as { code?: number | string; stdout?: string; stderr?: string; message?: string };
    return {
      exitCode: typeof e.code === 'number' ? e.code : 1,
      stdout: e.stdout ?? '',
      stderr: e.stderr || e.message || 'Execution failed',
      durationMs: Date.now() - t0,
    };
  } finally {
    activeCmdCount = Math.max(0, activeCmdCount - 1);
  }
}

function discoverWorkspaceTests(): WorkspaceTestItem[] {
  const results: WorkspaceTestItem[] = [];
  const walk = (dir: string, relBase: string) => {
    const entries = fs.readdirSync(dir, { withFileTypes: true });
    entries.sort((a, b) => a.name.localeCompare(b.name));
    for (const ent of entries) {
      if (ent.name === 'target' || ent.name === '.aksum' || ent.name === '.git' || ent.name === 'node_modules') {
        continue;
      }
      const rel = relBase ? `${relBase}/${ent.name}` : ent.name;
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) {
        walk(full, rel);
      } else if (ent.isFile() && isAksumSourceFile(ent.name)) {
        const inTestsDir = /(?:^|\/)tests\//.test(rel);
        const isNamedTest =
          ent.name.endsWith('_test.ኣክ') ||
          ent.name.endsWith('_test.ak') ||
          ent.name.endsWith('_test.aks') ||
          ent.name.startsWith('test_');
        if (inTestsDir || isNamedTest) {
          const projRoot = findProjectRootForFile(full);
          const projRel = path.relative(WORKSPACE_ROOT, projRoot) || '.';
          results.push({
            path: rel,
            name: ent.name,
            projectDir: projRel,
          });
        }
      }
    }
  };
  walk(WORKSPACE_ROOT, '');
  return results;
}

async function runWorkspaceGit(args: string[]): Promise<{ ok: boolean; stdout: string; stderr: string }> {
  try {
    const { stdout, stderr } = await execFileAsync('git', args, {
      cwd: WORKSPACE_ROOT,
      timeout: 5000,
      maxBuffer: 512 * 1024,
    });
    return { ok: true, stdout, stderr };
  } catch (err: unknown) {
    const e = err as { stdout?: string; stderr?: string; message?: string };
    return {
      ok: false,
      stdout: e.stdout ?? '',
      stderr: e.stderr || e.message || 'git command failed',
    };
  }
}

function parseGitStatusPorcelain(raw: string): GitFileEntry[] {
  const entries: GitFileEntry[] = [];
  for (const line of raw.split('\n')) {
    if (line.length < 4) continue;
    const x = line[0];
    const y = line[1];
    let filePath = line.slice(3);
    const arrow = filePath.indexOf(' -> ');
    if (arrow !== -1) filePath = filePath.slice(arrow + 4);
    const status = `${x}${y}`.trim() || 'M';
    entries.push({
      path: filePath,
      status,
      staged: x !== ' ' && x !== '?',
    });
  }
  return entries;
}


class AksumLspBridge {
  private proc: ChildProcessWithoutNullStreams | null = null;
  private nextId = 1;
  private buffer = Buffer.alloc(0);
  private pending = new Map<number, { resolve: (val: unknown) => void; reject: (err: Error) => void }>();
  private latestDiags = new Map<string, unknown[]>();
  private initialized = false;
  private queue: Promise<unknown> = Promise.resolve();

  private async ensureStarted(): Promise<void> {
    if (this.proc && !this.proc.killed && this.proc.exitCode === null) return;
    if (!fs.existsSync(AKSUM_BIN)) {
      await ensureAksumBuilt();
    }
    if (!fs.existsSync(AKSUM_BIN)) {
      throw new Error('Native AKSUM compiler binary is unavailable. Build c-compiler first.');
    }
    this.initialized = false;
    this.buffer = Buffer.alloc(0);
    const proc = spawn(AKSUM_BIN, ['lsp'], {
      cwd: WORKSPACE_ROOT,
      stdio: ['pipe', 'pipe', 'pipe'],
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR, AKSUM_WORKSPACE_ROOT: WORKSPACE_ROOT },
    });
    this.proc = proc;
    proc.stdin.on('error', () => {
      // Handled via proc error/exit listeners
    });
    proc.stdout.on('error', () => {
      // Ignore stream close errors
    });
    proc.stderr.on('error', () => {
      // Ignore stream close errors
    });
    proc.stderr.on('data', () => {
      // Drain stderr to prevent pipe backpressure
    });
    proc.stdout.on('data', (chunk: Buffer) => this.onData(chunk));
    proc.on('error', (err) => {
      if (this.proc === proc) {
        this.proc = null;
        this.initialized = false;
      }
      for (const p of this.pending.values()) {
        p.reject(new Error(`LSP process error: ${err.message}`));
      }
      this.pending.clear();
    });
    proc.on('exit', () => {
      if (this.proc === proc) {
        this.proc = null;
        this.initialized = false;
      }
      for (const p of this.pending.values()) p.reject(new Error('LSP process exited'));
      this.pending.clear();
    });
  }

  private onData(chunk: Buffer): void {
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
      const msgStart = sep + 4;
      if (this.buffer.length < msgStart + clen) break;
      const bodyStr = this.buffer.subarray(msgStart, msgStart + clen).toString('utf8');
      this.buffer = this.buffer.subarray(msgStart + clen);
      try {
        const msg = JSON.parse(bodyStr) as {
          id?: number;
          method?: string;
          params?: { uri?: string; diagnostics?: unknown[] };
          result?: unknown;
          error?: { message?: string };
        };
        if (msg.method === 'textDocument/publishDiagnostics' && msg.params?.uri) {
          this.latestDiags.set(msg.params.uri, msg.params.diagnostics ?? []);
        } else if (typeof msg.id === 'number') {
          const waiter = this.pending.get(msg.id);
          if (waiter) {
            this.pending.delete(msg.id);
            if (msg.error) waiter.reject(new Error(msg.error.message || 'LSP error'));
            else waiter.resolve(msg.result);
          }
        }
      } catch {
        // Ignore malformed JSON frame
      }
    }
  }

  private sendFrame(obj: unknown): void {
    if (
      !this.proc ||
      this.proc.killed ||
      this.proc.exitCode !== null ||
      this.proc.stdin.destroyed ||
      !this.proc.stdin.writable
    ) {
      throw new Error('LSP not running');
    }
    const json = JSON.stringify(obj);
    const bytes = Buffer.from(json, 'utf8');
    const header = Buffer.from(`Content-Length: ${bytes.length}\r\n\r\n`, 'ascii');
    this.proc.stdin.write(Buffer.concat([header, bytes]));
  }

  private sendRequest(method: string, params: unknown, timeoutMs = 4000): Promise<unknown> {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`LSP request '${method}' timed out`));
      }, timeoutMs);
      const rejectWaiter = (err: Error) => {
        clearTimeout(timer);
        this.pending.delete(id);
        reject(err);
      };
      this.pending.set(id, {
        resolve: (val) => {
          clearTimeout(timer);
          resolve(val);
        },
        reject: (err) => {
          clearTimeout(timer);
          reject(err);
        },
      });
      try {
        this.sendFrame({ jsonrpc: '2.0', id, method, params });
      } catch (err) {
        rejectWaiter(err instanceof Error ? err : new Error('LSP write failed'));
      }
    });
  }

  async execute<T>(fn: () => Promise<T>): Promise<T> {
    const run = this.queue.then(fn, fn);
    this.queue = run.then(() => undefined, () => undefined);
    return run;
  }

  async syncAndQuery(payload: {
    uri: string;
    text: string;
    action: string;
    line?: number;
    character?: number;
    newName?: string;
    query?: string;
  }): Promise<{ result: unknown; diagnostics: unknown[] }> {
    return this.execute(async () => {
      await this.ensureStarted();
      if (!this.initialized) {
        await this.sendRequest('initialize', { rootUri: `file://${WORKSPACE_ROOT}` });
        this.sendFrame({ jsonrpc: '2.0', method: 'initialized', params: {} });
        this.initialized = true;
      }
      this.sendFrame({
        jsonrpc: '2.0',
        method: 'textDocument/didOpen',
        params: {
          textDocument: {
            uri: payload.uri,
            languageId: 'aksum',
            version: Date.now(),
            text: payload.text,
          },
        },
      });

      const pos = { line: payload.line ?? 0, character: payload.character ?? 0 };
      const td = { uri: payload.uri };
      let result: unknown = null;

      switch (payload.action) {
        case 'diagnostics':
          // Wait briefly via a lightweight foldingRange barrier so publishDiagnostics arrives first
          await this.sendRequest('textDocument/foldingRange', { textDocument: td });
          result = this.latestDiags.get(payload.uri) ?? [];
          break;
        case 'hover':
          result = await this.sendRequest('textDocument/hover', { textDocument: td, position: pos });
          break;
        case 'definition':
          result = await this.sendRequest('textDocument/definition', { textDocument: td, position: pos });
          break;
        case 'references':
          result = await this.sendRequest('textDocument/references', { textDocument: td, position: pos });
          break;
        case 'completion':
          result = await this.sendRequest('textDocument/completion', { textDocument: td, position: pos });
          break;
        case 'signatureHelp':
          result = await this.sendRequest('textDocument/signatureHelp', { textDocument: td, position: pos });
          break;
        case 'documentSymbol':
          result = await this.sendRequest('textDocument/documentSymbol', { textDocument: td });
          break;
        case 'workspaceSymbol':
          result = await this.sendRequest('workspace/symbol', { query: payload.query ?? '' });
          break;
        case 'foldingRange':
          result = await this.sendRequest('textDocument/foldingRange', { textDocument: td });
          break;
        case 'formatting':
          result = await this.sendRequest('textDocument/formatting', { textDocument: td });
          break;
        case 'rename':
          result = await this.sendRequest('textDocument/rename', {
            textDocument: td,
            position: pos,
            newName: payload.newName ?? 'renamed_sym',
          });
          break;
        default:
          throw new Error(`Unsupported LSP action '${payload.action}'`);
      }

      return {
        result,
        diagnostics: this.latestDiags.get(payload.uri) ?? [],
      };
    });
  }

  shutdown(): void {
    if (this.proc && !this.proc.killed) {
      this.proc.kill('SIGTERM');
    }
    this.proc = null;
  }
}

const lspBridge = new AksumLspBridge();

interface DapStackFrame {
  id: number;
  name: string;
  line: number;
  column: number;
  instructionPointerReference?: string;
  source?: { name?: string; path?: string; relPath?: string };
}

interface DapVariable {
  name: string;
  value: string;
  type?: string;
  variablesReference: number;
}

interface DapBreakpointInfo {
  id: number;
  verified: boolean;
  line: number;
  path?: string;
}

interface DapSessionState {
  status: 'stopped' | 'terminated' | 'running';
  reason?: string;
  exitCode?: number;
  frames: DapStackFrame[];
  locals: DapVariable[];
  registers: DapVariable[];
  output: string;
  breakpoints: DapBreakpointInfo[];
}

function toWorkspaceRelPath(absOrRelPath: string | undefined): string | undefined {
  if (!absOrRelPath) return undefined;
  try {
    const wsReal = fs.realpathSync(WORKSPACE_ROOT);
    const candidate = path.isAbsolute(absOrRelPath)
      ? absOrRelPath
      : path.resolve(WORKSPACE_ROOT, absOrRelPath);
    const real = fs.existsSync(candidate) ? fs.realpathSync(candidate) : candidate;
    if (real.startsWith(wsReal + path.sep)) {
      return path.relative(wsReal, real).replace(/\\/g, '/');
    }
  } catch {
    // Ignore outside paths
  }
  return undefined;
}

function stripAksumExtension(fileName: string): string {
  for (const ext of ['.ኣክ', '.አክ', '.aksum', '.aks', '.ak']) {
    if (fileName.endsWith(ext) && fileName.length > ext.length) {
      return fileName.slice(0, fileName.length - ext.length);
    }
  }
  return fileName;
}

function sanitizeArtifactStem(absPath: string): string {
  const base = stripAksumExtension(path.basename(absPath));
  const clean = base.replace(/[^\w\u1200-\u137F.-]/g, '_');
  return clean || 'program';
}

function detectGuiAppFromSource(absEntryPath: string): boolean {
  try {
    const src = fs.readFileSync(absEntryPath, 'utf8');
    if (
      /import\s+["']std\/gui["']/.test(src) ||
      /ጨምር\s+["']std\/gui["']/.test(src) ||
      /\bgui_(?:canvas_new|draw_box|draw_text|draw_progress|present|x11_)\b/.test(src)
    ) {
      return true;
    }
  } catch {
    // Ignore read errors
  }
  return false;
}

function detectGuiAppFromOutput(text: string): boolean {
  if (!text) return false;
  if (/\x1b\[[0-9;?]*[A-Za-z]/.test(text)) return true;
  if (/[┌┐└┘╔╗╚╝═║│─█▓░]/.test(text)) return true;
  if (/^\+[-]{3,}.*\+$/m.test(text) && /^\|.*\|$/m.test(text)) return true;
  return false;
}

class AksumDapSession {
  readonly id = randomUUID();
  readonly tmpDir: string;
  readonly sourcePath: string;
  private proc: ChildProcessWithoutNullStreams;
  private seq = 1;
  private buffer = Buffer.alloc(0);
  private pending = new Map<number, { resolve: (val: unknown) => void; reject: (err: Error) => void }>();
  private eventWaiters: Array<{ resolve: (ev: { event: string; body?: Record<string, unknown> }) => void }> = [];
  private queuedEvents: Array<{ event: string; body?: Record<string, unknown> }> = [];
  private status: 'stopped' | 'terminated' | 'running' = 'running';
  private reason = '';
  private exitCode: number | undefined;
  private outputBuf = '';
  private breakpointsByFile = new Map<string, DapBreakpointInfo[]>();
  lastActivity = Date.now();

  constructor(tmpDir: string, sourcePath: string, exePath: string) {
    this.tmpDir = tmpDir;
    this.sourcePath = sourcePath;
    if (!fs.existsSync(AKSUM_BIN)) {
      throw new Error('Native AKSUM compiler binary is unavailable. Build c-compiler first.');
    }
    this.proc = spawn(AKSUM_BIN, ['dap'], {
      cwd: path.dirname(sourcePath),
      stdio: ['pipe', 'pipe', 'pipe'],
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR, AKSUM_WORKSPACE_ROOT: WORKSPACE_ROOT },
    });
    this.proc.stdin.on('error', () => {
      // Handled via proc error/exit listeners
    });
    this.proc.stdout.on('error', () => {
      // Ignore stream close errors
    });
    this.proc.stderr.on('error', () => {
      // Ignore stream close errors
    });
    this.proc.stdout.on('data', (chunk: Buffer) => this.onStdout(chunk));
    this.proc.stderr.on('data', (chunk: Buffer) => {
      if (this.outputBuf.length < 65536) {
        this.outputBuf += chunk.toString('utf8');
      }
    });
    this.proc.on('error', (err) => {
      this.status = 'terminated';
      if (this.exitCode === undefined) this.exitCode = 1;
      if (this.outputBuf.length < 65536) {
        this.outputBuf += `DAP process error: ${err.message}\n`;
      }
      for (const p of this.pending.values()) p.reject(new Error(`DAP process error: ${err.message}`));
      this.pending.clear();
      this.pushEvent({ event: 'terminated', body: { exitCode: this.exitCode } });
    });
    this.proc.on('exit', (code) => {
      this.status = 'terminated';
      if (this.exitCode === undefined && typeof code === 'number') this.exitCode = code;
      for (const p of this.pending.values()) p.reject(new Error('DAP process exited'));
      this.pending.clear();
      this.pushEvent({ event: 'terminated', body: { exitCode: this.exitCode ?? 0 } });
    });
    void exePath;
  }

  getAllBreakpoints(): DapBreakpointInfo[] {
    const all: DapBreakpointInfo[] = [];
    for (const arr of this.breakpointsByFile.values()) {
      all.push(...arr);
    }
    return all;
  }

  private pushEvent(ev: { event: string; body?: Record<string, unknown> }): void {
    const waiter = this.eventWaiters.shift();
    if (waiter) waiter.resolve(ev);
    else this.queuedEvents.push(ev);
  }

  private onStdout(chunk: Buffer): void {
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
      const msgStart = sep + 4;
      if (this.buffer.length < msgStart + clen) break;
      const bodyStr = this.buffer.subarray(msgStart, msgStart + clen).toString('utf8');
      this.buffer = this.buffer.subarray(msgStart + clen);
      try {
        const msg = JSON.parse(bodyStr) as {
          type?: string;
          request_seq?: number;
          success?: boolean;
          message?: string;
          body?: Record<string, unknown>;
          event?: string;
        };
        if (msg.type === 'response' && typeof msg.request_seq === 'number') {
          const waiter = this.pending.get(msg.request_seq);
          if (waiter) {
            this.pending.delete(msg.request_seq);
            if (msg.success === false) {
              waiter.reject(new Error(msg.message || 'DAP request failed'));
            } else {
              waiter.resolve(msg.body ?? {});
            }
          }
        } else if (msg.type === 'event' && msg.event) {
          if (msg.event === 'output' && typeof msg.body?.output === 'string') {
            if (this.outputBuf.length < 65536) {
              this.outputBuf += msg.body.output.slice(0, 65536 - this.outputBuf.length);
            }
          } else if (msg.event === 'stopped') {
            this.status = 'stopped';
            this.reason = String(msg.body?.reason ?? 'breakpoint');
          } else if (msg.event === 'exited') {
            if (typeof msg.body?.exitCode === 'number') this.exitCode = msg.body.exitCode;
          } else if (msg.event === 'terminated') {
            this.status = 'terminated';
          }
          this.pushEvent({ event: msg.event, body: msg.body });
        }
      } catch {
        // Ignore malformed frame
      }
    }
  }

  private sendRequest(command: string, args: unknown = undefined, timeoutMs = 4000): Promise<Record<string, unknown>> {
    this.lastActivity = Date.now();
    if (
      this.status === 'terminated' ||
      this.proc.killed ||
      this.proc.exitCode !== null ||
      this.proc.stdin.destroyed ||
      !this.proc.stdin.writable
    ) {
      return Promise.reject(new Error('DAP process is not running'));
    }
    const seq = this.seq++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(seq);
        reject(new Error(`DAP '${command}' timed out`));
      }, timeoutMs);
      const rejectWaiter = (err: Error) => {
        clearTimeout(timer);
        this.pending.delete(seq);
        reject(err);
      };
      this.pending.set(seq, {
        resolve: (v) => {
          clearTimeout(timer);
          resolve((v as Record<string, unknown>) ?? {});
        },
        reject: (err) => {
          clearTimeout(timer);
          reject(err);
        },
      });
      try {
        const json = JSON.stringify({ seq, type: 'request', command, arguments: args ?? {} });
        const bytes = Buffer.from(json, 'utf8');
        const header = Buffer.from(`Content-Length: ${bytes.length}\r\n\r\n`, 'ascii');
        this.proc.stdin.write(Buffer.concat([header, bytes]));
      } catch (err) {
        rejectWaiter(err instanceof Error ? err : new Error('DAP write failed'));
      }
    });
  }

  private waitForStopOrExit(timeoutMs = 3500): Promise<void> {
    if (this.status === 'terminated') {
      return Promise.resolve();
    }
    return new Promise((resolve) => {
      const deadline = Date.now() + timeoutMs;
      const checkNext = () => {
        if (this.status === 'terminated') {
          resolve();
          return;
        }
        while (this.queuedEvents.length > 0) {
          const ev = this.queuedEvents.shift()!;
          if (ev.event === 'stopped' || ev.event === 'terminated') {
            resolve();
            return;
          }
        }
        const rem = deadline - Date.now();
        if (rem <= 0) {
          resolve();
          return;
        }
        const t = setTimeout(() => {
          const idx = this.eventWaiters.findIndex((w) => w.resolve === onEv);
          if (idx !== -1) this.eventWaiters.splice(idx, 1);
          resolve();
        }, rem);
        const onEv = (ev: { event: string }) => {
          clearTimeout(t);
          if (ev.event === 'stopped' || ev.event === 'terminated') resolve();
          else checkNext();
        };
        this.eventWaiters.push({ resolve: onEv });
      };
      checkNext();
    });
  }

  private async collectState(): Promise<DapSessionState> {
    if (this.status !== 'stopped') {
      return {
        status: this.status,
        reason: this.reason,
        exitCode: this.exitCode,
        frames: [],
        locals: [],
        registers: [],
        output: this.outputBuf,
        breakpoints: this.getAllBreakpoints(),
      };
    }
    try {
      const [stRes, locRes, regRes] = await Promise.all([
        this.sendRequest('stackTrace', { threadId: 1 }),
        this.sendRequest('variables', { variablesReference: 1000 }),
        this.sendRequest('variables', { variablesReference: 2000 }),
      ]);
      const rawFrames = Array.isArray(stRes.stackFrames) ? (stRes.stackFrames as DapStackFrame[]) : [];
      const frames = rawFrames.map((f) => ({
        ...f,
        source: f.source
          ? {
              ...f.source,
              relPath: toWorkspaceRelPath(f.source.path) ?? toWorkspaceRelPath(this.sourcePath),
            }
          : undefined,
      }));
      return {
        status: this.status,
        reason: this.reason,
        exitCode: this.exitCode,
        frames,
        locals: Array.isArray(locRes.variables) ? (locRes.variables as DapVariable[]) : [],
        registers: Array.isArray(regRes.variables) ? (regRes.variables as DapVariable[]) : [],
        output: this.outputBuf,
        breakpoints: this.getAllBreakpoints(),
      };
    } catch {
      return {
        status: this.status,
        reason: this.reason,
        exitCode: this.exitCode,
        frames: [],
        locals: [],
        registers: [],
        output: this.outputBuf,
        breakpoints: this.getAllBreakpoints(),
      };
    }
  }

  async boot(
    exePath: string,
    bpByFile: Map<string, number[]>,
    stopOnEntry: boolean,
  ): Promise<DapSessionState> {
    await this.sendRequest('initialize', { adapterID: 'aksum' });
    await this.sendRequest('launch', { program: exePath, stopOnEntry });
    for (const [absFile, lines] of bpByFile.entries()) {
      if (lines.length > 0) {
        await this.applyBreakpoints(absFile, lines);
      }
    }
    this.queuedEvents = this.queuedEvents.filter((e) => e.event !== 'stopped' && e.event !== 'terminated');
    this.status = 'running';
    await this.sendRequest('configurationDone');
    await this.waitForStopOrExit(4000);
    return this.collectState();
  }

  async applyBreakpoints(absFilePath: string, bpLines: number[]): Promise<DapBreakpointInfo[]> {
    const clean = bpLines
      .filter((n) => Number.isInteger(n) && n >= 1 && n <= 100000)
      .slice(0, 64)
      .map((line) => ({ line }));
    const res = await this.sendRequest('setBreakpoints', {
      source: { path: absFilePath },
      breakpoints: clean,
    });
    const rel = toWorkspaceRelPath(absFilePath) ?? path.basename(absFilePath);
    const list: DapBreakpointInfo[] = Array.isArray(res.breakpoints)
      ? (res.breakpoints as Array<{ id: number; verified: boolean; line: number }>).map((b) => ({
          ...b,
          path: rel,
        }))
      : [];
    if (list.length === 0) {
      this.breakpointsByFile.delete(rel);
    } else {
      this.breakpointsByFile.set(rel, list);
    }
    return this.getAllBreakpoints();
  }

  async stepOrContinue(
    action: 'continue' | 'next' | 'stepIn' | 'stepOut' | 'pause',
  ): Promise<DapSessionState> {
    if (this.status === 'terminated') return this.collectState();
    if (action === 'pause' && this.status === 'stopped') {
      return this.collectState();
    }
    this.queuedEvents = this.queuedEvents.filter((e) => e.event !== 'stopped' && e.event !== 'terminated');
    this.status = 'running';
    await this.sendRequest(action, { threadId: 1 });
    await this.waitForStopOrExit(4000);
    return this.collectState();
  }

  async evaluate(expression: string): Promise<{ result: string; type?: string }> {
    const res = await this.sendRequest('evaluate', { expression: expression.slice(0, 256), frameId: 0 });
    return { result: String(res.result ?? ''), type: res.type ? String(res.type) : undefined };
  }

  async terminate(): Promise<void> {
    try {
      await this.sendRequest('terminate', {}, 600);
    } catch {
      // Ignore terminate errors if already stopped/terminated
    }
    try {
      await this.sendRequest('disconnect', {}, 600);
    } catch {
      // Ignore shutdown errors
    }
    if (!this.proc.killed && this.proc.exitCode === null) {
      this.proc.kill('SIGTERM');
    }
    try {
      fs.rmSync(this.tmpDir, { recursive: true, force: true });
    } catch {
      // Ignore cleanup errors
    }
  }
}

class AksumDapManager {
  private sessions = new Map<string, AksumDapSession>();

  private pruneExpired(): void {
    const cutoff = Date.now() - 5 * 60 * 1000;
    for (const [id, sess] of this.sessions.entries()) {
      if (sess.lastActivity < cutoff) {
        this.sessions.delete(id);
        void sess.terminate();
      }
    }
  }

  async start(absSourcePath: string, bpByFile: Map<string, number[]>, stopOnEntry: boolean) {
    this.pruneExpired();
    while (this.sessions.size >= 4) {
      const oldest = this.sessions.keys().next().value;
      if (!oldest) break;
      const s = this.sessions.get(oldest);
      this.sessions.delete(oldest);
      if (s) await s.terminate();
    }
    const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'aksum_dap_'));
    const exePath = path.join(tmpDir, 'debug_target');
    const cwd = findProjectRootForFile(absSourcePath);
    const build = await runAksumCmd(
      ['build', absSourcePath, '-o', exePath, '--std-dir', STD_DIR, '-O0'],
      cwd,
      10000,
    );
    if (build.exitCode !== 0 || !fs.existsSync(exePath)) {
      fs.rmSync(tmpDir, { recursive: true, force: true });
      throw new Error(build.stderr || build.stdout || 'Debug build failed');
    }
    const session = new AksumDapSession(tmpDir, absSourcePath, exePath);
    this.sessions.set(session.id, session);
    const state = await session.boot(exePath, bpByFile, stopOnEntry);
    return { sessionId: session.id, state };
  }

  get(sessionId: string): AksumDapSession | undefined {
    return this.sessions.get(sessionId);
  }

  async stop(sessionId: string): Promise<void> {
    const sess = this.sessions.get(sessionId);
    if (sess) {
      this.sessions.delete(sessionId);
      await sess.terminate();
    }
  }

  shutdownAll(): void {
    for (const sess of this.sessions.values()) {
      void sess.terminate();
    }
    this.sessions.clear();
  }
}

const dapManager = new AksumDapManager();

interface RunSession {
  id: string;
  relPath: string;
  exePath: string;
  status: 'running' | 'exited' | 'stopped' | 'error';
  exitCode: number | null;
  stdout: string;
  stderr: string;
  isGui: boolean;
  stoppedByUser: boolean;
  startedAt: number;
  durationMs: number;
  proc: ChildProcess | null;
  subscribers: Set<Response>;
  chunks: Array<{ stream: 'stdout' | 'stderr'; data: string }>;
  timeoutHandle: NodeJS.Timeout | null;
}

export class AksumRunManager {
  private sessions = new Map<string, RunSession>();

  private pruneOld(): void {
    const cutoff = Date.now() - 120 * 1000;
    for (const [id, sess] of this.sessions.entries()) {
      if (sess.status !== 'running' && sess.startedAt < cutoff) {
        this.sessions.delete(id);
      }
    }
    while (this.sessions.size > 20) {
      const oldest = this.sessions.keys().next().value;
      if (!oldest) break;
      const s = this.sessions.get(oldest);
      if (s && s.status !== 'running') {
        this.sessions.delete(oldest);
      } else {
        break;
      }
    }
  }

  private emitSse(res: Response, event: string, data: unknown): void {
    try {
      res.write(`event: ${event}\ndata: ${JSON.stringify(data)}\n\n`);
    } catch {
      // Ignore closed stream
    }
  }

  private appendOutput(sess: RunSession, stream: 'stdout' | 'stderr', text: string): void {
    const maxTotal = 512 * 1024;
    const currentLen = sess.stdout.length + sess.stderr.length;
    const slice = currentLen < maxTotal ? text.slice(0, maxTotal - currentLen) : '';
    if (!slice) return;
    if (stream === 'stdout') {
      sess.stdout += slice;
      if (!sess.isGui && detectGuiAppFromOutput(sess.stdout)) {
        sess.isGui = true;
      }
    } else {
      sess.stderr += slice;
    }
    sess.chunks.push({ stream, data: slice });
    for (const sub of sess.subscribers) {
      this.emitSse(sub, 'chunk', { stream, data: slice, isGui: sess.isGui });
    }
  }

  async start(
    relPath: string,
    absSourcePath: string,
    target: string,
    backend: string,
    optLevel: string,
  ): Promise<
    | { ok: true; id: string; isGui: boolean; compileMs: number }
    | { ok: false; phase: 'compile'; exitCode: number; stdout: string; stderr: string; durationMs: number; isGui: boolean }
  > {
    this.pruneOld();
    let activeCount = 0;
    for (const s of this.sessions.values()) {
      if (s.status === 'running') activeCount++;
    }
    if (activeCount >= 6) {
      return {
        ok: false,
        phase: 'compile',
        exitCode: 429,
        stdout: '',
        stderr: 'Too many active running processes. Stop an existing process first.',
        durationMs: 0,
        isGui: false,
      };
    }

    const cwd = findProjectRootForFile(absSourcePath);
    const id = randomUUID();
    const isGui = detectGuiAppFromSource(absSourcePath);
    const runDir = path.join(cwd, 'target', 'run');
    fs.mkdirSync(runDir, { recursive: true });
    const stem = sanitizeArtifactStem(absSourcePath);
    const isWasm = target === 'wasm32-wasi';
    const outPath = path.join(runDir, isWasm ? `${stem}_${id.slice(0, 8)}.wasm` : `${stem}_${id.slice(0, 8)}`);

    const buildArgs = ['build', absSourcePath, '-o', outPath, '--std-dir', STD_DIR, '--target', target];
    if (!isWasm) buildArgs.push('--backend', backend);
    buildArgs.push(optLevel);

    const buildOut = await runAksumCmd(buildArgs, cwd, 12000);
    if (buildOut.exitCode !== 0 || !fs.existsSync(outPath)) {
      try {
        fs.rmSync(outPath, { force: true });
      } catch {
        // Ignore cleanup failure
      }
      return {
        ok: false,
        phase: 'compile',
        exitCode: buildOut.exitCode,
        stdout: buildOut.stdout,
        stderr: buildOut.stderr,
        durationMs: buildOut.durationMs,
        isGui,
      };
    }

    const sess: RunSession = {
      id,
      relPath,
      exePath: outPath,
      status: 'running',
      exitCode: null,
      stdout: '',
      stderr: '',
      isGui,
      stoppedByUser: false,
      startedAt: Date.now(),
      durationMs: 0,
      proc: null,
      subscribers: new Set<Response>(),
      chunks: [],
      timeoutHandle: null,
    };
    this.sessions.set(id, sess);

    const spawnBin = isWasm ? process.execPath : outPath;
    const spawnArgs = isWasm
      ? ['--no-warnings', '--input-type=module', '-e', WASI_EXEC_SCRIPT, outPath]
      : [];

    const proc = spawn(spawnBin, spawnArgs, {
      cwd,
      detached: true,
      stdio: ['ignore', 'pipe', 'pipe'],
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR, AKSUM_WORKSPACE_ROOT: WORKSPACE_ROOT },
    });
    sess.proc = proc;

    proc.stdout?.on('error', () => {
      // Ignore stream close errors
    });
    proc.stderr?.on('error', () => {
      // Ignore stream close errors
    });
    proc.stdout?.on('data', (chunk: Buffer) => {
      this.appendOutput(sess, 'stdout', chunk.toString('utf8'));
    });
    proc.stderr?.on('data', (chunk: Buffer) => {
      this.appendOutput(sess, 'stderr', chunk.toString('utf8'));
    });

    sess.timeoutHandle = setTimeout(() => {
      if (sess.status === 'running') {
        this.appendOutput(sess, 'stderr', '\n[Process terminated after 60s Studio run limit]\n');
        void this.stop(id, false);
      }
    }, 60000);

    const finalize = (code: number | null, signal: NodeJS.Signals | null) => {
      if (sess.status !== 'running') return;
      if (sess.timeoutHandle) {
        clearTimeout(sess.timeoutHandle);
        sess.timeoutHandle = null;
      }
      sess.durationMs = Date.now() - sess.startedAt;
      if (sess.stoppedByUser) {
        sess.status = 'stopped';
        sess.exitCode = typeof code === 'number' ? code : 143;
      } else if (signal) {
        sess.status = 'error';
        sess.exitCode = 128;
      } else {
        sess.status = (code ?? 1) === 0 ? 'exited' : 'error';
        sess.exitCode = code ?? 1;
      }
      sess.proc = null;
      try {
        fs.rmSync(sess.exePath, { force: true });
      } catch {
        // Ignore cleanup failure
      }
      const donePayload = {
        ok: sess.status === 'exited' && sess.exitCode === 0,
        exitCode: sess.exitCode,
        status: sess.status,
        durationMs: sess.durationMs,
        isGui: sess.isGui,
      };
      for (const sub of sess.subscribers) {
        this.emitSse(sub, 'done', donePayload);
        try {
          sub.end();
        } catch {
          // Ignore close failure
        }
      }
      sess.subscribers.clear();
    };

    proc.on('error', (err) => {
      this.appendOutput(sess, 'stderr', err.message || 'Failed to spawn process');
      finalize(1, null);
    });
    proc.on('close', (code, signal) => {
      finalize(code, signal);
    });

    return { ok: true, id, isGui, compileMs: buildOut.durationMs };
  }

  get(id: string): RunSession | undefined {
    return this.sessions.get(id);
  }

  subscribe(id: string, res: Response): boolean {
    const sess = this.sessions.get(id);
    if (!sess) return false;
    res.setHeader('Content-Type', 'text/event-stream; charset=utf-8');
    res.setHeader('Cache-Control', 'no-cache, no-transform');
    res.setHeader('Connection', 'keep-alive');
    res.flushHeaders?.();

    for (const ch of sess.chunks) {
      this.emitSse(res, 'chunk', { stream: ch.stream, data: ch.data, isGui: sess.isGui });
    }
    if (sess.status !== 'running') {
      this.emitSse(res, 'done', {
        ok: sess.status === 'exited' && sess.exitCode === 0,
        exitCode: sess.exitCode ?? 0,
        status: sess.status,
        durationMs: sess.durationMs,
        isGui: sess.isGui,
      });
      res.end();
      return true;
    }

    sess.subscribers.add(res);
    res.on('close', () => {
      sess.subscribers.delete(res);
    });
    return true;
  }

  async stop(id: string, markUserStop = true): Promise<RunSession | undefined> {
    const sess = this.sessions.get(id);
    if (!sess) return undefined;
    if (sess.status !== 'running' || !sess.proc) return sess;
    if (markUserStop) sess.stoppedByUser = true;
    const pid = sess.proc.pid;
    if (pid) {
      try {
        process.kill(-pid, 'SIGTERM');
      } catch {
        try {
          sess.proc.kill('SIGTERM');
        } catch {
          // Ignore
        }
      }
      await new Promise((r) => setTimeout(r, 250));
      if (sess.status === 'running') {
        try {
          process.kill(-pid, 'SIGKILL');
        } catch {
          try {
            sess.proc?.kill('SIGKILL');
          } catch {
            // Ignore
          }
        }
      }
    }
    return sess;
  }

  shutdownAll(): void {
    for (const [id, sess] of this.sessions.entries()) {
      if (sess.timeoutHandle) {
        clearTimeout(sess.timeoutHandle);
        sess.timeoutHandle = null;
      }
      if (sess.status === 'running' && sess.proc?.pid) {
        try {
          process.kill(-sess.proc.pid, 'SIGKILL');
        } catch {
          try {
            sess.proc.kill('SIGKILL');
          } catch {
            // Ignore
          }
        }
      }
      try {
        fs.rmSync(sess.exePath, { force: true });
      } catch {
        // Ignore
      }
      this.sessions.delete(id);
    }
  }
}

interface SearchMatch {
  path: string;
  line: number;
  column: number;
  preview: string;
}

function searchWorkspace(query: string, maxResults = 150): SearchMatch[] {
  const needle = query.trim().toLowerCase();
  if (!needle) return [];
  const matches: SearchMatch[] = [];
  const walk = (dir: string, relBase: string) => {
    if (matches.length >= maxResults) return;
    const entries = fs.readdirSync(dir, { withFileTypes: true });
    for (const ent of entries) {
      if (matches.length >= maxResults) break;
      if (ent.name === 'target' || ent.name === '.aksum' || ent.name === '.git' || ent.name === 'node_modules') {
        continue;
      }
      const rel = relBase ? `${relBase}/${ent.name}` : ent.name;
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) {
        walk(full, rel);
      } else if (ent.isFile()) {
        const st = fs.statSync(full);
        if (st.size > 512 * 1024) continue;
        const txt = fs.readFileSync(full, 'utf8');
        const lines = txt.split('\n');
        for (let i = 0; i < lines.length; i++) {
          const col = lines[i].toLowerCase().indexOf(needle);
          if (col !== -1) {
            matches.push({
              path: rel,
              line: i,
              column: col,
              preview: lines[i].trim().slice(0, 140),
            });
            if (matches.length >= maxResults) break;
          }
        }
      }
    }
  };
  walk(WORKSPACE_ROOT, '');
  return matches;
}

function splitCommandArgs(input: string): string[] {
  const args: string[] = [];
  let cur = '';
  let quote: '"' | "'" | null = null;
  for (let i = 0; i < input.length; i++) {
    const ch = input[i];
    if (quote) {
      if (ch === quote) quote = null;
      else cur += ch;
    } else if (ch === '"' || ch === "'") {
      quote = ch;
    } else if (/\s/.test(ch)) {
      if (cur.length > 0) {
        args.push(cur);
        cur = '';
      }
    } else {
      cur += ch;
    }
  }
  if (cur.length > 0) args.push(cur);
  return args;
}

function sanitizeErrorMessage(err: unknown): string {
  const raw = err instanceof Error ? err.message : 'Request failed';
  return raw.split(ROOT_DIR).join('.').slice(0, 400);
}

function parseConfiguredTrustedOrigins(): { origins: Set<string>; hosts: Set<string> } {
  const origins = new Set<string>();
  const hosts = new Set<string>();

  const addOriginCandidate = (raw: string) => {
    const val = raw.trim();
    if (!val || val === '*' || val.includes('*')) return;
    if (/^https?:\/\//i.test(val)) {
      try {
        const u = new URL(val);
        if ((u.protocol === 'http:' || u.protocol === 'https:') && !u.username && !u.password) {
          origins.add(u.origin.toLowerCase());
          hosts.add(u.host.toLowerCase());
          const m = /^https:\/\/ais-(dev|pre)-([a-z0-9.-]+)$/i.exec(u.origin);
          if (m) {
            const sibling = `https://ais-${m[1].toLowerCase() === 'dev' ? 'pre' : 'dev'}-${m[2]}`;
            origins.add(sibling.toLowerCase());
            hosts.add(`ais-${m[1].toLowerCase() === 'dev' ? 'pre' : 'dev'}-${m[2]}`.toLowerCase());
          }
        }
      } catch {
        // Ignore malformed URL
      }
      return;
    }
    if (/^[a-z0-9.-]+(:\d{1,5})?$/i.test(val)) {
      hosts.add(val.toLowerCase());
    }
  };

  for (const envUrl of [process.env.APP_URL || '', process.env.VITE_APP_URL || '']) {
    if (envUrl.trim()) addOriginCandidate(envUrl);
  }

  for (const entry of (process.env.NG_ALLOWED_HOSTS || '').split(',')) {
    addOriginCandidate(entry);
  }

  for (const entry of (process.env.AKSUM_TRUSTED_ORIGINS || '').split(',')) {
    addOriginCandidate(entry);
  }

  return { origins, hosts };
}

function extractForwardedHosts(req: Request): string[] {
  const candidates: string[] = [];
  const xfHost = req.header('x-forwarded-host');
  if (xfHost) {
    for (const part of xfHost.split(',')) {
      const h = part.trim().toLowerCase();
      if (h && /^[a-z0-9.-]+(:\d{1,5})?$/.test(h)) {
        candidates.push(h);
      }
    }
  }
  const forwarded = req.header('forwarded');
  if (forwarded) {
    for (const seg of forwarded.split(',')) {
      const m = /(?:^|;)\s*host="?([^";\s]+)"?/i.exec(seg);
      if (m && /^[a-z0-9.-]+(:\d{1,5})?$/i.test(m[1])) {
        candidates.push(m[1].toLowerCase());
      }
    }
  }
  const directHost = (req.header('host') || '').trim().toLowerCase();
  if (directHost && /^[a-z0-9.-]+(:\d{1,5})?$/.test(directHost)) {
    candidates.push(directHost);
  }
  return candidates;
}

function isOriginTrusted(rawOrigin: string, req: Request): { valid: boolean; trusted: boolean; normalizedOrigin: string } {
  const trimmed = rawOrigin.trim();
  if (!trimmed || trimmed.toLowerCase() === 'null' || trimmed.includes('*')) {
    return { valid: false, trusted: false, normalizedOrigin: '' };
  }
  let parsed: URL;
  try {
    parsed = new URL(trimmed);
  } catch {
    return { valid: false, trusted: false, normalizedOrigin: '' };
  }
  if ((parsed.protocol !== 'http:' && parsed.protocol !== 'https:') || parsed.username || parsed.password) {
    return { valid: false, trusted: false, normalizedOrigin: '' };
  }

  const normalizedOrigin = parsed.origin.toLowerCase();
  const originHost = parsed.host.toLowerCase();
  const originHostname = parsed.hostname.toLowerCase();
  const originProto = parsed.protocol.slice(0, -1).toLowerCase();

  const configured = parseConfiguredTrustedOrigins();
  if (configured.origins.has(normalizedOrigin) || configured.hosts.has(originHost)) {
    return { valid: true, trusted: true, normalizedOrigin };
  }

  const reqHosts = extractForwardedHosts(req);
  const hostMatched =
    reqHosts.includes(originHost) ||
    reqHosts.some((h) => h.split(':')[0] === originHostname && (parsed.port === '' || h === originHost));
  if (!hostMatched) {
    return { valid: true, trusted: false, normalizedOrigin };
  }

  const xfProto = (req.header('x-forwarded-proto') || '').split(',')[0].trim().toLowerCase();
  if (xfProto === 'https' && originProto === 'http') {
    return { valid: true, trusted: false, normalizedOrigin };
  }

  return { valid: true, trusted: true, normalizedOrigin };
}

function issueCsrfToken(): string {
  const nonce = randomBytes(16).toString('hex');
  const sig = createHmac('sha256', CSRF_SECRET).update(nonce).digest('hex');
  return `${nonce}.${sig}`;
}

function verifyCsrfToken(token: string): boolean {
  const parts = token.trim().split('.');
  if (parts.length !== 2) return false;
  const [nonce, sig] = parts;
  if (!/^[a-f0-9]{32}$/.test(nonce) || !/^[a-f0-9]{64}$/.test(sig)) return false;
  const expected = createHmac('sha256', CSRF_SECRET).update(nonce).digest('hex');
  const sigBuf = Buffer.from(sig, 'utf8');
  const expBuf = Buffer.from(expected, 'utf8');
  return sigBuf.length === expBuf.length && timingSafeEqual(sigBuf, expBuf);
}

function apiSecurityGuard(req: Request, res: Response, next: NextFunction): void {
  res.setHeader('X-Content-Type-Options', 'nosniff');
  res.setHeader('X-Frame-Options', 'SAMEORIGIN');
  res.setHeader('Referrer-Policy', 'same-origin');

  const origin = req.header('origin');
  const originCheck = origin ? isOriginTrusted(origin, req) : null;

  if (originCheck && originCheck.valid && originCheck.trusted) {
    res.setHeader('Vary', 'Origin');
    res.setHeader('Access-Control-Allow-Origin', originCheck.normalizedOrigin);
    res.setHeader('Access-Control-Allow-Credentials', 'true');
  }

  if (req.method === 'OPTIONS') {
    if (origin && (!originCheck || !originCheck.valid || !originCheck.trusted)) {
      res.status(403).json({ ok: false, error: 'Cross-origin preflight rejected', code: 'CROSS_ORIGIN_REJECTED' });
      return;
    }
    res.setHeader('Access-Control-Allow-Methods', 'GET, POST, PUT, DELETE, PATCH, OPTIONS');
    res.setHeader('Access-Control-Allow-Headers', 'Content-Type, Authorization, X-AKSUM-Studio, X-AKSUM-CSRF');
    res.status(204).end();
    return;
  }

  const isMutating = req.method === 'POST' || req.method === 'PUT' || req.method === 'DELETE' || req.method === 'PATCH';
  if (!isMutating) {
    next();
    return;
  }

  const fetchSite = (req.header('sec-fetch-site') || '').trim().toLowerCase();
  if (fetchSite === 'cross-site') {
    res.status(403).json({ ok: false, error: 'Cross-site mutation rejected', code: 'CROSS_SITE_REJECTED' });
    return;
  }

  const fetchMode = (req.header('sec-fetch-mode') || '').trim().toLowerCase();
  if (fetchMode === 'no-cors' || fetchMode === 'navigate') {
    res.status(403).json({ ok: false, error: 'Cross-origin simple mutation rejected', code: 'CSRF_MODE_REJECTED' });
    return;
  }

  if (origin) {
    if (!originCheck || !originCheck.valid) {
      res.status(403).json({ ok: false, error: 'Invalid Origin header', code: 'INVALID_ORIGIN' });
      return;
    }
    if (!originCheck.trusted) {
      res.status(403).json({ ok: false, error: 'Cross-origin mutation rejected', code: 'CROSS_ORIGIN_REJECTED' });
      return;
    }
  } else {
    const referer = req.header('referer');
    if (referer) {
      let refOrigin = '';
      try {
        refOrigin = new URL(referer).origin;
      } catch {
        res.status(403).json({ ok: false, error: 'Invalid Referer header', code: 'INVALID_ORIGIN' });
        return;
      }
      const refCheck = isOriginTrusted(refOrigin, req);
      if (!refCheck.valid || !refCheck.trusted) {
        res.status(403).json({ ok: false, error: 'Cross-origin mutation rejected', code: 'CROSS_ORIGIN_REJECTED' });
        return;
      }
    }
  }

  const csrfHeader = req.header('x-aksum-csrf');
  const isStudioClient = req.header('x-aksum-studio') === '1';
  const hasCookie = Boolean(req.header('cookie'));
  if (csrfHeader !== undefined || isStudioClient || (hasCookie && Boolean(origin))) {
    if (!csrfHeader || !verifyCsrfToken(csrfHeader)) {
      res.status(403).json({ ok: false, error: 'Invalid or missing CSRF token', code: 'CSRF_INVALID' });
      return;
    }
  }

  if (STUDIO_TOKEN) {
    const auth = req.header('authorization') || '';
    const bearer = auth.startsWith('Bearer ') ? auth.slice(7).trim() : '';
    const bBuf = Buffer.from(bearer, 'utf8');
    const tBuf = Buffer.from(STUDIO_TOKEN, 'utf8');
    if (!bearer || bBuf.length !== tBuf.length || !timingSafeEqual(bBuf, tBuf)) {
      res.status(401).json({ ok: false, error: 'Unauthorized Studio API token', code: 'UNAUTHORIZED' });
      return;
    }
  }

  next();
}

async function startServer() {
  ensureStarterWorkspace();
  await ensureAksumBuilt();
  const app = express();
  app.set('trust proxy', true);
  app.use(express.json({ limit: '1mb' }));
  app.use('/api', apiSecurityGuard);

  app.get('/api/health', (_req, res) => {
    res.json({
      ok: true,
      version: STUDIO_VERSION,
      compilerAvailable: fs.existsSync(AKSUM_BIN),
      workspaceRoot: '.studio_workspace',
      authRequired: Boolean(STUDIO_TOKEN),
      csrfToken: issueCsrfToken(),
    });
  });

  app.get('/api/files', (_req, res) => {
    try {
      ensureStarterWorkspace();
      const tree = buildTree(WORKSPACE_ROOT);
      res.json({ ok: true, tree });
    } catch (err: unknown) {
      res.status(500).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.get('/api/file', (req, res) => {
    try {
      const rel = String(req.query.path ?? '');
      const abs = resolveConfinedPath(rel);
      if (!fs.existsSync(abs) || !fs.statSync(abs).isFile()) {
        res.status(404).json({ ok: false, error: 'File not found' });
        return;
      }
      const content = fs.readFileSync(abs, 'utf8');
      res.json({ ok: true, path: rel, content });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.put('/api/file', (req, res) => {
    try {
      const { path: rel, content } = req.body as { path?: string; content?: string };
      if (!rel || typeof content !== 'string') {
        res.status(400).json({ ok: false, error: 'path and string content are required' });
        return;
      }
      const abs = resolveConfinedPath(rel);
      fs.mkdirSync(path.dirname(abs), { recursive: true });
      fs.writeFileSync(abs, content, 'utf8');
      res.json({ ok: true, path: rel });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.delete('/api/file', (req, res) => {
    try {
      const rel = String(req.query.path ?? '');
      const abs = resolveConfinedPath(rel);
      if (abs === fs.realpathSync(WORKSPACE_ROOT)) {
        res.status(400).json({ ok: false, error: 'Cannot delete workspace root' });
        return;
      }
      if (fs.existsSync(abs)) {
        fs.rmSync(abs, { recursive: true, force: true });
      }
      res.json({ ok: true });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/check', async (req, res) => {
    try {
      const { path: rel, target, backend, optLevel } = req.body as {
        path?: string;
        target?: string;
        backend?: string;
        optLevel?: string;
      };
      const abs = resolveConfinedPath(rel ?? '');
      const cwd = findProjectRootForFile(abs);
      const args = ['check', abs, '--std-dir', STD_DIR];
      if (target) args.push('--target', target);
      if (backend) args.push('--backend', backend);
      if (optLevel) args.push(optLevel);
      const out = await runAksumCmd(args, cwd);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/build', async (req, res) => {
    const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'aksum_web_build_'));
    try {
      const {
        path: rel,
        target = 'x86_64-linux-gnu',
        backend = 'native',
        optLevel = '-O2',
        emitIr = false,
        emitLlvm = false,
      } = req.body as {
        path?: string;
        target?: string;
        backend?: string;
        optLevel?: string;
        emitIr?: boolean;
        emitLlvm?: boolean;
      };
      const abs = resolveConfinedPath(rel ?? '');
      const cwd = findProjectRootForFile(abs);
      const isWasm = target === 'wasm32-wasi' || target === 'wasm32';
      const outBin = path.join(tmpDir, emitLlvm ? 'out.ll' : isWasm ? 'out.wasm' : 'out_bin');
      const args = ['build', abs, '-o', outBin, '--std-dir', STD_DIR, '--target', target, '--backend', backend, optLevel];
      if (emitIr) args.push('--emit-ir');
      if (emitLlvm) args.push('--emit-llvm');

      const out = await runAksumCmd(args, cwd);
      let llvmText = '';
      if (emitLlvm && fs.existsSync(outBin)) {
        llvmText = fs.readFileSync(outBin, 'utf8');
      }
      let elfHeader = '';
      let artifactInfo = '';
      if (!emitLlvm && out.exitCode === 0 && fs.existsSync(outBin)) {
        if (isWasm) {
          try {
            const buf = fs.readFileSync(outBin);
            const hasMagic =
              buf.length >= 8 && buf[0] === 0x00 && buf[1] === 0x61 && buf[2] === 0x73 && buf[3] === 0x6d;
            const wasmVer = buf.length >= 8 ? buf.readUInt32LE(4) : 0;
            artifactInfo = hasMagic
              ? `WebAssembly Binary Module (.wasm)\nTarget: ${target}\nSize: ${buf.length} bytes\nMagic: 00 61 73 6d (\\0asm)\nVersion: ${wasmVer}`
              : `Binary output (${buf.length} bytes)`;
          } catch {
            artifactInfo = '';
          }
        } else {
          try {
            const re = await execFileAsync('readelf', ['-h', outBin], { timeout: 3000 });
            elfHeader = re.stdout;
            artifactInfo = re.stdout;
          } catch {
            elfHeader = '';
          }
        }
      }
      res.json({ ok: out.exitCode === 0, ...out, llvmText, elfHeader, artifactInfo });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    } finally {
      fs.rmSync(tmpDir, { recursive: true, force: true });
    }
  });

  app.post('/api/run', async (req, res) => {
    const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'aksum_web_run_'));
    try {
      const {
        path: rel,
        target = 'x86_64-linux-gnu',
        backend = 'native',
        optLevel = '-O2',
      } = req.body as {
        path?: string;
        target?: string;
        backend?: string;
        optLevel?: string;
      };
      const abs = resolveConfinedPath(rel ?? '');
      const cwd = findProjectRootForFile(abs);
      if (target === 'wasm32-wasi') {
        const wasmOut = path.join(tmpDir, 'prog.wasm');
        const buildOut = await runAksumCmd(
          ['build', abs, '-o', wasmOut, '--std-dir', STD_DIR, '--target', 'wasm32-wasi', optLevel],
          cwd,
          10000,
        );
        if (buildOut.exitCode !== 0 || !fs.existsSync(wasmOut)) {
          res.json({ ok: false, ...buildOut });
          return;
        }
        const t0 = Date.now();
        try {
          const { stdout, stderr } = await execFileAsync(
            process.execPath,
            ['--no-warnings', '--input-type=module', '-e', WASI_EXEC_SCRIPT, wasmOut],
            { cwd, timeout: 8000, maxBuffer: 512 * 1024 },
          );
          res.json({ ok: true, exitCode: 0, stdout, stderr, durationMs: Date.now() - t0 });
        } catch (err: unknown) {
          const e = err as { code?: number | string; stdout?: string; stderr?: string; message?: string };
          res.json({
            ok: false,
            exitCode: typeof e.code === 'number' ? e.code : 1,
            stdout: e.stdout ?? '',
            stderr: e.stderr || e.message || 'WASI execution failed',
            durationMs: Date.now() - t0,
          });
        }
        return;
      }
      if (target === 'wasm32') {
        res.status(400).json({
          ok: false,
          exitCode: 1,
          stdout: '',
          stderr:
            "Standalone 'wasm32' builds zero-import WebAssembly library modules (verify via Build or choose 'wasm32-wasi' to run via Node WASI).",
        });
        return;
      }
      if (target !== 'x86_64-linux-gnu' && target !== 'x86_64-linux') {
        res.status(400).json({
          ok: false,
          exitCode: 1,
          stdout: '',
          stderr: `Cross-target '${target}' produces native ELF64 binaries (verified via Build / readelf), but cannot execute directly on an x86_64 host without QEMU.`,
        });
        return;
      }
      const args = ['run', abs, '--std-dir', STD_DIR, '--target', target, '--backend', backend, optLevel];
      const out = await runAksumCmd(args, cwd, 8000);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    } finally {
      fs.rmSync(tmpDir, { recursive: true, force: true });
    }
  });

  app.post('/api/project/new', async (req, res) => {
    try {
      const { name, template = 'cli' } = req.body as { name?: string; template?: string };
      if (!name || !/^[a-zA-Z0-9_-]{1,64}$/.test(name)) {
        res.status(400).json({ ok: false, error: 'Project name must match [a-zA-Z0-9_-]{1,64}' });
        return;
      }
      if (!VALID_PROJECT_TEMPLATES.has(template)) {
        res.status(400).json({
          ok: false,
          error: `Unknown template '${template}' (supported: cli, lib, net, gui, sys, shared)`,
        });
        return;
      }
      const targetDir = resolveConfinedPath(name);
      if (fs.existsSync(targetDir)) {
        res.status(409).json({ ok: false, error: `Project '${name}' already exists in workspace` });
        return;
      }
      const out = await runAksumCmd(['new', name, '--template', template], WORKSPACE_ROOT, 10000);
      const entryPath = fs.existsSync(path.join(targetDir, 'src/main.ኣክ'))
        ? `${name}/src/main.ኣክ`
        : `${name}/src/main.ak`;
      res.json({
        ok: out.exitCode === 0,
        projectDir: name,
        template,
        entryPath,
        ...out,
      });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.get('/api/tests', (_req, res) => {
    try {
      ensureStarterWorkspace();
      const tests = discoverWorkspaceTests();
      res.json({ ok: true, tests });
    } catch (err: unknown) {
      res.status(500).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/test', async (req, res) => {
    try {
      const { path: rel, testFile } = req.body as { path?: string; testFile?: string };
      if (testFile) {
        const absTest = resolveConfinedPath(testFile);
        if (!fs.existsSync(absTest) || !fs.statSync(absTest).isFile()) {
          res.status(404).json({ ok: false, error: 'Test file not found' });
          return;
        }
        const cwd = findProjectRootForFile(absTest);
        const out = await runAksumCmd(['run', absTest, '--std-dir', STD_DIR], cwd, 10000);
        res.json({ ok: out.exitCode === 0, testFile, ...out });
        return;
      }
      const abs = rel ? resolveConfinedPath(rel) : WORKSPACE_ROOT;
      const cwd = findProjectRootForFile(abs);
      const out = await runAksumCmd(['test', '--std-dir', STD_DIR], cwd, 10000);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.get('/api/git/status', async (_req, res) => {
    try {
      if (!fs.existsSync(path.join(WORKSPACE_ROOT, '.git'))) {
        res.json({ ok: true, initialized: false, branch: '', files: [] });
        return;
      }
      const [stRes, brRes] = await Promise.all([
        runWorkspaceGit(['status', '--porcelain=v1', '-uall']),
        runWorkspaceGit(['rev-parse', '--abbrev-ref', 'HEAD']),
      ]);
      const branch = brRes.ok && brRes.stdout.trim() ? brRes.stdout.trim() : 'main';
      const files = stRes.ok ? parseGitStatusPorcelain(stRes.stdout) : [];
      res.json({ ok: true, initialized: true, branch, files });
    } catch (err: unknown) {
      res.status(500).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/git/init', async (_req, res) => {
    try {
      let initOut = { ok: true, stdout: 'Already initialized', stderr: '' };
      if (!fs.existsSync(path.join(WORKSPACE_ROOT, '.git'))) {
        initOut = await runWorkspaceGit(['init', '-b', 'main']);
        if (!initOut.ok) {
          initOut = await runWorkspaceGit(['init']);
        }
      }
      if (!initOut.ok) {
        res.status(500).json({ ok: false, error: initOut.stderr || 'Failed to initialize git repository' });
        return;
      }
      const [stRes, brRes] = await Promise.all([
        runWorkspaceGit(['status', '--porcelain=v1', '-uall']),
        runWorkspaceGit(['rev-parse', '--abbrev-ref', 'HEAD']),
      ]);
      const branch = brRes.ok && brRes.stdout.trim() ? brRes.stdout.trim() : 'main';
      const files = stRes.ok ? parseGitStatusPorcelain(stRes.stdout) : [];
      res.json({ ok: true, initialized: true, branch, files, stdout: initOut.stdout });
    } catch (err: unknown) {
      res.status(500).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.get('/api/git/diff', async (req, res) => {
    try {
      if (!fs.existsSync(path.join(WORKSPACE_ROOT, '.git'))) {
        res.status(400).json({ ok: false, error: 'Git repository is not initialized in workspace' });
        return;
      }
      const file = String(req.query.file ?? '');
      const args = ['diff'];
      let relWs = '';
      if (file) {
        const abs = resolveConfinedPath(file);
        relWs = path.relative(WORKSPACE_ROOT, abs);
        args.push('--', relWs);
      }
      const diffRes = await runWorkspaceGit(args);
      let diffText = diffRes.stdout;
      if (!diffText && relWs) {
        const cached = await runWorkspaceGit(['diff', '--cached', '--', relWs]);
        if (cached.stdout) {
          diffText = cached.stdout;
        } else {
          const abs = resolveConfinedPath(file);
          if (fs.existsSync(abs) && fs.statSync(abs).isFile()) {
            const st = await runWorkspaceGit(['status', '--porcelain=v1', '--', relWs]);
            if (st.stdout.startsWith('??')) {
              const raw = fs.readFileSync(abs, 'utf8').slice(0, 16384);
              const plusLines = raw
                .split('\n')
                .map((l) => `+${l}`)
                .join('\n');
              diffText = `--- /dev/null\n+++ b/${relWs}\n@@ -0,0 +1,${raw.split('\n').length} @@\n${plusLines}`;
            }
          }
        }
      }
      res.json({ ok: true, file: relWs || file, diff: diffText || '(No uncommitted changes)' });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/fmt', async (req, res) => {
    try {
      const { path: rel, write = false } = req.body as { path?: string; write?: boolean };
      const abs = resolveConfinedPath(rel ?? '');
      const args = write ? ['fmt', abs, '-w'] : ['fmt', abs];
      const out = await runAksumCmd(args, path.dirname(abs));
      res.json({ ok: out.exitCode === 0, formatted: out.stdout, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/lint', async (req, res) => {
    try {
      const { path: rel } = req.body as { path?: string };
      const abs = resolveConfinedPath(rel ?? '');
      const cwd = findProjectRootForFile(abs);
      const out = await runAksumCmd(['lint', abs], cwd);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.get('/api/pkg', async (req, res) => {
    try {
      const rel = String(req.query.path ?? '');
      const abs = rel ? resolveConfinedPath(rel) : WORKSPACE_ROOT;
      const cwd = findProjectRootForFile(abs);
      const manifestPath = path.join(cwd, 'aksum.toml');
      const manifest = fs.existsSync(manifestPath) ? fs.readFileSync(manifestPath, 'utf8') : '';
      const lockPath = path.join(cwd, 'aksum.lock');
      const lockfile = fs.existsSync(lockPath) ? fs.readFileSync(lockPath, 'utf8') : '';
      const listOut = await runAksumCmd(['pkg', 'list'], cwd);
      const graphOut = await runAksumCmd(['pkg', 'graph'], cwd);
      res.json({
        ok: true,
        projectDir: path.relative(WORKSPACE_ROOT, cwd) || '.',
        manifest,
        lockfile,
        packagesText: listOut.stdout || listOut.stderr,
        graphText: graphOut.stdout || graphOut.stderr,
      });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/lsp', async (req, res) => {
    try {
      const { path: rel, text, action, line, character, newName, query } = req.body as {
        path?: string;
        text?: string;
        action?: string;
        line?: number;
        character?: number;
        newName?: string;
        query?: string;
      };
      if (!action || typeof text !== 'string') {
        res.status(400).json({ ok: false, error: 'action and text are required' });
        return;
      }
      const abs = rel ? resolveConfinedPath(rel) : path.join(WORKSPACE_ROOT, 'scratch.ኣክ');
      const result = await lspBridge.syncAndQuery({
        uri: `file://${abs}`,
        text,
        action,
        line,
        character,
        newName,
        query,
      });
      res.json({ ok: true, ...result });
    } catch (err: unknown) {
      const msg = sanitizeErrorMessage(err);
      const status = msg.includes('unavailable') ? 503 : 500;
      res.status(status).json({ ok: false, error: msg });
    }
  });

  app.get('/api/search', (req, res) => {
    try {
      const q = String(req.query.q ?? '');
      const results = searchWorkspace(q, 150);
      res.json({ ok: true, results });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/pkg/action', async (req, res) => {
    try {
      const { path: rel, action, name, version, localPath } = req.body as {
        path?: string;
        action?: string;
        name?: string;
        version?: string;
        localPath?: string;
      };
      const abs = rel ? resolveConfinedPath(rel) : WORKSPACE_ROOT;
      const cwd = findProjectRootForFile(abs);
      let args: string[] = [];
      if (action === 'install') {
        args = ['pkg', 'install'];
      } else if (action === 'list') {
        args = ['pkg', 'list'];
      } else if (action === 'graph') {
        args = ['pkg', 'graph'];
      } else if (action === 'audit') {
        args = ['pkg', 'audit'];
      } else if (action === 'remove') {
        if (!name || !/^[a-zA-Z0-9_-]{1,64}$/.test(name)) {
          res.status(400).json({ ok: false, error: 'Invalid package name' });
          return;
        }
        args = ['pkg', 'remove', name];
      } else if (action === 'add') {
        if (!name || !/^[a-zA-Z0-9_-]{1,64}$/.test(name)) {
          res.status(400).json({ ok: false, error: 'Invalid package name' });
          return;
        }
        args = ['pkg', 'add', name];
        if (version && version.trim()) {
          const ver = version.trim();
          if (!/^[a-zA-Z0-9._^-]{1,32}$/.test(ver)) {
            res.status(400).json({ ok: false, error: 'Invalid package version' });
            return;
          }
          args.push('--version', ver);
        }
        if (localPath && localPath.trim()) {
          const absPkg = resolveConfinedPath(localPath.trim());
          args.push('--path', absPkg);
        }
      } else {
        res.status(400).json({ ok: false, error: 'Unsupported package action' });
        return;
      }
      const out = await runAksumCmd(args, cwd, 10000);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/debug/start', async (req, res) => {
    try {
      const { path: rel, breakpoints = [], stopOnEntry = true } = req.body as {
        path?: string;
        breakpoints?: number[];
        stopOnEntry?: boolean;
      };
      const abs = resolveConfinedPath(rel ?? '');
      const cleanBps = Array.isArray(breakpoints)
        ? breakpoints.filter((n): n is number => typeof n === 'number' && Number.isInteger(n) && n >= 1)
        : [];
      const bpMap = new Map<string, number[]>([[abs, cleanBps]]);
      const started = await dapManager.start(abs, bpMap, Boolean(stopOnEntry));
      res.json({ ok: true, ...started });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/debug/command', async (req, res) => {
    try {
      const { sessionId, action, expression, breakpoints } = req.body as {
        sessionId?: string;
        action?: string;
        expression?: string;
        breakpoints?: number[];
      };
      if (!sessionId || !action) {
        res.status(400).json({ ok: false, error: 'sessionId and action are required' });
        return;
      }
      if (action === 'stop') {
        await dapManager.stop(sessionId);
        res.json({ ok: true, stopped: true });
        return;
      }
      const sess = dapManager.get(sessionId);
      if (!sess) {
        res.status(404).json({ ok: false, error: 'Debug session not found' });
        return;
      }
      if (action === 'evaluate') {
        if (!expression || typeof expression !== 'string') {
          res.status(400).json({ ok: false, error: 'expression is required' });
          return;
        }
        const evalRes = await sess.evaluate(expression);
        res.json({ ok: true, evalResult: evalRes });
        return;
      }
      if (action === 'setBreakpoints') {
        const cleanBps = Array.isArray(breakpoints)
          ? breakpoints.filter((n): n is number => typeof n === 'number' && Number.isInteger(n) && n >= 1)
          : [];
        const updated = await sess.applyBreakpoints(sess.sourcePath, cleanBps);
        res.json({ ok: true, breakpoints: updated });
        return;
      }
      if (action === 'continue' || action === 'next' || action === 'stepIn' || action === 'stepOut') {
        const state = await sess.stepOrContinue(action);
        res.json({ ok: true, state });
        return;
      }
      res.status(400).json({ ok: false, error: `Unsupported debug action '${action}'` });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  app.post('/api/terminal', async (req, res) => {
    try {
      const { command, path: activeRel } = req.body as { command?: string; path?: string };
      if (!command || typeof command !== 'string' || command.length > 512) {
        res.status(400).json({ ok: false, error: 'Invalid command' });
        return;
      }
      const tokens = splitCommandArgs(command.trim());
      if (tokens.length === 0) {
        res.json({ ok: true, exitCode: 0, stdout: '', stderr: '' });
        return;
      }
      const baseCwd = activeRel
        ? findProjectRootForFile(resolveConfinedPath(activeRel))
        : WORKSPACE_ROOT;
      const bin = tokens[0];
      if (bin === 'help') {
        res.json({
          ok: true,
          exitCode: 0,
          stdout:
            'Allowed workspace commands:\n  aksum version | check <file> | build <file> [-O0..-O3] | run <file> | test | fmt <file> | lint <file> | doc <file> | pkg <list|graph|install>\n  ls [rel_path]\n  cat <rel_path>\n  pwd',
          stderr: '',
        });
        return;
      }
      if (bin === 'pwd') {
        res.json({
          ok: true,
          exitCode: 0,
          stdout: path.relative(WORKSPACE_ROOT, baseCwd) || '.',
          stderr: '',
        });
        return;
      }
      const confineTerminalPath = (rawArg: string): string => {
        if (path.isAbsolute(rawArg)) return resolveConfinedPath(rawArg);
        const fromCwd = path.resolve(baseCwd, rawArg);
        const rel = fs.existsSync(fromCwd)
          ? path.relative(WORKSPACE_ROOT, fromCwd)
          : rawArg;
        return resolveConfinedPath(rel);
      };
      if (bin === 'ls') {
        const targetDir = tokens[1] ? confineTerminalPath(tokens[1]) : baseCwd;
        const st = fs.statSync(targetDir);
        const list = st.isDirectory()
          ? fs.readdirSync(targetDir, { withFileTypes: true }).map((e) => (e.isDirectory() ? `${e.name}/` : e.name))
          : [path.basename(targetDir)];
        res.json({ ok: true, exitCode: 0, stdout: list.join('\n'), stderr: '' });
        return;
      }
      if (bin === 'cat') {
        if (!tokens[1]) {
          res.status(400).json({ ok: false, error: 'cat requires a workspace file path' });
          return;
        }
        const targetFile = confineTerminalPath(tokens[1]);
        const content = fs.readFileSync(targetFile, 'utf8');
        res.json({ ok: true, exitCode: 0, stdout: content.slice(0, 65536), stderr: '' });
        return;
      }
      if (bin === 'aksum') {
        const sub = tokens[1] ?? '';
        const allowedSubs = new Set(['version', '--version', '--help', 'check', 'build', 'run', 'test', 'fmt', 'lint', 'doc', 'pkg']);
        if (!allowedSubs.has(sub)) {
          res.status(400).json({ ok: false, error: `Unsupported aksum subcommand '${sub}'` });
          return;
        }
        const safeArgs = [sub];
        const allowedStandaloneFlags = new Set(['-O0', '-O1', '-O2', '-O3', '-Os', '-Oz', '--emit-ir', '--emit-llvm', '--strict', '--json', '-c', '--emit-obj', '--help', '-h']);
        const allowedTargets = new Set(['x86_64-linux-gnu', 'x86_64-linux', 'aarch64-linux-gnu', 'aarch64-linux', 'wasm32-wasi', 'wasm32']);
        const allowedBackends = new Set(['native', 'llvm']);
        const allowedPkgSub = new Set(['list', 'graph', 'install', 'audit', '--help']);

        for (let i = 2; i < tokens.length; i++) {
          const arg = tokens[i];
          if (arg === '--target' || arg === '--backend') {
            const nextVal = tokens[i + 1];
            if (!nextVal) throw new Error(`Flag '${arg}' requires a value`);
            if (arg === '--target' && !allowedTargets.has(nextVal)) {
              throw new Error(`Unsupported target '${nextVal}'`);
            }
            if (arg === '--backend' && !allowedBackends.has(nextVal)) {
              throw new Error(`Unsupported backend '${nextVal}'`);
            }
            safeArgs.push(arg, nextVal);
            i++;
            continue;
          }
          if (arg.startsWith('-')) {
            if (!allowedStandaloneFlags.has(arg)) {
              throw new Error(`Flag '${arg}' is not permitted in Studio terminal`);
            }
            safeArgs.push(arg);
          } else if (sub !== 'pkg') {
            safeArgs.push(confineTerminalPath(arg));
          } else {
            if (!allowedPkgSub.has(arg)) {
              throw new Error(`Package subcommand '${arg}' is not permitted in Studio terminal`);
            }
            safeArgs.push(arg);
          }
        }
        if (['check', 'build', 'run', 'test'].includes(sub)) {
          safeArgs.push('--std-dir', STD_DIR);
        }
        const out = await runAksumCmd(safeArgs, baseCwd, 8000);
        res.json({ ok: out.exitCode === 0, ...out });
        return;
      }
      res.status(400).json({
        ok: false,
        error: `Command '${bin}' not permitted. Run 'help' to see supported toolchain commands.`,
      });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: sanitizeErrorMessage(err) });
    }
  });

  if (process.env.NODE_ENV !== 'production') {
    const { createServer: createViteServer } = await import('vite');
    const vite = await createViteServer({
      server: { middlewareMode: true, hmr: false, ws: false },
      appType: 'spa',
    });
    app.use(vite.middlewares);
  } else {
    const distDir = path.resolve(ROOT_DIR, 'dist');
    app.use(express.static(distDir));
    app.get('/{*splat}', (_req, res) => {
      res.sendFile(path.join(distDir, 'index.html'));
    });
  }

  const server = app.listen(PORT, '0.0.0.0', () => {
    console.log(`AKSUM Studio listening on http://0.0.0.0:${PORT}`);
  });

  const cleanup = () => {
    lspBridge.shutdown();
    dapManager.shutdownAll();
    server.close();
  };
  process.on('SIGINT', cleanup);
  process.on('SIGTERM', cleanup);
}

startServer().catch((err) => {
  console.error(err);
  process.exit(1);
});
