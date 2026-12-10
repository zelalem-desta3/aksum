import {
  ASTNode,
  DataType,
  Diagnostic,
  EnumDeclNode,
  FunctionNode,
  Parameter,
  StructDeclNode,
  StructFieldDef,
  SwitchCase,
  Token,
  TokenType,
} from './types';

function mapTypeName(lexeme: string, aliases: Map<string, DataType>): DataType {
  const aliased = aliases.get(lexeme);
  if (aliased) return aliased;

  switch (lexeme) {
    case 'int':
    case 'int32':
    case 'int64':
    case 'i32':
    case 'i64':
    case 'ኢ32':
    case 'ቁጥር':
      return 'i32';
    case 'float':
    case 'f64':
    case 'double':
    case 'ነጥብ':
      return 'f64';
    case 'str':
    case 'string':
    case 'ጽሑፍ':
      return 'string';
    case 'char':
    case 'ቁምፊ':
      return 'char';
    case 'bool':
    case 'እውነት_ሐሰት':
      return 'bool';
    case 'void':
    case 'ባዶ':
      return 'void';
    default:
      return 'struct';
  }
}

export function parse(tokens: Token[]): {
  ast: Extract<ASTNode, { kind: 'Program' }>;
  diagnostics: Diagnostic[];
} {
  const diagnostics: Diagnostic[] = [];
  const typeAliases = new Map<string, DataType>();
  let current = 0;

  const peek = (offset = 0): Token =>
    tokens[Math.min(current + offset, tokens.length - 1)];
  const previous = (): Token => tokens[Math.max(0, current - 1)];
  const isAtEnd = (): boolean => peek().type === TokenType.EOF;

  const advance = (): Token => {
    if (!isAtEnd()) current++;
    return previous();
  };

  const check = (type: TokenType): boolean => {
    if (isAtEnd()) return false;
    return peek().type === type;
  };

  const match = (...types: TokenType[]): boolean => {
    for (const t of types) {
      if (check(t)) {
        advance();
        return true;
      }
    }
    return false;
  };

  const consume = (type: TokenType, message: string): Token | null => {
    if (check(type)) return advance();
    const tok = peek();
    diagnostics.push({
      severity: 'error',
      stage: 'parser',
      line: tok.line,
      column: tok.column,
      message,
    });
    return null;
  };

  const consumeOptionalSemicolon = () => {
    while (match(TokenType.SEMICOLON)) {
      // allow optional semicolons
    }
  };

  const parseTypeAnnotation = (): DataType => {
    if (match(TokenType.KW_VOID)) return 'void';
    if (match(TokenType.LBRACKET)) {
      if (!check(TokenType.RBRACKET)) {
        parseTypeAnnotation();
      }
      consume(TokenType.RBRACKET, "']' ተጠበቀ (Expected ']')");
      return 'array';
    }
    if (match(TokenType.IDENTIFIER)) {
      return mapTypeName(previous().lexeme, typeAliases);
    }
    const tok = peek();
    diagnostics.push({
      severity: 'error',
      stage: 'parser',
      line: tok.line,
      column: tok.column,
      message: 'የአይነት ስም ተጠበቀ (Expected type name)',
    });
    return 'i32';
  };

  const parseExpression = (): ASTNode => parseOr();

  const parseOr = (): ASTNode => {
    let expr = parseAnd();
    while (match(TokenType.LOGICAL_OR)) {
      const opTok = previous();
      const right = parseAnd();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: '||',
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseAnd = (): ASTNode => {
    let expr = parseBitOr();
    while (match(TokenType.LOGICAL_AND)) {
      const opTok = previous();
      const right = parseBitOr();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: '&&',
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseBitOr = (): ASTNode => {
    let expr = parseBitXor();
    while (match(TokenType.PIPE)) {
      const opTok = previous();
      const right = parseBitXor();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: '|',
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseBitXor = (): ASTNode => {
    let expr = parseBitAnd();
    while (match(TokenType.CARET)) {
      const opTok = previous();
      const right = parseBitAnd();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: '^',
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseBitAnd = (): ASTNode => {
    let expr = parseEquality();
    while (match(TokenType.AMPERSAND)) {
      const opTok = previous();
      const right = parseEquality();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: '&',
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseEquality = (): ASTNode => {
    let expr = parseComparison();
    while (match(TokenType.EQUAL_EQUAL, TokenType.BANG_EQUAL)) {
      const opTok = previous();
      const right = parseComparison();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: opTok.lexeme,
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseComparison = (): ASTNode => {
    let expr = parseShift();
    while (
      match(
        TokenType.LESS,
        TokenType.LESS_EQUAL,
        TokenType.GREATER,
        TokenType.GREATER_EQUAL,
      )
    ) {
      const opTok = previous();
      const right = parseShift();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: opTok.lexeme,
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseShift = (): ASTNode => {
    let expr = parseAddition();
    while (match(TokenType.LESS_LESS, TokenType.GREATER_GREATER)) {
      const opTok = previous();
      const right = parseAddition();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: opTok.lexeme,
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseAddition = (): ASTNode => {
    let expr = parseMultiplication();
    while (match(TokenType.PLUS, TokenType.MINUS)) {
      const opTok = previous();
      const right = parseMultiplication();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: opTok.lexeme,
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseMultiplication = (): ASTNode => {
    let expr = parseUnary();
    while (match(TokenType.STAR, TokenType.SLASH, TokenType.PERCENT)) {
      const opTok = previous();
      const right = parseUnary();
      expr = {
        kind: 'BinaryOp',
        left: expr,
        right,
        op: opTok.lexeme,
        line: opTok.line,
        column: opTok.column,
      };
    }
    return expr;
  };

  const parseUnary = (): ASTNode => {
    if (match(TokenType.MINUS, TokenType.BANG, TokenType.TILDE)) {
      const opTok = previous();
      const operand = parseUnary();
      return {
        kind: 'UnaryOp',
        op: opTok.lexeme,
        operand,
        line: opTok.line,
        column: opTok.column,
      };
    }
    return parsePostfix();
  };

  const parsePostfix = (): ASTNode => {
    let expr = parsePrimary();

    while (true) {
      if (match(TokenType.LBRACKET)) {
        const tok = previous();
        const index = parseExpression();
        consume(TokenType.RBRACKET, "']' ተጠበቀ (Expected ']')");
        expr = {
          kind: 'IndexExpr',
          object: expr,
          index,
          line: tok.line,
          column: tok.column,
        };
      } else if (match(TokenType.DOT)) {
        const dotTok = previous();
        const propTok = consume(
          TokenType.IDENTIFIER,
          'የመስክ ስም ተጠበቀ (Expected property name)',
        );
        expr = {
          kind: 'MemberExpr',
          object: expr,
          property: propTok?.lexeme ?? '',
          line: dotTok.line,
          column: dotTok.column,
        };
      } else {
        break;
      }
    }

    return expr;
  };

  const isStructLiteralAhead = (): boolean => {
    if (!check(TokenType.LBRACE)) return false;
    const t1 = peek(1);
    const t2 = peek(2);
    if (t1.type === TokenType.RBRACE) return true;
    if (t1.type === TokenType.IDENTIFIER && t2.type === TokenType.COLON) {
      return true;
    }
    return false;
  };

  const parsePrimary = (): ASTNode => {
    if (match(TokenType.INTEGER)) {
      const tok = previous();
      return {
        kind: 'Integer',
        value: tok.intValue ?? 0,
        line: tok.line,
        column: tok.column,
      };
    }

    if (match(TokenType.FLOAT)) {
      const tok = previous();
      return {
        kind: 'Float',
        value: tok.floatValue ?? 0,
        line: tok.line,
        column: tok.column,
      };
    }

    if (match(TokenType.STRING)) {
      const tok = previous();
      return {
        kind: 'String',
        value: tok.stringValue ?? '',
        line: tok.line,
        column: tok.column,
      };
    }

    if (match(TokenType.CHAR)) {
      const tok = previous();
      return {
        kind: 'Char',
        value: tok.charValue ?? '',
        line: tok.line,
        column: tok.column,
      };
    }

    if (match(TokenType.KW_TRUE, TokenType.KW_FALSE)) {
      const tok = previous();
      return {
        kind: 'Bool',
        value: tok.type === TokenType.KW_TRUE,
        line: tok.line,
        column: tok.column,
      };
    }

    if (match(TokenType.LBRACKET)) {
      const tok = previous();
      const elements: ASTNode[] = [];
      if (!check(TokenType.RBRACKET)) {
        do {
          elements.push(parseExpression());
        } while (match(TokenType.COMMA));
      }
      consume(TokenType.RBRACKET, "']' ተጠበቀ (Expected ']')");
      return {
        kind: 'ArrayLiteral',
        elements,
        line: tok.line,
        column: tok.column,
      };
    }

    if (match(TokenType.IDENTIFIER)) {
      const idTok = previous();
      if (match(TokenType.LPAREN)) {
        const args: ASTNode[] = [];
        if (!check(TokenType.RPAREN)) {
          do {
            args.push(parseExpression());
          } while (match(TokenType.COMMA));
        }
        consume(TokenType.RPAREN, "')' ተጠበቀ (Expected ')')");
        return {
          kind: 'Call',
          callee: idTok.lexeme,
          args,
          line: idTok.line,
          column: idTok.column,
        };
      }
      if (isStructLiteralAhead()) {
        advance(); // '{'
        const fields: Array<{ name: string; value: ASTNode }> = [];
        if (!check(TokenType.RBRACE)) {
          do {
            if (check(TokenType.RBRACE)) break;
            const fname = consume(
              TokenType.IDENTIFIER,
              'የመስክ ስም ተጠበቀ (Expected field name)',
            );
            consume(TokenType.COLON, "':' ተጠበቀ (Expected ':')");
            const val = parseExpression();
            if (fname) fields.push({ name: fname.lexeme, value: val });
          } while (match(TokenType.COMMA));
        }
        consume(TokenType.RBRACE, "'}' ተጠበቀ (Expected '}')");
        return {
          kind: 'StructLiteral',
          structName: idTok.lexeme,
          fields,
          line: idTok.line,
          column: idTok.column,
        };
      }
      return {
        kind: 'Identifier',
        name: idTok.lexeme,
        line: idTok.line,
        column: idTok.column,
      };
    }

    if (match(TokenType.LPAREN)) {
      const expr = parseExpression();
      consume(TokenType.RPAREN, "')' ተጠበቀ (Expected ')')");
      return expr;
    }

    const tok = peek();
    diagnostics.push({
      severity: 'error',
      stage: 'parser',
      line: tok.line,
      column: tok.column,
      message: `ያልተጠበቀ ምልክት '${tok.lexeme || 'EOF'}' (Unexpected token)`,
    });
    if (!isAtEnd()) advance();
    return {
      kind: 'Integer',
      value: 0,
      line: tok.line,
      column: tok.column,
    };
  };

  const parseBlock = (): Extract<ASTNode, { kind: 'Block' }> => {
    const statements: ASTNode[] = [];
    while (!check(TokenType.RBRACE) && !isAtEnd()) {
      const stmt = parseStatement();
      if (stmt) statements.push(stmt);
      consumeOptionalSemicolon();
    }
    consume(TokenType.RBRACE, "'}' ተጠበቀ (Expected '}')");
    return { kind: 'Block', statements };
  };

  const parseVarDecl = (
    kwTok: Token,
    requireSemi = true,
  ): Extract<ASTNode, { kind: 'VarDecl' }> => {
    const isMutable = kwTok.type === TokenType.KW_VAR;
    const nameTok = consume(
      TokenType.IDENTIFIER,
      'የተለዋዋጭ ስም ተጠበቀ (Expected variable name)',
    );
    let declaredType: DataType | undefined;
    if (match(TokenType.COLON)) {
      declaredType = parseTypeAnnotation();
    }
    let init: ASTNode | null = null;
    if (match(TokenType.EQUAL)) {
      init = parseExpression();
    }
    if (requireSemi) consumeOptionalSemicolon();
    return {
      kind: 'VarDecl',
      name: nameTok?.lexeme ?? '_unnamed',
      declaredType,
      init,
      isMutable,
      line: kwTok.line,
      column: kwTok.column,
    };
  };

  const parseSimpleAssignmentOrExpr = (): ASTNode => {
    const expr = parseExpression();
    if (
      match(
        TokenType.EQUAL,
        TokenType.PLUS_EQUAL,
        TokenType.MINUS_EQUAL,
        TokenType.STAR_EQUAL,
        TokenType.SLASH_EQUAL,
      )
    ) {
      const opTok = previous();
      const rhs = parseExpression();
      if (expr.kind === 'Identifier') {
        return {
          kind: 'Assign',
          target: { kind: 'VarTarget', name: expr.name },
          operator: opTok.lexeme as '=' | '+=' | '-=' | '*=' | '/=',
          expr: rhs,
          line: expr.line,
          column: expr.column,
        };
      }
      if (expr.kind === 'IndexExpr') {
        return {
          kind: 'Assign',
          target: {
            kind: 'IndexTarget',
            array: expr.object,
            index: expr.index,
          },
          operator: opTok.lexeme as '=' | '+=' | '-=' | '*=' | '/=',
          expr: rhs,
          line: expr.line,
          column: expr.column,
        };
      }
      if (expr.kind === 'MemberExpr') {
        return {
          kind: 'Assign',
          target: {
            kind: 'MemberTarget',
            object: expr.object,
            property: expr.property,
          },
          operator: opTok.lexeme as '=' | '+=' | '-=' | '*=' | '/=',
          expr: rhs,
          line: expr.line,
          column: expr.column,
        };
      }
      diagnostics.push({
        severity: 'error',
        stage: 'parser',
        line: opTok.line,
        column: opTok.column,
        message: 'ትክክለኛ የምደባ ዒላማ አይደለም (Invalid assignment target)',
      });
    }
    return expr;
  };

  const parseForStatement = (forTok: Token): ASTNode => {
    const hasParen = match(TokenType.LPAREN);

    // Range/Iterable form: for i in 0..10 { ... } OR ለ i ውስጥ 0..10 { ... }
    if (check(TokenType.IDENTIFIER) && peek(1).type === TokenType.KW_IN) {
      const varTok = advance();
      advance(); // consume 'in' / 'ውስጥ'
      const iterable = parseExpression();
      let rangeEnd: ASTNode | undefined;
      let inclusive = false;
      if (match(TokenType.DOT_DOT, TokenType.DOT_DOT_EQUAL)) {
        inclusive = previous().type === TokenType.DOT_DOT_EQUAL;
        rangeEnd = parseExpression();
      }
      if (hasParen) consume(TokenType.RPAREN, "')' ተጠበቀ (Expected ')')");
      consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
      const body = parseBlock();
      return {
        kind: 'ForIn',
        variable: varTok.lexeme,
        iterable,
        rangeEnd,
        inclusive,
        body,
        line: forTok.line,
        column: forTok.column,
      };
    }

    // C-style for(init; cond; update) { ... }
    let init: ASTNode | null = null;
    if (!check(TokenType.SEMICOLON)) {
      if (match(TokenType.KW_VAR, TokenType.KW_CONST)) {
        init = parseVarDecl(previous(), false);
      } else {
        init = parseSimpleAssignmentOrExpr();
      }
    }
    consume(TokenType.SEMICOLON, "';' ተጠበቀ በ'ለ'/'for' ውስጥ (Expected ';')");

    let condition: ASTNode | null = null;
    if (!check(TokenType.SEMICOLON)) {
      condition = parseExpression();
    }
    consume(TokenType.SEMICOLON, "';' ተጠበቀ በ'ለ'/'for' ውስጥ (Expected ';')");

    let update: ASTNode | null = null;
    if (!check(TokenType.LBRACE) && !(hasParen && check(TokenType.RPAREN))) {
      update = parseSimpleAssignmentOrExpr();
    }
    if (hasParen) consume(TokenType.RPAREN, "')' ተጠበቀ (Expected ')')");
    consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
    const body = parseBlock();

    return {
      kind: 'For',
      init,
      condition,
      update,
      body,
      line: forTok.line,
      column: forTok.column,
    };
  };

  const parseSwitchStatement = (switchTok: Token): ASTNode => {
    const discriminant = parseExpression();
    consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
    const cases: SwitchCase[] = [];

    while (!check(TokenType.RBRACE) && !isAtEnd()) {
      if (match(TokenType.KW_CASE)) {
        const caseTok = previous();
        const value = parseExpression();
        consume(TokenType.COLON, "':' ተጠበቀ (Expected ':')");
        const stmts: ASTNode[] = [];
        if (match(TokenType.LBRACE)) {
          stmts.push(parseBlock());
        } else {
          while (
            !check(TokenType.KW_CASE) &&
            !check(TokenType.KW_DEFAULT) &&
            !check(TokenType.RBRACE) &&
            !isAtEnd()
          ) {
            const s = parseStatement();
            if (s) stmts.push(s);
            consumeOptionalSemicolon();
          }
        }
        cases.push({
          value,
          statements: stmts,
          line: caseTok.line,
          column: caseTok.column,
        });
      } else if (match(TokenType.KW_DEFAULT)) {
        const defTok = previous();
        consume(TokenType.COLON, "':' ተጠበቀ (Expected ':')");
        const stmts: ASTNode[] = [];
        if (match(TokenType.LBRACE)) {
          stmts.push(parseBlock());
        } else {
          while (
            !check(TokenType.KW_CASE) &&
            !check(TokenType.KW_DEFAULT) &&
            !check(TokenType.RBRACE) &&
            !isAtEnd()
          ) {
            const s = parseStatement();
            if (s) stmts.push(s);
            consumeOptionalSemicolon();
          }
        }
        cases.push({
          value: null,
          statements: stmts,
          line: defTok.line,
          column: defTok.column,
        });
      } else {
        const tok = peek();
        diagnostics.push({
          severity: 'error',
          stage: 'parser',
          line: tok.line,
          column: tok.column,
          message: "'ጉዳይ'/'case' ወይም 'ነባሪ'/'default' ተጠበቀ",
        });
        advance();
      }
    }

    consume(TokenType.RBRACE, "'}' ተጠበቀ (Expected '}')");
    return {
      kind: 'Switch',
      discriminant,
      cases,
      line: switchTok.line,
      column: switchTok.column,
    };
  };

  const parseStatement = (): ASTNode | null => {
    if (match(TokenType.KW_VAR, TokenType.KW_CONST)) {
      return parseVarDecl(previous());
    }

    if (match(TokenType.KW_RETURN)) {
      const retTok = previous();
      let expr: ASTNode | null = null;
      if (
        !check(TokenType.SEMICOLON) &&
        !check(TokenType.RBRACE) &&
        !isAtEnd()
      ) {
        const nextTok = peek();
        if (
          nextTok.line === retTok.line ||
          (nextTok.type !== TokenType.KW_VAR &&
            nextTok.type !== TokenType.KW_CONST &&
            nextTok.type !== TokenType.KW_IF &&
            nextTok.type !== TokenType.KW_WHILE &&
            nextTok.type !== TokenType.KW_FOR &&
            nextTok.type !== TokenType.KW_SWITCH &&
            nextTok.type !== TokenType.KW_DEFER &&
            nextTok.type !== TokenType.KW_RETURN &&
            nextTok.type !== TokenType.KW_FUNC)
        ) {
          expr = parseExpression();
        }
      }
      consumeOptionalSemicolon();
      return {
        kind: 'Return',
        expr,
        line: retTok.line,
        column: retTok.column,
      };
    }

    if (match(TokenType.KW_DEFER)) {
      const deferTok = previous();
      const stmt = parseStatement();
      return {
        kind: 'Defer',
        statement: stmt ?? { kind: 'Block', statements: [] },
        line: deferTok.line,
        column: deferTok.column,
      };
    }

    if (match(TokenType.KW_IF)) {
      const ifTok = previous();
      const condition = parseExpression();
      consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
      const thenBranch = parseBlock();
      let elseBranch: ASTNode | null = null;
      if (match(TokenType.KW_ELSE)) {
        if (check(TokenType.KW_IF)) {
          elseBranch = parseStatement();
        } else {
          consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
          elseBranch = parseBlock();
        }
      }
      return {
        kind: 'If',
        condition,
        thenBranch,
        elseBranch,
        line: ifTok.line,
        column: ifTok.column,
      };
    }

    if (match(TokenType.KW_WHILE)) {
      const whileTok = previous();
      const condition = parseExpression();
      consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
      const body = parseBlock();
      return {
        kind: 'While',
        condition,
        body,
        line: whileTok.line,
        column: whileTok.column,
      };
    }

    if (match(TokenType.KW_FOR)) {
      return parseForStatement(previous());
    }

    if (match(TokenType.KW_SWITCH)) {
      return parseSwitchStatement(previous());
    }

    if (match(TokenType.KW_BREAK)) {
      const tok = previous();
      consumeOptionalSemicolon();
      return { kind: 'Break', line: tok.line, column: tok.column };
    }

    if (match(TokenType.KW_CONTINUE)) {
      const tok = previous();
      consumeOptionalSemicolon();
      return { kind: 'Continue', line: tok.line, column: tok.column };
    }

    if (match(TokenType.LBRACE)) {
      return parseBlock();
    }

    const res = parseSimpleAssignmentOrExpr();
    consumeOptionalSemicolon();
    return res;
  };

  const parseStructDecl = (structTok: Token): StructDeclNode => {
    const nameTok = consume(
      TokenType.IDENTIFIER,
      'የመዋቅር ስም ተጠበቀ (Expected struct name)',
    );
    consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
    const fields: StructFieldDef[] = [];
    while (!check(TokenType.RBRACE) && !isAtEnd()) {
      const fieldTok = consume(
        TokenType.IDENTIFIER,
        'የመስክ ስም ተጠበቀ (Expected field name)',
      );
      let fieldType: DataType = 'i32';
      if (match(TokenType.COLON)) {
        fieldType = parseTypeAnnotation();
      }
      if (fieldTok) {
        fields.push({
          name: fieldTok.lexeme,
          fieldType,
          line: fieldTok.line,
          column: fieldTok.column,
        });
      }
      match(TokenType.COMMA, TokenType.SEMICOLON);
    }
    consume(TokenType.RBRACE, "'}' ተጠበቀ (Expected '}')");
    return {
      kind: 'StructDecl',
      name: nameTok?.lexeme ?? '_AnonStruct',
      fields,
      line: structTok.line,
      column: structTok.column,
    };
  };

  const parseEnumDecl = (enumTok: Token): EnumDeclNode => {
    const nameTok = consume(
      TokenType.IDENTIFIER,
      'የመረጃ ስም ተጠበቀ (Expected enum name)',
    );
    consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
    const variants: string[] = [];
    while (!check(TokenType.RBRACE) && !isAtEnd()) {
      const vTok = consume(
        TokenType.IDENTIFIER,
        'የመረጃ አባል ስም ተጠበቀ (Expected enum variant)',
      );
      if (vTok) variants.push(vTok.lexeme);
      match(TokenType.COMMA, TokenType.SEMICOLON);
    }
    consume(TokenType.RBRACE, "'}' ተጠበቀ (Expected '}')");
    return {
      kind: 'EnumDecl',
      name: nameTok?.lexeme ?? '_AnonEnum',
      variants,
      line: enumTok.line,
      column: enumTok.column,
    };
  };

  const parseFunction = (): FunctionNode => {
    const funcTok = previous();
    const nameTok = consume(
      TokenType.IDENTIFIER,
      'የተግባር ስም ተጠበቀ (Expected function name)',
    );
    consume(TokenType.LPAREN, "'(' ተጠበቀ (Expected '(')");

    const params: Parameter[] = [];
    if (!check(TokenType.RPAREN)) {
      do {
        const paramNameTok = consume(
          TokenType.IDENTIFIER,
          'የግቤት ስም ተጠበቀ (Expected parameter name)',
        );
        let paramType: DataType = 'i32';
        if (match(TokenType.COLON)) {
          paramType = parseTypeAnnotation();
        }
        if (paramNameTok) {
          params.push({
            name: paramNameTok.lexeme,
            paramType,
            line: paramNameTok.line,
            column: paramNameTok.column,
          });
        }
      } while (match(TokenType.COMMA));
    }

    consume(TokenType.RPAREN, "')' ተጠበቀ (Expected ')')");

    let returnType: DataType = 'i32';
    if (match(TokenType.COLON, TokenType.ARROW)) {
      returnType = parseTypeAnnotation();
    }

    consume(TokenType.LBRACE, "'{' ተጠበቀ (Expected '{')");
    const body = parseBlock();

    return {
      kind: 'Function',
      name: nameTok?.lexeme ?? 'anonymous',
      params,
      returnType,
      body,
      line: funcTok.line,
      column: funcTok.column,
    };
  };

  const imports: string[] = [];
  const structs: StructDeclNode[] = [];
  const enums: EnumDeclNode[] = [];
  const functions: FunctionNode[] = [];
  const topStatements: ASTNode[] = [];

  while (!isAtEnd()) {
    if (match(TokenType.KW_FUNC)) {
      functions.push(parseFunction());
    } else if (match(TokenType.KW_STRUCT)) {
      structs.push(parseStructDecl(previous()));
    } else if (match(TokenType.KW_ENUM)) {
      enums.push(parseEnumDecl(previous()));
    } else if (match(TokenType.KW_TYPE)) {
      const nameTok = consume(TokenType.IDENTIFIER, 'የአይነት ስም ተጠበቀ');
      consume(TokenType.EQUAL, "'=' ተጠበቀ");
      const targetType = parseTypeAnnotation();
      if (nameTok) typeAliases.set(nameTok.lexeme, targetType);
      consumeOptionalSemicolon();
    } else if (match(TokenType.KW_IMPORT)) {
      if (match(TokenType.STRING, TokenType.IDENTIFIER)) {
        const tok = previous();
        imports.push(tok.stringValue ?? tok.lexeme);
      }
      consumeOptionalSemicolon();
    } else if (match(TokenType.SEMICOLON)) {
      continue;
    } else if (check(TokenType.ERROR)) {
      advance();
    } else {
      const stmt = parseStatement();
      if (stmt) topStatements.push(stmt);
    }
  }

  return {
    ast: {
      kind: 'Program',
      imports,
      structs,
      enums,
      functions,
      statements: topStatements,
    },
    diagnostics,
  };
}
