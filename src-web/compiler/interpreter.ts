import { ASTNode, Diagnostic, EnumDeclNode, FunctionNode } from './types';

type RuntimeVal =
  | number
  | string
  | boolean
  | RuntimeVal[]
  | { __struct: string; fields: Record<string, RuntimeVal> };

class ReturnSignal {
  constructor(public value: RuntimeVal) {}
}
class BreakSignal {}
class ContinueSignal {}

function formatGeezNumber(n: number): string {
  const num = Math.trunc(n);
  if (num <= 0) return String(num);
  const units = ['', '፩', '፪', '፫', '፬', '፭', '፮', '፯', '፰', '፱'];
  const tens = ['', '፲', '፳', '፴', '፵', '፶', '፷', '፸', '፹', '፺'];

  const twoDigit = (v: number) => tens[Math.floor(v / 10)] + units[v % 10];
  if (num < 100) return twoDigit(num);
  if (num < 10000) {
    const h = Math.floor(num / 100);
    const rem = num % 100;
    return `${h === 1 ? '' : twoDigit(h)}፻${rem > 0 ? twoDigit(rem) : ''}`;
  }
  return String(num);
}

function formatRuntimeValue(val: RuntimeVal): string {
  if (Array.isArray(val)) {
    return `[${val.map(formatRuntimeValue).join(', ')}]`;
  }
  if (val && typeof val === 'object' && '__struct' in val) {
    const entries = Object.entries(val.fields)
      .map(([k, v]) => `${k}: ${formatRuntimeValue(v)}`)
      .join(', ');
    return `${val.__struct} { ${entries} }`;
  }
  return String(val);
}

