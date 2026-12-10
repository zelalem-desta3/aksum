export enum TokenType {
  EOF = 'EOF',
  ERROR = 'ERROR',

  // Keywords
  KW_IF = 'KW_IF',
  KW_ELSE = 'KW_ELSE',
  KW_FOR = 'KW_FOR',
  KW_WHILE = 'KW_WHILE',
  KW_RETURN = 'KW_RETURN',
  KW_FUNC = 'KW_FUNC',
  KW_STRUCT = 'KW_STRUCT',
  KW_VAR = 'KW_VAR',
  KW_CONST = 'KW_CONST',
  KW_TYPE = 'KW_TYPE',
  KW_ENUM = 'KW_ENUM',
  KW_UNION = 'KW_UNION',
  KW_BREAK = 'KW_BREAK',
  KW_CONTINUE = 'KW_CONTINUE',
  KW_SWITCH = 'KW_SWITCH',
  KW_CASE = 'KW_CASE',
  KW_DEFAULT = 'KW_DEFAULT',
  KW_TRUE = 'KW_TRUE',
  KW_FALSE = 'KW_FALSE',
  KW_VOID = 'KW_VOID',
  KW_DEFER = 'KW_DEFER',
  KW_IMPORT = 'KW_IMPORT',
  KW_DATA = 'KW_DATA',
  KW_MUT = 'KW_MUT',
  KW_AS = 'KW_AS',
  KW_WITH = 'KW_WITH',
  KW_IN = 'KW_IN',
  KW_OUT = 'KW_OUT',

  // Literals & Identifiers
  IDENTIFIER = 'IDENTIFIER',
  INTEGER = 'INTEGER',
  FLOAT = 'FLOAT',
  STRING = 'STRING',
  CHAR = 'CHAR',

  // Operators
  PLUS = '+',
  MINUS = '-',
  STAR = '*',
  SLASH = '/',
  PERCENT = '%',
  AMPERSAND = '&',
  PIPE = '|',
  CARET = '^',
  TILDE = '~',
  LESS = '<',
  GREATER = '>',
  EQUAL = '=',
  BANG = '!',
  PLUS_EQUAL = '+=',
  MINUS_EQUAL = '-=',
  STAR_EQUAL = '*=',
  SLASH_EQUAL = '/=',
  PERCENT_EQUAL = '%=',
  LESS_LESS = '<<',
  GREATER_GREATER = '>>',
  LESS_EQUAL = '<=',
  GREATER_EQUAL = '>=',
  EQUAL_EQUAL = '==',
  BANG_EQUAL = '!=',
  LOGICAL_AND = '&&',
  LOGICAL_OR = '||',

  // Punctuation
  ARROW = '->',
  DOT = '.',
  DOT_DOT = '..',
  DOT_DOT_EQUAL = '..=',
  COLON = ':',
  SEMICOLON = ';',
  COMMA = ',',
  LPAREN = '(',
  RPAREN = ')',
  LBRACE = '{',
  RBRACE = '}',
  LBRACKET = '[',
  RBRACKET = ']',
}

export interface Token {
  type: TokenType;
  lexeme: string;
  line: number;
  column: number;
  position: number;
  intValue?: number;
  floatValue?: number;
  stringValue?: string;
  charValue?: string;
  boolValue?: boolean;
  isGeezKeyword?: boolean;
}

export type DataType =
  | 'void'
  | 'i32'
  | 'f64'
  | 'string'
  | 'bool'
  | 'char'
  | 'array'
  | 'struct';

export interface Parameter {
  name: string;
  paramType: DataType;
  line: number;
  column: number;
}

export interface StructFieldDef {
  name: string;
  fieldType: DataType;
  line: number;
  column: number;
}

export interface SwitchCase {
  value: ASTNode | null; // null represents default
  statements: ASTNode[];
  line: number;
  column: number;
}

