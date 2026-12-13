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

export interface RunBuildResponse {
  ok: boolean;
  exitCode?: number;
  stdout?: string;
  stderr?: string;
  durationMs?: number;
  llvmText?: string;
  elfHeader?: string;
  formatted?: string;
  error?: string;
}
