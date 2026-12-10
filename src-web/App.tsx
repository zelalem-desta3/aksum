import React, { useEffect, useMemo, useRef, useState } from 'react';
import {
  AlertCircle,
  BookOpen,
  CheckCircle2,
  Code2,
  Copy,
  Cpu,
  FileCode,
  Layers,
  Play,
  RotateCcw,
  Terminal,
  Zap,
} from 'lucide-react';
import { compileAndRun } from './compiler';
import { SAMPLE_PROGRAMS, SampleProgram } from './compiler/samples';
import { ASTNode, OptimizationFlags, TargetArch, TokenType } from './compiler/types';

type OutputTab = 'output' | 'tokens' | 'ast' | 'ir' | 'asm';

const GEEZ_QUICK_KEYWORDS = [
  { geez: 'ተግባር', english: 'func' },
  { geez: 'ዋና', english: 'main' },
  { geez: 'ለውጥ', english: 'var' },
  { geez: 'ቋሚ', english: 'const' },
  { geez: 'ከሆነ', english: 'if' },
  { geez: 'ሌላ', english: 'else' },
  { geez: 'እስከ', english: 'while' },
  { geez: 'ለ', english: 'for' },
  { geez: 'ውስጥ', english: 'in' },
  { geez: 'ወደ', english: 'switch' },
  { geez: 'ጉዳይ', english: 'case' },
  { geez: 'ነባሪ', english: 'default' },
  { geez: 'መዋቅር', english: 'struct' },
  { geez: 'አስተናግድ', english: 'defer' },
  { geez: 'ተመለስ', english: 'return' },
  { geez: 'አትም', english: 'print' },
  { geez: 'ኢ32', english: 'i32' },
];

