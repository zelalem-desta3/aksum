import express from 'express';
import { execFile, spawn, type ChildProcessWithoutNullStreams } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { promisify } from 'node:util';

const execFileAsync = promisify(execFile);

const ROOT_DIR = process.cwd();
const WORKSPACE_ROOT = path.resolve(ROOT_DIR, '.studio_workspace');
const AKSUM_BIN = path.resolve(ROOT_DIR, 'c-compiler/build/aksum');
const STD_DIR = path.resolve(ROOT_DIR, 'lib/std');
const PORT = 3000;

interface TreeNode {
  name: string;
  path: string;
  type: 'file' | 'dir';
  children?: TreeNode[];
}

function ensureStarterWorkspace(): void {
  fs.mkdirSync(WORKSPACE_ROOT, { recursive: true });
  const existing = fs.readdirSync(WORKSPACE_ROOT);
  if (existing.length > 0) return;

  const starterDir = path.join(WORKSPACE_ROOT, 'geez_project');
  fs.mkdirSync(path.join(starterDir, 'src'), { recursive: true });
  fs.mkdirSync(path.join(starterDir, 'tests'), { recursive: true });

  fs.writeFileSync(
    path.join(starterDir, 'aksum.toml'),
    `[package]\nname = "geez_project"\nversion = "0.1.0"\nentry = "src/main.ak"\n\n[test]\ndir = "tests"\n`,
    'utf8',
  );

  fs.writeFileSync(
    path.join(starterDir, 'src/math.ak'),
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
    'utf8',
  );

  fs.writeFileSync(
    path.join(starterDir, 'src/main.ak'),
    `// AKSUM 2.2 Multi-File Project
import "./math.ak"

struct Summary {
    range_sum: int
    fact5: int
}

ተግባር ዋና(): int {
    var s = Summary {
        range_sum: ድምር_ክልል(1, 10),
        fact5: factorial(5)
    };
    አትም("Range 1..10 =", s.range_sum, "| 5! =", s.fact5);
    ተመለስ 0
}
`,
    'utf8',
  );

  fs.writeFileSync(
    path.join(starterDir, 'tests/math_test.ak'),
    `import "../src/math.ak"
import "std/test"

func main(): int {
    test_suite_begin("geez_project");
    test_eq_i("range_sum_1_to_10", ድምር_ክልል(1, 10), 55);
    test_eq_i("factorial_5", factorial(5), 120);
    return 0;
}
`,
    'utf8',
  );

  const playgroundDir = path.join(WORKSPACE_ROOT, 'examples');
  fs.mkdirSync(playgroundDir, { recursive: true });
  fs.writeFileSync(
    path.join(playgroundDir, 'async_hello.ak'),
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
    'utf8',
  );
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

  // Verify closest existing ancestor resolves strictly inside WORKSPACE_ROOT
  let probe = candidate;
  const tail: string[] = [];
  while (!fs.existsSync(probe)) {
    const parent = path.dirname(probe);
    if (parent === probe) break;
    tail.unshift(path.basename(probe));
    probe = parent;
  }
  const realAncestor = fs.realpathSync(probe);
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

async function runAksumCmd(
  args: string[],
  cwd: string,
  timeoutMs = 8000,
): Promise<{ exitCode: number; stdout: string; stderr: string; durationMs: number }> {
  if (!fs.existsSync(AKSUM_BIN)) {
    return {
      exitCode: 127,
      stdout: '',
      stderr: `Native AKSUM binary not found at ${AKSUM_BIN}. Build c-compiler first.`,
      durationMs: 0,
    };
  }
  const t0 = Date.now();
  try {
    const { stdout, stderr } = await execFileAsync(AKSUM_BIN, args, {
      cwd,
      timeout: timeoutMs,
      maxBuffer: 512 * 1024,
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR },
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
  }
}

class AksumLspBridge {
  private proc: ChildProcessWithoutNullStreams | null = null;
  private nextId = 1;
  private buffer = Buffer.alloc(0);
  private pending = new Map<number, { resolve: (val: unknown) => void; reject: (err: Error) => void }>();
  private latestDiags = new Map<string, unknown[]>();
  private initialized = false;
  private queue: Promise<unknown> = Promise.resolve();

  private ensureStarted(): void {
    if (this.proc && !this.proc.killed && this.proc.exitCode === null) return;
    this.initialized = false;
    this.buffer = Buffer.alloc(0);
    const proc = spawn(AKSUM_BIN, ['lsp'], {
      cwd: WORKSPACE_ROOT,
      stdio: ['pipe', 'pipe', 'pipe'],
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR },
    });
    this.proc = proc;
    proc.stdout.on('data', (chunk: Buffer) => this.onData(chunk));
    proc.on('exit', () => {
      for (const p of this.pending.values()) p.reject(new Error('LSP process exited'));
      this.pending.clear();
      if (this.proc === proc) this.proc = null;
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
    if (!this.proc) throw new Error('LSP not running');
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
      this.sendFrame({ jsonrpc: '2.0', id, method, params });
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
      this.ensureStarted();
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
  source?: { name?: string; path?: string };
}

interface DapVariable {
  name: string;
  value: string;
  type?: string;
  variablesReference: number;
}

interface DapSessionState {
  status: 'stopped' | 'terminated' | 'running';
  reason?: string;
  exitCode?: number;
  frames: DapStackFrame[];
  locals: DapVariable[];
  registers: DapVariable[];
  output: string;
  breakpoints: Array<{ id: number; verified: boolean; line: number }>;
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
  private lastBreakpoints: Array<{ id: number; verified: boolean; line: number }> = [];
  lastActivity = Date.now();

  constructor(tmpDir: string, sourcePath: string, exePath: string) {
    this.tmpDir = tmpDir;
    this.sourcePath = sourcePath;
    this.proc = spawn(AKSUM_BIN, ['dap'], {
      cwd: path.dirname(sourcePath),
      stdio: ['pipe', 'pipe', 'pipe'],
      env: { ...process.env, AKSUM_STD_DIR: STD_DIR },
    });
    this.proc.stdout.on('data', (chunk: Buffer) => this.onStdout(chunk));
    this.proc.stderr.on('data', (chunk: Buffer) => {
      if (this.outputBuf.length < 32768) {
        this.outputBuf += chunk.toString('utf8');
      }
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
          if (msg.event === 'stopped') {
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
    const seq = this.seq++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(seq);
        reject(new Error(`DAP '${command}' timed out`));
      }, timeoutMs);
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
      const json = JSON.stringify({ seq, type: 'request', command, arguments: args ?? {} });
      const bytes = Buffer.from(json, 'utf8');
      const header = Buffer.from(`Content-Length: ${bytes.length}\r\n\r\n`, 'ascii');
      this.proc.stdin.write(Buffer.concat([header, bytes]));
    });
  }

  private waitForStopOrExit(timeoutMs = 3500): Promise<void> {
    return new Promise((resolve) => {
      const deadline = Date.now() + timeoutMs;
      const checkNext = () => {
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
        breakpoints: this.lastBreakpoints,
      };
    }
    try {
      const [stRes, locRes, regRes] = await Promise.all([
        this.sendRequest('stackTrace', { threadId: 1 }),
        this.sendRequest('variables', { variablesReference: 1000 }),
        this.sendRequest('variables', { variablesReference: 2000 }),
      ]);
      return {
        status: this.status,
        reason: this.reason,
        exitCode: this.exitCode,
        frames: Array.isArray(stRes.stackFrames) ? (stRes.stackFrames as DapStackFrame[]) : [],
        locals: Array.isArray(locRes.variables) ? (locRes.variables as DapVariable[]) : [],
        registers: Array.isArray(regRes.variables) ? (regRes.variables as DapVariable[]) : [],
        output: this.outputBuf,
        breakpoints: this.lastBreakpoints,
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
        breakpoints: this.lastBreakpoints,
      };
    }
  }

  async boot(exePath: string, bpLines: number[], stopOnEntry: boolean): Promise<DapSessionState> {
    await this.sendRequest('initialize', { adapterID: 'aksum' });
    await this.sendRequest('launch', { program: exePath, stopOnEntry });
    await this.applyBreakpoints(bpLines);
    this.queuedEvents = this.queuedEvents.filter((e) => e.event !== 'stopped' && e.event !== 'terminated');
    this.status = 'running';
    await this.sendRequest('configurationDone');
    await this.waitForStopOrExit(4000);
    return this.collectState();
  }

  async applyBreakpoints(bpLines: number[]): Promise<Array<{ id: number; verified: boolean; line: number }>> {
    const clean = bpLines
      .filter((n) => Number.isInteger(n) && n >= 1 && n <= 100000)
      .slice(0, 64)
      .map((line) => ({ line }));
    const res = await this.sendRequest('setBreakpoints', {
      source: { path: this.sourcePath },
      breakpoints: clean,
    });
    const list = Array.isArray(res.breakpoints)
      ? (res.breakpoints as Array<{ id: number; verified: boolean; line: number }>)
      : [];
    this.lastBreakpoints = list;
    return list;
  }

  async stepOrContinue(action: 'continue' | 'next' | 'stepIn' | 'stepOut'): Promise<DapSessionState> {
    if (this.status === 'terminated') return this.collectState();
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
      await this.sendRequest('disconnect', {}, 800);
    } catch {
      // Ignore shutdown errors
    }
    if (!this.proc.killed) this.proc.kill('SIGTERM');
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

  async start(absSourcePath: string, bpLines: number[], stopOnEntry: boolean) {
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
    const state = await session.boot(exePath, bpLines, stopOnEntry);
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

async function startServer() {
  ensureStarterWorkspace();
  const app = express();
  app.use(express.json({ limit: '1mb' }));

  app.get('/api/health', (_req, res) => {
    res.json({
      ok: true,
      compilerAvailable: fs.existsSync(AKSUM_BIN),
      workspaceRoot: WORKSPACE_ROOT,
    });
  });

  app.get('/api/files', (_req, res) => {
    try {
      ensureStarterWorkspace();
      const tree = buildTree(WORKSPACE_ROOT);
      res.json({ ok: true, tree });
    } catch (err: unknown) {
      res.status(500).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      const outBin = path.join(tmpDir, emitLlvm ? 'out.ll' : 'out_bin');
      const args = ['build', abs, '-o', outBin, '--std-dir', STD_DIR, '--target', target, '--backend', backend, optLevel];
      if (emitIr) args.push('--emit-ir');
      if (emitLlvm) args.push('--emit-llvm');

      const out = await runAksumCmd(args, cwd);
      let llvmText = '';
      if (emitLlvm && fs.existsSync(outBin)) {
        llvmText = fs.readFileSync(outBin, 'utf8');
      }
      let elfHeader = '';
      if (!emitLlvm && out.exitCode === 0 && fs.existsSync(outBin)) {
        try {
          const re = await execFileAsync('readelf', ['-h', outBin], { timeout: 3000 });
          elfHeader = re.stdout;
        } catch {
          elfHeader = '';
        }
      }
      res.json({ ok: out.exitCode === 0, ...out, llvmText, elfHeader });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    } finally {
      fs.rmSync(tmpDir, { recursive: true, force: true });
    }
  });

  app.post('/api/run', async (req, res) => {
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
      if (target !== 'x86_64-linux-gnu' && target !== 'x86_64-linux') {
        res.status(400).json({
          ok: false,
          exitCode: 1,
          stdout: '',
          stderr: `Cross-target '${target}' produces native ELF64 binaries (verified via Build / readelf), but cannot execute directly on an x86_64 host without QEMU.`,
        });
        return;
      }
      const cwd = findProjectRootForFile(abs);
      const args = ['run', abs, '--std-dir', STD_DIR, '--target', target, '--backend', backend, optLevel];
      const out = await runAksumCmd(args, cwd, 8000);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  app.post('/api/test', async (req, res) => {
    try {
      const { path: rel } = req.body as { path?: string };
      const abs = resolveConfinedPath(rel ?? '');
      const cwd = findProjectRootForFile(abs);
      const out = await runAksumCmd(['test', '--std-dir', STD_DIR], cwd, 10000);
      res.json({ ok: out.exitCode === 0, ...out });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      const abs = rel ? resolveConfinedPath(rel) : path.join(WORKSPACE_ROOT, 'scratch.ak');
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
      res.status(500).json({ ok: false, error: (err as Error).message });
    }
  });

  app.get('/api/search', (req, res) => {
    try {
      const q = String(req.query.q ?? '');
      const results = searchWorkspace(q, 150);
      res.json({ ok: true, results });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
      const started = await dapManager.start(abs, cleanBps, Boolean(stopOnEntry));
      res.json({ ok: true, ...started });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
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
        const updated = await sess.applyBreakpoints(cleanBps);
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
      res.status(400).json({ ok: false, error: (err as Error).message });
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
        for (let i = 2; i < tokens.length; i++) {
          const arg = tokens[i];
          if (arg === '--std-dir' || arg === '-o') {
            i++;
            continue;
          }
          if (arg.startsWith('-')) {
            safeArgs.push(arg);
          } else if (sub !== 'pkg') {
            safeArgs.push(confineTerminalPath(arg));
          } else {
            if (!/^[a-zA-Z0-9._-]+$/.test(arg)) throw new Error(`Invalid package argument '${arg}'`);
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
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  if (process.env.NODE_ENV !== 'production') {
    const { createServer: createViteServer } = await import('vite');
    const vite = await createViteServer({
      server: { middlewareMode: true, hmr: false },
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
