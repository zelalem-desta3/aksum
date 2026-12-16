import React, { useState } from 'react';
import {
  CheckCircle2,
  ChevronDown,
  ChevronRight,
  FileCode2,
  FilePlus2,
  FlaskConical,
  Folder,
  FolderOpen,
  FolderPlus,
  GitBranch,
  ListTree,
  Package,
  Play,
  RefreshCw,
  Search,
  Trash2,
  XCircle,
} from 'lucide-react';
import {
  GitStatusResponse,
  LspSymbol,
  PkgInfo,
  ProjectTemplate,
  SearchMatch,
  TestRunResult,
  TreeNode,
  WorkspaceTestItem,
} from '../types/ide';

type SidebarView = 'explorer' | 'outline' | 'search' | 'packages' | 'tests' | 'git';

const DIR_DEPTH_PL = ['pl-2', 'pl-5', 'pl-8', 'pl-11', 'pl-14'];
const FILE_DEPTH_PL = ['pl-5', 'pl-8', 'pl-11', 'pl-14', 'pl-16'];

const PROJECT_TEMPLATES: Array<{ id: ProjectTemplate; label: string }> = [
  { id: 'cli', label: 'cli (Command Line)' },
  { id: 'lib', label: 'lib (Library)' },
  { id: 'net', label: 'net (Async TCP)' },
  { id: 'gui', label: 'gui (Canvas UI)' },
  { id: 'sys', label: 'sys (Freestanding)' },
  { id: 'shared', label: 'shared (C ABI .so)' },
];

interface WorkspaceSidebarProps {
  tree: TreeNode[];
  activePath: string;
  dirtyPaths: Set<string>;
  symbols: LspSymbol[];
  pkgInfo: PkgInfo | null;
  tests: WorkspaceTestItem[];
  testResults: Record<string, TestRunResult>;
  runningTestPath: string | null;
  gitStatus: GitStatusResponse | null;
  gitDiffText: string;
  gitSelectedFile: string;
  gitBusy: boolean;
  onSelectFile: (path: string, jumpPos?: { line: number; character: number }) => void;
  onCreateFile: (relPath: string) => Promise<void>;
  onCreateProject: (name: string, template: ProjectTemplate) => Promise<string>;
  onDeletePath: (relPath: string) => Promise<void>;
  onRefreshTree: () => void;
  onJumpToLine: (line0: number, col0?: number) => void;
  onRefreshPkg: () => void;
  onPkgAction: (payload: {
    action: 'install' | 'add' | 'remove' | 'audit';
    name?: string;
    version?: string;
    localPath?: string;
  }) => Promise<string>;
  onRefreshTests: () => void;
  onRunSingleTest: (testPath: string) => Promise<void>;
  onRunAllTests: () => Promise<void>;
  onRefreshGit: () => void;
  onGitInit: () => Promise<void>;
  onGitSelectFile: (relPath: string) => Promise<void>;
}

function symbolKindLabel(kind?: number): string {
  switch (kind) {
    case 12:
      return 'fn';
    case 23:
      return 'struct';
    case 10:
      return 'enum';
    case 13:
      return 'var';
    case 14:
      return 'const';
    case 8:
      return 'field';
    default:
      return 'sym';
  }
}