export type ASTNode =
  | {
      kind: 'Program';
      imports: string[];
      structs: StructDeclNode[];
      enums: EnumDeclNode[];
      functions: FunctionNode[];
      statements: ASTNode[];
    }
  | FunctionNode
  | StructDeclNode
  | EnumDeclNode
  | {
      kind: 'Block';
      statements: ASTNode[];
    }
  | {
      kind: 'VarDecl';
      name: string;
      declaredType?: DataType;
      init: ASTNode | null;
      isMutable: boolean;
      line: number;
      column: number;
    }
  | {
      kind: 'Assign';
      target:
        | { kind: 'VarTarget'; name: string }
        | { kind: 'IndexTarget'; array: ASTNode; index: ASTNode }
        | { kind: 'MemberTarget'; object: ASTNode; property: string };
      operator: '=' | '+=' | '-=' | '*=' | '/=';
      expr: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'Return';
      expr: ASTNode | null;
      line: number;
      column: number;
    }
  | {
      kind: 'Defer';
      statement: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'If';
      condition: ASTNode;
      thenBranch: ASTNode;
      elseBranch: ASTNode | null;
      line: number;
      column: number;
    }
  | {
      kind: 'While';
      condition: ASTNode;
      body: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'For';
      init: ASTNode | null;
      condition: ASTNode | null;
      update: ASTNode | null;
      body: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'ForIn';
      variable: string;
      iterable: ASTNode;
      rangeEnd?: ASTNode;
      inclusive?: boolean;
      body: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'Switch';
      discriminant: ASTNode;
      cases: SwitchCase[];
      line: number;
      column: number;
    }
  | {
      kind: 'Break';
      line: number;
      column: number;
    }
  | {
      kind: 'Continue';
      line: number;
      column: number;
    }
  | {
      kind: 'Call';
      callee: string;
      args: ASTNode[];
      line: number;
      column: number;
    }
  | {
      kind: 'ArrayLiteral';
      elements: ASTNode[];
      line: number;
      column: number;
    }
  | {
      kind: 'IndexExpr';
      object: ASTNode;
      index: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'StructLiteral';
      structName: string;
      fields: Array<{ name: string; value: ASTNode }>;
      line: number;
      column: number;
    }
  | {
      kind: 'MemberExpr';
      object: ASTNode;
      property: string;
      line: number;
      column: number;
    }
  | {
      kind: 'BinaryOp';
      left: ASTNode;
      right: ASTNode;
      op: string;
      line: number;
      column: number;
    }
  | {
      kind: 'UnaryOp';
      op: string;
      operand: ASTNode;
      line: number;
      column: number;
    }
  | {
      kind: 'Integer';
      value: number;
      line: number;
      column: number;
    }
  | {
      kind: 'Float';
      value: number;
      line: number;
      column: number;
    }
  | {
      kind: 'String';
      value: string;
      line: number;
      column: number;
    }
  | {
      kind: 'Char';
      value: string;
      line: number;
      column: number;
    }
  | {
      kind: 'Bool';
      value: boolean;
      line: number;
      column: number;
    }
  | {
      kind: 'Identifier';
      name: string;
      line: number;
      column: number;
    };

export interface FunctionNode {
  kind: 'Function';
  name: string;
  params: Parameter[];
  returnType: DataType;
  body: Extract<ASTNode, { kind: 'Block' }>;
  line: number;
  column: number;
}

export interface StructDeclNode {
  kind: 'StructDecl';
  name: string;
  fields: StructFieldDef[];
  line: number;
  column: number;
}

export interface EnumDeclNode {
  kind: 'EnumDecl';
  name: string;
  variants: string[];
  line: number;
  column: number;
}

export interface Diagnostic {
  severity: 'error' | 'warning';
  stage: 'lexer' | 'parser' | 'semantic' | 'ir' | 'runtime';
  line: number;
  column: number;
  message: string;
}

export interface SymbolEntry {
  name: string;
  type: DataType | string;
  isMutable: boolean;
  isInitialized: boolean;
  scope: string;
  line: number;
}

export type IROpcode =
  | 'IR_FUNC_START'
  | 'IR_FUNC_END'
  | 'IR_ASSIGN'
  | 'IR_ADD'
  | 'IR_SUB'
  | 'IR_MUL'
  | 'IR_DIV'
  | 'IR_MOD'
  | 'IR_BIT_AND'
  | 'IR_BIT_OR'
  | 'IR_BIT_XOR'
  | 'IR_SHL'
  | 'IR_SHR'
  | 'IR_EQ'
  | 'IR_NEQ'
  | 'IR_LT'
  | 'IR_LTE'
  | 'IR_GT'
  | 'IR_GTE'
  | 'IR_NEG'
  | 'IR_NOT'
  | 'IR_BIT_NOT'
  | 'IR_LABEL'
  | 'IR_JMP'
  | 'IR_JZ'
  | 'IR_PARAM'
  | 'IR_CALL'
  | 'IR_PRINT'
  | 'IR_RETURN';

export interface IRInstruction {
  opcode: IROpcode;
  dest?: string;
  arg1?: string;
  arg2?: string;
}

export interface IRProgram {
  instructions: IRInstruction[];
  tempCounter: number;
  labelCounter: number;
}

export type TargetArch = 'x86_64' | 'arm64' | 'riscv64';

export interface OptimizationFlags {
  constantFolding: boolean;
  deadCodeElimination: boolean;
}

export interface CompileResult {
  tokens: Token[];
  ast: Extract<ASTNode, { kind: 'Program' }> | null;
  symbols: SymbolEntry[];
  ir: IRProgram | null;
  irText: string;
  optimizedIr: IRProgram | null;
  optimizedIrText: string;
  assembly: string;
  diagnostics: Diagnostic[];
  stdout: string[];
  exitCode: number | null;
  success: boolean;
  durationMs: number;
}
