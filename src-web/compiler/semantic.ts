import {
  ASTNode,
  DataType,
  Diagnostic,
  EnumDeclNode,
  FunctionNode,
  StructDeclNode,
  SymbolEntry,
} from './types';

interface ScopeSymbol {
  name: string;
  type: DataType;
  structName?: string;
  isMutable: boolean;
  isInitialized: boolean;
}

class Scope {
  symbols = new Map<string, ScopeSymbol>();
  constructor(
    public parent: Scope | null,
    public label: string,
  ) {}

  lookupLocal(name: string): ScopeSymbol | undefined {
    return this.symbols.get(name);
  }

  lookup(name: string): ScopeSymbol | undefined {
    const local = this.symbols.get(name);
    if (local) return local;
    return this.parent?.lookup(name);
  }

  insert(sym: ScopeSymbol) {
    this.symbols.set(sym.name, sym);
  }
}

const BUILTIN_FUNCTIONS = new Map<string, DataType>([
  ['print', 'void'],
  ['println', 'void'],
  ['አትም', 'void'],
  ['aksum_print', 'void'],
  ['aksum_println', 'void'],
  ['aksum_print_int', 'void'],
  ['len', 'i32'],
  ['ርዝመት', 'i32'],
  ['abs', 'i32'],
  ['ፍጹም', 'i32'],
  ['min', 'i32'],
  ['max', 'i32'],
  ['to_geez_num', 'string'],
  ['ወደ_ግዕዝ_ቁጥር', 'string'],
]);