function ASTTree({ node, depth = 0 }: { node: ASTNode; depth?: number }) {
  const indent = depth * 16;

  const renderLabel = () => {
    switch (node.kind) {
      case 'Program':
        return (
          <span className="text-amber-400 font-semibold">
            Program ({node.functions.length} fn, {node.structs.length} struct,{' '}
            {node.enums.length} enum, {node.statements.length} stmt)
          </span>
        );
      case 'Function':
        return (
          <span className="text-sky-400">
            Function <span className="text-emerald-300">{node.name}</span>(
            {node.params.map((p) => `${p.name}: ${p.paramType}`).join(', ')}) :{' '}
            <span className="text-purple-300">{node.returnType}</span>
          </span>
        );
      case 'StructDecl':
        return (
          <span className="text-teal-300">
            StructDecl <span className="text-white">{node.name}</span> (
            {node.fields.map((f) => `${f.name}: ${f.fieldType}`).join(', ')})
          </span>
        );
      case 'EnumDecl':
        return (
          <span className="text-teal-300">
            EnumDecl <span className="text-white">{node.name}</span> (
            {node.variants.join(', ')})
          </span>
        );
      case 'Block':
        return <span className="text-slate-400">Block ({node.statements.length})</span>;
      case 'VarDecl':
        return (
          <span className="text-cyan-300">
            {node.isMutable ? 'VarDecl' : 'ConstDecl'}{' '}
            <span className="text-white">{node.name}</span>
            {node.declaredType ? `: ${node.declaredType}` : ''}
          </span>
        );
      case 'Assign': {
        const targetLabel =
          node.target.kind === 'VarTarget'
            ? node.target.name
            : node.target.kind === 'IndexTarget'
              ? '[index]'
              : `.${node.target.property}`;
        return (
          <span className="text-cyan-300">
            Assign <span className="text-white">{targetLabel}</span> {node.operator}
          </span>
        );
      }
      case 'Return':
        return <span className="text-rose-400">Return</span>;
      case 'Defer':
        return <span className="text-fuchsia-300">Defer</span>;
      case 'If':
        return <span className="text-amber-300">If</span>;
      case 'While':
        return <span className="text-amber-300">While</span>;
      case 'For':
        return <span className="text-amber-300">For</span>;
      case 'ForIn':
        return (
          <span className="text-amber-300">
            ForIn <span className="text-white">{node.variable}</span>
          </span>
        );
      case 'Switch':
        return <span className="text-amber-300">Switch ({node.cases.length} cases)</span>;
      case 'Break':
        return <span className="text-rose-300">Break</span>;
      case 'Continue':
        return <span className="text-rose-300">Continue</span>;
      case 'Call':
        return (
          <span className="text-emerald-400">
            Call <span className="text-white">{node.callee}</span>({node.args.length})
          </span>
        );
      case 'ArrayLiteral':
        return <span className="text-indigo-300">ArrayLiteral ({node.elements.length})</span>;
      case 'IndexExpr':
        return <span className="text-indigo-300">IndexExpr</span>;
      case 'StructLiteral':
        return (
          <span className="text-teal-300">
            StructLiteral <span className="text-white">{node.structName}</span>
          </span>
        );
      case 'MemberExpr':
        return (
          <span className="text-teal-200">
            MemberExpr <span className="text-white">.{node.property}</span>
          </span>
        );
      case 'BinaryOp':
        return <span className="text-orange-300">BinaryOp ({node.op})</span>;
      case 'UnaryOp':
        return <span className="text-orange-300">UnaryOp ({node.op})</span>;
      case 'Integer':
        return <span className="text-lime-300">Integer ({node.value})</span>;
      case 'Float':
        return <span className="text-lime-300">Float ({node.value})</span>;
      case 'String':
        return <span className="text-yellow-200">String ({JSON.stringify(node.value)})</span>;
      case 'Char':
        return <span className="text-yellow-200">Char ({JSON.stringify(node.value)})</span>;
      case 'Bool':
        return <span className="text-purple-300">Bool ({String(node.value)})</span>;
      case 'Identifier':
        return <span className="text-slate-200">Identifier ({node.name})</span>;
    }
  };

  const children: ASTNode[] = [];
  if (node.kind === 'Program') {
    children.push(...node.structs, ...node.enums, ...node.statements, ...node.functions);
  } else if (node.kind === 'Function') {
    children.push(node.body);
  } else if (node.kind === 'Block') {
    children.push(...node.statements);
  } else if (node.kind === 'VarDecl' && node.init) {
    children.push(node.init);
  } else if (node.kind === 'Assign') {
    children.push(node.expr);
  } else if (node.kind === 'Return' && node.expr) {
    children.push(node.expr);
  } else if (node.kind === 'Defer') {
    children.push(node.statement);
  } else if (node.kind === 'If') {
    children.push(node.condition, node.thenBranch);
    if (node.elseBranch) children.push(node.elseBranch);
  } else if (node.kind === 'While') {
    children.push(node.condition, node.body);
  } else if (node.kind === 'For') {
    if (node.init) children.push(node.init);
    if (node.condition) children.push(node.condition);
    if (node.update) children.push(node.update);
    children.push(node.body);
  } else if (node.kind === 'ForIn') {
    children.push(node.iterable);
    if (node.rangeEnd) children.push(node.rangeEnd);
    children.push(node.body);
  } else if (node.kind === 'Switch') {
    children.push(node.discriminant);
    for (const c of node.cases) children.push(...c.statements);
  } else if (node.kind === 'Call') {
    children.push(...node.args);
  } else if (node.kind === 'ArrayLiteral') {
    children.push(...node.elements);
  } else if (node.kind === 'IndexExpr') {
    children.push(node.object, node.index);
  } else if (node.kind === 'StructLiteral') {
    for (const f of node.fields) children.push(f.value);
  } else if (node.kind === 'MemberExpr') {
    children.push(node.object);
  } else if (node.kind === 'BinaryOp') {
    children.push(node.left, node.right);
  } else if (node.kind === 'UnaryOp') {
    children.push(node.operand);
  }

  return (
    <div>
      <div
        className="py-0.5 text-xs font-mono leading-relaxed hover:bg-white/5 rounded px-1"
        style={{ paddingLeft: `${indent + 6}px` }}
      >
        {depth > 0 && <span className="text-slate-600 mr-1.5">├─</span>}
        {renderLabel()}
      </div>
      {children.map((child, idx) => (
        <ASTTree key={idx} node={child} depth={depth + 1} />
      ))}
    </div>
  );
}

