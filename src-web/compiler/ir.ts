import {
  ASTNode,
  IRInstruction,
  IROpcode,
  IRProgram,
  OptimizationFlags,
} from './types';

export function generateIR(
  program: Extract<ASTNode, { kind: 'Program' }>,
): IRProgram {
  const ir: IRProgram = {
    instructions: [],
    tempCounter: 0,
    labelCounter: 0,
  };

  const emit = (
    opcode: IROpcode,
    dest?: string,
    arg1?: string,
    arg2?: string,
  ) => {
    ir.instructions.push({ opcode, dest, arg1, arg2 });
  };

  const newTemp = (): string => `t${ir.tempCounter++}`;
  const newLabel = (prefix = 'L'): string => `${prefix}${ir.labelCounter++}`;

  const loopStack: Array<{ breakLbl: string; continueLbl: string }> = [];
  const deferStack: ASTNode[][] = [];

  const genExpr = (node: ASTNode): string => {
    switch (node.kind) {
      case 'Integer':
      case 'Float':
        return String(node.value);
      case 'Bool':
        return node.value ? '1' : '0';
      case 'String':
      case 'Char':
        return JSON.stringify(node.value);
      case 'Identifier':
        return node.name;
      case 'ArrayLiteral': {
        const elems = node.elements.map((e) => genExpr(e));
        const dest = newTemp();
        emit('IR_ASSIGN', dest, `[${elems.join(', ')}]`);
        return dest;
      }
      case 'IndexExpr': {
        const obj = genExpr(node.object);
        const idx = genExpr(node.index);
        const dest = newTemp();
        emit('IR_ASSIGN', dest, `${obj}[${idx}]`);
        return dest;
      }
      case 'StructLiteral': {
        const fields = node.fields
          .map((f) => `${f.name}: ${genExpr(f.value)}`)
          .join(', ');
        const dest = newTemp();
        emit('IR_ASSIGN', dest, `${node.structName}{${fields}}`);
        return dest;
      }
      case 'MemberExpr': {
        const obj = genExpr(node.object);
        const dest = newTemp();
        emit('IR_ASSIGN', dest, `${obj}.${node.property}`);
        return dest;
      }
      case 'UnaryOp': {
        const operand = genExpr(node.operand);
        const dest = newTemp();
        const op: IROpcode =
          node.op === '-'
            ? 'IR_NEG'
            : node.op === '~'
              ? 'IR_BIT_NOT'
              : 'IR_NOT';
        emit(op, dest, operand);
        return dest;
      }
      case 'BinaryOp': {
        // Short-circuit && and ||
        if (node.op === '&&' || node.op === '||') {
          const dest = newTemp();
          const shortLbl = newLabel('sc_');
          const endLbl = newLabel('sc_end_');
          const left = genExpr(node.left);
          if (node.op === '&&') {
            emit('IR_JZ', shortLbl, left);
            const right = genExpr(node.right);
            emit('IR_NEQ', dest, right, '0');
            emit('IR_JMP', endLbl);
            emit('IR_LABEL', shortLbl);
            emit('IR_ASSIGN', dest, '0');
            emit('IR_LABEL', endLbl);
          } else {
            const evalRightLbl = newLabel('sc_rhs_');
            emit('IR_JZ', evalRightLbl, left);
            emit('IR_ASSIGN', dest, '1');
            emit('IR_JMP', endLbl);
            emit('IR_LABEL', evalRightLbl);
            const right = genExpr(node.right);
            emit('IR_NEQ', dest, right, '0');
            emit('IR_LABEL', endLbl);
          }
          return dest;
        }

        const left = genExpr(node.left);
        const right = genExpr(node.right);
        const dest = newTemp();
        const opMap: Record<string, IROpcode> = {
          '+': 'IR_ADD',
          '-': 'IR_SUB',
          '*': 'IR_MUL',
          '/': 'IR_DIV',
          '%': 'IR_MOD',
          '&': 'IR_BIT_AND',
          '|': 'IR_BIT_OR',
          '^': 'IR_BIT_XOR',
          '<<': 'IR_SHL',
          '>>': 'IR_SHR',
          '==': 'IR_EQ',
          '!=': 'IR_NEQ',
          '<': 'IR_LT',
          '<=': 'IR_LTE',
          '>': 'IR_GT',
          '>=': 'IR_GTE',
        };
        const opcode = opMap[node.op] ?? 'IR_ADD';
        emit(opcode, dest, left, right);
        return dest;
      }
      case 'Call': {
        const argOperands = node.args.map((a) => genExpr(a));
        if (
          node.callee === 'print' ||
          node.callee === 'println' ||
          node.callee === 'አትም'
        ) {
          for (const op of argOperands) {
            emit('IR_PRINT', undefined, op);
          }
          return '0';
        }
        for (const op of argOperands) {
          emit('IR_PARAM', undefined, op);
        }
        const dest = newTemp();
        emit('IR_CALL', dest, node.callee, String(argOperands.length));
        return dest;
      }
      default:
        return '0';
    }
  };

  const emitDefers = () => {
    const top = deferStack[deferStack.length - 1];
    if (!top) return;
    for (let i = top.length - 1; i >= 0; i--) {
      genStmt(top[i]);
    }
  };

  const genStmt = (node: ASTNode) => {
    switch (node.kind) {
      case 'Block':
        for (const s of node.statements) genStmt(s);
        break;
      case 'VarDecl':
        if (node.init) {
          const val = genExpr(node.init);
          emit('IR_ASSIGN', node.name, val);
        }
        break;
      case 'Assign': {
        const rhs = genExpr(node.expr);
        const targetStr =
          node.target.kind === 'VarTarget'
            ? node.target.name
            : node.target.kind === 'IndexTarget'
              ? `${genExpr(node.target.array)}[${genExpr(node.target.index)}]`
              : `${genExpr(node.target.object)}.${node.target.property}`;

        if (node.operator === '=') {
          emit('IR_ASSIGN', targetStr, rhs);
        } else {
          const opMap: Record<string, IROpcode> = {
            '+=': 'IR_ADD',
            '-=': 'IR_SUB',
            '*=': 'IR_MUL',
            '/=': 'IR_DIV',
          };
          const tmp = newTemp();
          emit(opMap[node.operator], tmp, targetStr, rhs);
          emit('IR_ASSIGN', targetStr, tmp);
        }
        break;
      }
      case 'Defer': {
        const top = deferStack[deferStack.length - 1];
        if (top) top.push(node.statement);
        break;
      }
      case 'Return': {
        const val = node.expr ? genExpr(node.expr) : '0';
        emitDefers();
        emit('IR_RETURN', val);
        break;
      }
      case 'If': {
        const cond = genExpr(node.condition);
        const elseLbl = newLabel('else_');
        const endLbl = newLabel('endif_');
        emit('IR_JZ', node.elseBranch ? elseLbl : endLbl, cond);
        genStmt(node.thenBranch);
        if (node.elseBranch) {
          emit('IR_JMP', endLbl);
          emit('IR_LABEL', elseLbl);
          genStmt(node.elseBranch);
        }
        emit('IR_LABEL', endLbl);
        break;
      }
      case 'While': {
        const startLbl = newLabel('while_');
        const endLbl = newLabel('endwhile_');
        loopStack.push({ breakLbl: endLbl, continueLbl: startLbl });
        emit('IR_LABEL', startLbl);
        const cond = genExpr(node.condition);
        emit('IR_JZ', endLbl, cond);
        genStmt(node.body);
        emit('IR_JMP', startLbl);
        emit('IR_LABEL', endLbl);
        loopStack.pop();
        break;
      }
      case 'For': {
        if (node.init) genStmt(node.init);
        const condLbl = newLabel('for_cond_');
        const updateLbl = newLabel('for_upd_');
        const endLbl = newLabel('endfor_');
        loopStack.push({ breakLbl: endLbl, continueLbl: updateLbl });
        emit('IR_LABEL', condLbl);
        if (node.condition) {
          const cond = genExpr(node.condition);
          emit('IR_JZ', endLbl, cond);
        }
        genStmt(node.body);
        emit('IR_LABEL', updateLbl);
        if (node.update) genStmt(node.update);
        emit('IR_JMP', condLbl);
        emit('IR_LABEL', endLbl);
        loopStack.pop();
        break;
      }
      case 'ForIn': {
        const startVal = genExpr(node.iterable);
        const endVal = node.rangeEnd ? genExpr(node.rangeEnd) : '0';
        emit('IR_ASSIGN', node.variable, startVal);
        const condLbl = newLabel('forin_cond_');
        const updateLbl = newLabel('forin_upd_');
        const endLbl = newLabel('endforin_');
        loopStack.push({ breakLbl: endLbl, continueLbl: updateLbl });
        emit('IR_LABEL', condLbl);
        const cmpTmp = newTemp();
        emit(
          node.inclusive ? 'IR_LTE' : 'IR_LT',
          cmpTmp,
          node.variable,
          endVal,
        );
        emit('IR_JZ', endLbl, cmpTmp);
        genStmt(node.body);
        emit('IR_LABEL', updateLbl);
        const incTmp = newTemp();
        emit('IR_ADD', incTmp, node.variable, '1');
        emit('IR_ASSIGN', node.variable, incTmp);
        emit('IR_JMP', condLbl);
        emit('IR_LABEL', endLbl);
        loopStack.pop();
        break;
      }
      case 'Switch': {
        const disc = genExpr(node.discriminant);
        const endLbl = newLabel('endswitch_');
        const caseLabels = node.cases.map((_, idx) =>
          newLabel(`case_${idx}_`),
        );
        let defaultLbl = endLbl;
        node.cases.forEach((c, idx) => {
          if (c.value === null) {
            defaultLbl = caseLabels[idx];
          } else {
            const cVal = genExpr(c.value);
            const cmp = newTemp();
            emit('IR_NEQ', cmp, disc, cVal);
            emit('IR_JZ', caseLabels[idx], cmp);
          }
        });
        emit('IR_JMP', defaultLbl);
        node.cases.forEach((c, idx) => {
          emit('IR_LABEL', caseLabels[idx]);
          for (const s of c.statements) genStmt(s);
          emit('IR_JMP', endLbl);
        });
        emit('IR_LABEL', endLbl);
        break;
      }
      case 'Break': {
        const top = loopStack[loopStack.length - 1];
        if (top) emit('IR_JMP', top.breakLbl);
        break;
      }
      case 'Continue': {
        const top = loopStack[loopStack.length - 1];
        if (top) emit('IR_JMP', top.continueLbl);
        break;
      }
      default:
        genExpr(node);
        break;
    }
  };

  if (program.statements.length > 0 && program.functions.length === 0) {
    deferStack.push([]);
    emit('IR_FUNC_START', 'ዋና');
    for (const s of program.statements) genStmt(s);
    emitDefers();
    emit('IR_FUNC_END', 'ዋና');
    deferStack.pop();
  }

  for (const fn of program.functions) {
    deferStack.push([]);
    emit('IR_FUNC_START', fn.name);
    genStmt(fn.body);
    emitDefers();
    emit('IR_FUNC_END', fn.name);
    deferStack.pop();
  }

  return ir;
}

