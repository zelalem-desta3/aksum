export interface TreeNode {
  name: string;
  path: string;
  type: 'file' | 'dir';
  children?: TreeNode[];
}

export interface OpenTab {
  path: string;
  content: string;
  savedContent: string;
  loading?: boolean;
}

export interface LspPosition {
  line: number;
  character: number;
}

export interface LspRange {
  start: LspPosition;
  end: LspPosition;
}

export interface LspDiagnostic {
  range: LspRange;
  severity?: number;
  message: string;
  source?: string;
}

export interface LspLocation {
  uri: string;
  range: LspRange;
}

export interface LspSymbol {
  name: string;
  kind?: number;
  range?: LspRange;
  selectionRange?: LspRange;
  location?: LspLocation;
  containerName?: string;
}

export interface LspCompletionItem {
  label: string;
  kind?: number;
  detail?: string;
  documentation?: string | { value?: string };
}

export interface PkgInfo {
  projectDir: string;
  manifest: string;
  lockfile: string;
  packagesText: string;
  graphText: string;
}

export interface SearchMatch {
  path: string;
  line: number;
  column: number;
  preview: string;
}

export interface DapStackFrame {
  id: number;
  name: string;
  line: number;
  column: number;
  instructionPointerReference?: string;
  source?: { name?: string; path?: string };
}

export interface DapVariable {
  name: string;
  value: string;
  type?: string;
  variablesReference: number;
}

export interface DapSessionState {
  status: 'stopped' | 'terminated' | 'running';
  reason?: string;
  exitCode?: number;
  frames: DapStackFrame[];
  locals: DapVariable[];
  registers: DapVariable[];
  output: string;
  breakpoints: Array<{ id: number; verified: boolean; line: number }>;
}

export interface TerminalEntry {
  id: number;
  command: string;
  ok: boolean;
  stdout: string;
  stderr: string;
  durationMs?: number;
}

export type IdeTarget = 'x86_64-linux-gnu' | 'aarch64-linux-gnu' | 'wasm32-wasi' | 'wasm32';
export type ProjectTemplate = 'cli' | 'lib' | 'net' | 'gui' | 'sys' | 'shared';
export type EditorFontSize = 'xs' | 'sm' | 'md' | 'lg';

export interface WorkspaceTestItem {
  path: string;
  name: string;
  projectDir: string;
}

export interface TestRunResult {
  ok: boolean;
  exitCode?: number;
  stdout: string;
  stderr: string;
  durationMs?: number;
}

export interface GitFileEntry {
  path: string;
  status: string;
  staged: boolean;
}

export interface GitStatusResponse {
  initialized: boolean;
  branch: string;
  files: GitFileEntry[];
}

export interface IdeSettings {
  backend: 'native' | 'llvm';
  target: IdeTarget;
  optLevel: '-O0' | '-O1' | '-O2' | '-O3';
  showGeezBar: boolean;
  fontSize: EditorFontSize;
}

export interface RunBuildResponse {
  ok: boolean;
  exitCode?: number;
  stdout?: string;
  stderr?: string;
  durationMs?: number;
  llvmText?: string;
  elfHeader?: string;
  artifactInfo?: string;
  formatted?: string;
  error?: string;
}