export default function App() {
  const [selectedSampleId, setSelectedSampleId] = useState<string>(SAMPLE_PROGRAMS[1].id);
  const [sourceCode, setSourceCode] = useState<string>(SAMPLE_PROGRAMS[1].code);
  const [arch, setArch] = useState<TargetArch>('x86_64');
  const [optFlags, setOptFlags] = useState<OptimizationFlags>({
    constantFolding: true,
    deadCodeElimination: true,
  });
  const [activeTab, setActiveTab] = useState<OutputTab>('output');
  const [showKeywordBar, setShowKeywordBar] = useState<boolean>(true);
  const [copiedAsm, setCopiedAsm] = useState<boolean>(false);

  const textareaRef = useRef<HTMLTextAreaElement | null>(null);

  const selectedSample: SampleProgram = useMemo(
    () => SAMPLE_PROGRAMS.find((s) => s.id === selectedSampleId) ?? SAMPLE_PROGRAMS[0],
    [selectedSampleId],
  );

  const [compileResult, setCompileResult] = useState(() =>
    compileAndRun(SAMPLE_PROGRAMS[1].code, 'x86_64', {
      constantFolding: true,
      deadCodeElimination: true,
    }),
  );

  const handleCompile = (
    code = sourceCode,
    targetArch = arch,
    flags = optFlags,
  ) => {
    const res = compileAndRun(code, targetArch, flags);
    setCompileResult(res);
  };

  useEffect(() => {
    const timer = setTimeout(() => {
      handleCompile(sourceCode, arch, optFlags);
    }, 150);
    return () => clearTimeout(timer);
  }, [sourceCode, arch, optFlags]);

  const handleSampleChange = (sample: SampleProgram) => {
    setSelectedSampleId(sample.id);
    setSourceCode(sample.code);
  };

  const handleInsertKeyword = (word: string) => {
    const el = textareaRef.current;
    if (!el) {
      setSourceCode((prev) => `${prev}${word}`);
      return;
    }
    const start = el.selectionStart;
    const end = el.selectionEnd;
    const updated = sourceCode.slice(0, start) + word + sourceCode.slice(end);
    setSourceCode(updated);
    requestAnimationFrame(() => {
      el.focus();
      const cursor = start + word.length;
      el.setSelectionRange(cursor, cursor);
    });
  };

  const handleKeyDown = (e: React.KeyboardEvent<HTMLTextAreaElement>) => {
    if ((e.metaKey || e.ctrlKey) && e.key === 'Enter') {
      e.preventDefault();
      handleCompile();
    } else if (e.key === 'Tab') {
      e.preventDefault();
      handleInsertKeyword('    ');
    }
  };

  const handleCopyAssembly = async () => {
    if (!compileResult.assembly) return;
    await navigator.clipboard.writeText(compileResult.assembly);
    setCopiedAsm(true);
    setTimeout(() => setCopiedAsm(false), 1500);
  };

  const lineNumbers = useMemo(() => {
    const count = sourceCode.split('\n').length;
    return Array.from({ length: count }, (_, i) => i + 1);
  }, [sourceCode]);

  const visibleTokens = useMemo(
    () => compileResult.tokens.filter((t) => t.type !== TokenType.EOF),
    [compileResult.tokens],
  );

  const errors = compileResult.diagnostics.filter((d) => d.severity === 'error');
  const warnings = compileResult.diagnostics.filter((d) => d.severity === 'warning');

  return (
    <div className="min-h-screen flex flex-col bg-[#0d1117] text-[#e6edf3]">
      {/* Header */}
      <header className="border-b border-[#30363d] bg-[#161b22] px-4 py-3 flex flex-wrap items-center justify-between gap-3">
        <div className="flex items-center gap-3">
          <div className="w-9 h-9 rounded-lg bg-amber-500/15 border border-amber-500/40 flex items-center justify-center text-amber-400 font-bold text-lg">
            አ
          </div>
          <div>
            <div className="flex items-center gap-2">
              <h1 className="text-base font-semibold tracking-tight text-white">
                አክሱም <span className="text-amber-400 font-mono text-sm">AKSUM</span>
              </h1>
              <span className="text-[11px] font-mono px-1.5 py-0.5 rounded bg-[#21262d] text-slate-300 border border-[#30363d]">
                v0.1.0
              </span>
            </div>
            <p className="text-xs text-slate-400">
              Ge&apos;ez-script systems programming compiler &amp; IR workbench
            </p>
          </div>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          {/* Sample Picker */}
          <div className="flex items-center gap-1.5 bg-[#0d1117] border border-[#30363d] rounded-md px-2.5 py-1.5">
            <FileCode className="w-3.5 h-3.5 text-amber-400" />
            <select
              aria-label="Select sample program"
              value={selectedSampleId}
              onChange={(e) => {
                const found = SAMPLE_PROGRAMS.find((s) => s.id === e.target.value);
                if (found) handleSampleChange(found);
              }}
              className="bg-transparent text-xs text-slate-200 focus:outline-none cursor-pointer"
            >
              {SAMPLE_PROGRAMS.map((sample) => (
                <option key={sample.id} value={sample.id} className="bg-[#161b22]">
                  {sample.title}
                </option>
              ))}
            </select>
          </div>

          {/* Target Architecture */}
          <div className="flex items-center gap-1.5 bg-[#0d1117] border border-[#30363d] rounded-md px-2.5 py-1.5">
            <Cpu className="w-3.5 h-3.5 text-sky-400" />
            <select
              aria-label="Target architecture"
              value={arch}
              onChange={(e) => setArch(e.target.value as TargetArch)}
              className="bg-transparent text-xs font-mono text-slate-200 focus:outline-none cursor-pointer"
            >
              <option value="x86_64" className="bg-[#161b22]">
                target: x86_64
              </option>
              <option value="arm64" className="bg-[#161b22]">
                target: arm64
              </option>
              <option value="riscv64" className="bg-[#161b22]">
                target: riscv64
              </option>
            </select>
          </div>

          {/* Optimization Toggles */}
          <button
            type="button"
            onClick={() =>
              setOptFlags((prev) => ({
                ...prev,
                constantFolding: !prev.constantFolding,
              }))
            }
            className={`flex items-center gap-1.5 text-xs px-2.5 py-1.5 rounded-md border transition-colors cursor-pointer ${
              optFlags.constantFolding
                ? 'bg-emerald-500/15 border-emerald-500/40 text-emerald-300'
                : 'bg-[#0d1117] border-[#30363d] text-slate-400 hover:text-slate-200'
            }`}
            title="Toggle IR Constant Folding pass"
          >
            <Zap className="w-3.5 h-3.5" />
            Const Fold
          </button>

          <button
            type="button"
            onClick={() => setShowKeywordBar((v) => !v)}
            className={`flex items-center gap-1.5 text-xs px-2.5 py-1.5 rounded-md border transition-colors cursor-pointer ${
              showKeywordBar
                ? 'bg-amber-500/15 border-amber-500/40 text-amber-300'
                : 'bg-[#0d1117] border-[#30363d] text-slate-400 hover:text-slate-200'
            }`}
          >
            <BookOpen className="w-3.5 h-3.5" />
            Ge&apos;ez Keys
          </button>

          <button
            type="button"
            onClick={() => setSourceCode(selectedSample.code)}
            className="flex items-center gap-1.5 text-xs px-2.5 py-1.5 rounded-md border border-[#30363d] bg-[#0d1117] text-slate-300 hover:bg-[#21262d] cursor-pointer"
            title="Reset editor to selected sample"
          >
            <RotateCcw className="w-3.5 h-3.5" />
            Reset
          </button>

          <button
            type="button"
            onClick={() => handleCompile()}
            className="flex items-center gap-1.5 text-xs font-medium px-3.5 py-1.5 rounded-md bg-amber-500 hover:bg-amber-400 text-slate-950 transition-colors cursor-pointer"
          >
            <Play className="w-3.5 h-3.5 fill-current" />
            Compile &amp; Run
          </button>
        </div>
      </header>

      {/* Ge'ez Quick Insert Bar */}
      {showKeywordBar && (
        <div className="border-b border-[#30363d] bg-[#12171e] px-4 py-2 flex items-center gap-2 overflow-x-auto">
          <span className="text-[11px] font-medium uppercase tracking-wider text-slate-400 shrink-0 mr-1">
            Ge&apos;ez Keywords:
          </span>
          {GEEZ_QUICK_KEYWORDS.map((item) => (
            <button
              key={item.geez}
              type="button"
              onClick={() => handleInsertKeyword(item.geez)}
              className="shrink-0 inline-flex items-center gap-1.5 px-2 py-1 rounded bg-[#1c222b] hover:bg-[#272f3b] border border-[#30363d] text-xs transition-colors cursor-pointer"
              title={`Insert ${item.geez} (${item.english})`}
            >
              <span className="text-amber-300 font-medium">{item.geez}</span>
              <span className="text-[10px] font-mono text-slate-400">{item.english}</span>
            </button>
          ))}
        </div>
      )}

      {/* Main Split Workspace */}
      <main className="flex-1 grid grid-cols-1 lg:grid-cols-2 min-h-0">
        {/* Left: Source Editor */}
        <section className="flex flex-col border-b lg:border-b-0 lg:border-r border-[#30363d] min-h-[380px]">
          <div className="flex items-center justify-between px-4 py-2 bg-[#161b22] border-b border-[#30363d]">
            <div className="flex items-center gap-2">
              <Code2 className="w-4 h-4 text-amber-400" />
              <span className="text-xs font-mono text-slate-200">{selectedSample.filename}</span>
              <span className="text-xs text-slate-500 hidden sm:inline">
                — {selectedSample.subtitle}
              </span>
            </div>
            <span className="text-[11px] font-mono text-slate-500">Ctrl/Cmd + Enter</span>
          </div>

          <div className="relative flex-1 flex bg-[#0d1117] overflow-auto">
            <div
              aria-hidden="true"
              className="select-none py-4 px-3 text-right font-mono text-xs leading-6 text-slate-600 bg-[#0d1117] border-r border-[#21262d] min-w-[3rem]"
            >
              {lineNumbers.map((num) => (
                <div key={num}>{num}</div>
              ))}
            </div>
            <textarea
              ref={textareaRef}
              value={sourceCode}
              onChange={(e) => setSourceCode(e.target.value)}
              onKeyDown={handleKeyDown}
              spellCheck={false}
              aria-label="AKSUM source code editor"
              className="code-editor flex-1 w-full bg-transparent text-[#e6edf3] p-4 text-sm leading-6 resize-none focus:outline-none min-h-[340px]"
            />
          </div>
        </section>

        {/* Right: Compiler Pipeline & Output */}
        <section className="flex flex-col bg-[#0d1117] min-h-[420px]">
          {/* Stage Tabs */}
          <div className="flex items-center justify-between px-3 bg-[#161b22] border-b border-[#30363d] overflow-x-auto">
            <div className="flex items-center">
              {(
                [
                  { id: 'output', label: 'Console & Diagnostics', icon: Terminal },
                  { id: 'tokens', label: `Tokens (${visibleTokens.length})`, icon: Layers },
                  { id: 'ast', label: 'AST', icon: Code2 },
                  { id: 'ir', label: 'IR', icon: Zap },
                  { id: 'asm', label: `ASM (${arch})`, icon: Cpu },
                ] as const
              ).map((tab) => {
                const Icon = tab.icon;
                const active = activeTab === tab.id;
                return (
                  <button
                    key={tab.id}
                    type="button"
                    onClick={() => setActiveTab(tab.id)}
                    className={`flex items-center gap-1.5 px-3 py-2.5 text-xs font-medium border-b-2 transition-colors whitespace-nowrap cursor-pointer ${
                      active
                        ? 'border-amber-400 text-amber-300 bg-[#0d1117]/50'
                        : 'border-transparent text-slate-400 hover:text-slate-200'
                    }`}
                  >
                    <Icon className="w-3.5 h-3.5" />
                    {tab.label}
                  </button>
                );
              })}
            </div>

            <div className="flex items-center gap-2 pl-2 shrink-0">
              {compileResult.success ? (
                <span className="inline-flex items-center gap-1 text-[11px] font-mono text-emerald-400">
                  <CheckCircle2 className="w-3.5 h-3.5" />
                  OK ({compileResult.durationMs} ms)
                </span>
              ) : (
                <span className="inline-flex items-center gap-1 text-[11px] font-mono text-rose-400">
                  <AlertCircle className="w-3.5 h-3.5" />
                  {errors.length} error{errors.length === 1 ? '' : 's'}
                </span>
              )}
            </div>
          </div>

          {/* Tab Content */}
          <div className="flex-1 overflow-auto p-4 space-y-4">
            {activeTab === 'output' && (
              <>
                {/* Diagnostics */}
                {compileResult.diagnostics.length > 0 && (
                  <div className="space-y-2">
                    <h2 className="text-xs font-semibold uppercase tracking-wider text-slate-400">
                      Compiler Diagnostics
                    </h2>
                    <div className="space-y-1.5">
                      {compileResult.diagnostics.map((d, idx) => (
                        <div
                          key={idx}
                          className={`rounded-md border px-3 py-2 text-xs font-mono flex items-start gap-2 ${
                            d.severity === 'error'
                              ? 'bg-rose-500/10 border-rose-500/30 text-rose-200'
                              : 'bg-amber-500/10 border-amber-500/30 text-amber-200'
                          }`}
                        >
                          <AlertCircle className="w-4 h-4 shrink-0 mt-0.5" />
                          <div>
                            <span className="opacity-75 mr-2">
                              [{d.stage} {d.line}:{d.column}]
                            </span>
                            <span>{d.message}</span>
                          </div>
                        </div>
                      ))}
                    </div>
                  </div>
                )}

                {/* Execution Output */}
                <div className="rounded-lg border border-[#30363d] bg-[#161b22] overflow-hidden">
                  <div className="px-3 py-2 border-b border-[#30363d] flex items-center justify-between text-xs">
                    <span className="font-mono text-slate-300">
                      aksumc {selectedSample.filename} &amp;&amp; ./program
                    </span>
                    {compileResult.exitCode !== null && (
                      <span className="font-mono px-2 py-0.5 rounded bg-[#0d1117] border border-[#30363d] text-amber-300">
                        exit code: {compileResult.exitCode}
                      </span>
                    )}
                  </div>
                  <div className="p-3 font-mono text-xs space-y-1 min-h-[120px]">
                    <div className="text-slate-400">
                      AKSUM Compiler v0.1.0 — Building systems with Ge&apos;ez script
                    </div>
                    {compileResult.success ? (
                      <>
                        <div className="text-emerald-400">
                          ✓ Lexing, Parsing, Semantic Analysis &amp; IR Generation complete
                        </div>
                        {compileResult.stdout.length > 0 ? (
                          <div className="pt-2 mt-2 border-t border-[#21262d] space-y-1">
                            {compileResult.stdout.map((line, i) => (
                              <div key={i} className="text-white text-sm">
                                {line}
                              </div>
                            ))}
                          </div>
                        ) : (
                          <div className="pt-2 mt-2 border-t border-[#21262d] text-slate-500 italic">
                            (no stdout output — program returned {compileResult.exitCode ?? 0})
                          </div>
                        )}
                      </>
                    ) : (
                      <div className="text-rose-400 pt-1">
                        ✗ Compilation aborted ({errors.length} error
                        {errors.length === 1 ? '' : 's'}, {warnings.length} warning
                        {warnings.length === 1 ? '' : 's'}).
                      </div>
                    )}
                  </div>
                </div>

                {/* Symbol Table */}
                <div className="rounded-lg border border-[#30363d] bg-[#161b22] overflow-hidden">
                  <div className="px-3 py-2 border-b border-[#30363d] text-xs font-semibold text-slate-300">
                    Symbol Table ({compileResult.symbols.length})
                  </div>
                  {compileResult.symbols.length === 0 ? (
                    <div className="p-3 text-xs text-slate-500">No symbols declared.</div>
                  ) : (
                    <table className="w-full text-left text-xs font-mono">
                      <thead className="bg-[#0d1117]/60 text-slate-400 border-b border-[#30363d]">
                        <tr>
                          <th className="px-3 py-1.5">Name</th>
                          <th className="px-3 py-1.5">Type</th>
                          <th className="px-3 py-1.5">Scope</th>
                          <th className="px-3 py-1.5">Kind</th>
                          <th className="px-3 py-1.5">Line</th>
                        </tr>
                      </thead>
                      <tbody className="divide-y divide-[#21262d]">
                        {compileResult.symbols.map((sym, i) => (
                          <tr key={i} className="hover:bg-white/5">
                            <td className="px-3 py-1.5 text-amber-300">{sym.name}</td>
                            <td className="px-3 py-1.5 text-purple-300">{sym.type}</td>
                            <td className="px-3 py-1.5 text-slate-300">{sym.scope}</td>
                            <td className="px-3 py-1.5 text-slate-400">
                              {sym.isMutable ? 'mut var' : 'const / fn'}
                            </td>
                            <td className="px-3 py-1.5 text-slate-500">{sym.line}</td>
                          </tr>
                        ))}
                      </tbody>
                    </table>
                  )}
                </div>
              </>
            )}

            {activeTab === 'tokens' && (
              <div className="rounded-lg border border-[#30363d] bg-[#161b22] overflow-hidden">
                <table className="w-full text-left text-xs font-mono">
                  <thead className="bg-[#0d1117] text-slate-400 border-b border-[#30363d]">
                    <tr>
                      <th className="px-3 py-2">#</th>
                      <th className="px-3 py-2">Token Type</th>
                      <th className="px-3 py-2">Lexeme</th>
                      <th className="px-3 py-2">Line:Col</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#21262d]">
                    {visibleTokens.map((tok, i) => (
                      <tr key={i} className="hover:bg-white/5">
                        <td className="px-3 py-1.5 text-slate-500">{i}</td>
                        <td className="px-3 py-1.5 text-sky-300">{tok.type}</td>
                        <td className="px-3 py-1.5 text-amber-300">
                          {tok.lexeme}
                          {tok.isGeezKeyword && (
                            <span className="ml-2 text-[10px] px-1 py-0.5 rounded bg-amber-500/15 text-amber-300">
                              Ge&apos;ez
                            </span>
                          )}
                        </td>
                        <td className="px-3 py-1.5 text-slate-400">
                          {tok.line}:{tok.column}
                        </td>
                      </tr>
                    ))}
                  </tbody>
                </table>
              </div>
            )}

            {activeTab === 'ast' && (
              <div className="rounded-lg border border-[#30363d] bg-[#161b22] p-3 overflow-auto">
                {compileResult.ast ? (
                  <ASTTree node={compileResult.ast} />
                ) : (
                  <div className="text-xs text-slate-500">No AST produced.</div>
                )}
              </div>
            )}

            {activeTab === 'ir' && (
              <div className="space-y-3">
                <div className="rounded-lg border border-[#30363d] bg-[#161b22] overflow-hidden">
                  <div className="px-3 py-2 border-b border-[#30363d] text-xs font-semibold text-slate-300 flex items-center justify-between">
                    <span>
                      3-Address IR {optFlags.constantFolding ? '(Optimized)' : '(Unoptimized)'}
                    </span>
                    <span className="font-mono text-slate-400">
                      {compileResult.optimizedIr?.instructions.length ?? 0} instructions
                    </span>
                  </div>
                  <pre className="p-3 text-xs font-mono text-emerald-300 overflow-x-auto leading-relaxed">
                    {compileResult.optimizedIrText || '// Fix compiler errors to emit IR'}
                  </pre>
                </div>
                {optFlags.constantFolding &&
                  compileResult.irText &&
                  compileResult.irText !== compileResult.optimizedIrText && (
                    <div className="rounded-lg border border-[#30363d] bg-[#161b22] overflow-hidden">
                      <div className="px-3 py-2 border-b border-[#30363d] text-xs font-semibold text-slate-400">
                        Raw IR (Before Optimization)
                      </div>
                      <pre className="p-3 text-xs font-mono text-slate-400 overflow-x-auto leading-relaxed">
                        {compileResult.irText}
                      </pre>
                    </div>
                  )}
              </div>
            )}

            {activeTab === 'asm' && (
              <div className="rounded-lg border border-[#30363d] bg-[#161b22] overflow-hidden">
                <div className="px-3 py-2 border-b border-[#30363d] flex items-center justify-between">
                  <span className="text-xs font-mono text-slate-300">
                    Generated {arch} Assembly
                  </span>
                  <button
                    type="button"
                    onClick={handleCopyAssembly}
                    disabled={!compileResult.assembly}
                    className="inline-flex items-center gap-1 text-xs px-2 py-1 rounded bg-[#0d1117] border border-[#30363d] text-slate-300 hover:bg-[#21262d] disabled:opacity-40 cursor-pointer"
                  >
                    <Copy className="w-3 h-3" />
                    {copiedAsm ? 'Copied' : 'Copy'}
                  </button>
                </div>
                <pre className="p-3 text-xs font-mono text-sky-300 overflow-x-auto leading-relaxed">
                  {compileResult.assembly || '// Fix compiler errors to emit assembly'}
                </pre>
              </div>
            )}
          </div>
        </section>
      </main>
    </div>
  );
}
