import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  AlertCircle,
  ArrowDownToLine,
  ArrowUpFromLine,
  BookOpen,
  Bug,
  CheckCircle2,
  Code2,
  Copy,
  Cpu,
  Edit3,
  FlaskConical,
  Hammer,
  Keyboard,
  Play,
  Save,
  Search,
  Sparkles,
  Square,
  StepForward,
  Terminal,
  Wand2,
  X,
} from 'lucide-react';
import { compileAndRun } from './compiler';
import { SAMPLE_PROGRAMS } from './compiler/samples';
import { TargetArch, TokenType } from './compiler/types';
import { AstInspector } from './components/AstInspector';
import { WorkspaceSidebar } from './components/WorkspaceSidebar';
import {
  DapSessionState,
  LspCompletionItem,
  LspDiagnostic,
  LspLocation,
  LspSymbol,
  OpenTab,
  PkgInfo,
  RunBuildResponse,
  TerminalEntry,
  TreeNode,
} from './types/ide';

type BottomTab = 'terminal' | 'problems' | 'debug' | 'shell' | 'ir_llvm' | 'browser_ast';

const GEEZ_QUICK_KEYS = [
  { label: 'ተግባር', hint: 'func', insert: 'ተግባር ' },
  { label: 'ዋና', hint: 'main', insert: 'ዋና' },
  { label: 'ለውጥ', hint: 'var', insert: 'ለውጥ ' },
  { label: 'ቋሚ', hint: 'const', insert: 'ቋሚ ' },
  { label: 'ከሆነ', hint: 'if', insert: 'ከሆነ ' },
  { label: 'ሌላ', hint: 'else', insert: 'ሌላ ' },
  { label: 'እስከ', hint: 'while', insert: 'እስከ ' },
  { label: 'ለ', hint: 'for', insert: 'ለ ' },
  { label: 'ውስጥ', hint: 'in', insert: 'ውስጥ ' },
  { label: 'መዋቅር', hint: 'struct', insert: 'መዋቅር ' },
  { label: 'ጨምር', hint: 'import', insert: 'ጨምር ' },
  { label: 'ተመለስ', hint: 'return', insert: 'ተመለስ ' },
  { label: 'አትም', hint: 'print', insert: 'አትም(' },
  { label: 'እውነት', hint: 'true', insert: 'እውነት' },
  { label: 'ሐሰት', hint: 'false', insert: 'ሐሰት' },
  { label: '፩', hint: '1', insert: '፩' },
  { label: '፲', hint: '10', insert: '፲' },
];

function computeLineCol(text: string, offset: number): { line: number; col: number } {
  const prefix = text.slice(0, Math.max(0, offset));
  const lines = prefix.split('\n');
  const line = lines.length - 1;
  const col = lines[lines.length - 1].length;
  return { line, col };
}

function lineColToOffset(text: string, line: number, col: number): number {
  const lines = text.split('\n');
  let off = 0;
  const targetLine = Math.min(Math.max(0, line), lines.length - 1);
  for (let i = 0; i < targetLine; i++) {
    off += lines[i].length + 1;
  }
  return off + Math.min(Math.max(0, col), lines[targetLine]?.length ?? 0);
}

