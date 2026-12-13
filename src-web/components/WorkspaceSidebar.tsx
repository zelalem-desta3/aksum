import React, { useState } from 'react';
import {
  ChevronDown,
  ChevronRight,
  FileCode2,
  FilePlus2,
  Folder,
  FolderOpen,
  Package,
  RefreshCw,
  Trash2,
  ListTree,
} from 'lucide-react';
import { LspSymbol, PkgInfo, TreeNode } from '../types/ide';

type SidebarView = 'explorer' | 'outline' | 'packages';

interface WorkspaceSidebarProps {
  tree: TreeNode[];
  activePath: string;
  dirtyPaths: Set<string>;
  symbols: LspSymbol[];
  pkgInfo: PkgInfo | null;
  onSelectFile: (path: string) => void;
  onCreateFile: (relPath: string) => Promise<void>;
  onDeletePath: (relPath: string) => Promise<void>;
  onRefreshTree: () => void;
  onJumpToLine: (line0: number, col0?: number) => void;
  onRefreshPkg: () => void;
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
  onSelectFile,
  onCreateFile,
  onDeletePath,
  onRefreshTree,
  onJumpToLine,
  onRefreshPkg,
}: WorkspaceSidebarProps) {
  const [view, setView] = useState<SidebarView>('explorer');
  const [expandedDirs, setExpandedDirs] = useState<Set<string>>(
    () => new Set(['geez_project', 'geez_project/src', 'geez_project/tests', 'examples']),
  );
  const [creatingFile, setCreatingFile] = useState(false);
  const [newFilePath, setNewFilePath] = useState('geez_project/src/helper.ak');
  const [confirmDelete, setConfirmDelete] = useState<string | null>(null);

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

  const renderNodes = (nodes: TreeNode[], depth = 0): React.ReactNode => {
    return nodes.map((node) => {
      if (node.type === 'dir') {
        const isOpen = expandedDirs.has(node.path);
        return (
          <div key={node.path}>
            <div
              className="group flex items-center justify-between px-2 py-1 text-xs text-slate-300 hover:bg-slate-800/70 cursor-pointer select-none"
              style={{ paddingLeft: `${depth * 12 + 8}px` }}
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
                  setNewFilePath(`${node.path}/module.ak`);
                  setCreatingFile(true);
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
          className={`group flex items-center justify-between px-2 py-1 text-xs cursor-pointer select-none border-l-2 ${
            isActive
              ? 'bg-slate-800/90 text-white border-amber-500'
              : 'text-slate-400 hover:bg-slate-800/50 hover:text-slate-200 border-transparent'
          }`}
          style={{ paddingLeft: `${depth * 12 + 22}px` }}
          onClick={() => onSelectFile(node.path)}
        >
          <div className="flex items-center gap-1.5 min-w-0">
            <FileCode2
              className={`w-3.5 h-3.5 shrink-0 ${
                node.name.endsWith('.ak') ? 'text-cyan-400' : 'text-slate-400'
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
                className="px-1 py-0.5 text-[10px] bg-rose-600 text-white rounded"
              >
                Del
              </button>
              <button
                type="button"
                onClick={() => setConfirmDelete(null)}
                className="px-1 py-0.5 text-[10px] bg-slate-700 text-slate-300 rounded"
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

  return (
    <aside className="w-64 shrink-0 bg-[#111827] border-r border-slate-800 flex flex-col min-h-0">
      <div className="flex border-b border-slate-800 text-[11px] font-medium">
        <button
          type="button"
          onClick={() => setView('explorer')}
          className={`flex-1 py-2 px-2 border-b-2 flex items-center justify-center gap-1 transition ${
            view === 'explorer'
              ? 'border-amber-500 text-white bg-slate-900/40'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <Folder className="w-3.5 h-3.5" />
          Files
        </button>
        <button
          type="button"
          onClick={() => setView('outline')}
          className={`flex-1 py-2 px-2 border-b-2 flex items-center justify-center gap-1 transition ${
            view === 'outline'
              ? 'border-amber-500 text-white bg-slate-900/40'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <ListTree className="w-3.5 h-3.5" />
          Outline
        </button>
        <button
          type="button"
          onClick={() => {
            setView('packages');
            onRefreshPkg();
          }}
          className={`flex-1 py-2 px-2 border-b-2 flex items-center justify-center gap-1 transition ${
            view === 'packages'
              ? 'border-amber-500 text-white bg-slate-900/40'
              : 'border-transparent text-slate-400 hover:text-slate-200'
          }`}
        >
          <Package className="w-3.5 h-3.5" />
          Pkg
        </button>
      </div>

      {view === 'explorer' && (
        <div className="flex-1 flex flex-col min-h-0">
          <div className="flex items-center justify-between px-3 py-1.5 border-b border-slate-800/80 text-[11px] uppercase tracking-wider text-slate-400">
            <span>Workspace</span>
            <div className="flex items-center gap-1">
              <button
                type="button"
                title="New workspace file"
                onClick={() => setCreatingFile((v) => !v)}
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

          {creatingFile && (
            <form
              onSubmit={handleCreateSubmit}
              className="p-2 border-b border-slate-800 bg-slate-900/80 flex flex-col gap-1.5"
            >
              <input
                type="text"
                value={newFilePath}
                onChange={(e) => setNewFilePath(e.target.value)}
                placeholder="project/src/file.ak"
                className="w-full px-2 py-1 text-xs font-mono bg-[#0B0F19] border border-slate-700 rounded text-slate-100 focus:outline-none focus:border-amber-500"
              />
              <div className="flex justify-end gap-1.5">
                <button
                  type="button"
                  onClick={() => setCreatingFile(false)}
                  className="px-2 py-0.5 text-[11px] bg-slate-800 text-slate-300 rounded hover:bg-slate-700"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  className="px-2 py-0.5 text-[11px] bg-amber-600 text-white rounded hover:bg-amber-500 font-medium"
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
          <div className="text-[11px] uppercase tracking-wider text-slate-400 px-1 pb-2">
            Symbols ({symbols.length})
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
                    <span className="text-[10px] font-mono text-cyan-400 shrink-0">
                      {symbolKindLabel(sym.kind)} {pos ? `:${pos.line + 1}` : ''}
                    </span>
                  </button>
                );
              })}
            </div>
          )}
        </div>
      )}

      {view === 'packages' && (
        <div className="flex-1 overflow-auto p-3 space-y-3 text-xs">
          <div>
            <div className="text-[11px] uppercase tracking-wider text-slate-400 mb-1">
              Project Root
            </div>
            <div className="font-mono text-amber-300 bg-[#0B0F19] border border-slate-800 rounded px-2 py-1">
              {pkgInfo?.projectDir || '.'}
            </div>
          </div>
          <div>
            <div className="text-[11px] uppercase tracking-wider text-slate-400 mb-1">
              aksum.toml
            </div>
            <pre className="font-mono text-[11px] text-slate-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
              {pkgInfo?.manifest || '(No manifest in active folder)'}
            </pre>
          </div>
          {pkgInfo?.packagesText && (
            <div>
              <div className="text-[11px] uppercase tracking-wider text-slate-400 mb-1">
                Dependencies
              </div>
              <pre className="font-mono text-[11px] text-slate-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
                {pkgInfo.packagesText}
              </pre>
            </div>
          )}
          {pkgInfo?.graphText && (
            <div>
              <div className="text-[11px] uppercase tracking-wider text-slate-400 mb-1">
                Dependency Graph
              </div>
              <pre className="font-mono text-[11px] text-cyan-300 bg-[#0B0F19] border border-slate-800 rounded p-2 whitespace-pre-wrap">
                {pkgInfo.graphText}
              </pre>
            </div>
          )}
        </div>
      )}
    </aside>
  );
}