export function WorkspaceSidebar({
  tree,
  activePath,
  dirtyPaths,
  symbols,
  pkgInfo,
  tests,
  testResults,
  runningTestPath,
  gitStatus,
  gitDiffText,
  gitSelectedFile,
  gitBusy,
  onSelectFile,
  onCreateFile,
  onCreateProject,
  onDeletePath,
  onRefreshTree,
  onJumpToLine,
  onRefreshPkg,
  onPkgAction,
  onRefreshTests,
  onRunSingleTest,
  onRunAllTests,
  onRefreshGit,
  onGitInit,
  onGitSelectFile,
}: WorkspaceSidebarProps) {
  const [view, setView] = useState<SidebarView>('explorer');
  const [expandedDirs, setExpandedDirs] = useState<Set<string>>(
    () => new Set(['geez_project', 'geez_project/src', 'geez_project/tests', 'examples']),
  );
  const [creatingFile, setCreatingFile] = useState(false);
  const [newFilePath, setNewFilePath] = useState('geez_project/src/helper.ኣክ');
  const [creatingProject, setCreatingProject] = useState(false);
  const [newProjName, setNewProjName] = useState('my_app');
  const [newProjTemplate, setNewProjTemplate] = useState<ProjectTemplate>('cli');
  const [newProjError, setNewProjError] = useState('');
  const [confirmDelete, setConfirmDelete] = useState<string | null>(null);

  const [searchQuery, setSearchQuery] = useState('');
  const [searchResults, setSearchResults] = useState<SearchMatch[]>([]);
  const [searching, setSearching] = useState(false);

  const [pkgName, setPkgName] = useState('');
  const [pkgVersion, setPkgVersion] = useState('0.1.0');
  const [pkgPath, setPkgPath] = useState('');
  const [pkgStatus, setPkgStatus] = useState('');

  const [selectedTestOut, setSelectedTestOut] = useState<string | null>(null);

  const toggleDir = (dirPath: string) => {
    setExpandedDirs((prev) => {
      const next = new Set(prev);
      if (next.has(dirPath)) next.delete(dirPath);
      else next.add(dirPath);
      return next;
    });
  };

  const handleCreateSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    const cleaned = newFilePath.trim().replace(/^\/+/, '');
    if (!cleaned) return;
    await onCreateFile(cleaned);
    setCreatingFile(false);
  };

  const handleCreateProjectSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    const name = newProjName.trim();
    if (!name) return;
    setNewProjError('');
    const err = await onCreateProject(name, newProjTemplate);
    if (err) {
      setNewProjError(err);
      return;
    }
    setExpandedDirs((prev) => {
      const next = new Set(prev);
      next.add(name);
      next.add(`${name}/src`);
      next.add(`${name}/tests`);
      return next;
    });
    setCreatingProject(false);
  };

  const handleSearchSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!searchQuery.trim()) {
      setSearchResults([]);
      return;
    }
    setSearching(true);
    try {
      const res = await fetch(`/api/search?q=${encodeURIComponent(searchQuery.trim())}`, {
        credentials: 'same-origin',
      });
      if (!res.ok) return;
      const data = (await res.json()) as { ok: boolean; results?: SearchMatch[] };
      if (data.ok && Array.isArray(data.results)) {
        setSearchResults(data.results);
      }
    } catch {
      // Ignore transient search errors
    } finally {
      setSearching(false);
    }
  };

  const renderNodes = (nodes: TreeNode[], depth = 0): React.ReactNode => {
    const dirPlClass = DIR_DEPTH_PL[Math.min(depth, DIR_DEPTH_PL.length - 1)];
    const filePlClass = FILE_DEPTH_PL[Math.min(depth, FILE_DEPTH_PL.length - 1)];

    return nodes.map((node) => {
      if (node.type === 'dir') {
        const isOpen = expandedDirs.has(node.path);
        return (
          <div key={node.path}>
            <div
              className={`group flex items-center justify-between pr-2 py-1 text-xs text-slate-300 hover:bg-slate-800/70 cursor-pointer select-none ${dirPlClass}`}
              onClick={() => toggleDir(node.path)}
            >
              <div className="flex items-center gap-1.5 min-w-0">
                {isOpen ? (
                  <ChevronDown className="w-3.5 h-3.5 text-slate-500 shrink-0" />
                ) : (
                  <ChevronRight className="w-3.5 h-3.5 text-slate-500 shrink-0" />
                )}
                {isOpen ? (
                  <FolderOpen className="w-3.5 h-3.5 text-amber-400 shrink-0" />
                ) : (
                  <Folder className="w-3.5 h-3.5 text-amber-500/80 shrink-0" />
                )}
                <span className="truncate font-medium">{node.name}</span>
              </div>
              <button
                type="button"
                title="New file inside folder"
                onClick={(e) => {
                  e.stopPropagation();
                  setNewFilePath(`${node.path}/module.ኣክ`);
                  setCreatingFile(true);
                  setCreatingProject(false);
                }}
                className="opacity-0 group-hover:opacity-100 text-slate-400 hover:text-amber-400 p-0.5"
              >
                <FilePlus2 className="w-3 h-3" />
              </button>
            </div>
            {isOpen && node.children && <div>{renderNodes(node.children, depth + 1)}</div>}
          </div>
        );
      }

      const isActive = node.path === activePath;
      const isDirty = dirtyPaths.has(node.path);
      return (
        <div
          key={node.path}
          className={`group flex items-center justify-between pr-2 py-1 text-xs cursor-pointer select-none transition-colors ${filePlClass} ${
            isActive
              ? 'bg-slate-800 text-white font-medium'
              : 'text-slate-400 hover:bg-slate-800/50 hover:text-slate-200'
          }`}
          onClick={() => onSelectFile(node.path)}
        >
          <div className="flex items-center gap-1.5 min-w-0">
            <FileCode2
              className={`w-3.5 h-3.5 shrink-0 ${
                node.name.endsWith('.ኣክ') ||
                node.name.endsWith('.ak') ||
                node.name.endsWith('.aks') ||
                node.name.endsWith('.aksum') ||
                node.name.endsWith('.አክ')
                  ? 'text-cyan-400'
                  : 'text-slate-400'
              }`}
            />
            <span className="truncate font-mono">{node.name}</span>
            {isDirty && <span className="text-amber-400 font-bold">*</span>}
          </div>
          {confirmDelete === node.path ? (
            <div className="flex items-center gap-1" onClick={(e) => e.stopPropagation()}>
              <button
                type="button"
                onClick={async () => {
                  await onDeletePath(node.path);
                  setConfirmDelete(null);
                }}
                className="px-1.5 py-0.5 text-[10px] bg-rose-600 text-white rounded whitespace-nowrap shrink-0"
              >
                Del
              </button>
              <button
                type="button"
                onClick={() => setConfirmDelete(null)}
                className="px-1.5 py-0.5 text-[10px] bg-slate-700 text-slate-300 rounded whitespace-nowrap shrink-0"
              >
                No
              </button>
            </div>
          ) : (
            <button
              type="button"
              title="Delete file"
              onClick={(e) => {
                e.stopPropagation();
                setConfirmDelete(node.path);
              }}
              className="opacity-0 group-hover:opacity-100 text-slate-500 hover:text-rose-400 p-0.5"
            >
              <Trash2 className="w-3 h-3" />
            </button>
          )}
        </div>
      );
    });
  };

  const passedCount = tests.filter((t) => testResults[t.path]?.ok === true).length;
  const failedCount = tests.filter((t) => testResults[t.path]?.ok === false).length;
  const activeTestResult =
    selectedTestOut && testResults[selectedTestOut]
      ? { path: selectedTestOut, res: testResults[selectedTestOut] }
      : null;

  return (
    <aside className="w-64 shrink-0 bg-[#111827] border-r border-slate-800 flex flex-col min-h-0">
      <div className="grid grid-cols-3 border-b border-slate-800 text-[11px] font-medium">
        <button
          type="button"
          onClick={() => setView('explorer')}
          className={`py-1.5 px-1 border-b-2 flex items-center justify-center gap-1 transition whitespace-nowrap shrink-0 ${
            view === 'explorer'
              ? 'border-amber-500 text-white bg-slate-900/50'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <Folder className="w-3.5 h-3.5 shrink-0" />
          Files
        </button>
        <button
          type="button"
          onClick={() => setView('outline')}
          className={`py-1.5 px-1 border-b-2 flex items-center justify-center gap-1 transition whitespace-nowrap shrink-0 ${
            view === 'outline'
              ? 'border-amber-500 text-white bg-slate-900/50'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <ListTree className="w-3.5 h-3.5 shrink-0" />
          Outline
        </button>
        <button
          type="button"
          onClick={() => setView('search')}
          className={`py-1.5 px-1 border-b-2 flex items-center justify-center gap-1 transition whitespace-nowrap shrink-0 ${
            view === 'search'
              ? 'border-amber-500 text-white bg-slate-900/50'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <Search className="w-3.5 h-3.5 shrink-0" />
          Find
        </button>
        <button
          type="button"
          onClick={() => {
            setView('packages');
            onRefreshPkg();
          }}
          className={`py-1.5 px-1 border-b-2 flex items-center justify-center gap-1 transition whitespace-nowrap shrink-0 ${
            view === 'packages'
              ? 'border-amber-500 text-white bg-slate-900/50'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <Package className="w-3.5 h-3.5 shrink-0" />
          Pkg
        </button>
        <button
          type="button"
          onClick={() => {
            setView('tests');
            onRefreshTests();
          }}
          className={`py-1.5 px-1 border-b-2 flex items-center justify-center gap-1 transition whitespace-nowrap shrink-0 ${
            view === 'tests'
              ? 'border-amber-500 text-white bg-slate-900/50'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <FlaskConical className="w-3.5 h-3.5 shrink-0" />
          Tests
        </button>
        <button
          type="button"
          onClick={() => {
            setView('git');
            onRefreshGit();
          }}
          className={`py-1.5 px-1 border-b-2 flex items-center justify-center gap-1 transition whitespace-nowrap shrink-0 ${
            view === 'git'
              ? 'border-amber-500 text-white bg-slate-900/50'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <GitBranch className="w-3.5 h-3.5 shrink-0" />
          Git
        </button>
      </div>

      {view === 'explorer' && (
        <div className="flex-1 flex flex-col min-h-0">
          <div className="flex items-center justify-between px-3 py-1.5 border-b border-slate-800/80 text-[11px] text-slate-400">
            <span className="font-medium">Workspace</span>
            <div className="flex items-center gap-1">
              <button
                type="button"
                title="New project from template"
                onClick={() => {
                  setCreatingProject((v) => !v);
                  setCreatingFile(false);
                  setNewProjError('');
                }}
                className="p-1 text-slate-400 hover:text-cyan-400 rounded hover:bg-slate-800"
              >
                <FolderPlus className="w-3.5 h-3.5" />
              </button>
              <button
                type="button"
                title="New workspace file"
                onClick={() => {
                  setCreatingFile((v) => !v);
                  setCreatingProject(false);
                }}
                className="p-1 text-slate-400 hover:text-amber-400 rounded hover:bg-slate-800"
              >
                <FilePlus2 className="w-3.5 h-3.5" />
              </button>
              <button
                type="button"
                title="Refresh files"
                onClick={onRefreshTree}
                className="p-1 text-slate-400 hover:text-white rounded hover:bg-slate-800"
              >
                <RefreshCw className="w-3.5 h-3.5" />
              </button>
            </div>
          </div>

          {creatingProject && (
            <form
              onSubmit={handleCreateProjectSubmit}
              className="p-2 border-b border-slate-800 bg-slate-900/80 flex flex-col gap-1.5"
            >
              <div className="text-[11px] font-medium text-cyan-300">New Project Template</div>
              <input
                type="text"
                value={newProjName}
                onChange={(e) => setNewProjName(e.target.value)}
                placeholder="project_name"
                className="w-full px-2 py-1 text-xs font-mono bg-[#0B0F19] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
              />
              <select
                aria-label="Project Template"
                value={newProjTemplate}
                onChange={(e) => setNewProjTemplate(e.target.value as ProjectTemplate)}
                className="w-full px-2 py-1 text-xs font-mono bg-[#0B0F19] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
              >
                {PROJECT_TEMPLATES.map((t) => (
                  <option key={t.id} value={t.id}>
                    {t.label}
                  </option>
                ))}
              </select>
              {newProjError && <div className="text-[11px] text-rose-400">{newProjError}</div>}
              <div className="flex justify-end gap-1.5">
                <button
                  type="button"
                  onClick={() => setCreatingProject(false)}
                  className="px-2 py-0.5 text-[11px] bg-slate-800 text-slate-300 rounded hover:bg-slate-700 whitespace-nowrap shrink-0"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  className="px-2 py-0.5 text-[11px] bg-cyan-700 text-white rounded hover:bg-cyan-600 font-medium whitespace-nowrap shrink-0"
                >
                  Create Project
                </button>
              </div>
            </form>
          )}

          {creatingFile && (
            <form
              onSubmit={handleCreateSubmit}
              className="p-2 border-b border-slate-800 bg-slate-900/80 flex flex-col gap-1.5"
            >
              <input
                type="text"
                value={newFilePath}
                onChange={(e) => setNewFilePath(e.target.value)}
                placeholder="project/src/file.ኣክ"
                className="w-full px-2 py-1 text-xs font-mono bg-[#0B0F19] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
              />
              <div className="flex justify-end gap-1.5">
                <button
                  type="button"
                  onClick={() => setCreatingFile(false)}
                  className="px-2 py-0.5 text-[11px] bg-slate-800 text-slate-300 rounded hover:bg-slate-700 whitespace-nowrap shrink-0"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  className="px-2 py-0.5 text-[11px] bg-amber-600 text-white rounded hover:bg-amber-500 font-medium whitespace-nowrap shrink-0"
                >
                  Create
                </button>
              </div>
            </form>
          )}

          <div className="flex-1 overflow-auto py-1">{renderNodes(tree)}</div>
        </div>
      )}

      {view === 'outline' && (
        <div className="flex-1 overflow-auto p-2">
          <div className="text-[11px] text-slate-400 px-1 pb-2 flex items-center justify-between">
            <span>Symbols</span>
            <span className="font-mono tabular-nums text-slate-500">{symbols.length}</span>
          </div>
          {symbols.length === 0 ? (
            <div className="text-xs text-slate-500 px-1 py-2">
              No symbols parsed in active file.
            </div>
          ) : (
            <div className="space-y-0.5">
              {symbols.map((sym, idx) => {
                const pos = sym.selectionRange?.start ?? sym.range?.start ?? sym.location?.range?.start;
                return (
                  <button
                    key={`${sym.name}-${idx}`}
                    type="button"
                    onClick={() => pos && onJumpToLine(pos.line, pos.character)}
                    className="w-full text-left px-2 py-1 rounded hover:bg-slate-800/70 flex items-center justify-between gap-2 text-xs"
                  >
                    <span className="font-mono text-slate-200 truncate">{sym.name}</span>
                    <span className="text-[10px] font-mono tabular-nums text-cyan-400 shrink-0">
                      {symbolKindLabel(sym.kind)} {pos ? `:${pos.line + 1}` : ''}
                    </span>
                  </button>
                );
              })}
            </div>
          )}
        </div>
      )}

      {view === 'search' && (
        <div className="flex-1 flex flex-col min-h-0 p-2 gap-2">
          <form onSubmit={(e) => void handleSearchSubmit(e)} className="flex gap-1">
            <input
              type="text"
              value={searchQuery}
              onChange={(e) => setSearchQuery(e.target.value)}
              placeholder="Search across workspace..."
              className="flex-1 min-w-0 px-2 py-1 text-xs font-mono bg-[#0B0F19] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
            />
            <button
              type="submit"
              disabled={searching}
              className="px-2 py-1 text-xs bg-amber-600 hover:bg-amber-500 text-white rounded whitespace-nowrap shrink-0"
            >
              Find
            </button>
          </form>
          <div className="flex-1 overflow-auto space-y-1">
            {searching ? (
              <div className="text-xs text-slate-400 px-1">Searching...</div>
            ) : searchResults.length === 0 ? (
              <div className="text-xs text-slate-500 px-1">
                {searchQuery ? 'No matches found.' : 'Enter text or symbol name to search workspace.'}
              </div>
            ) : (
              searchResults.map((m, idx) => (
                <button
                  key={`${m.path}-${m.line}-${idx}`}
                  type="button"
                  onClick={() => onSelectFile(m.path, { line: m.line, character: m.column })}
                  className="w-full text-left px-2 py-1.5 rounded bg-[#0B0F19] border border-slate-800 hover:border-slate-700 text-xs block"
                >
                  <div className="font-mono text-[11px] text-cyan-300 truncate tabular-nums">
                    {m.path}:{m.line + 1}:{m.column + 1}
                  </div>
                  <div className="font-mono text-[11px] text-slate-300 truncate mt-0.5">
                    {m.preview}
                  </div>
                </button>
              ))
            )}
          </div>
        </div>
      )}

      {view === 'packages' && (
        <div className="flex-1 overflow-auto p-3 space-y-3 text-xs">
          <div className="space-y-1.5">
            <div className="min-w-0">
              <div className="text-[11px] text-slate-400 mb-0.5">Project Root</div>
              <div className="font-mono text-amber-300 truncate">{pkgInfo?.projectDir || '.'}</div>
            </div>
            <div className="flex items-center gap-1.5">
              <button
                type="button"
                onClick={async () => {
                  const msg = await onPkgAction({ action: 'install' });
                  setPkgStatus(msg);
                  onRefreshPkg();
                }}
                className="flex-1 px-2.5 py-1 rounded bg-slate-800 hover:bg-slate-700 border border-slate-700 text-slate-200 whitespace-nowrap shrink-0"
              >
                Install
              </button>
              <button
                type="button"
                onClick={async () => {
                  const msg = await onPkgAction({ action: 'audit' });
                  setPkgStatus(msg);
                }}
                className="flex-1 px-2.5 py-1 rounded bg-slate-800 hover:bg-slate-700 border border-slate-700 text-cyan-300 whitespace-nowrap shrink-0"
              >
                Audit
              </button>
            </div>
          </div>

          <form
            onSubmit={async (e) => {
              e.preventDefault();
              if (!pkgName.trim()) return;
              const msg = await onPkgAction({
                action: 'add',
                name: pkgName.trim(),
                version: pkgVersion.trim() || '0.1.0',
                localPath: pkgPath.trim() || undefined,
              });
              setPkgStatus(msg);
              setPkgName('');
              onRefreshPkg();
            }}
            className="space-y-1.5 border border-slate-800 bg-[#0B0F19] rounded p-2"
          >
            <div className="text-[11px] text-slate-400 font-medium">Manage Dependency</div>
            <div className="grid grid-cols-2 gap-1.5">
              <input
                type="text"
                value={pkgName}
                onChange={(e) => setPkgName(e.target.value)}
                placeholder="name"
                className="px-2 py-1 text-[11px] font-mono bg-[#111827] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
              />
              <input
                type="text"
                value={pkgVersion}
                onChange={(e) => setPkgVersion(e.target.value)}
                placeholder="0.1.0"
                className="px-2 py-1 text-[11px] font-mono bg-[#111827] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
              />
            </div>
            <input
              type="text"
              value={pkgPath}
              onChange={(e) => setPkgPath(e.target.value)}
              placeholder="Optional workspace path"
              className="w-full px-2 py-1 text-[11px] font-mono bg-[#111827] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
            />
            <div className="flex items-center gap-1.5">
              <button
                type="submit"
                className="flex-1 py-1 px-2 text-[11px] font-medium rounded bg-amber-600 hover:bg-amber-500 text-white whitespace-nowrap shrink-0"
              >
                Add
              </button>
              <button
                type="button"
                onClick={async () => {
                  if (!pkgName.trim()) return;
                  const msg = await onPkgAction({
                    action: 'remove',
                    name: pkgName.trim(),
                  });
                  setPkgStatus(msg);
                  setPkgName('');
                  onRefreshPkg();
                }}
                className="py-1 px-2.5 text-[11px] font-medium rounded bg-slate-800 hover:bg-rose-900/60 border border-slate-700 text-rose-300 whitespace-nowrap shrink-0"
              >
                Remove
              </button>
            </div>
            {pkgStatus && (
              <div className="text-[11px] font-mono text-slate-300 whitespace-pre-wrap pt-1 border-t border-slate-800/80">
                {pkgStatus}
              </div>
            )}
          </form>

          {(() => {
            const deps: string[] = [];
            let inDeps = false;
            for (const rawLine of (pkgInfo?.manifest || '').split('\n')) {
              const line = rawLine.trim();
              if (line.startsWith('[')) {
                inDeps = line === '[dependencies]';
                continue;
              }
              if (inDeps && line && !line.startsWith('#')) {
                const eqIdx = line.indexOf('=');
                if (eqIdx > 0) {
                  const depName = line.slice(0, eqIdx).trim();
                  if (/^[a-zA-Z0-9_-]{1,64}$/.test(depName)) {
                    deps.push(depName);
                  }
                }
              }
            }
            if (deps.length === 0) return null;
            return (
              <div>
                <div className="text-[11px] text-slate-400 mb-1">Declared Dependencies</div>
                <div className="border border-slate-800 bg-[#0B0F19] rounded divide-y divide-slate-800">
                  {deps.map((dep) => (
                    <div key={dep} className="flex items-center justify-between px-2 py-1.5 gap-2">
                      <span className="font-mono text-[11px] text-slate-200 truncate">{dep}</span>
                      <button
                        type="button"
                        onClick={async () => {
                          const msg = await onPkgAction({ action: 'remove', name: dep });
                          setPkgStatus(msg);
                          onRefreshPkg();
                        }}
                        className="px-2 py-0.5 text-[10px] rounded bg-slate-800 hover:bg-rose-900/60 border border-slate-700 text-rose-300 whitespace-nowrap shrink-0"
                      >
                        Remove
                      </button>
                    </div>
                  ))}
                </div>
              </div>
            );
          })()}

          <div>
            <div className="text-[11px] text-slate-400 mb-1">aksum.toml</div>
            <pre className="font-mono text-[11px] text-slate-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
              {pkgInfo?.manifest || '(No manifest in active folder)'}
            </pre>
          </div>
          {pkgInfo?.packagesText && (
            <div>
              <div className="text-[11px] text-slate-400 mb-1">Dependencies</div>
              <pre className="font-mono text-[11px] text-slate-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
                {pkgInfo.packagesText}
              </pre>
            </div>
          )}
          {pkgInfo?.graphText && (
            <div>
              <div className="text-[11px] text-slate-400 mb-1">Dependency Graph</div>
              <pre className="font-mono text-[11px] text-cyan-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
                {pkgInfo.graphText}
              </pre>
            </div>
          )}
        </div>
      )}

      {view === 'tests' && (
        <div className="flex-1 flex flex-col min-h-0 p-2.5 gap-2 text-xs">
          <div className="flex items-center justify-between gap-1.5 border-b border-slate-800 pb-2">
            <button
              type="button"
              onClick={() => void onRunAllTests()}
              disabled={runningTestPath !== null || tests.length === 0}
              className="flex items-center gap-1 px-2.5 py-1 rounded bg-emerald-700 hover:bg-emerald-600 disabled:opacity-40 text-white text-[11px] font-medium whitespace-nowrap shrink-0"
            >
              <Play className="w-3 h-3 fill-current" />
              {runningTestPath === '__all__' ? 'Running...' : 'Run All'}
            </button>
            <div className="text-[11px] font-mono tabular-nums text-slate-400 truncate">
              {passedCount} pass · {failedCount} fail
            </div>
            <button
              type="button"
              title="Refresh tests"
              onClick={onRefreshTests}
              className="p-1 text-slate-400 hover:text-white rounded hover:bg-slate-800 shrink-0"
            >
              <RefreshCw className="w-3.5 h-3.5" />
            </button>
          </div>

          <div className="flex-1 overflow-auto space-y-1">
            {tests.length === 0 ? (
              <div className="text-slate-500 px-1 py-2">
                No test files (*_test.ኣክ or tests/*.ኣክ) found in workspace.
              </div>
            ) : (
              tests.map((t) => {
                const res = testResults[t.path];
                const isRunning = runningTestPath === t.path || runningTestPath === '__all__';
                return (
                  <div
                    key={t.path}
                    className="border border-slate-800 bg-[#0B0F19] rounded-sm p-2 space-y-1"
                  >
                    <div className="flex items-center justify-between gap-1.5">
                      <button
                        type="button"
                        onClick={() => {
                          onSelectFile(t.path);
                          setSelectedTestOut(t.path);
                        }}
                        className="text-left min-w-0 flex-1 flex items-center gap-1.5 hover:text-amber-300"
                      >
                        {res?.ok === true ? (
                          <CheckCircle2 className="w-3.5 h-3.5 text-emerald-400 shrink-0" />
                        ) : res?.ok === false ? (
                          <XCircle className="w-3.5 h-3.5 text-rose-400 shrink-0" />
                        ) : (
                          <FlaskConical className="w-3.5 h-3.5 text-slate-500 shrink-0" />
                        )}
                        <span className="font-mono text-[11px] text-slate-200 truncate">
                          {t.name}
                        </span>
                      </button>
                      <button
                        type="button"
                        onClick={async () => {
                          setSelectedTestOut(t.path);
                          await onRunSingleTest(t.path);
                        }}
                        disabled={runningTestPath !== null}
                        className="px-2 py-0.5 text-[10px] font-medium rounded-sm bg-slate-800 hover:bg-slate-700 disabled:opacity-40 text-cyan-300 border border-slate-700 whitespace-nowrap shrink-0"
                      >
                        {isRunning ? 'Run...' : 'Run'}
                      </button>
                    </div>
                    <div className="flex items-center justify-between text-[10px] font-mono tabular-nums text-slate-500">
                      <span className="truncate">{t.projectDir}</span>
                      {res && (
                        <span className={res.ok ? 'text-emerald-400' : 'text-rose-400'}>
                          {res.ok ? 'PASS' : 'FAIL'}
                          {typeof res.durationMs === 'number' ? ` · ${res.durationMs}ms` : ''}
                        </span>
                      )}
                    </div>
                  </div>
                );
              })
            )}
          </div>

          {activeTestResult && (
            <div className="max-h-36 overflow-auto border border-slate-800 bg-[#0B0F19] rounded-sm p-2">
              <div className="text-[10px] font-mono text-slate-400 mb-1 truncate">
                Output · {activeTestResult.path}
              </div>
              {activeTestResult.res.stdout && (
                <pre className="text-[11px] font-mono text-emerald-300 whitespace-pre-wrap">
                  {activeTestResult.res.stdout}
                </pre>
              )}
              {activeTestResult.res.stderr && (
                <pre className="text-[11px] font-mono text-rose-300 whitespace-pre-wrap">
                  {activeTestResult.res.stderr}
                </pre>
              )}
            </div>
          )}
        </div>
      )}

      {view === 'git' && (
        <div className="flex-1 flex flex-col min-h-0 p-2.5 gap-2 text-xs">
          {!gitStatus?.initialized ? (
            <div className="border border-slate-800 bg-[#0B0F19] rounded-sm p-3 space-y-2">
              <div className="text-slate-200 font-medium">Git Not Initialized</div>
              <p className="text-[11px] text-slate-400 leading-relaxed">
                Initialize a Git repository in this workspace to track source changes and inspect unified diffs.
              </p>
              <button
                type="button"
                onClick={() => void onGitInit()}
                disabled={gitBusy}
                className="w-full py-1.5 px-3 rounded-sm bg-amber-600 hover:bg-amber-500 disabled:opacity-50 text-white text-xs font-medium whitespace-nowrap"
              >
                {gitBusy ? 'Initializing...' : 'Initialize Git Repo'}
              </button>
            </div>
          ) : (
            <>
              <div className="flex items-center justify-between gap-2 border-b border-slate-800 pb-2">
                <div className="flex items-center gap-1.5 min-w-0">
                  <GitBranch className="w-3.5 h-3.5 text-amber-400 shrink-0" />
                  <span className="font-mono text-slate-200 truncate">{gitStatus.branch || 'main'}</span>
                </div>
                <span className="text-[11px] font-mono tabular-nums text-slate-500 shrink-0">
                  {gitStatus.files.length} changed
                </span>
                <button
                  type="button"
                  title="Refresh Git status"
                  onClick={onRefreshGit}
                  className="p-1 text-slate-400 hover:text-white rounded hover:bg-slate-800 shrink-0"
                >
                  <RefreshCw className="w-3.5 h-3.5" />
                </button>
              </div>

              <div className="flex-1 overflow-auto space-y-1">
                {gitStatus.files.length === 0 ? (
                  <div className="text-slate-400 px-1 py-2">Working tree clean.</div>
                ) : (
                  gitStatus.files.map((f) => {
                    const selected = gitSelectedFile === f.path;
                    return (
                      <div
                        key={f.path}
                        className={`flex items-center justify-between gap-2 px-2 py-1 rounded-sm border text-[11px] cursor-pointer ${
                          selected
                            ? 'bg-slate-800 border-amber-500/60 text-white'
                            : 'bg-[#0B0F19] border-slate-800 text-slate-300 hover:border-slate-700'
                        }`}
                        onClick={() => void onGitSelectFile(f.path)}
                      >
                        <span className="font-mono truncate">{f.path}</span>
                        <span
                          className={`font-mono shrink-0 ${
                            f.status === '??'
                              ? 'text-emerald-400'
                              : f.status.includes('D')
                                ? 'text-rose-400'
                                : 'text-amber-300'
                          }`}
                        >
                          {f.status}
                        </span>
                      </div>
                    );
                  })
                )}
              </div>

              {gitDiffText && (
                <div className="max-h-48 overflow-auto border border-slate-800 bg-[#0B0F19] rounded-sm p-2">
                  <div className="flex items-center justify-between text-[10px] font-mono text-slate-400 mb-1">
                    <span className="truncate">{gitSelectedFile || 'Diff'}</span>
                    {gitSelectedFile && (
                      <button
                        type="button"
                        onClick={() => onSelectFile(gitSelectedFile)}
                        className="text-cyan-400 hover:text-cyan-300 whitespace-nowrap shrink-0 ml-2"
                      >
                        Open
                      </button>
                    )}
                  </div>
                  <pre className="text-[10px] font-mono text-slate-200 whitespace-pre">
                    {gitDiffText}
                  </pre>
                </div>
              )}
            </>
          )}
        </div>
      )}
    </aside>
  );
}