export function analyzeSemantics(
  program: Extract<ASTNode, { kind: 'Program' }>,
): {
  symbols: SymbolEntry[];
  diagnostics: Diagnostic[];
} {
  const diagnostics: Diagnostic[] = [];
  const symbols: SymbolEntry[] = [];
  const functionMap = new Map<string, FunctionNode>();
  const structMap = new Map<string, StructDeclNode>();
  const enumMap = new Map<string, EnumDeclNode>();

  for (const st of program.structs) {
    if (structMap.has(st.name)) {
      diagnostics.push({
        severity: 'error',
        stage: 'semantic',
        line: st.line,
        column: st.column,
        message: `መዋቅር '${st.name}' እንደገና ተደንግጓል (Struct '${st.name}' redeclared)`,
      });
    } else {
      structMap.set(st.name, st);
      symbols.push({
        name: st.name,
        type: 'struct',
        isMutable: false,
        isInitialized: true,
        scope: 'global',
        line: st.line,
      });
    }
  }

  for (const en of program.enums) {
    if (enumMap.has(en.name)) {
      diagnostics.push({
        severity: 'error',
        stage: 'semantic',
        line: en.line,
        column: en.column,
        message: `መረጃ '${en.name}' እንደገና ተደንግጓል (Enum '${en.name}' redeclared)`,
      });
    } else {
      enumMap.set(en.name, en);
      symbols.push({
        name: en.name,
        type: 'enum',
        isMutable: false,
        isInitialized: true,
        scope: 'global',
        line: en.line,
      });
    }
  }

  for (const fn of program.functions) {
    if (functionMap.has(fn.name)) {
      diagnostics.push({
        severity: 'error',
        stage: 'semantic',
        line: fn.line,
        column: fn.column,
        message: `ተግባር '${fn.name}' እንደገና ተደንግጓል (Function '${fn.name}' redeclared)`,
      });
    } else {
      functionMap.set(fn.name, fn);
      symbols.push({
        name: fn.name,
        type: fn.returnType,
        isMutable: false,
        isInitialized: true,
        scope: 'global',
        line: fn.line,
      });
    }
  }

  let currentScope = new Scope(null, 'global');
  let loopDepth = 0;

  for (const enName of enumMap.keys()) {
    currentScope.insert({
      name: enName,
      type: 'i32',
      isMutable: false,
      isInitialized: true,
    });
  }

  const analyzeExpr = (node: ASTNode): DataType => {
    switch (node.kind) {
      case 'Integer':
        return 'i32';
      case 'Float':
        return 'f64';
      case 'String':
        return 'string';
      case 'Char':
        return 'char';
      case 'Bool':
        return 'bool';
      case 'ArrayLiteral':
        for (const el of node.elements) analyzeExpr(el);
        return 'array';
      case 'IndexExpr': {
        const objT = analyzeExpr(node.object);
        const idxT = analyzeExpr(node.index);
        if (objT !== 'array' && objT !== 'string' && objT !== 'void') {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: 'ስህተት: ኢንዴክስ በድርድር ወይም ጽሑፍ ላይ ብቻ ይሰራል (Indexing requires array or string)',
          });
        }
        if (idxT !== 'i32' && idxT !== 'void') {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: 'ስህተት: የድርድር ኢንዴክስ ቁጥር (i32) መሆን አለበት',
          });
        }
        return objT === 'string' ? 'char' : 'i32';
      }
      case 'StructLiteral': {
        const def = structMap.get(node.structName);
        if (!def) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: ያልታወቀ መዋቅር '${node.structName}' (Undeclared struct '${node.structName}')`,
          });
        }
        for (const f of node.fields) {
          analyzeExpr(f.value);
          if (def && !def.fields.some((df) => df.name === f.name)) {
            diagnostics.push({
              severity: 'error',
              stage: 'semantic',
              line: node.line,
              column: node.column,
              message: `ስህተት: መዋቅር '${node.structName}' '${f.name}' የሚባል መስክ የለውም`,
            });
          }
        }
        return 'struct';
      }
      case 'MemberExpr': {
        if (node.object.kind === 'Identifier') {
          const en = enumMap.get(node.object.name);
          if (en) {
            if (!en.variants.includes(node.property)) {
              diagnostics.push({
                severity: 'error',
                stage: 'semantic',
                line: node.line,
                column: node.column,
                message: `ስህተት: መረጃ '${en.name}' '${node.property}' የሚባል አባል የለውም`,
              });
            }
            return 'i32';
          }
          const sym = currentScope.lookup(node.object.name);
          if (sym?.structName) {
            const st = structMap.get(sym.structName);
            const f = st?.fields.find((df) => df.name === node.property);
            if (st && !f) {
              diagnostics.push({
                severity: 'error',
                stage: 'semantic',
                line: node.line,
                column: node.column,
                message: `ስህተት: መዋቅር '${st.name}' '${node.property}' የሚባል መስክ የለውም`,
              });
            }
            return f?.fieldType ?? 'i32';
          }
        }
        analyzeExpr(node.object);
        return 'i32';
      }
      case 'Identifier': {
        const sym = currentScope.lookup(node.name);
        if (!sym) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: ያልታወቀ ተለዋዋጭ '${node.name}' (Undeclared variable '${node.name}')`,
          });
          return 'void';
        }
        if (!sym.isInitialized) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: ተለዋዋጭ '${node.name}' ዋጋ አልተሰጠውም (Variable '${node.name}' used before initialization)`,
          });
        }
        return sym.type;
      }
      case 'UnaryOp': {
        const t = analyzeExpr(node.operand);
        if (node.op === '!' && t !== 'bool' && t !== 'i32') {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: "ስህተት: '!' በቦሌያን ወይም ቁጥር ላይ ብቻ ይሰራል (Invalid operand for '!')",
          });
        }
        return node.op === '!' ? 'bool' : t;
      }
      case 'BinaryOp': {
        const leftT = analyzeExpr(node.left);
        const rightT = analyzeExpr(node.right);
        if (
          node.op === '==' ||
          node.op === '!=' ||
          node.op === '<' ||
          node.op === '<=' ||
          node.op === '>' ||
          node.op === '>=' ||
          node.op === '&&' ||
          node.op === '||'
        ) {
          return 'bool';
        }
        if (node.op === '+' && (leftT === 'string' || rightT === 'string')) {
          return 'string';
        }
        if (
          (leftT !== 'i32' && leftT !== 'f64' && leftT !== 'void') ||
          (rightT !== 'i32' && rightT !== 'f64' && rightT !== 'void')
        ) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message:
              'ስህተት: የአይነት አለመመሳሰል በሂሳብ ስሌት ላይ (Type mismatch in arithmetic expression)',
          });
          return 'void';
        }
        return leftT === 'f64' || rightT === 'f64' ? 'f64' : 'i32';
      }
      case 'Call': {
        for (const arg of node.args) {
          analyzeExpr(arg);
        }
        const builtinRet = BUILTIN_FUNCTIONS.get(node.callee);
        if (builtinRet !== undefined) {
          return builtinRet;
        }
        const fn = functionMap.get(node.callee);
        if (!fn) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: ያልታወቀ ተግባር '${node.callee}' (Undeclared function '${node.callee}')`,
          });
          return 'void';
        }
        if (fn.params.length !== node.args.length) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: ተግባር '${node.callee}' ${fn.params.length} ግቤቶችን ይፈልጋል፣ ግን ${node.args.length} ተሰጥቷል`,
          });
        }
        return fn.returnType;
      }
      default:
        return 'void';
    }
  };

  const analyzeStmt = (node: ASTNode) => {
    switch (node.kind) {
      case 'Block': {
        currentScope = new Scope(currentScope, currentScope.label);
        for (const stmt of node.statements) {
          analyzeStmt(stmt);
        }
        currentScope = currentScope.parent!;
        break;
      }
      case 'VarDecl': {
        if (currentScope.lookupLocal(node.name)) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: ተለዋዋጭ '${node.name}' እንደገና ተደንግጓል (Variable '${node.name}' already declared)`,
          });
          break;
        }
        const hasInit = node.init !== null;
        let inferredType: DataType = node.declaredType ?? 'i32';
        let structName: string | undefined;
        if (node.init) {
          if (node.init.kind === 'StructLiteral') {
            structName = node.init.structName;
          }
          const initT = analyzeExpr(node.init);
          if (
            node.declaredType &&
            initT !== 'void' &&
            node.declaredType !== initT
          ) {
            diagnostics.push({
              severity: 'error',
              stage: 'semantic',
              line: node.line,
              column: node.column,
              message: `ስህተት: የአይነት አለመመሳሰል ተለዋዋጭ '${node.name}' ሲደነገግ (Expected ${node.declaredType}, got ${initT})`,
            });
          } else if (!node.declaredType && initT !== 'void') {
            inferredType = initT;
          }
        }
        currentScope.insert({
          name: node.name,
          type: inferredType,
          structName,
          isMutable: node.isMutable,
          isInitialized: hasInit,
        });
        symbols.push({
          name: node.name,
          type: structName ?? inferredType,
          isMutable: node.isMutable,
          isInitialized: hasInit,
          scope: currentScope.label,
          line: node.line,
        });
        break;
      }
      case 'Assign': {
        if (node.target.kind === 'VarTarget') {
          const sym = currentScope.lookup(node.target.name);
          if (!sym) {
            diagnostics.push({
              severity: 'error',
              stage: 'semantic',
              line: node.line,
              column: node.column,
              message: `ስህተት: ያልታወቀ ተለዋዋጭ '${node.target.name}' በዋጋ ምደባ ላይ (Undeclared variable '${node.target.name}')`,
            });
            break;
          }
          if (!sym.isMutable) {
            diagnostics.push({
              severity: 'error',
              stage: 'semantic',
              line: node.line,
              column: node.column,
              message: `ስህተት: ቋሚ '${node.target.name}' ሊቀየር አይችልም (Cannot reassign const '${node.target.name}')`,
            });
          }
          const exprT = analyzeExpr(node.expr);
          if (exprT !== 'void' && sym.type !== exprT && !(sym.type === 'i32' && exprT === 'i32')) {
            diagnostics.push({
              severity: 'error',
              stage: 'semantic',
              line: node.line,
              column: node.column,
              message: `ስህተት: የአይነት አለመመሳሰል በምደባ ላይ ለ'${node.target.name}'`,
            });
          }
          sym.isInitialized = true;
        } else if (node.target.kind === 'IndexTarget') {
          analyzeExpr(node.target.array);
          analyzeExpr(node.target.index);
          analyzeExpr(node.expr);
        } else if (node.target.kind === 'MemberTarget') {
          analyzeExpr(node.target.object);
          analyzeExpr(node.expr);
        }
        break;
      }
      case 'Return': {
        if (node.expr) analyzeExpr(node.expr);
        break;
      }
      case 'Defer': {
        analyzeStmt(node.statement);
        break;
      }
      case 'If': {
        analyzeExpr(node.condition);
        analyzeStmt(node.thenBranch);
        if (node.elseBranch) analyzeStmt(node.elseBranch);
        break;
      }
      case 'While': {
        analyzeExpr(node.condition);
        loopDepth++;
        analyzeStmt(node.body);
        loopDepth--;
        break;
      }
      case 'For': {
        currentScope = new Scope(currentScope, currentScope.label);
        if (node.init) analyzeStmt(node.init);
        if (node.condition) analyzeExpr(node.condition);
        if (node.update) analyzeStmt(node.update);
        loopDepth++;
        analyzeStmt(node.body);
        loopDepth--;
        currentScope = currentScope.parent!;
        break;
      }
      case 'ForIn': {
        analyzeExpr(node.iterable);
        if (node.rangeEnd) analyzeExpr(node.rangeEnd);
        currentScope = new Scope(currentScope, currentScope.label);
        currentScope.insert({
          name: node.variable,
          type: 'i32',
          isMutable: false,
          isInitialized: true,
        });
        symbols.push({
          name: node.variable,
          type: 'i32',
          isMutable: false,
          isInitialized: true,
          scope: currentScope.label,
          line: node.line,
        });
        loopDepth++;
        analyzeStmt(node.body);
        loopDepth--;
        currentScope = currentScope.parent!;
        break;
      }
      case 'Switch': {
        analyzeExpr(node.discriminant);
        for (const c of node.cases) {
          if (c.value) analyzeExpr(c.value);
          for (const s of c.statements) analyzeStmt(s);
        }
        break;
      }
      case 'Break':
      case 'Continue': {
        if (loopDepth === 0) {
          diagnostics.push({
            severity: 'error',
            stage: 'semantic',
            line: node.line,
            column: node.column,
            message: `ስህተት: '${node.kind === 'Break' ? 'ሰብስብ/break' : 'ቀጥል/continue'}' ከዑደት (loop) ውጭ መጠቀም አይቻልም`,
          });
        }
        break;
      }
      default: {
        analyzeExpr(node);
        break;
      }
    }
  };

  for (const stmt of program.statements) {
    analyzeStmt(stmt);
  }

  for (const fn of program.functions) {
    currentScope = new Scope(currentScope, fn.name);
    for (const p of fn.params) {
      currentScope.insert({
        name: p.name,
        type: p.paramType,
        isMutable: true,
        isInitialized: true,
      });
      symbols.push({
        name: p.name,
        type: p.paramType,
        isMutable: true,
        isInitialized: true,
        scope: fn.name,
        line: p.line,
      });
    }
    for (const stmt of fn.body.statements) {
      analyzeStmt(stmt);
    }
    currentScope = currentScope.parent!;
  }

  if (
    program.functions.length > 0 &&
    !functionMap.has('main') &&
    !functionMap.has('ዋና')
  ) {
    diagnostics.push({
      severity: 'warning',
      stage: 'semantic',
      line: 1,
      column: 1,
      message:
        "ማስጠንቀቂያ: 'ዋና' ወይም 'main' ተግባር አልተገኘም (No entry point 'main'/'ዋና' found)",
    });
  }

  return { symbols, diagnostics };
}