export function optimizeIR(
  program: IRProgram,
  flags: OptimizationFlags,
): IRProgram {
  let instructions: IRInstruction[] = program.instructions.map((ins) => ({
    ...ins,
  }));

  if (flags.constantFolding) {
    const constants = new Map<string, number>();
    const folded: IRInstruction[] = [];

    for (const ins of instructions) {
      if (ins.opcode === 'IR_FUNC_START' || ins.opcode === 'IR_LABEL') {
        constants.clear();
        folded.push(ins);
        continue;
      }

      const resolveConst = (arg?: string): number | null => {
        if (!arg) return null;
        if (/^-?\d+$/.test(arg)) return Number.parseInt(arg, 10);
        return constants.get(arg) ?? null;
      };

      if (ins.opcode === 'IR_ASSIGN' && ins.dest && ins.arg1) {
        const c = resolveConst(ins.arg1);
        if (c !== null && /^t\d+$/.test(ins.dest)) {
          constants.set(ins.dest, c);
        } else {
          constants.delete(ins.dest);
        }
        folded.push({
          ...ins,
          arg1: c !== null ? String(c) : ins.arg1,
        });
        continue;
      }

      if ((ins.opcode === 'IR_NEG' || ins.opcode === 'IR_NOT' || ins.opcode === 'IR_BIT_NOT') && ins.dest) {
        const a = resolveConst(ins.arg1);
        if (a !== null) {
          const val =
            ins.opcode === 'IR_NEG'
              ? -a
              : ins.opcode === 'IR_BIT_NOT'
                ? ~a
                : a === 0
                  ? 1
                  : 0;
          if (/^t\d+$/.test(ins.dest)) constants.set(ins.dest, val);
          folded.push({ opcode: 'IR_ASSIGN', dest: ins.dest, arg1: String(val) });
          continue;
        }
      }

      const foldableBinary: Partial<Record<IROpcode, (a: number, b: number) => number | null>> = {
        IR_ADD: (a, b) => a + b,
        IR_SUB: (a, b) => a - b,
        IR_MUL: (a, b) => a * b,
        IR_DIV: (a, b) => (b === 0 ? null : Math.trunc(a / b)),
        IR_MOD: (a, b) => (b === 0 ? null : a % b),
        IR_BIT_AND: (a, b) => a & b,
        IR_BIT_OR: (a, b) => a | b,
        IR_BIT_XOR: (a, b) => a ^ b,
        IR_SHL: (a, b) => a << b,
        IR_SHR: (a, b) => a >> b,
        IR_EQ: (a, b) => (a === b ? 1 : 0),
        IR_NEQ: (a, b) => (a !== b ? 1 : 0),
        IR_LT: (a, b) => (a < b ? 1 : 0),
        IR_LTE: (a, b) => (a <= b ? 1 : 0),
        IR_GT: (a, b) => (a > b ? 1 : 0),
        IR_GTE: (a, b) => (a >= b ? 1 : 0),
      };

      const folder = foldableBinary[ins.opcode];
      if (folder && ins.dest) {
        const a = resolveConst(ins.arg1);
        const b = resolveConst(ins.arg2);
        if (a !== null && b !== null) {
          const res = folder(a, b);
          if (res !== null) {
            if (/^t\d+$/.test(ins.dest)) constants.set(ins.dest, res);
            folded.push({ opcode: 'IR_ASSIGN', dest: ins.dest, arg1: String(res) });
            continue;
          }
        }
      }

      if (ins.opcode === 'IR_RETURN' && ins.dest) {
        const c = resolveConst(ins.dest);
        folded.push({
          ...ins,
          dest: c !== null ? String(c) : ins.dest,
        });
        continue;
      }

      folded.push(ins);
    }
    instructions = folded;
  }

  if (flags.deadCodeElimination) {
    const used = new Set<string>();
    for (const ins of instructions) {
      if (ins.arg1) used.add(ins.arg1);
      if (ins.arg2) used.add(ins.arg2);
      if (ins.opcode === 'IR_RETURN' && ins.dest) used.add(ins.dest);
    }
    instructions = instructions.filter((ins) => {
      if (
        ins.opcode === 'IR_ASSIGN' &&
        ins.dest &&
        /^t\d+$/.test(ins.dest) &&
        !used.has(ins.dest)
      ) {
        return false;
      }
      return true;
    });
  }

  return {
    instructions,
    tempCounter: program.tempCounter,
    labelCounter: program.labelCounter,
  };
}