function uriToRelPath(uri: string, workspaceRoot: string): string {
  const cleanRoot = workspaceRoot.replace(/\/+$/, '');
  const prefix = `file://${cleanRoot}/`;
  if (uri.startsWith(prefix)) {
    return uri.slice(prefix.length);
  }
  return uri.replace(/^file:\/\//, '');
}

function firstTreeFile(nodes: TreeNode[]): string | null {
  for (const n of nodes) {
    if (n.type === 'file') return n.path;
    if (n.type === 'dir' && n.children) {
      const found = firstTreeFile(n.children);
      if (found) return found;
    }
  }
  return null;
}

export default function App() {
  const [workspaceRoot, setWorkspaceRoot] = useState<string>('');
  const [compilerAvailable, setCompilerAvailable] = useState<boolean>(true);
  const [tree, setTree] = useState<TreeNode[]>([]);
  const [tabs, setTabs] = useState<OpenTab[]>([]);
  const [activePath, setActivePath] = useState<string>('');

  const [backend, setBackend] = useState<'native' | 'llvm'>('native');
  const [target, setTarget] = useState<'x86_64-linux-gnu' | 'aarch64-linux-gnu'>('x86_64-linux-gnu');
  const [optLevel, setOptLevel] = useState<'-O0' | '-O1' | '-O2' | '-O3'>('-O2');

  const [bottomTab, setBottomTab] = useState<BottomTab>('terminal');
  const [showGeezBar, setShowGeezBar] = useState<boolean>(true);
  const [busyAction, setBusyAction] = useState<string | null>(null);

  const [terminalOut, setTerminalOut] = useState<{
    action: string;
    ok: boolean;
    exitCode?: number;
    durationMs?: number;
    stdout: string;
    stderr: string;
    elfHeader?: string;
  }>({
    action: 'ready',
    ok: true,
    stdout: 'AKSUM Native 2.2 IDE ready. Click Run, Build, or Test to invoke the standalone C11 compiler.',
    stderr: '',
  });

  const [irText, setIrText] = useState<string>('');
  const [llvmText, setLlvmText] = useState<string>('');
  const [copiedIr, setCopiedIr] = useState<boolean>(false);

  const [diagnostics, setDiagnostics] = useState<LspDiagnostic[]>([]);
  const [symbols, setSymbols] = useState<LspSymbol[]>([]);
  const [pkgInfo, setPkgInfo] = useState<PkgInfo | null>(null);

  const [cursorOffset, setCursorOffset] = useState<number>(0);
  const [lspPanel, setLspPanel] = useState<{
    title: string;
    text?: string;
    locations?: LspLocation[];
    completions?: LspCompletionItem[];
  } | null>(null);
  const [renameOpen, setRenameOpen] = useState<boolean>(false);
  const [renameNewName, setRenameNewName] = useState<string>('');
  const [browserViewMode, setBrowserViewMode] = useState<'ast' | 'tokens' | 'asm'>('ast');

  const [breakpointsByFile, setBreakpointsByFile] = useState<Record<string, number[]>>({});
  const [debugSessionId, setDebugSessionId] = useState<string | null>(null);
  const [debugState, setDebugState] = useState<DapSessionState | null>(null);
  const [debugError, setDebugError] = useState<string>('');
  const [evalExpr, setEvalExpr] = useState<string>('');
  const [evalOut, setEvalOut] = useState<string>('');

  const [shellInput, setShellInput] = useState<string>('aksum version');
  const [shellHistory, setShellHistory] = useState<TerminalEntry[]>([]);

  const textareaRef = useRef<HTMLTextAreaElement | null>(null);
  const gutterRef = useRef<HTMLDivElement | null>(null);

  const activeTab = useMemo(
    () => tabs.find((t) => t.path === activePath) ?? null,
    [tabs, activePath],
  );
  const activeCode = activeTab?.content ?? '';

  const dirtyPaths = useMemo(() => {
    const s = new Set<string>();
    for (const t of tabs) {
      if (t.content !== t.savedContent) s.add(t.path);
    }
    return s;
  }, [tabs]);

  const cursorPos = useMemo(
    () => computeLineCol(activeCode, cursorOffset),
    [activeCode, cursorOffset],
  );

  const browserAnalysis = useMemo(() => {
    const btArch: TargetArch = target.startsWith('aarch64') ? 'arm64' : 'x86_64';
    return compileAndRun(activeCode, btArch, {
      constantFolding: optLevel !== '-O0',
      deadCodeElimination: optLevel === '-O2' || optLevel === '-O3',
    });
  }, [activeCode, target, optLevel]);

  const loadFilesTree = useCallback(async (): Promise<TreeNode[]> => {
    const res = await fetch('/api/files');
    const data = (await res.json()) as { ok: boolean; tree?: TreeNode[] };
    if (data.ok && data.tree) {
      setTree(data.tree);
      return data.tree;
    }
    return [];
  }, []);

  const refreshPkg = useCallback(async (forPath?: string) => {
    const p = forPath ?? activePath;
    const qs = p ? `?path=${encodeURIComponent(p)}` : '';
    const res = await fetch(`/api/pkg${qs}`);
    const data = (await res.json()) as { ok: boolean } & Partial<PkgInfo>;
    if (data.ok) {
      setPkgInfo({
        projectDir: data.projectDir ?? '.',
        manifest: data.manifest ?? '',
        lockfile: data.lockfile ?? '',
        packagesText: data.packagesText ?? '',
        graphText: data.graphText ?? '',
      });
    }
  }, [activePath]);

  const openFile = useCallback(
    async (relPath: string, jumpPos?: { line: number; character: number }) => {
      const existing = tabs.find((t) => t.path === relPath);
      if (existing) {
        setActivePath(relPath);
        if (jumpPos) {
          requestAnimationFrame(() => {
            const el = textareaRef.current;
            if (!el) return;
            const off = lineColToOffset(existing.content, jumpPos.line, jumpPos.character);
            el.focus();
            el.setSelectionRange(off, off);
            setCursorOffset(off);
          });
        }
        return;
      }

      const res = await fetch(`/api/file?path=${encodeURIComponent(relPath)}`);
      const data = (await res.json()) as { ok: boolean; content?: string; error?: string };
      if (!data.ok || typeof data.content !== 'string') return;
      const loadedContent = data.content;
      setTabs((prev) => {
        if (prev.some((t) => t.path === relPath)) return prev;
        return [...prev, { path: relPath, content: loadedContent, savedContent: loadedContent }];
      });
      setActivePath(relPath);
      if (jumpPos) {
        requestAnimationFrame(() => {
          const el = textareaRef.current;
          if (!el) return;
          const off = lineColToOffset(loadedContent, jumpPos.line, jumpPos.character);
          el.focus();
          el.setSelectionRange(off, off);
          setCursorOffset(off);
        });
      }
    },
    [tabs],
  );

  useEffect(() => {
    (async () => {
      try {
        const hRes = await fetch('/api/health');
        const hData = (await hRes.json()) as {
          ok: boolean;
          compilerAvailable?: boolean;
          workspaceRoot?: string;
        };
        if (hData.workspaceRoot) setWorkspaceRoot(hData.workspaceRoot);
        if (typeof hData.compilerAvailable === 'boolean') {
          setCompilerAvailable(hData.compilerAvailable);
        }
      } catch {
        // Ignore transient startup failure
      }
      const initialTree = await loadFilesTree();
      const defaultPath = 'geez_project/src/main.ak';
      const hasDefault = JSON.stringify(initialTree).includes(defaultPath);
      const first = hasDefault ? defaultPath : firstTreeFile(initialTree);
      if (first) {
        await openFile(first);
      }
      await refreshPkg(first ?? '');
    })();
    // Initial boot only
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const syncDiagnosticsAndSymbols = useCallback(
    async (filePath: string, text: string) => {
      if (!filePath.endsWith('.ak')) {
        setDiagnostics([]);
        setSymbols([]);
        return;
      }
      try {
        const [diagRes, symRes] = await Promise.all([
          fetch('/api/lsp', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ path: filePath, text, action: 'diagnostics' }),
          }).then((r) => r.json() as Promise<{ ok: boolean; diagnostics?: LspDiagnostic[] }>),
          fetch('/api/lsp', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ path: filePath, text, action: 'documentSymbol' }),
          }).then((r) => r.json() as Promise<{ ok: boolean; result?: LspSymbol[] }>),
        ]);
        if (diagRes.ok && Array.isArray(diagRes.diagnostics)) {
          setDiagnostics(diagRes.diagnostics);
        }
        if (symRes.ok && Array.isArray(symRes.result)) {
          setSymbols(symRes.result);
        }
      } catch {
        // Keep current diagnostics on transient error
      }
    },
    [],
  );

  useEffect(() => {
    if (!activeTab) return;
    const timer = setTimeout(() => {
      void syncDiagnosticsAndSymbols(activeTab.path, activeTab.content);
    }, 350);
    return () => clearTimeout(timer);
  }, [activeTab?.path, activeTab?.content, syncDiagnosticsAndSymbols]);

  const updateActiveContent = (newText: string) => {
    setTabs((prev) =>
      prev.map((t) => (t.path === activePath ? { ...t, content: newText } : t)),
    );
  };

  const saveFile = useCallback(
    async (targetPath = activePath, overrideText?: string): Promise<boolean> => {
      const tab = tabs.find((t) => t.path === targetPath);
      const content = overrideText ?? tab?.content;
      if (!targetPath || typeof content !== 'string') return false;
      const res = await fetch('/api/file', {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: targetPath, content }),
      });
      const data = (await res.json()) as { ok: boolean; error?: string };
      if (data.ok) {
        setTabs((prev) =>
          prev.map((t) =>
            t.path === targetPath ? { ...t, content, savedContent: content } : t,
          ),
        );
        return true;
      }
      setTerminalOut({
        action: 'save',
        ok: false,
        stdout: '',
        stderr: data.error || 'Failed to save file',
      });
      return false;
    },
    [activePath, tabs],
  );

  const saveDirtyTabs = async () => {
    for (const t of tabs) {
      if (t.content !== t.savedContent) {
        await saveFile(t.path, t.content);
      }
    }
  };

  const handleCreateFile = async (relPath: string) => {
    const res = await fetch('/api/file', {
      method: 'PUT',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        path: relPath,
        content: relPath.endsWith('.ak')
          ? `// ${relPath}\nfunc helper(x: int): int {\n    return x * 2;\n}\n`
          : '',
      }),
    });
    const data = (await res.json()) as { ok: boolean };
    if (data.ok) {
      await loadFilesTree();
      await openFile(relPath);
    }
  };

  const handleDeletePath = async (relPath: string) => {
    await fetch(`/api/file?path=${encodeURIComponent(relPath)}`, { method: 'DELETE' });
    setTabs((prev) => prev.filter((t) => t.path !== relPath && !t.path.startsWith(`${relPath}/`)));
    if (activePath === relPath || activePath.startsWith(`${relPath}/`)) {
      setActivePath('');
    }
    const nextTree = await loadFilesTree();
    if (activePath === relPath) {
      const next = firstTreeFile(nextTree);
      if (next) await openFile(next);
    }
  };

  const closeTab = (relPath: string) => {
    setTabs((prev) => {
      const next = prev.filter((t) => t.path !== relPath);
      if (activePath === relPath) {
        setActivePath(next.length > 0 ? next[next.length - 1].path : '');
      }
      return next;
    });
  };

  const handleRunNative = async () => {
    if (!activePath) return;
    setBusyAction('run');
    try {
      await saveDirtyTabs();
      const res = await fetch('/api/run', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: activePath, target, backend, optLevel }),
      });
      const data = (await res.json()) as RunBuildResponse;
      setTerminalOut({
        action: 'aksum run',
        ok: data.ok,
        exitCode: data.exitCode,
        durationMs: data.durationMs,
        stdout: data.stdout ?? '',
        stderr: data.stderr || data.error || '',
      });
      setBottomTab('terminal');
    } finally {
      setBusyAction(null);
    }
  };

  const activeBreakpoints = useMemo(
    () => (activePath ? breakpointsByFile[activePath] ?? [] : []),
    [breakpointsByFile, activePath],
  );

  const toggleBreakpoint = async (line1: number) => {
    if (!activePath) return;
    const prev = breakpointsByFile[activePath] ?? [];
    const next = prev.includes(line1)
      ? prev.filter((l) => l !== line1)
      : [...prev, line1].sort((a, b) => a - b);
    setBreakpointsByFile((m) => ({ ...m, [activePath]: next }));
    if (debugSessionId) {
      await fetch('/api/debug/command', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          sessionId: debugSessionId,
          action: 'setBreakpoints',
          breakpoints: next,
        }),
      });
    }
  };

  const handleDebugStart = async () => {
    if (!activePath || !activePath.endsWith('.ak')) return;
    setBusyAction('debug');
    setDebugError('');
    setEvalOut('');
    try {
      await saveDirtyTabs();
      if (debugSessionId) {
        await fetch('/api/debug/command', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ sessionId: debugSessionId, action: 'stop' }),
        });
      }
      const res = await fetch('/api/debug/start', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          path: activePath,
          breakpoints: activeBreakpoints,
          stopOnEntry: activeBreakpoints.length === 0,
        }),
      });
      const data = (await res.json()) as {
        ok: boolean;
        sessionId?: string;
        state?: DapSessionState;
        error?: string;
      };
      if (!data.ok || !data.sessionId || !data.state) {
        setDebugError(data.error || 'Failed to launch debugger');
        setDebugSessionId(null);
        setDebugState(null);
      } else {
        setDebugSessionId(data.sessionId);
        setDebugState(data.state);
      }
      setBottomTab('debug');
    } finally {
      setBusyAction(null);
    }
  };

  const handleDebugCommand = async (action: 'continue' | 'next' | 'stepIn' | 'stepOut' | 'stop') => {
    if (!debugSessionId) return;
    setBusyAction('debug_step');
    setDebugError('');
    try {
      const res = await fetch('/api/debug/command', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ sessionId: debugSessionId, action }),
      });
      const data = (await res.json()) as {
        ok: boolean;
        state?: DapSessionState;
        stopped?: boolean;
        error?: string;
      };
      if (action === 'stop') {
        setDebugSessionId(null);
        setDebugState(null);
        return;
      }
      if (!data.ok || !data.state) {
        setDebugError(data.error || 'Debug command failed');
      } else {
        setDebugState(data.state);
        if (data.state.status === 'terminated') {
          setDebugSessionId(null);
        }
      }
    } finally {
      setBusyAction(null);
    }
  };

  const handleDebugEvaluate = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!debugSessionId || !evalExpr.trim()) return;
    const res = await fetch('/api/debug/command', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        sessionId: debugSessionId,
        action: 'evaluate',
        expression: evalExpr.trim(),
      }),
    });
    const data = (await res.json()) as {
      ok: boolean;
      evalResult?: { result: string; type?: string };
      error?: string;
    };
    if (data.ok && data.evalResult) {
      setEvalOut(`${evalExpr.trim()} => ${data.evalResult.result}`);
    } else {
      setEvalOut(`Error: ${data.error || 'Expression could not be evaluated'}`);
    }
  };

  const handlePkgAction = async (payload: {
    action: 'install' | 'add' | 'remove' | 'audit';
    name?: string;
    version?: string;
    localPath?: string;
  }): Promise<string> => {
    const res = await fetch('/api/pkg/action', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ path: activePath, ...payload }),
    });
    const data = (await res.json()) as RunBuildResponse;
    const out = [data.stdout, data.stderr, data.error].filter((s) => s && s.trim()).join('\n');
    return (out || (data.ok ? 'Done' : 'Failed')).trim();
  };

  const handleRunShell = async (e: React.FormEvent) => {
    e.preventDefault();
    const cmd = shellInput.trim();
    if (!cmd) return;
    setBusyAction('shell');
    try {
      const res = await fetch('/api/terminal', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ command: cmd, path: activePath || undefined }),
      });
      const data = (await res.json()) as RunBuildResponse;
      setShellHistory((prev) => [
        ...prev.slice(-24),
        {
          id: Date.now(),
          command: cmd,
          ok: data.ok,
          stdout: data.stdout ?? '',
          stderr: data.stderr || data.error || '',
          durationMs: data.durationMs,
        },
      ]);
      setShellInput('');
    } finally {
      setBusyAction(null);
    }
  };

  const handleBuildNative = async () => {
    if (!activePath) return;
    setBusyAction('build');
    try {
      await saveDirtyTabs();
      const [binRes, llvmRes] = await Promise.all([
        fetch('/api/build', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            path: activePath,
            target,
            backend,
            optLevel,
            emitIr: true,
          }),
        }).then((r) => r.json() as Promise<RunBuildResponse>),
        fetch('/api/build', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            path: activePath,
            target,
            backend: 'native',
            optLevel,
            emitLlvm: true,
          }),
        }).then((r) => r.json() as Promise<RunBuildResponse>),
      ]);
      setIrText(binRes.stdout ?? '');
      setLlvmText(llvmRes.llvmText ?? '');
      setTerminalOut({
        action: `aksum build (${target}, ${backend})`,
        ok: binRes.ok,
        exitCode: binRes.exitCode,
        durationMs: binRes.durationMs,
        stdout: binRes.ok
          ? `Native ELF64 build succeeded (${target}, ${optLevel}).\nSee IR / LLVM tab for lowered IR and LLVM bitcode text.`
          : '',
        stderr: binRes.stderr || binRes.error || '',
        elfHeader: binRes.elfHeader,
      });
      setBottomTab('terminal');
    } finally {
      setBusyAction(null);
    }
  };

  const handleTestNative = async () => {
    if (!activePath) return;
    setBusyAction('test');
    try {
      await saveDirtyTabs();
      const res = await fetch('/api/test', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: activePath }),
      });
      const data = (await res.json()) as RunBuildResponse;
      setTerminalOut({
        action: 'aksum test',
        ok: data.ok,
        exitCode: data.exitCode,
        durationMs: data.durationMs,
        stdout: data.stdout ?? '',
        stderr: data.stderr || data.error || '',
      });
      setBottomTab('terminal');
    } finally {
      setBusyAction(null);
    }
  };

  const handleFormatNative = async () => {
    if (!activePath) return;
    setBusyAction('fmt');
    try {
      await saveFile();
      const res = await fetch('/api/fmt', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: activePath, write: true }),
      });
      const data = (await res.json()) as RunBuildResponse;
      if (data.ok) {
        const reload = await fetch(`/api/file?path=${encodeURIComponent(activePath)}`);
        const rdata = (await reload.json()) as { ok: boolean; content?: string };
        if (rdata.ok && typeof rdata.content === 'string') {
          setTabs((prev) =>
            prev.map((t) =>
              t.path === activePath
                ? { ...t, content: rdata.content!, savedContent: rdata.content! }
                : t,
            ),
          );
        }
      } else {
        setTerminalOut({
          action: 'aksum fmt',
          ok: false,
          stdout: data.stdout ?? '',
          stderr: data.stderr || data.error || 'Format failed',
        });
        setBottomTab('terminal');
      }
    } finally {
      setBusyAction(null);
    }
  };

  const handleLintNative = async () => {
    if (!activePath) return;
    setBusyAction('lint');
    try {
      await saveFile();
      const res = await fetch('/api/lint', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ path: activePath }),
      });
      const data = (await res.json()) as RunBuildResponse;
      setTerminalOut({
        action: 'aksum lint',
        ok: data.ok,
        exitCode: data.exitCode,
        durationMs: data.durationMs,
        stdout: data.stdout ?? '',
        stderr: data.stderr || data.error || '',
      });
      setBottomTab('terminal');
    } finally {
      setBusyAction(null);
    }
  };

  const handleLspAction = async (
    action: 'hover' | 'definition' | 'references' | 'signatureHelp' | 'completion',
  ) => {
    if (!activePath) return;
    const res = await fetch('/api/lsp', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        path: activePath,
        text: activeCode,
        action,
        line: cursorPos.line,
        character: cursorPos.col,
      }),
    });
    const data = (await res.json()) as {
      ok: boolean;
      result?: unknown;
      diagnostics?: LspDiagnostic[];
      error?: string;
    };
    if (!data.ok) {
      setLspPanel({ title: `LSP ${action}`, text: data.error || 'Request failed' });
      return;
    }
    if (action === 'hover') {
      const r = data.result as { contents?: { value?: string } | string } | null;
      const text =
        typeof r?.contents === 'string'
          ? r.contents
          : r?.contents?.value ?? 'No hover information at cursor.';
      setLspPanel({ title: 'LSP Hover', text });
    } else if (action === 'definition') {
      const locs = Array.isArray(data.result)
        ? (data.result as LspLocation[])
        : data.result
          ? [data.result as LspLocation]
          : [];
      if (locs.length === 1 && locs[0].uri) {
        const rel = uriToRelPath(locs[0].uri, workspaceRoot);
        await openFile(rel, locs[0].range.start);
        setLspPanel(null);
      } else {
        setLspPanel({
          title: 'Go to Definition',
          text: locs.length === 0 ? 'No definition found at cursor.' : undefined,
          locations: locs,
        });
      }
    } else if (action === 'references') {
      const locs = Array.isArray(data.result) ? (data.result as LspLocation[]) : [];
      setLspPanel({
        title: `References (${locs.length})`,
        text: locs.length === 0 ? 'No references found at cursor.' : undefined,
        locations: locs,
      });
    } else if (action === 'signatureHelp') {
      const sig = data.result as {
        signatures?: Array<{ label?: string; documentation?: string }>;
      } | null;
      const item = sig?.signatures?.[0];
      setLspPanel({
        title: 'Signature Help',
        text: item?.label
          ? `${item.label}${item.documentation ? `\n${item.documentation}` : ''}`
          : 'No active call signature at cursor.',
      });
    } else if (action === 'completion') {
      const raw = data.result as
        | { items?: LspCompletionItem[] }
        | LspCompletionItem[]
        | null;
      const items = Array.isArray(raw) ? raw : raw?.items ?? [];
      setLspPanel({
        title: `Completions (${items.length})`,
        completions: items.slice(0, 24),
        text: items.length === 0 ? 'No completion items.' : undefined,
      });
    }
  };

  const handleLspRename = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!activePath || !renameNewName.trim()) return;
    const res = await fetch('/api/lsp', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        path: activePath,
        text: activeCode,
        action: 'rename',
        line: cursorPos.line,
        character: cursorPos.col,
        newName: renameNewName.trim(),
      }),
    });
    const data = (await res.json()) as {
      ok: boolean;
      result?: {
        changes?: Record<
          string,
          Array<{
            range: { start: { line: number; character: number }; end: { line: number; character: number } };
            newText: string;
          }>
        >;
      };
      error?: string;
    };
    const changes = data.result?.changes;
    if (!data.ok || !changes) {
      setLspPanel({ title: 'Rename Symbol', text: data.error || 'No symbol at cursor to rename.' });
      return;
    }

    let filesUpdated = 0;
    for (const [uri, edits] of Object.entries(changes)) {
      const rel = uriToRelPath(uri, workspaceRoot);
      let fileText = tabs.find((t) => t.path === rel)?.content;
      if (typeof fileText !== 'string') {
        const fRes = await fetch(`/api/file?path=${encodeURIComponent(rel)}`);
        const fData = (await fRes.json()) as { ok: boolean; content?: string };
        if (fData.ok && typeof fData.content === 'string') fileText = fData.content;
      }
      if (typeof fileText !== 'string') continue;

      const sorted = [...edits].sort((a, b) => {
        if (a.range.start.line !== b.range.start.line) {
          return b.range.start.line - a.range.start.line;
        }
        return b.range.start.character - a.range.start.character;
      });
      let updated = fileText;
      for (const ed of sorted) {
        const sOff = lineColToOffset(updated, ed.range.start.line, ed.range.start.character);
        const eOff = lineColToOffset(updated, ed.range.end.line, ed.range.end.character);
        updated = updated.slice(0, sOff) + ed.newText + updated.slice(eOff);
      }
      await saveFile(rel, updated);
      filesUpdated++;
    }
    setRenameOpen(false);
    setRenameNewName('');
    setLspPanel({
      title: 'Rename Applied',
      text: `Updated ${filesUpdated} file(s) across workspace.`,
    });
  };

  const handleLoadSample = async (sampleId: string) => {
    const sample = SAMPLE_PROGRAMS.find((s) => s.id === sampleId);
    if (!sample) return;
    const rel = `examples/${sample.id}.ak`;
    await fetch('/api/file', {
      method: 'PUT',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ path: rel, content: sample.code }),
    });
    await loadFilesTree();
    await openFile(rel);
  };

  const insertAtCursor = (snippet: string) => {
    const el = textareaRef.current;
    if (!el) {
      updateActiveContent(activeCode + snippet);
      return;
    }
    const start = el.selectionStart;
    const end = el.selectionEnd;
    const updated = activeCode.slice(0, start) + snippet + activeCode.slice(end);
    updateActiveContent(updated);
    requestAnimationFrame(() => {
      el.focus();
      const nextPos = start + snippet.length;
      el.setSelectionRange(nextPos, nextPos);
      setCursorOffset(nextPos);
    });
  };

  const jumpToEditorLine = (line0: number, col0 = 0) => {
    const el = textareaRef.current;
    if (!el) return;
    const off = lineColToOffset(activeCode, line0, col0);
    el.focus();
    el.setSelectionRange(off, off);
    setCursorOffset(off);
  };

  const handleEditorKeyDown = (e: React.KeyboardEvent<HTMLTextAreaElement>) => {
    if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 's') {
      e.preventDefault();
      void saveFile();
    } else if ((e.metaKey || e.ctrlKey) && e.key === 'Enter') {
      e.preventDefault();
      void handleRunNative();
    } else if (e.key === 'Tab') {
      e.preventDefault();
      insertAtCursor('    ');
    }
  };

  const lineNumbers = useMemo(() => {
    const count = Math.max(1, activeCode.split('\n').length);
    return Array.from({ length: count }, (_, i) => i + 1);
  }, [activeCode]);

  const diagByLine = useMemo(() => {
    const map = new Map<number, number>();
    for (const d of diagnostics) {
      const ln = (d.range?.start?.line ?? 0) + 1;
      const sev = d.severity ?? 1;
      if (!map.has(ln) || sev < (map.get(ln) ?? 9)) {
        map.set(ln, sev);
      }
    }
    return map;
  }, [diagnostics]);

  const visibleTokens = useMemo(
    () => browserAnalysis.tokens.filter((t) => t.type !== TokenType.EOF),
    [browserAnalysis.tokens],
  );

  const errorCount = diagnostics.filter((d) => (d.severity ?? 1) === 1).length;
  const warnCount = diagnostics.filter((d) => (d.severity ?? 1) === 2).length;

  return (
    <div className="h-screen bg-[#0B0F19] text-slate-100 flex flex-col overflow-hidden">
      {/* Top IDE Command Bar */}
      <header className="h-12 shrink-0 border-b border-slate-800 bg-[#0F172A] px-3 flex items-center justify-between gap-2">
        <div className="flex items-center gap-3 min-w-0">
          <div className="flex items-center gap-2 shrink-0">
            <div className="w-7 h-7 rounded bg-amber-600 flex items-center justify-center font-bold text-slate-950 text-base">
              አ
            </div>
            <div>
              <div className="text-xs font-semibold tracking-tight text-white leading-none">
                AKSUM 2.2 Studio
              </div>
              <div className="text-[10px] font-mono text-slate-400 leading-tight">
                {compilerAvailable ? 'Native C11 Compiler + LSP' : 'Compiler Binary Missing'}
              </div>
            </div>
          </div>

          <div className="h-5 w-px bg-slate-800" />

          <select
            aria-label="Backend"
            value={backend}
            onChange={(e) => setBackend(e.target.value as 'native' | 'llvm')}
            className="bg-[#111827] border border-slate-700 rounded px-2 py-1 text-xs font-mono text-slate-200 focus:outline-none focus:border-amber-500"
          >
            <option value="native">backend: native</option>
            <option value="llvm">backend: llvm</option>
          </select>

          <select
            aria-label="Target Architecture"
            value={target}
            onChange={(e) => setTarget(e.target.value as 'x86_64-linux-gnu' | 'aarch64-linux-gnu')}
            className="bg-[#111827] border border-slate-700 rounded px-2 py-1 text-xs font-mono text-slate-200 focus:outline-none focus:border-amber-500"
          >
            <option value="x86_64-linux-gnu">x86_64-linux-gnu</option>
            <option value="aarch64-linux-gnu">aarch64-linux-gnu</option>
          </select>

          <select
            aria-label="Optimization Level"
            value={optLevel}
            onChange={(e) => setOptLevel(e.target.value as '-O0' | '-O1' | '-O2' | '-O3')}
            className="bg-[#111827] border border-slate-700 rounded px-2 py-1 text-xs font-mono text-slate-200 focus:outline-none focus:border-amber-500"
          >
            <option value="-O0">-O0</option>
            <option value="-O1">-O1</option>
            <option value="-O2">-O2</option>
            <option value="-O3">-O3</option>
          </select>

          <select
            aria-label="Load Sample"
            defaultValue=""
            onChange={(e) => {
              if (e.target.value) void handleLoadSample(e.target.value);
              e.target.value = '';
            }}
            className="hidden xl:block bg-[#111827] border border-slate-700 rounded px-2 py-1 text-xs text-slate-300 focus:outline-none focus:border-amber-500"
          >
            <option value="" disabled>
              Open Sample...
            </option>
            {SAMPLE_PROGRAMS.map((s) => (
              <option key={s.id} value={s.id}>
                {s.title}
              </option>
            ))}
          </select>
        </div>

        <div className="flex items-center gap-1.5 shrink-0">
          <button
            type="button"
            onClick={() => void saveFile()}
            disabled={!activePath || !dirtyPaths.has(activePath)}
            className="flex items-center gap-1 px-2.5 py-1 rounded text-xs bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700"
          >
            <Save className="w-3.5 h-3.5" />
            Save
          </button>

          <button
            type="button"
            onClick={() => void handleRunNative()}
            disabled={!activePath || busyAction !== null}
            className="flex items-center gap-1 px-3 py-1 rounded text-xs font-semibold bg-emerald-600 hover:bg-emerald-500 disabled:opacity-50 text-white whitespace-nowrap shrink-0"
          >
            <Play className="w-3.5 h-3.5 fill-current" />
            {busyAction === 'run' ? 'Running...' : 'Run'}
          </button>

          <button
            type="button"
            onClick={() => void handleDebugStart()}
            disabled={!activePath.endsWith('.ak') || busyAction !== null}
            className="flex items-center gap-1 px-2.5 py-1 rounded text-xs font-medium bg-cyan-700 hover:bg-cyan-600 disabled:opacity-50 text-white whitespace-nowrap shrink-0"
          >
            <Bug className="w-3.5 h-3.5" />
            Debug
          </button>

          <button
            type="button"
            onClick={() => void handleBuildNative()}
            disabled={!activePath || busyAction !== null}
            className="flex items-center gap-1 px-2.5 py-1 rounded text-xs font-medium bg-amber-600 hover:bg-amber-500 disabled:opacity-50 text-white whitespace-nowrap shrink-0"
          >
            <Hammer className="w-3.5 h-3.5" />
            {busyAction === 'build' ? 'Building...' : 'Build'}
          </button>

          <button
            type="button"
            onClick={() => void handleTestNative()}
            disabled={!activePath || busyAction !== null}
            className="flex items-center gap-1 px-2.5 py-1 rounded text-xs bg-slate-800 hover:bg-slate-700 disabled:opacity-50 text-cyan-300 border border-slate-700 whitespace-nowrap shrink-0"
          >
            <FlaskConical className="w-3.5 h-3.5" />
            Test
          </button>

          <button
            type="button"
            onClick={() => void handleFormatNative()}
            disabled={!activePath || busyAction !== null}
            className="flex items-center gap-1 px-2 py-1 rounded text-xs bg-slate-800 hover:bg-slate-700 disabled:opacity-50 text-slate-200 border border-slate-700 whitespace-nowrap shrink-0"
          >
            <Wand2 className="w-3.5 h-3.5" />
            Fmt
          </button>

          <button
            type="button"
            onClick={() => void handleLintNative()}
            disabled={!activePath || busyAction !== null}
            className="flex items-center gap-1 px-2 py-1 rounded text-xs bg-slate-800 hover:bg-slate-700 disabled:opacity-50 text-slate-200 border border-slate-700 whitespace-nowrap shrink-0"
          >
            <Sparkles className="w-3.5 h-3.5" />
            Lint
          </button>

          <button
            type="button"
            onClick={() => setShowGeezBar((v) => !v)}
            title="Toggle Ge'ez keyword palette"
            className={`flex items-center gap-1 px-2 py-1 rounded text-xs border whitespace-nowrap shrink-0 ${
              showGeezBar
                ? 'bg-amber-500/15 border-amber-500/50 text-amber-300'
                : 'bg-slate-800 border-slate-700 text-slate-400'
            }`}
          >
            <Keyboard className="w-3.5 h-3.5" />
            ግዕዝ
          </button>
        </div>
      </header>

      {/* Main Split Body */}
      <div className="flex-1 flex min-h-0 overflow-hidden">
        <WorkspaceSidebar
          tree={tree}
          activePath={activePath}
          dirtyPaths={dirtyPaths}
          symbols={symbols}
          pkgInfo={pkgInfo}
          onSelectFile={(p, pos) => void openFile(p, pos)}
          onCreateFile={handleCreateFile}
          onDeletePath={handleDeletePath}
          onRefreshTree={() => void loadFilesTree()}
          onJumpToLine={jumpToEditorLine}
          onRefreshPkg={() => void refreshPkg()}
          onPkgAction={handlePkgAction}
        />

        {/* Center Editor + Bottom Output */}
        <div className="flex-1 flex flex-col min-w-0 min-h-0">
          {/* Open File Tabs */}
          <div className="flex items-center bg-[#0F172A] border-b border-slate-800 overflow-x-auto shrink-0">
            {tabs.map((tab) => {
              const active = tab.path === activePath;
              const dirty = tab.content !== tab.savedContent;
              return (
                <div
                  key={tab.path}
                  onClick={() => setActivePath(tab.path)}
                  className={`flex items-center gap-2 px-3 py-1.5 text-xs font-mono border-r border-slate-800 border-b-2 cursor-pointer shrink-0 ${
                    active
                      ? 'bg-[#0B0F19] text-white border-b-amber-500'
                      : 'text-slate-400 hover:bg-slate-800/50 border-b-transparent'
                  }`}
                >
                  <span>{tab.path.split('/').pop()}</span>
                  {dirty && <span className="text-amber-400 font-bold">*</span>}
                  <button
                    type="button"
                    onClick={(e) => {
                      e.stopPropagation();
                      closeTab(tab.path);
                    }}
                    className="text-slate-500 hover:text-white"
                  >
                    <X className="w-3 h-3" />
                  </button>
                </div>
              );
            })}
            <div className="ml-auto px-3 py-1 text-[11px] font-mono text-slate-400 shrink-0">
              {activePath || 'No file open'}
            </div>
          </div>

          {/* LSP Action Strip */}
          <div className="flex flex-wrap items-center justify-between gap-2 px-3 py-1.5 bg-[#111827] border-b border-slate-800 text-xs shrink-0">
            <div className="flex items-center gap-1.5">
              <button
                type="button"
                onClick={() => void handleLspAction('hover')}
                disabled={!activePath.endsWith('.ak')}
                className="px-2 py-0.5 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px]"
              >
                Hover
              </button>
              <button
                type="button"
                onClick={() => void handleLspAction('definition')}
                disabled={!activePath.endsWith('.ak')}
                className="px-2 py-0.5 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px]"
              >
                Definition
              </button>
              <button
                type="button"
                onClick={() => void handleLspAction('references')}
                disabled={!activePath.endsWith('.ak')}
                className="flex items-center gap-1 px-2 py-0.5 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px]"
              >
                <Search className="w-3 h-3" />
                Refs
              </button>
              <button
                type="button"
                onClick={() => void handleLspAction('signatureHelp')}
                disabled={!activePath.endsWith('.ak')}
                className="px-2 py-0.5 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px]"
              >
                Signature
              </button>
              <button
                type="button"
                onClick={() => void handleLspAction('completion')}
                disabled={!activePath.endsWith('.ak')}
                className="px-2 py-0.5 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px]"
              >
                Complete
              </button>
              <button
                type="button"
                onClick={() => setRenameOpen((v) => !v)}
                disabled={!activePath.endsWith('.ak')}
                className="flex items-center gap-1 px-2 py-0.5 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-cyan-300 border border-slate-700 text-[11px]"
              >
                <Edit3 className="w-3 h-3" />
                Rename
              </button>
            </div>

            <div className="flex items-center gap-3 font-mono text-[11px] text-slate-400">
              <span>
                Ln {cursorPos.line + 1}, Col {cursorPos.col + 1}
              </span>
              <span className={errorCount > 0 ? 'text-rose-400' : 'text-emerald-400'}>
                {errorCount} err / {warnCount} warn
              </span>
            </div>
          </div>

          {renameOpen && (
            <form
              onSubmit={(e) => void handleLspRename(e)}
              className="flex items-center gap-2 px-3 py-1.5 bg-slate-900 border-b border-slate-800 text-xs shrink-0"
            >
              <span className="text-slate-300">Rename symbol at cursor to:</span>
              <input
                type="text"
                value={renameNewName}
                onChange={(e) => setRenameNewName(e.target.value)}
                placeholder="new_identifier"
                className="px-2 py-0.5 font-mono bg-[#0B0F19] border border-slate-700 rounded text-white focus:outline-none focus:border-amber-500"
              />
              <button
                type="submit"
                className="px-2.5 py-0.5 bg-amber-600 hover:bg-amber-500 text-white rounded font-medium"
              >
                Apply Multi-File Rename
              </button>
              <button
                type="button"
                onClick={() => setRenameOpen(false)}
                className="px-2 py-0.5 bg-slate-800 text-slate-300 rounded"
              >
                Cancel
              </button>
            </form>
          )}

          {showGeezBar && (
            <div className="flex items-center gap-1 px-3 py-1 bg-[#0D1322] border-b border-slate-800 overflow-x-auto shrink-0">
              {GEEZ_QUICK_KEYS.map((k) => (
                <button
                  key={k.label}
                  type="button"
                  onClick={() => insertAtCursor(k.insert)}
                  className="px-1.5 py-0.5 rounded bg-slate-800/80 hover:bg-amber-600/25 border border-slate-700/80 hover:border-amber-500/60 text-[11px] font-mono text-amber-300 shrink-0"
                >
                  {k.label}
                  <span className="text-slate-500 ml-1 text-[10px]">{k.hint}</span>
                </button>
              ))}
            </div>
          )}

          {/* Code Editor Surface */}
          <div className="relative flex-1 flex min-h-0 bg-[#0B0F19]">
            <div
              ref={gutterRef}
              className="w-14 py-3 px-1.5 text-right text-xs font-mono tabular-nums leading-6 select-none bg-[#0D1322] border-r border-slate-800/90 overflow-hidden shrink-0"
            >
              {lineNumbers.map((ln) => {
                const sev = diagByLine.get(ln);
                const hasBp = activeBreakpoints.includes(ln);
                const isExecLine = debugState?.status === 'stopped' && debugState.frames[0]?.line === ln;
                return (
                  <button
                    key={ln}
                    type="button"
                    onClick={() => void toggleBreakpoint(ln)}
                    title="Click to toggle DAP breakpoint"
                    className={`w-full flex items-center justify-end gap-1 rounded px-1 ${
                      isExecLine
                        ? 'bg-amber-500/20 text-amber-300 font-semibold'
                        : sev === 1
                          ? 'text-rose-400 font-semibold'
                          : sev === 2
                            ? 'text-amber-400'
                            : 'text-slate-600 hover:text-slate-300'
                    }`}
                  >
                    {hasBp ? (
                      <span className="w-2 h-2 rounded-full bg-rose-500 shrink-0" />
                    ) : sev ? (
                      <span
                        className={`w-1.5 h-1.5 rounded-sm shrink-0 ${
                          sev === 1 ? 'bg-rose-500' : 'bg-amber-400'
                        }`}
                      />
                    ) : null}
                    <span>{ln}</span>
                  </button>
                );
              })}
            </div>

            <textarea
              ref={textareaRef}
              value={activeCode}
              onChange={(e) => {
                updateActiveContent(e.target.value);
                setCursorOffset(e.target.selectionStart);
              }}
              onClick={(e) => setCursorOffset(e.currentTarget.selectionStart)}
              onKeyUp={(e) => setCursorOffset(e.currentTarget.selectionStart)}
              onScroll={() => {
                if (gutterRef.current && textareaRef.current) {
                  gutterRef.current.scrollTop = textareaRef.current.scrollTop;
                }
              }}
              onKeyDown={handleEditorKeyDown}
              spellCheck={false}
              disabled={!activePath}
              placeholder="Select or create a workspace file..."
              className="code-editor flex-1 w-full h-full py-3 px-4 bg-[#0B0F19] text-slate-100 text-xs font-mono leading-6 resize-none focus:outline-none overflow-auto"
            />

            {lspPanel && (
              <div className="absolute right-4 top-3 w-96 max-h-64 bg-[#111827] border border-slate-700 rounded shadow-xl flex flex-col overflow-hidden z-20">
                <div className="flex items-center justify-between px-3 py-1.5 bg-slate-900 border-b border-slate-800 text-xs font-medium text-amber-300">
                  <span>{lspPanel.title}</span>
                  <button
                    type="button"
                    onClick={() => setLspPanel(null)}
                    className="text-slate-400 hover:text-white"
                  >
                    <X className="w-3.5 h-3.5" />
                  </button>
                </div>
                <div className="p-2.5 overflow-auto text-xs space-y-1.5">
                  {lspPanel.text && (
                    <pre className="font-mono text-slate-200 whitespace-pre-wrap">{lspPanel.text}</pre>
                  )}
                  {lspPanel.locations &&
                    lspPanel.locations.map((loc, idx) => {
                      const rel = uriToRelPath(loc.uri, workspaceRoot);
                      return (
                        <button
                          key={idx}
                          type="button"
                          onClick={() => {
                            void openFile(rel, loc.range.start);
                            setLspPanel(null);
                          }}
                          className="w-full text-left px-2 py-1 rounded bg-slate-800/70 hover:bg-slate-800 font-mono text-[11px] text-cyan-300 block"
                        >
                          {rel}:{loc.range.start.line + 1}:{loc.range.start.character + 1}
                        </button>
                      );
                    })}
                  {lspPanel.completions && (
                    <div className="grid grid-cols-1 gap-1">
                      {lspPanel.completions.map((item, idx) => (
                        <button
                          key={idx}
                          type="button"
                          onClick={() => {
                            insertAtCursor(item.label);
                            setLspPanel(null);
                          }}
                          className="w-full text-left px-2 py-1 rounded bg-slate-800/70 hover:bg-slate-800 font-mono text-[11px] flex items-center justify-between"
                        >
                          <span className="text-emerald-300">{item.label}</span>
                          {item.detail && (
                            <span className="text-slate-400 text-[10px] truncate ml-2">
                              {item.detail}
                            </span>
                          )}
                        </button>
                      ))}
                    </div>
                  )}
                </div>
              </div>
            )}
          </div>

          {/* Bottom Output Workbench */}
          <div className="h-64 shrink-0 border-t border-slate-800 bg-[#111827] flex flex-col min-h-0">
            <div className="flex items-center justify-between border-b border-slate-800 bg-[#0F172A] px-2 overflow-x-auto">
              <div className="flex items-center">
                <button
                  type="button"
                  onClick={() => setBottomTab('terminal')}
                  className={`flex items-center gap-1.5 px-3 py-2 text-xs border-b-2 transition whitespace-nowrap shrink-0 ${
                    bottomTab === 'terminal'
                      ? 'border-amber-500 text-white font-medium'
                      : 'border-transparent text-slate-400 hover:text-slate-200'
                  }`}
                >
                  <Terminal className="w-3.5 h-3.5" />
                  Output
                </button>
                <button
                  type="button"
                  onClick={() => setBottomTab('problems')}
                  className={`flex items-center gap-1.5 px-3 py-2 text-xs border-b-2 transition whitespace-nowrap shrink-0 ${
                    bottomTab === 'problems'
                      ? 'border-amber-500 text-white font-medium'
                      : 'border-transparent text-slate-400 hover:text-slate-200'
                  }`}
                >
                  <AlertCircle className="w-3.5 h-3.5" />
                  Problems ({diagnostics.length})
                </button>
                <button
                  type="button"
                  onClick={() => setBottomTab('debug')}
                  className={`flex items-center gap-1.5 px-3 py-2 text-xs border-b-2 transition whitespace-nowrap shrink-0 ${
                    bottomTab === 'debug'
                      ? 'border-amber-500 text-white font-medium'
                      : 'border-transparent text-slate-400 hover:text-slate-200'
                  }`}
                >
                  <Bug className="w-3.5 h-3.5" />
                  Debug{debugSessionId ? ' (Active)' : ''}
                </button>
                <button
                  type="button"
                  onClick={() => setBottomTab('shell')}
                  className={`flex items-center gap-1.5 px-3 py-2 text-xs border-b-2 transition whitespace-nowrap shrink-0 ${
                    bottomTab === 'shell'
                      ? 'border-amber-500 text-white font-medium'
                      : 'border-transparent text-slate-400 hover:text-slate-200'
                  }`}
                >
                  <Terminal className="w-3.5 h-3.5" />
                  Console
                </button>
                <button
                  type="button"
                  onClick={() => setBottomTab('ir_llvm')}
                  className={`flex items-center gap-1.5 px-3 py-2 text-xs border-b-2 transition whitespace-nowrap shrink-0 ${
                    bottomTab === 'ir_llvm'
                      ? 'border-amber-500 text-white font-medium'
                      : 'border-transparent text-slate-400 hover:text-slate-200'
                  }`}
                >
                  <Cpu className="w-3.5 h-3.5" />
                  IR & LLVM
                </button>
                <button
                  type="button"
                  onClick={() => setBottomTab('browser_ast')}
                  className={`flex items-center gap-1.5 px-3 py-2 text-xs border-b-2 transition whitespace-nowrap shrink-0 ${
                    bottomTab === 'browser_ast'
                      ? 'border-amber-500 text-white font-medium'
                      : 'border-transparent text-slate-400 hover:text-slate-200'
                  }`}
                >
                  <Code2 className="w-3.5 h-3.5" />
                  AST & Tokens
                </button>
              </div>

              {terminalOut.action !== 'ready' && (
                <div className="flex items-center gap-2 text-[11px] font-mono pr-2">
                  {terminalOut.ok ? (
                    <span className="flex items-center gap-1 text-emerald-400">
                      <CheckCircle2 className="w-3.5 h-3.5" />
                      {terminalOut.action}
                    </span>
                  ) : (
                    <span className="flex items-center gap-1 text-rose-400">
                      <AlertCircle className="w-3.5 h-3.5" />
                      {terminalOut.action} (exit {terminalOut.exitCode ?? 1})
                    </span>
                  )}
                  {typeof terminalOut.durationMs === 'number' && (
                    <span className="text-slate-500">{terminalOut.durationMs}ms</span>
                  )}
                </div>
              )}
            </div>

            <div className="flex-1 overflow-auto p-3 text-xs font-mono">
              {bottomTab === 'terminal' && (
                <div className="space-y-3">
                  {terminalOut.stdout && (
                    <pre className="text-emerald-300 whitespace-pre-wrap">{terminalOut.stdout}</pre>
                  )}
                  {terminalOut.stderr && (
                    <pre className="text-rose-300 bg-rose-950/30 border border-rose-900/50 rounded p-2 whitespace-pre-wrap">
                      {terminalOut.stderr}
                    </pre>
                  )}
                  {terminalOut.elfHeader && (
                    <div>
                      <div className="text-[11px] uppercase tracking-wider text-slate-400 mb-1">
                        readelf -h (ELF64 Header)
                      </div>
                      <pre className="text-cyan-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
                        {terminalOut.elfHeader}
                      </pre>
                    </div>
                  )}
                </div>
              )}

              {bottomTab === 'problems' && (
                <div className="space-y-1.5">
                  {diagnostics.length === 0 ? (
                    <div className="text-emerald-400">No LSP diagnostics in {activePath || 'buffer'}.</div>
                  ) : (
                    diagnostics.map((d, idx) => {
                      const ln = d.range?.start?.line ?? 0;
                      const ch = d.range?.start?.character ?? 0;
                      const isErr = (d.severity ?? 1) === 1;
                      return (
                        <button
                          key={idx}
                          type="button"
                          onClick={() => jumpToEditorLine(ln, ch)}
                          className="w-full text-left px-2.5 py-1.5 rounded bg-[#0B0F19] border border-slate-800 hover:border-slate-700 flex items-start gap-2"
                        >
                          <span className={isErr ? 'text-rose-400' : 'text-amber-400'}>
                            [{isErr ? 'ERR' : 'WARN'} {ln + 1}:{ch + 1}]
                          </span>
                          <span className="text-slate-200">{d.message}</span>
                        </button>
                      );
                    })
                  )}
                </div>
              )}

              {bottomTab === 'debug' && (
                <div className="space-y-3 h-full flex flex-col">
                  <div className="flex flex-wrap items-center justify-between gap-2 pb-2 border-b border-slate-800 shrink-0">
                    <div className="flex items-center gap-1.5">
                      <button
                        type="button"
                        onClick={() => void handleDebugCommand('continue')}
                        disabled={!debugSessionId || busyAction !== null}
                        className="flex items-center gap-1 px-2 py-1 rounded bg-emerald-700 hover:bg-emerald-600 disabled:opacity-40 text-white text-[11px] whitespace-nowrap shrink-0"
                      >
                        <Play className="w-3 h-3" />
                        Continue
                      </button>
                      <button
                        type="button"
                        onClick={() => void handleDebugCommand('next')}
                        disabled={!debugSessionId || busyAction !== null}
                        className="flex items-center gap-1 px-2 py-1 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px] whitespace-nowrap shrink-0"
                      >
                        <StepForward className="w-3 h-3" />
                        Step Over
                      </button>
                      <button
                        type="button"
                        onClick={() => void handleDebugCommand('stepIn')}
                        disabled={!debugSessionId || busyAction !== null}
                        className="flex items-center gap-1 px-2 py-1 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px] whitespace-nowrap shrink-0"
                      >
                        <ArrowDownToLine className="w-3 h-3" />
                        Step In
                      </button>
                      <button
                        type="button"
                        onClick={() => void handleDebugCommand('stepOut')}
                        disabled={!debugSessionId || busyAction !== null}
                        className="flex items-center gap-1 px-2 py-1 rounded bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-slate-200 border border-slate-700 text-[11px] whitespace-nowrap shrink-0"
                      >
                        <ArrowUpFromLine className="w-3 h-3" />
                        Step Out
                      </button>
                      <button
                        type="button"
                        onClick={() => void handleDebugCommand('stop')}
                        disabled={!debugSessionId || busyAction !== null}
                        className="flex items-center gap-1 px-2 py-1 rounded bg-rose-800 hover:bg-rose-700 disabled:opacity-40 text-white text-[11px] whitespace-nowrap shrink-0"
                      >
                        <Square className="w-3 h-3" />
                        Stop
                      </button>
                    </div>
                    <div className="text-[11px] text-slate-400 font-mono tabular-nums">
                      Breakpoints ({activeBreakpoints.length}): {activeBreakpoints.join(', ') || 'none'}
                      {debugState && ` · ${debugState.status}${debugState.reason ? ` (${debugState.reason})` : ''}`}
                      {typeof debugState?.exitCode === 'number' && ` · exit ${debugState.exitCode}`}
                    </div>
                  </div>

                  {debugError && (
                    <div className="text-rose-300 bg-rose-950/30 border border-rose-900/50 rounded p-2">
                      {debugError}
                    </div>
                  )}

                  {!debugState ? (
                    <div className="text-slate-400">
                      Click line numbers in the editor gutter to set breakpoints, then click Debug in the top toolbar.
                    </div>
                  ) : (
                    <div className="grid grid-cols-1 lg:grid-cols-3 gap-3 flex-1 min-h-0">
                      <div className="bg-[#0B0F19] border border-slate-800 rounded p-2 overflow-auto">
                        <div className="text-[11px] text-slate-400 mb-1.5 font-sans font-medium">
                          Call Stack ({debugState.frames.length})
                        </div>
                        {debugState.frames.length === 0 ? (
                          <div className="text-slate-500">No active frames.</div>
                        ) : (
                          debugState.frames.map((fr) => (
                            <button
                              key={fr.id}
                              type="button"
                              onClick={() => fr.line > 0 && jumpToEditorLine(fr.line - 1, Math.max(0, fr.column - 1))}
                              className="w-full text-left px-2 py-1 rounded hover:bg-slate-800/70 flex items-center justify-between gap-2 tabular-nums"
                            >
                              <span className="text-cyan-300 truncate">{fr.name}</span>
                              <span className="text-slate-400 shrink-0">ln {fr.line}</span>
                            </button>
                          ))
                        )}
                      </div>

                      <div className="bg-[#0B0F19] border border-slate-800 rounded p-2 overflow-auto">
                        <div className="text-[11px] text-slate-400 mb-1.5 font-sans font-medium">
                          Locals & Registers
                        </div>
                        {debugState.locals.map((v, i) => (
                          <div key={`loc-${i}`} className="flex justify-between gap-2 py-0.5 border-b border-slate-800/50 tabular-nums">
                            <span className="text-amber-300">{v.name}</span>
                            <span className="text-slate-200 truncate">{v.value}</span>
                          </div>
                        ))}
                        {debugState.registers.slice(0, 6).map((r, i) => (
                          <div key={`reg-${i}`} className="flex justify-between gap-2 py-0.5 text-slate-400 tabular-nums">
                            <span>${r.name}</span>
                            <span className="text-slate-300 truncate">{r.value}</span>
                          </div>
                        ))}
                      </div>

                      <div className="bg-[#0B0F19] border border-slate-800 rounded p-2 flex flex-col min-h-0">
                        <div className="text-[11px] text-slate-400 mb-1.5 font-sans font-medium">
                          Evaluate & Target Output
                        </div>
                        <form onSubmit={(e) => void handleDebugEvaluate(e)} className="flex gap-1 mb-2">
                          <input
                            type="text"
                            value={evalExpr}
                            onChange={(e) => setEvalExpr(e.target.value)}
                            placeholder="a + b or $rip"
                            className="flex-1 min-w-0 px-2 py-1 text-[11px] bg-[#111827] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
                          />
                          <button
                            type="submit"
                            disabled={!debugSessionId}
                            className="px-2 py-1 text-[11px] bg-amber-600 hover:bg-amber-500 disabled:opacity-40 text-white rounded shrink-0"
                          >
                            Eval
                          </button>
                        </form>
                        {evalOut && <div className="text-cyan-300 mb-1.5">{evalOut}</div>}
                        <pre className="flex-1 overflow-auto text-emerald-300 whitespace-pre-wrap">
                          {debugState.output || '(No target output captured yet)'}
                        </pre>
                      </div>
                    </div>
                  )}
                </div>
              )}

              {bottomTab === 'shell' && (
                <div className="flex flex-col h-full gap-2">
                  <div className="flex-1 overflow-auto space-y-2">
                    {shellHistory.length === 0 ? (
                      <div className="text-slate-400">
                        Workspace toolchain shell. Run commands such as: aksum version, aksum check, aksum test, ls, cat, help
                      </div>
                    ) : (
                      shellHistory.map((item) => (
                        <div key={item.id} className="bg-[#0B0F19] border border-slate-800 rounded p-2">
                          <div className="flex items-center justify-between text-[11px] text-slate-400 mb-1">
                            <span className="text-amber-300">$ {item.command}</span>
                            {typeof item.durationMs === 'number' && (
                              <span className="tabular-nums">{item.durationMs}ms</span>
                            )}
                          </div>
                          {item.stdout && <pre className="text-emerald-300 whitespace-pre-wrap">{item.stdout}</pre>}
                          {item.stderr && <pre className="text-rose-300 whitespace-pre-wrap">{item.stderr}</pre>}
                        </div>
                      ))
                    )}
                  </div>
                  <form onSubmit={(e) => void handleRunShell(e)} className="flex gap-2 shrink-0">
                    <input
                      type="text"
                      value={shellInput}
                      onChange={(e) => setShellInput(e.target.value)}
                      placeholder="aksum test | aksum check src/main.ak | ls | help"
                      className="flex-1 px-2.5 py-1.5 bg-[#0B0F19] border border-slate-700 rounded text-xs text-slate-100 focus:outline-none focus:border-amber-500"
                    />
                    <button
                      type="submit"
                      disabled={busyAction !== null}
                      className="px-3 py-1.5 bg-amber-600 hover:bg-amber-500 disabled:opacity-50 text-white rounded text-xs font-medium whitespace-nowrap shrink-0"
                    >
                      Execute
                    </button>
                  </form>
                </div>
              )}

              {bottomTab === 'ir_llvm' && (
                <div className="grid grid-cols-1 lg:grid-cols-2 gap-3 h-full">
                  <div className="flex flex-col min-h-0">
                    <div className="text-[11px] uppercase tracking-wider text-slate-400 mb-1">
                      Verified Typed IR (--emit-ir)
                    </div>
                    <pre className="flex-1 overflow-auto bg-[#0B0F19] border border-slate-800 rounded p-2 text-slate-200 whitespace-pre">
                      {irText || 'Click Build to inspect verified AKSUM IR.'}
                    </pre>
                  </div>
                  <div className="flex flex-col min-h-0">
                    <div className="flex items-center justify-between mb-1">
                      <span className="text-[11px] uppercase tracking-wider text-slate-400">
                        LLVM IR (--emit-llvm)
                      </span>
                      {llvmText && (
                        <button
                          type="button"
                          onClick={async () => {
                            await navigator.clipboard.writeText(llvmText);
                            setCopiedIr(true);
                            setTimeout(() => setCopiedIr(false), 1500);
                          }}
                          className="flex items-center gap-1 text-[11px] text-cyan-400 hover:text-cyan-300"
                        >
                          <Copy className="w-3 h-3" />
                          {copiedIr ? 'Copied' : 'Copy LLVM'}
                        </button>
                      )}
                    </div>
                    <pre className="flex-1 overflow-auto bg-[#0B0F19] border border-slate-800 rounded p-2 text-cyan-200 whitespace-pre">
                      {llvmText || 'Click Build to inspect generated LLVM IR.'}
                    </pre>
                  </div>
                </div>
              )}

              {bottomTab === 'browser_ast' && (
                <div className="space-y-2">
                  <div className="flex items-center justify-between border-b border-slate-800 pb-2">
                    <div className="flex items-center gap-1.5">
                      <button
                        type="button"
                        onClick={() => setBrowserViewMode('ast')}
                        className={`px-2 py-0.5 rounded text-[11px] ${
                          browserViewMode === 'ast'
                            ? 'bg-amber-600 text-white'
                            : 'bg-slate-800 text-slate-300'
                        }`}
                      >
                        AST ({browserAnalysis.ast ? 'OK' : 'err'})
                      </button>
                      <button
                        type="button"
                        onClick={() => setBrowserViewMode('tokens')}
                        className={`px-2 py-0.5 rounded text-[11px] ${
                          browserViewMode === 'tokens'
                            ? 'bg-amber-600 text-white'
                            : 'bg-slate-800 text-slate-300'
                        }`}
                      >
                        Tokens ({visibleTokens.length})
                      </button>
                      <button
                        type="button"
                        onClick={() => setBrowserViewMode('asm')}
                        className={`px-2 py-0.5 rounded text-[11px] ${
                          browserViewMode === 'asm'
                            ? 'bg-amber-600 text-white'
                            : 'bg-slate-800 text-slate-300'
                        }`}
                      >
                        Browser ASM
                      </button>
                    </div>
                    <div className="flex items-center gap-1 text-[11px] text-slate-400">
                      <BookOpen className="w-3.5 h-3.5" />
                      Client AST Visualizer
                    </div>
                  </div>

                  {browserViewMode === 'ast' &&
                    (browserAnalysis.ast ? (
                      <AstInspector node={browserAnalysis.ast} />
                    ) : (
                      <div className="text-slate-400">
                        Browser AST unavailable for current file syntax; use native Build/Run for full C11 module parsing.
                      </div>
                    ))}

                  {browserViewMode === 'tokens' && (
                    <div className="grid grid-cols-2 md:grid-cols-4 gap-1.5">
                      {visibleTokens.slice(0, 120).map((tok, idx) => (
                        <div
                          key={idx}
                          className="px-2 py-1 rounded bg-[#0B0F19] border border-slate-800 flex items-center justify-between gap-2"
                        >
                          <span className="text-cyan-300 truncate">{tok.type}</span>
                          <span className="text-slate-200 truncate">{tok.lexeme}</span>
                        </div>
                      ))}
                    </div>
                  )}

                  {browserViewMode === 'asm' && (
                    <pre className="bg-[#0B0F19] border border-slate-800 rounded p-2 text-slate-200 whitespace-pre">
                      {browserAnalysis.assembly || '// No browser ASM emitted'}
                    </pre>
                  )}
                </div>
              )}
            </div>
          </div>
        </div>
      </div>
    </div>
  );
}
