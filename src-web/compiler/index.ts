import { generateAssembly } from './codegen';
import { executeProgram } from './interpreter';
import { formatIR, generateIR, optimizeIR } from './ir';
import { tokenize } from './lexer';
import { parse } from './parser';
import { analyzeSemantics } from './semantic';
import { CompileResult, OptimizationFlags, TargetArch } from './types';

export function compileAndRun(
  source: string,
  arch: TargetArch,
  optFlags: OptimizationFlags,
): CompileResult {
  const start = performance.now();

  const { tokens, diagnostics: lexDiags } = tokenize(source);
  const { ast, diagnostics: parseDiags } = parse(tokens);
  const { symbols, diagnostics: semDiags } = analyzeSemantics(ast);

  const diagnostics = [...lexDiags, ...parseDiags, ...semDiags];
  const hasError = diagnostics.some((d) => d.severity === 'error');

  if (hasError) {
    return {
      tokens,
      ast,
      symbols,
      ir: null,
      irText: '',
      optimizedIr: null,
      optimizedIrText: '',
      assembly: '',
      diagnostics,
      stdout: [],
      exitCode: null,
      success: false,
      durationMs: Math.round((performance.now() - start) * 100) / 100,
    };
  }

  const ir = generateIR(ast);
  const irText = formatIR(ir);
  const optimizedIr = optimizeIR(ir, optFlags);
  const optimizedIrText = formatIR(optimizedIr);
  const assembly = generateAssembly(optimizedIr, arch);
  const runtime = executeProgram(ast);

  const allDiagnostics = [...diagnostics, ...runtime.diagnostics];
  const finalSuccess = !allDiagnostics.some((d) => d.severity === 'error');

  return {
    tokens,
    ast,
    symbols,
    ir,
    irText,
    optimizedIr,
    optimizedIrText,
    assembly,
    diagnostics: allDiagnostics,
    stdout: runtime.stdout,
    exitCode: runtime.exitCode,
    success: finalSuccess,
    durationMs: Math.round((performance.now() - start) * 100) / 100,
  };
}