export function formatIR(program: IRProgram): string {
  const lines: string[] = [];
  for (const curr of program.instructions) {
    switch (curr.opcode) {
      case 'IR_FUNC_START':
        lines.push(`ተግባር ${curr.dest}:`);
        break;
      case 'IR_FUNC_END':
        lines.push(`ተግባር_ማብቂያ ${curr.dest}\n`);
        break;
      case 'IR_ASSIGN':
        lines.push(`  ${curr.dest} = ${curr.arg1}`);
        break;
      case 'IR_ADD':
        lines.push(`  ${curr.dest} = ${curr.arg1} + ${curr.arg2}`);
        break;
      case 'IR_SUB':
        lines.push(`  ${curr.dest} = ${curr.arg1} - ${curr.arg2}`);
        break;
      case 'IR_MUL':
        lines.push(`  ${curr.dest} = ${curr.arg1} * ${curr.arg2}`);
        break;
      case 'IR_DIV':
        lines.push(`  ${curr.dest} = ${curr.arg1} / ${curr.arg2}`);
        break;
      case 'IR_MOD':
        lines.push(`  ${curr.dest} = ${curr.arg1} % ${curr.arg2}`);
        break;
      case 'IR_BIT_AND':
        lines.push(`  ${curr.dest} = ${curr.arg1} & ${curr.arg2}`);
        break;
      case 'IR_BIT_OR':
        lines.push(`  ${curr.dest} = ${curr.arg1} | ${curr.arg2}`);
        break;
      case 'IR_BIT_XOR':
        lines.push(`  ${curr.dest} = ${curr.arg1} ^ ${curr.arg2}`);
        break;
      case 'IR_SHL':
        lines.push(`  ${curr.dest} = ${curr.arg1} << ${curr.arg2}`);
        break;
      case 'IR_SHR':
        lines.push(`  ${curr.dest} = ${curr.arg1} >> ${curr.arg2}`);
        break;
      case 'IR_EQ':
        lines.push(`  ${curr.dest} = ${curr.arg1} == ${curr.arg2}`);
        break;
      case 'IR_NEQ':
        lines.push(`  ${curr.dest} = ${curr.arg1} != ${curr.arg2}`);
        break;
      case 'IR_LT':
        lines.push(`  ${curr.dest} = ${curr.arg1} < ${curr.arg2}`);
        break;
      case 'IR_LTE':
        lines.push(`  ${curr.dest} = ${curr.arg1} <= ${curr.arg2}`);
        break;
      case 'IR_GT':
        lines.push(`  ${curr.dest} = ${curr.arg1} > ${curr.arg2}`);
        break;
      case 'IR_GTE':
        lines.push(`  ${curr.dest} = ${curr.arg1} >= ${curr.arg2}`);
        break;
      case 'IR_NEG':
        lines.push(`  ${curr.dest} = -${curr.arg1}`);
        break;
      case 'IR_NOT':
        lines.push(`  ${curr.dest} = !${curr.arg1}`);
        break;
      case 'IR_BIT_NOT':
        lines.push(`  ${curr.dest} = ~${curr.arg1}`);
        break;
      case 'IR_LABEL':
        lines.push(`${curr.dest}:`);
        break;
      case 'IR_JMP':
        lines.push(`  ዝለል ${curr.dest}`);
        break;
      case 'IR_JZ':
        lines.push(`  ከዜሮ_ዝለል ${curr.arg1}, ${curr.dest}`);
        break;
      case 'IR_PARAM':
        lines.push(`  ግቤት ${curr.arg1}`);
        break;
      case 'IR_CALL':
        lines.push(`  ${curr.dest} = ጥሪ ${curr.arg1}(${curr.arg2})`);
        break;
      case 'IR_PRINT':
        lines.push(`  አትም ${curr.arg1}`);
        break;
      case 'IR_RETURN':
        lines.push(`  ተመለስ ${curr.dest}`);
        break;
    }
  }
  return lines.join('\n').trim();
}
