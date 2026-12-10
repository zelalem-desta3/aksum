import { IRProgram, TargetArch } from './types';

function isNumericLiteral(val?: string): boolean {
  if (!val) return false;
  return /^-?\d+$/.test(val);
}

export function generateAssembly(ir: IRProgram, arch: TargetArch): string {
  const stringLiterals = new Map<string, string>();
  const registerString = (literal: string): string => {
    const existing = stringLiterals.get(literal);
    if (existing) return existing;
    const label = `.L_str_${stringLiterals.size}`;
    stringLiterals.set(literal, label);
    return label;
  };

  // Pre-collect string literals so .rodata can be emitted cleanly
  for (const ins of ir.instructions) {
    if (ins.arg1?.startsWith('"')) registerString(ins.arg1);
    if (ins.arg2?.startsWith('"')) registerString(ins.arg2);
    if (ins.dest?.startsWith('"')) registerString(ins.dest);
  }

  const lines: string[] = [];
  const stackVars = new Map<string, number>();
  let stackOffset = 0;

  const getOffset = (name: string): number => {
    const existing = stackVars.get(name);
    if (existing !== undefined) return existing;
    stackOffset -= 8;
    stackVars.set(name, stackOffset);
    return stackOffset;
  };

  if (stringLiterals.size > 0) {
    lines.push('        .section .rodata');
    for (const [lit, label] of stringLiterals.entries()) {
      lines.push(`${label}:`);
      lines.push(`        .asciz ${lit}`);
    }
    lines.push('');
  }

  if (arch === 'x86_64') {
    lines.push('        .text');
    const loadOpX86 = (op: string | undefined, reg: string) => {
      if (!op) return;
      if (isNumericLiteral(op)) {
        lines.push(`        movq    $${op}, ${reg}`);
      } else if (op.startsWith('"')) {
        const lbl = registerString(op);
        lines.push(`        leaq    ${lbl}(%rip), ${reg}`);
      } else {
        const off = getOffset(op);
        lines.push(`        movq    ${off}(%rbp), ${reg}`);
      }
    };

    const paramRegs = ['%rdi', '%rsi', '%rdx', '%rcx', '%r8', '%r9'];
    let pendingParams: string[] = [];

    for (const ins of ir.instructions) {
      switch (ins.opcode) {
        case 'IR_FUNC_START': {
          stackVars.clear();
          stackOffset = 0;
          pendingParams = [];
          const fnName = ins.dest === 'ዋና' ? 'main' : ins.dest;
          lines.push(`        .globl  ${fnName}`);
          lines.push(`${fnName}:`);
          lines.push('        pushq   %rbp');
          lines.push('        movq    %rsp, %rbp');
          lines.push('        subq    $128, %rsp');
          break;
        }
        case 'IR_FUNC_END':
          lines.push('        leave');
          lines.push('        ret\n');
          break;
        case 'IR_ASSIGN':
          if (ins.dest) {
            loadOpX86(ins.arg1, '%rax');
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_ADD':
        case 'IR_SUB':
        case 'IR_MUL':
        case 'IR_BIT_AND':
        case 'IR_BIT_OR':
        case 'IR_BIT_XOR': {
          if (!ins.dest) break;
          loadOpX86(ins.arg1, '%rax');
          loadOpX86(ins.arg2, '%rcx');
          const opMap: Record<string, string> = {
            IR_ADD: 'addq',
            IR_SUB: 'subq',
            IR_MUL: 'imulq',
            IR_BIT_AND: 'andq',
            IR_BIT_OR: 'orq',
            IR_BIT_XOR: 'xorq',
          };
          lines.push(`        ${opMap[ins.opcode]}   %rcx, %rax`);
          lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          break;
        }
        case 'IR_SHL':
        case 'IR_SHR':
          if (ins.dest) {
            loadOpX86(ins.arg1, '%rax');
            loadOpX86(ins.arg2, '%rcx');
            lines.push(`        ${ins.opcode === 'IR_SHL' ? 'shlq' : 'sarq'}    %cl, %rax`);
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_DIV':
        case 'IR_MOD':
          if (ins.dest) {
            loadOpX86(ins.arg1, '%rax');
            lines.push('        cqto');
            loadOpX86(ins.arg2, '%rcx');
            lines.push('        idivq   %rcx');
            lines.push(
              `        movq    ${ins.opcode === 'IR_DIV' ? '%rax' : '%rdx'}, ${getOffset(ins.dest)}(%rbp)`,
            );
          }
          break;
        case 'IR_EQ':
        case 'IR_NEQ':
        case 'IR_LT':
        case 'IR_LTE':
        case 'IR_GT':
        case 'IR_GTE':
          if (ins.dest) {
            const setMap: Record<string, string> = {
              IR_EQ: 'sete',
              IR_NEQ: 'setne',
              IR_LT: 'setl',
              IR_LTE: 'setle',
              IR_GT: 'setg',
              IR_GTE: 'setge',
            };
            loadOpX86(ins.arg1, '%rax');
            loadOpX86(ins.arg2, '%rcx');
            lines.push('        cmpq    %rcx, %rax');
            lines.push(`        ${setMap[ins.opcode]}    %al`);
            lines.push('        movzbq  %al, %rax');
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_NEG':
          if (ins.dest) {
            loadOpX86(ins.arg1, '%rax');
            lines.push('        negq    %rax');
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_BIT_NOT':
          if (ins.dest) {
            loadOpX86(ins.arg1, '%rax');
            lines.push('        notq    %rax');
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_NOT':
          if (ins.dest) {
            loadOpX86(ins.arg1, '%rax');
            lines.push('        cmpq    $0, %rax');
            lines.push('        sete    %al');
            lines.push('        movzbq  %al, %rax');
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_PARAM':
          if (ins.arg1) pendingParams.push(ins.arg1);
          break;
        case 'IR_CALL':
          pendingParams.slice(0, 6).forEach((p, idx) => {
            loadOpX86(p, paramRegs[idx]);
          });
          pendingParams = [];
          lines.push(`        call    ${ins.arg1}`);
          if (ins.dest) {
            lines.push(`        movq    %rax, ${getOffset(ins.dest)}(%rbp)`);
          }
          break;
        case 'IR_PRINT':
          loadOpX86(ins.arg1, '%rdi');
          lines.push(
            ins.arg1?.startsWith('"')
              ? '        call    aksum_println'
              : '        call    aksum_print_int',
          );
          break;
        case 'IR_LABEL':
          lines.push(`.${ins.dest}:`);
          break;
        case 'IR_JMP':
          lines.push(`        jmp     .${ins.dest}`);
          break;
        case 'IR_JZ':
          loadOpX86(ins.arg1, '%rax');
          lines.push('        cmpq    $0, %rax');
          lines.push(`        je      .${ins.dest}`);
          break;
        case 'IR_RETURN':
          loadOpX86(ins.dest, '%rax');
          lines.push('        leave');
          lines.push('        ret');
          break;
      }
    }
    return lines.join('\n');
  }

  if (arch === 'arm64') {
    lines.push('        .section __TEXT,__text,regular,pure_instructions');
    lines.push('        .p2align 2\n');
    const loadOpArm = (op: string | undefined, reg: string) => {
      if (!op) return;
      if (isNumericLiteral(op)) {
        lines.push(`        mov     ${reg}, #${op}`);
      } else if (op.startsWith('"')) {
        const lbl = registerString(op);
        lines.push(`        adrp    ${reg}, ${lbl}@PAGE`);
        lines.push(`        add     ${reg}, ${reg}, ${lbl}@PAGEOFF`);
      } else {
        const off = Math.abs(getOffset(op));
        lines.push(`        ldr     ${reg}, [sp, #${off}]`);
      }
    };

    let pendingParams: string[] = [];

    for (const ins of ir.instructions) {
      switch (ins.opcode) {
        case 'IR_FUNC_START': {
          stackVars.clear();
          stackOffset = 0;
          pendingParams = [];
          const fnName = ins.dest === 'ዋና' ? '_main' : `_${ins.dest}`;
          lines.push(`        .globl ${fnName}`);
          lines.push(`${fnName}:`);
          lines.push('        stp     x29, x30, [sp, #-128]!');
          lines.push('        mov     x29, sp');
          break;
        }
        case 'IR_FUNC_END':
          lines.push('        ldp     x29, x30, [sp], #128');
          lines.push('        ret\n');
          break;
        case 'IR_ASSIGN':
          if (ins.dest) {
            loadOpArm(ins.arg1, 'x0');
            lines.push(`        str     x0, [sp, #${Math.abs(getOffset(ins.dest))}]`);
          }
          break;
        case 'IR_ADD':
        case 'IR_SUB':
        case 'IR_MUL':
        case 'IR_DIV':
        case 'IR_BIT_AND':
        case 'IR_BIT_OR':
        case 'IR_BIT_XOR':
        case 'IR_SHL':
        case 'IR_SHR': {
          if (!ins.dest) break;
          loadOpArm(ins.arg1, 'x0');
          loadOpArm(ins.arg2, 'x1');
          const opMap: Record<string, string> = {
            IR_ADD: 'add',
            IR_SUB: 'sub',
            IR_MUL: 'mul',
            IR_DIV: 'sdiv',
            IR_BIT_AND: 'and',
            IR_BIT_OR: 'orr',
            IR_BIT_XOR: 'eor',
            IR_SHL: 'lsl',
            IR_SHR: 'asr',
          };
          lines.push(`        ${opMap[ins.opcode]}     x0, x0, x1`);
          lines.push(`        str     x0, [sp, #${Math.abs(getOffset(ins.dest))}]`);
          break;
        }
        case 'IR_MOD':
          if (ins.dest) {
            loadOpArm(ins.arg1, 'x0');
            loadOpArm(ins.arg2, 'x1');
            lines.push('        sdiv    x2, x0, x1');
            lines.push('        msub    x0, x2, x1, x0');
            lines.push(`        str     x0, [sp, #${Math.abs(getOffset(ins.dest))}]`);
          }
          break;
        case 'IR_EQ':
        case 'IR_NEQ':
        case 'IR_LT':
        case 'IR_LTE':
        case 'IR_GT':
        case 'IR_GTE':
          if (ins.dest) {
            const condMap: Record<string, string> = {
              IR_EQ: 'eq',
              IR_NEQ: 'ne',
              IR_LT: 'lt',
              IR_LTE: 'le',
              IR_GT: 'gt',
              IR_GTE: 'ge',
            };
            loadOpArm(ins.arg1, 'x0');
            loadOpArm(ins.arg2, 'x1');
            lines.push('        cmp     x0, x1');
            lines.push(`        cset    x0, ${condMap[ins.opcode]}`);
            lines.push(`        str     x0, [sp, #${Math.abs(getOffset(ins.dest))}]`);
          }
          break;
        case 'IR_NEG':
          if (ins.dest) {
            loadOpArm(ins.arg1, 'x0');
            lines.push('        neg     x0, x0');
            lines.push(`        str     x0, [sp, #${Math.abs(getOffset(ins.dest))}]`);
          }
          break;
        case 'IR_PARAM':
          if (ins.arg1) pendingParams.push(ins.arg1);
          break;
        case 'IR_CALL':
          pendingParams.slice(0, 8).forEach((p, idx) => {
            loadOpArm(p, `x${idx}`);
          });
          pendingParams = [];
          lines.push(`        bl      _${ins.arg1}`);
          if (ins.dest) {
            lines.push(`        str     x0, [sp, #${Math.abs(getOffset(ins.dest))}]`);
          }
          break;
        case 'IR_PRINT':
          loadOpArm(ins.arg1, 'x0');
          lines.push(
            ins.arg1?.startsWith('"')
              ? '        bl      _aksum_println'
              : '        bl      _aksum_print_int',
          );
          break;
        case 'IR_LABEL':
          lines.push(`.${ins.dest}:`);
          break;
        case 'IR_JMP':
          lines.push(`        b       .${ins.dest}`);
          break;
        case 'IR_JZ':
          loadOpArm(ins.arg1, 'x0');
          lines.push(`        cbz     x0, .${ins.dest}`);
          break;
        case 'IR_RETURN':
          loadOpArm(ins.dest, 'x0');
          lines.push('        ldp     x29, x30, [sp], #128');
          lines.push('        ret');
          break;
        default:
          break;
      }
    }
    return lines.join('\n');
  }

  // riscv64
  lines.push('        .section .text');
  lines.push('        .align 2\n');
  const loadOpRiscv = (op: string | undefined, reg: string) => {
    if (!op) return;
    if (isNumericLiteral(op)) {
      lines.push(`        li      ${reg}, ${op}`);
    } else if (op.startsWith('"')) {
      const lbl = registerString(op);
      lines.push(`        la      ${reg}, ${lbl}`);
    } else {
      const off = Math.abs(getOffset(op));
      lines.push(`        ld      ${reg}, ${off}(sp)`);
    }
  };

  let pendingParams: string[] = [];

  for (const ins of ir.instructions) {
    switch (ins.opcode) {
      case 'IR_FUNC_START': {
        stackVars.clear();
        stackOffset = 0;
        pendingParams = [];
        const fnName = ins.dest === 'ዋና' ? 'main' : ins.dest;
        lines.push(`        .globl ${fnName}`);
        lines.push(`${fnName}:`);
        lines.push('        addi    sp, sp, -128');
        lines.push('        sd      ra, 120(sp)');
        lines.push('        sd      s0, 112(sp)');
        break;
      }
      case 'IR_FUNC_END':
        lines.push('        ld      ra, 120(sp)');
        lines.push('        ld      s0, 112(sp)');
        lines.push('        addi    sp, sp, 128');
        lines.push('        ret\n');
        break;
      case 'IR_ASSIGN':
        if (ins.dest) {
          loadOpRiscv(ins.arg1, 'a0');
          lines.push(`        sd      a0, ${Math.abs(getOffset(ins.dest))}(sp)`);
        }
        break;
      case 'IR_ADD':
      case 'IR_SUB':
      case 'IR_MUL':
      case 'IR_DIV':
      case 'IR_MOD':
      case 'IR_BIT_AND':
      case 'IR_BIT_OR':
      case 'IR_BIT_XOR':
      case 'IR_SHL':
      case 'IR_SHR': {
        if (!ins.dest) break;
        loadOpRiscv(ins.arg1, 'a0');
        loadOpRiscv(ins.arg2, 'a1');
        const opMap: Record<string, string> = {
          IR_ADD: 'add',
          IR_SUB: 'sub',
          IR_MUL: 'mul',
          IR_DIV: 'div',
          IR_MOD: 'rem',
          IR_BIT_AND: 'and',
          IR_BIT_OR: 'or',
          IR_BIT_XOR: 'xor',
          IR_SHL: 'sll',
          IR_SHR: 'sra',
        };
        lines.push(`        ${opMap[ins.opcode]}     a0, a0, a1`);
        lines.push(`        sd      a0, ${Math.abs(getOffset(ins.dest))}(sp)`);
        break;
      }
      case 'IR_EQ':
      case 'IR_NEQ':
      case 'IR_LT':
      case 'IR_LTE':
      case 'IR_GT':
      case 'IR_GTE':
        if (ins.dest) {
          loadOpRiscv(ins.arg1, 'a0');
          loadOpRiscv(ins.arg2, 'a1');
          if (ins.opcode === 'IR_EQ') {
            lines.push('        sub     a0, a0, a1');
            lines.push('        seqz    a0, a0');
          } else if (ins.opcode === 'IR_NEQ') {
            lines.push('        sub     a0, a0, a1');
            lines.push('        snez    a0, a0');
          } else if (ins.opcode === 'IR_LT') {
            lines.push('        slt     a0, a0, a1');
          } else if (ins.opcode === 'IR_GT') {
            lines.push('        slt     a0, a1, a0');
          } else if (ins.opcode === 'IR_LTE') {
            lines.push('        slt     a0, a1, a0');
            lines.push('        xori    a0, a0, 1');
          } else {
            lines.push('        slt     a0, a0, a1');
            lines.push('        xori    a0, a0, 1');
          }
          lines.push(`        sd      a0, ${Math.abs(getOffset(ins.dest))}(sp)`);
        }
        break;
      case 'IR_NEG':
        if (ins.dest) {
          loadOpRiscv(ins.arg1, 'a0');
          lines.push('        neg     a0, a0');
          lines.push(`        sd      a0, ${Math.abs(getOffset(ins.dest))}(sp)`);
        }
        break;
      case 'IR_PARAM':
        if (ins.arg1) pendingParams.push(ins.arg1);
        break;
      case 'IR_CALL':
        pendingParams.slice(0, 8).forEach((p, idx) => {
          loadOpRiscv(p, `a${idx}`);
        });
        pendingParams = [];
        lines.push(`        call    ${ins.arg1}`);
        if (ins.dest) {
          lines.push(`        sd      a0, ${Math.abs(getOffset(ins.dest))}(sp)`);
        }
        break;
      case 'IR_PRINT':
        loadOpRiscv(ins.arg1, 'a0');
        lines.push(
          ins.arg1?.startsWith('"')
            ? '        call    aksum_println'
            : '        call    aksum_print_int',
        );
        break;
      case 'IR_LABEL':
        lines.push(`.${ins.dest}:`);
        break;
      case 'IR_JMP':
        lines.push(`        j       .${ins.dest}`);
        break;
      case 'IR_JZ':
        loadOpRiscv(ins.arg1, 'a0');
        lines.push(`        beqz    a0, .${ins.dest}`);
        break;
      case 'IR_RETURN':
        loadOpRiscv(ins.dest, 'a0');
        lines.push('        ld      ra, 120(sp)');
        lines.push('        ld      s0, 112(sp)');
        lines.push('        addi    sp, sp, 128');
        lines.push('        ret');
        break;
      default:
        break;
    }
  }
  return lines.join('\n');
}