export function executeProgram(
  program: Extract<ASTNode, { kind: 'Program' }>,
): {
  stdout: string[];
  exitCode: number | null;
  diagnostics: Diagnostic[];
} {
  const stdout: string[] = [];
  const diagnostics: Diagnostic[] = [];
  const functions = new Map<string, FunctionNode>();
  const enums = new Map<string, EnumDeclNode>();

  for (const fn of program.functions) functions.set(fn.name, fn);
  for (const en of program.enums) enums.set(en.name, en);

  let steps = 0;
  const MAX_STEPS = 20000;

  const tick = (line: number, column: number) => {
    steps++;
    if (steps > MAX_STEPS) {
      throw new Error(
        `[${line}:${column}] የአሂድ ገደብ አልፏል (Execution step limit exceeded — possible infinite loop)`,
      );
    }
  };

  const evalExpr = (
    node: ASTNode,
    env: Map<string, RuntimeVal>[],
  ): RuntimeVal => {
    const lookupVar = (name: string): RuntimeVal | undefined => {
      for (let i = env.length - 1; i >= 0; i--) {
        if (env[i].has(name)) return env[i].get(name);
      }
      return undefined;
    };

    switch (node.kind) {
      case 'Integer':
      case 'Float':
        return node.value;
      case 'String':
      case 'Char':
        return node.value;
      case 'Bool':
        return node.value;
      case 'ArrayLiteral':
        return node.elements.map((e) => evalExpr(e, env));
      case 'IndexExpr': {
        const obj = evalExpr(node.object, env);
        const idx = Number(evalExpr(node.index, env));
        if (Array.isArray(obj)) {
          if (idx < 0 || idx >= obj.length) {
            throw new Error(
              `[${node.line}:${node.column}] የድርድር ወሰን ስህተት: index ${idx} out of bounds (length ${obj.length})`,
            );
          }
          return obj[idx];
        }
        if (typeof obj === 'string') {
          if (idx < 0 || idx >= obj.length) {
            throw new Error(
              `[${node.line}:${node.column}] የጽሑፍ ወሰን ስህተት: index ${idx} out of bounds`,
            );
          }
          return obj[idx];
        }
        return 0;
      }
      case 'StructLiteral': {
        const fields: Record<string, RuntimeVal> = {};
        for (const f of node.fields) {
          fields[f.name] = evalExpr(f.value, env);
        }
        return { __struct: node.structName, fields };
      }
      case 'MemberExpr': {
        if (node.object.kind === 'Identifier') {
          const en = enums.get(node.object.name);
          if (en) {
            const idx = en.variants.indexOf(node.property);
            return idx >= 0 ? idx : 0;
          }
        }
        const obj = evalExpr(node.object, env);
        if (obj && typeof obj === 'object' && '__struct' in obj) {
          return obj.fields[node.property] ?? 0;
        }
        return 0;
      }
      case 'Identifier': {
        const v = lookupVar(node.name);
        if (v === undefined) {
          throw new Error(
            `[${node.line}:${node.column}] ያልታወቀ ተለዋዋጭ '${node.name}'`,
          );
        }
        return v;
      }
      case 'UnaryOp': {
        const val = evalExpr(node.operand, env);
        if (node.op === '-') return -Number(val);
        if (node.op === '~') return ~Number(val);
        return !val;
      }
      case 'BinaryOp': {
        if (node.op === '&&') {
          return Boolean(evalExpr(node.left, env)) && Boolean(evalExpr(node.right, env));
        }
        if (node.op === '||') {
          return Boolean(evalExpr(node.left, env)) || Boolean(evalExpr(node.right, env));
        }
        const l = evalExpr(node.left, env);
        const r = evalExpr(node.right, env);
        switch (node.op) {
          case '+':
            return typeof l === 'string' || typeof r === 'string'
              ? `${l}${r}`
              : Number(l) + Number(r);
          case '-':
            return Number(l) - Number(r);
          case '*':
            return Number(l) * Number(r);
          case '/':
            if (Number(r) === 0) {
              throw new Error(
                `[${node.line}:${node.column}] ስህተት: በዜሮ መካፈል አይቻልም (Division by zero)`,
              );
            }
            return Number.isInteger(l) && Number.isInteger(r)
              ? Math.trunc(Number(l) / Number(r))
              : Number(l) / Number(r);
          case '%':
            return Number(l) % Number(r);
          case '&':
            return Number(l) & Number(r);
          case '|':
            return Number(l) | Number(r);
          case '^':
            return Number(l) ^ Number(r);
          case '<<':
            return Number(l) << Number(r);
          case '>>':
            return Number(l) >> Number(r);
          case '==':
            return l === r;
          case '!=':
            return l !== r;
          case '<':
            return Number(l) < Number(r);
          case '<=':
            return Number(l) <= Number(r);
          case '>':
            return Number(l) > Number(r);
          case '>=':
            return Number(l) >= Number(r);
          default:
            return 0;
        }
      }
      case 'Call': {
        const args = node.args.map((a) => evalExpr(a, env));
        if (
          node.callee === 'print' ||
          node.callee === 'println' ||
          node.callee === 'አትም' ||
          node.callee === 'aksum_print' ||
          node.callee === 'aksum_println' ||
          node.callee === 'aksum_print_int'
        ) {
          stdout.push(args.map(formatRuntimeValue).join(' '));
          return 0;
        }
        if (node.callee === 'len' || node.callee === 'ርዝመት') {
          const target = args[0];
          if (Array.isArray(target) || typeof target === 'string') {
            return target.length;
          }
          return 0;
        }
        if (node.callee === 'abs' || node.callee === 'ፍጹም') {
          return Math.abs(Number(args[0] ?? 0));
        }
        if (node.callee === 'min') {
          return Math.min(Number(args[0] ?? 0), Number(args[1] ?? 0));
        }
        if (node.callee === 'max') {
          return Math.max(Number(args[0] ?? 0), Number(args[1] ?? 0));
        }
        if (node.callee === 'to_geez_num' || node.callee === 'ወደ_ግዕዝ_ቁጥር') {
          return formatGeezNumber(Number(args[0] ?? 0));
        }
        const targetFn = functions.get(node.callee);
        if (!targetFn) {
          throw new Error(
            `[${node.line}:${node.column}] ያልታወቀ ተግባር '${node.callee}'`,
          );
        }
        return execFunction(targetFn, args);
      }
      default:
        return 0;
    }
  };

  const applyCompound = (
    cur: RuntimeVal,
    op: '=' | '+=' | '-=' | '*=' | '/=',
    rhs: RuntimeVal,
  ): RuntimeVal => {
    if (op === '=') return rhs;
    if (op === '+=') {
      return typeof cur === 'string' || typeof rhs === 'string'
        ? `${cur}${rhs}`
        : Number(cur) + Number(rhs);
    }
    if (op === '-=') return Number(cur) - Number(rhs);
    if (op === '*=') return Number(cur) * Number(rhs);
    return Math.trunc(Number(cur) / Number(rhs));
  };

  const execStmt = (
    node: ASTNode,
    env: Map<string, RuntimeVal>[],
    defers: ASTNode[],
  ) => {
    switch (node.kind) {
      case 'Block': {
        env.push(new Map());
        try {
          for (const s of node.statements) {
            execStmt(s, env, defers);
          }
        } finally {
          env.pop();
        }
        break;
      }
      case 'VarDecl': {
        const val = node.init ? evalExpr(node.init, env) : 0;
        env[env.length - 1].set(node.name, val);
        break;
      }
      case 'Assign': {
        const rhs = evalExpr(node.expr, env);
        if (node.target.kind === 'VarTarget') {
          for (let i = env.length - 1; i >= 0; i--) {
            if (env[i].has(node.target.name)) {
              const cur = env[i].get(node.target.name)!;
              env[i].set(node.target.name, applyCompound(cur, node.operator, rhs));
              return;
            }
          }
        } else if (node.target.kind === 'IndexTarget') {
          const arr = evalExpr(node.target.array, env);
          const idx = Number(evalExpr(node.target.index, env));
          if (Array.isArray(arr) && idx >= 0 && idx < arr.length) {
            arr[idx] = applyCompound(arr[idx], node.operator, rhs);
          }
        } else if (node.target.kind === 'MemberTarget') {
          const obj = evalExpr(node.target.object, env);
          if (obj && typeof obj === 'object' && '__struct' in obj) {
            const cur = obj.fields[node.target.property] ?? 0;
            obj.fields[node.target.property] = applyCompound(
              cur,
              node.operator,
              rhs,
            );
          }
        }
        break;
      }
      case 'Defer': {
        defers.push(node.statement);
        break;
      }
      case 'Return': {
        const val = node.expr ? evalExpr(node.expr, env) : 0;
        throw new ReturnSignal(val);
      }
      case 'If': {
        tick(node.line, node.column);
        if (evalExpr(node.condition, env)) {
          execStmt(node.thenBranch, env, defers);
        } else if (node.elseBranch) {
          execStmt(node.elseBranch, env, defers);
        }
        break;
      }
      case 'While': {
        while (evalExpr(node.condition, env)) {
          tick(node.line, node.column);
          try {
            execStmt(node.body, env, defers);
          } catch (sig) {
            if (sig instanceof BreakSignal) break;
            if (sig instanceof ContinueSignal) continue;
            throw sig;
          }
        }
        break;
      }
      case 'For': {
        env.push(new Map());
        try {
          if (node.init) execStmt(node.init, env, defers);
          while (!node.condition || evalExpr(node.condition, env)) {
            tick(node.line, node.column);
            try {
              execStmt(node.body, env, defers);
            } catch (sig) {
              if (sig instanceof BreakSignal) break;
              if (sig instanceof ContinueSignal) {
                if (node.update) execStmt(node.update, env, defers);
                continue;
              }
              throw sig;
            }
            if (node.update) execStmt(node.update, env, defers);
          }
        } finally {
          env.pop();
        }
        break;
      }
      case 'ForIn': {
        const startOrCol = evalExpr(node.iterable, env);
        env.push(new Map());
        try {
          if (node.rangeEnd) {
            const start = Number(startOrCol);
            const end = Number(evalExpr(node.rangeEnd, env));
            for (
              let i = start;
              node.inclusive ? i <= end : i < end;
              i++
            ) {
              tick(node.line, node.column);
              env[env.length - 1].set(node.variable, i);
              try {
                execStmt(node.body, env, defers);
              } catch (sig) {
                if (sig instanceof BreakSignal) break;
                if (sig instanceof ContinueSignal) continue;
                throw sig;
              }
            }
          } else if (Array.isArray(startOrCol)) {
            for (const item of startOrCol) {
              tick(node.line, node.column);
              env[env.length - 1].set(node.variable, item);
              try {
                execStmt(node.body, env, defers);
              } catch (sig) {
                if (sig instanceof BreakSignal) break;
                if (sig instanceof ContinueSignal) continue;
                throw sig;
              }
            }
          }
        } finally {
          env.pop();
        }
        break;
      }
      case 'Switch': {
        const disc = evalExpr(node.discriminant, env);
        let matched = false;
        let defaultCase = null;
        for (const c of node.cases) {
          if (c.value === null) {
            defaultCase = c;
            continue;
          }
          if (evalExpr(c.value, env) === disc) {
            matched = true;
            for (const s of c.statements) execStmt(s, env, defers);
            break;
          }
        }
        if (!matched && defaultCase) {
          for (const s of defaultCase.statements) execStmt(s, env, defers);
        }
        break;
      }
      case 'Break':
        throw new BreakSignal();
      case 'Continue':
        throw new ContinueSignal();
      default:
        evalExpr(node, env);
        break;
    }
  };

  const globalScope = new Map<string, RuntimeVal>();

  const execFunction = (fn: FunctionNode, args: RuntimeVal[]): RuntimeVal => {
    const fnScope = new Map<string, RuntimeVal>();
    fn.params.forEach((p, idx) => {
      fnScope.set(p.name, args[idx] ?? 0);
    });
    const env = [globalScope, fnScope];
    const defers: ASTNode[] = [];
    let result: RuntimeVal = 0;
    try {
      for (const s of fn.body.statements) {
        execStmt(s, env, defers);
      }
    } catch (sig) {
      if (sig instanceof ReturnSignal) {
        result = sig.value;
      } else {
        throw sig;
      }
    } finally {
      for (let i = defers.length - 1; i >= 0; i--) {
        execStmt(defers[i], env, []);
      }
    }
    return result;
  };

  try {
    const entry = functions.get('ዋና') ?? functions.get('main');
    if (entry) {
      if (program.statements.length > 0) {
        const topEnv = [globalScope];
        for (const s of program.statements) {
          if (s.kind === 'VarDecl') {
            execStmt(s, topEnv, []);
          }
        }
      }
      const ret = execFunction(entry, []);
      return {
        stdout,
        exitCode: typeof ret === 'number' ? ret : 0,
        diagnostics,
      };
    } else if (program.statements.length > 0) {
      const env = [globalScope];
      const defers: ASTNode[] = [];
      try {
        for (const s of program.statements) {
          execStmt(s, env, defers);
        }
      } catch (sig) {
        if (sig instanceof ReturnSignal) {
          return {
            stdout,
            exitCode: typeof sig.value === 'number' ? sig.value : 0,
            diagnostics,
          };
        }
        throw sig;
      } finally {
        for (let i = defers.length - 1; i >= 0; i--) {
          execStmt(defers[i], env, []);
        }
      }
      return { stdout, exitCode: 0, diagnostics };
    }
  } catch (err) {
    diagnostics.push({
      severity: 'error',
      stage: 'runtime',
      line: 1,
      column: 1,
      message: err instanceof Error ? err.message : String(err),
    });
  }

  return { stdout, exitCode: null, diagnostics };
}
