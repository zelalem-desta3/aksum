import { Diagnostic, Token, TokenType } from './types';

// Combined keyword map: Ge'ez and English (ported & fixed from src/lexer/token.c)
const KEYWORD_MAP: Record<string, { type: TokenType; isGeez: boolean }> = {
  // English keywords
  func: { type: TokenType.KW_FUNC, isGeez: false },
  fn: { type: TokenType.KW_FUNC, isGeez: false },
  if: { type: TokenType.KW_IF, isGeez: false },
  else: { type: TokenType.KW_ELSE, isGeez: false },
  for: { type: TokenType.KW_FOR, isGeez: false },
  while: { type: TokenType.KW_WHILE, isGeez: false },
  return: { type: TokenType.KW_RETURN, isGeez: false },
  struct: { type: TokenType.KW_STRUCT, isGeez: false },
  var: { type: TokenType.KW_VAR, isGeez: false },
  let: { type: TokenType.KW_VAR, isGeez: false },
  const: { type: TokenType.KW_CONST, isGeez: false },
  type: { type: TokenType.KW_TYPE, isGeez: false },
  enum: { type: TokenType.KW_ENUM, isGeez: false },
  union: { type: TokenType.KW_UNION, isGeez: false },
  break: { type: TokenType.KW_BREAK, isGeez: false },
  continue: { type: TokenType.KW_CONTINUE, isGeez: false },
  switch: { type: TokenType.KW_SWITCH, isGeez: false },
  case: { type: TokenType.KW_CASE, isGeez: false },
  default: { type: TokenType.KW_DEFAULT, isGeez: false },
  true: { type: TokenType.KW_TRUE, isGeez: false },
  false: { type: TokenType.KW_FALSE, isGeez: false },
  void: { type: TokenType.KW_VOID, isGeez: false },
  defer: { type: TokenType.KW_DEFER, isGeez: false },
  import: { type: TokenType.KW_IMPORT, isGeez: false },
  data: { type: TokenType.KW_DATA, isGeez: false },
  mut: { type: TokenType.KW_MUT, isGeez: false },
  as: { type: TokenType.KW_AS, isGeez: false },
  with: { type: TokenType.KW_WITH, isGeez: false },
  in: { type: TokenType.KW_IN, isGeez: false },
  out: { type: TokenType.KW_OUT, isGeez: false },

  // Ge'ez keywords
  ከሆነ: { type: TokenType.KW_IF, isGeez: true },
  ሌላ: { type: TokenType.KW_ELSE, isGeez: true },
  ለ: { type: TokenType.KW_FOR, isGeez: true },
  እስከ: { type: TokenType.KW_WHILE, isGeez: true },
  ተመለስ: { type: TokenType.KW_RETURN, isGeez: true },
  ተግባር: { type: TokenType.KW_FUNC, isGeez: true },
  መዋቅር: { type: TokenType.KW_STRUCT, isGeez: true },
  ለውጥ: { type: TokenType.KW_VAR, isGeez: true },
  ቋሚ: { type: TokenType.KW_CONST, isGeez: true },
  አይነት: { type: TokenType.KW_TYPE, isGeez: true },
  መረጃ: { type: TokenType.KW_ENUM, isGeez: true },
  ጥምረት: { type: TokenType.KW_UNION, isGeez: true },
  ሰብስብ: { type: TokenType.KW_BREAK, isGeez: true },
  ቀጥል: { type: TokenType.KW_CONTINUE, isGeez: true },
  ወደ: { type: TokenType.KW_SWITCH, isGeez: true },
  ጉዳይ: { type: TokenType.KW_CASE, isGeez: true },
  ነባሪ: { type: TokenType.KW_DEFAULT, isGeez: true },
  እውነት: { type: TokenType.KW_TRUE, isGeez: true },
  ሐሰት: { type: TokenType.KW_FALSE, isGeez: true },
  ባዶ: { type: TokenType.KW_VOID, isGeez: true },
  አስተናግድ: { type: TokenType.KW_DEFER, isGeez: true },
  ጨምር: { type: TokenType.KW_IMPORT, isGeez: true },
  ውሂብ: { type: TokenType.KW_DATA, isGeez: true },
  ተለዋዋጭ: { type: TokenType.KW_MUT, isGeez: true },
  እንደ: { type: TokenType.KW_AS, isGeez: true },
  ጋር: { type: TokenType.KW_WITH, isGeez: true },
  ውስጥ: { type: TokenType.KW_IN, isGeez: true },
  ውጭ: { type: TokenType.KW_OUT, isGeez: true },
};

// Ethiopic numerals: U+1369..U+137C
export function isEthiopicNumeral(cp: number): boolean {
  return cp >= 0x1369 && cp <= 0x137c;
}

export function parseEthiopicNumeralChecked(str: string): {
  ok: boolean;
  value: number;
  invalidSequence?: boolean;
  overflow?: boolean;
} {
  if (!str) {
    return { ok: false, value: 0, invalidSequence: true };
  }
  const INT64_MAX = 9223372036854775807n;
  let total = 0n;
  let current = 0n;
  let seenTen = false;
  let seenUnit = false;
  let seenHundred = false;

  for (const ch of str) {
    const cp = ch.codePointAt(0);
    if (cp === undefined || !isEthiopicNumeral(cp)) {
      return { ok: false, value: 0, invalidSequence: true };
    }
    if (cp >= 0x1369 && cp <= 0x1371) {
      if (seenUnit) {
        return { ok: false, value: 0, invalidSequence: true };
      }
      seenUnit = true;
      current += BigInt(cp - 0x1369 + 1);
    } else if (cp >= 0x1372 && cp <= 0x137a) {
      if (seenTen || seenUnit) {
        return { ok: false, value: 0, invalidSequence: true };
      }
      seenTen = true;
      current += BigInt((cp - 0x1372 + 1) * 10);
    } else if (cp === 0x137b) {
      if (seenHundred) {
        return { ok: false, value: 0, invalidSequence: true };
      }
      seenHundred = true;
      seenTen = false;
      seenUnit = false;
      const mult = current === 0n ? 1n : current;
      const nextCurrent = mult * 100n;
      if (nextCurrent > INT64_MAX) {
        return { ok: false, value: 0, overflow: true };
      }
      current = nextCurrent;
    } else if (cp === 0x137c) {
      const base = total === 0n && current === 0n ? 1n : total + current;
      const nextTotal = base * 10000n;
      if (nextTotal > INT64_MAX) {
        return { ok: false, value: 0, overflow: true };
      }
      total = nextTotal;
      current = 0n;
      seenHundred = false;
      seenTen = false;
      seenUnit = false;
    }
  }

  const finalVal = total + current;
  if (finalVal > INT64_MAX) {
    return { ok: false, value: 0, overflow: true };
  }
  return { ok: true, value: Number(finalVal) };
}

export function parseEthiopicNumeral(str: string): number {
  const parsed = parseEthiopicNumeralChecked(str);
  return parsed.ok ? parsed.value : -1;
}

// Combining marks (Ethiopic U+135D-135F + general Unicode Mark category)
export function isCombiningMark(cp: number): boolean {
  if (cp >= 0x135d && cp <= 0x135f) return true;
  return /\p{M}/u.test(String.fromCodePoint(cp));
}

// Ge'ez letter blocks (excluding Ethiopic punctuation 0x1360-0x1368 and numerals 0x1369-0x137C)
export function isGeezLetter(cp: number): boolean {
  return (
    (cp >= 0x1200 && cp <= 0x135c) ||
    (cp >= 0x1380 && cp <= 0x138f) ||
    (cp >= 0x2d80 && cp <= 0x2ddf) ||
    (cp >= 0xab00 && cp <= 0xab2f)
  );
}

export function isIdentifierStart(cp: number): boolean {
  if (isGeezLetter(cp)) return true;
  if ((cp >= 65 && cp <= 90) || (cp >= 97 && cp <= 122) || cp === 95) {
    return true;
  }
  // Support general Unicode alphabetic letters (excluding Ethiopic punctuation/numerals)
  if (cp > 127 && !isEthiopicNumeral(cp) && !(cp >= 0x1360 && cp <= 0x1368)) {
    return /\p{L}/u.test(String.fromCodePoint(cp));
  }
  return false;
}

export function isDigit(cp: number): boolean {
  return cp >= 48 && cp <= 57;
}

export function isHexDigit(cp: number): boolean {
  return (
    isDigit(cp) ||
    (cp >= 65 && cp <= 70) ||
    (cp >= 97 && cp <= 102) ||
    cp === 95
  );
}

export function isIdentifierContinue(cp: number): boolean {
  return isIdentifierStart(cp) || isDigit(cp) || isCombiningMark(cp);
}

function validateUnicode(rawSource: string, diagnostics: Diagnostic[]) {
  let line = 1;
  let col = 1;
  for (let i = 0; i < rawSource.length; i++) {
    const code = rawSource.charCodeAt(i);
    if (code === 0xfffd) {
      diagnostics.push({
        severity: 'error',
        stage: 'lexer',
        line,
        column: col,
        message: 'የተበላሸ UTF-8 ቁምፊ U+FFFD (Invalid UTF-8 replacement character)',
      });
    } else if (code >= 0xd800 && code <= 0xdbff) {
      const next = i + 1 < rawSource.length ? rawSource.charCodeAt(i + 1) : 0;
      if (next >= 0xdc00 && next <= 0xdfff) {
        i++; // valid surrogate pair
      } else {
        diagnostics.push({
          severity: 'error',
          stage: 'lexer',
          line,
          column: col,
          message: 'ያልተሟላ Unicode surrogate (Invalid UTF-16/UTF-8 sequence)',
        });
      }
    } else if (code >= 0xdc00 && code <= 0xdfff) {
      diagnostics.push({
        severity: 'error',
        stage: 'lexer',
        line,
        column: col,
        message: 'ያልተሟላ Unicode trailing surrogate (Invalid UTF-8 sequence)',
      });
    }
    if (code === 10) {
      line++;
      col = 1;
    } else {
      col++;
    }
  }
}

export function tokenize(rawSource: string): {
  tokens: Token[];
  diagnostics: Diagnostic[];
} {
  const tokens: Token[] = [];
  const diagnostics: Diagnostic[] = [];

  validateUnicode(rawSource, diagnostics);
  const source = rawSource.normalize('NFC');

  let pos = 0;
  let line = 1;
  let column = 1;

  const peekCodePoint = (offset = 0): number | undefined => {
    const idx = pos + offset;
    if (idx >= source.length) return undefined;
    return source.codePointAt(idx);
  };

  const charLen = (cp: number): number => (cp > 0xffff ? 2 : 1);

  const advance = (): number | undefined => {
    const cp = source.codePointAt(pos);
    if (cp === undefined) return undefined;
    const step = charLen(cp);
    pos += step;
    if (cp === 10) {
      line++;
      column = 1;
    } else if (!isCombiningMark(cp)) {
      column++;
    }
    return cp;
  };

  const matchStr = (expected: string): boolean => {
    if (source.startsWith(expected, pos)) {
      for (const ch of expected) {
        const cp = ch.codePointAt(0)!;
        pos += charLen(cp);
        if (!isCombiningMark(cp)) column++;
      }
      return true;
    }
    return false;
  };

  while (pos < source.length) {
    const cp = peekCodePoint();
    if (cp === undefined) break;

    // Whitespace (including Ethiopic wordspace ፡ U+1361 as whitespace separator)
    if (cp === 32 || cp === 9 || cp === 13 || cp === 10 || cp === 0x1361) {
      advance();
      continue;
    }

    // Line comments //
    if (source.startsWith('//', pos)) {
      while (pos < source.length && peekCodePoint() !== 10) {
        advance();
      }
      continue;
    }

    // Block comments /* ... */
    if (source.startsWith('/*', pos)) {
      const startLine = line;
      const startCol = column;
      pos += 2;
      column += 2;
      let closed = false;
      while (pos < source.length) {
        if (source.startsWith('*/', pos)) {
          pos += 2;
          column += 2;
          closed = true;
          break;
        }
        advance();
      }
      if (!closed) {
        diagnostics.push({
          severity: 'error',
          stage: 'lexer',
          line: startLine,
          column: startCol,
          message: 'ያልተዘጋ አስተያየት (Unterminated block comment)',
        });
      }
      continue;
    }

    const startPos = pos;
    const startLine = line;
    const startCol = column;

    // Identifiers & Keywords (Ge'ez & Unicode/Latin)
    if (isIdentifierStart(cp)) {
      while (pos < source.length) {
        const nextCp = peekCodePoint();
        if (nextCp !== undefined && isIdentifierContinue(nextCp)) {
          advance();
        } else {
          break;
        }
      }
      const lexeme = source.slice(startPos, pos);
      const kw = KEYWORD_MAP[lexeme];
      if (kw) {
        tokens.push({
          type: kw.type,
          lexeme,
          line: startLine,
          column: startCol,
          position: startPos,
          isGeezKeyword: kw.isGeez,
          boolValue:
            kw.type === TokenType.KW_TRUE
              ? true
              : kw.type === TokenType.KW_FALSE
                ? false
                : undefined,
        });
      } else {
        tokens.push({
          type: TokenType.IDENTIFIER,
          lexeme,
          line: startLine,
          column: startCol,
          position: startPos,
        });
      }
      continue;
    }

    // Ethiopic Numerals (፩..፼)
    if (isEthiopicNumeral(cp)) {
      while (pos < source.length) {
        const nextCp = peekCodePoint();
        if (nextCp !== undefined && isEthiopicNumeral(nextCp)) {
          advance();
        } else {
          break;
        }
      }
      const lexeme = source.slice(startPos, pos);
      const parsedEth = parseEthiopicNumeralChecked(lexeme);
      if (!parsedEth.ok) {
        diagnostics.push({
          severity: 'error',
          stage: 'lexer',
          line: startLine,
          column: startCol,
          message: parsedEth.overflow
            ? 'የግዕዝ ቁጥር ወሰን አልፏል (Ethiopic numeral literal overflow for 64-bit int)'
            : `የተሳሳተ የግዕዝ ቁጥር ቅደም ተከተል (Invalid Ethiopic numeral sequence '${lexeme}')`,
        });
      }
      tokens.push({
        type: TokenType.INTEGER,
        lexeme,
        line: startLine,
        column: startCol,
        position: startPos,
        intValue: parsedEth.ok ? parsedEth.value : 0,
      });
      continue;
    }

    // Numbers (Hex, Binary, Decimal Integer & Float)
    if (isDigit(cp)) {
      if (
        cp === 48 &&
        (source[pos + 1] === 'x' || source[pos + 1] === 'X')
      ) {
        advance();
        advance();
        while (pos < source.length) {
          const nextCp = peekCodePoint();
          if (nextCp !== undefined && isHexDigit(nextCp)) {
            advance();
          } else {
            break;
          }
        }
        const lexeme = source.slice(startPos, pos);
        const cleanHex = lexeme.slice(2).replace(/_/g, '');
        tokens.push({
          type: TokenType.INTEGER,
          lexeme,
          line: startLine,
          column: startCol,
          position: startPos,
          intValue: cleanHex ? Number.parseInt(cleanHex, 16) : 0,
        });
        continue;
      }

      if (
        cp === 48 &&
        (source[pos + 1] === 'b' || source[pos + 1] === 'B')
      ) {
        advance();
        advance();
        while (pos < source.length) {
          const nextCp = peekCodePoint();
          if (nextCp === 48 || nextCp === 49 || nextCp === 95) {
            advance();
          } else {
            break;
          }
        }
        const lexeme = source.slice(startPos, pos);
        const cleanBin = lexeme.slice(2).replace(/_/g, '');
        tokens.push({
          type: TokenType.INTEGER,
          lexeme,
          line: startLine,
          column: startCol,
          position: startPos,
          intValue: cleanBin ? Number.parseInt(cleanBin, 2) : 0,
        });
        continue;
      }

      let isFloat = false;
      while (pos < source.length) {
        const nextCp = peekCodePoint();
        if (nextCp !== undefined && (isDigit(nextCp) || nextCp === 95)) {
          advance();
        } else {
          break;
        }
      }
      if (
        source[pos] === '.' &&
        source[pos + 1] !== '.' &&
        pos + 1 < source.length &&
        isDigit(source.codePointAt(pos + 1)!)
      ) {
        isFloat = true;
        advance(); // consume '.'
        while (pos < source.length) {
          const nextCp = peekCodePoint();
          if (nextCp !== undefined && (isDigit(nextCp) || nextCp === 95)) {
            advance();
          } else {
            break;
          }
        }
      }
      const lexeme = source.slice(startPos, pos);
      const normalizedNum = lexeme.replace(/_/g, '');
      if (isFloat) {
        tokens.push({
          type: TokenType.FLOAT,
          lexeme,
          line: startLine,
          column: startCol,
          position: startPos,
          floatValue: Number.parseFloat(normalizedNum),
        });
      } else {
        tokens.push({
          type: TokenType.INTEGER,
          lexeme,
          line: startLine,
          column: startCol,
          position: startPos,
          intValue: Number.parseInt(normalizedNum, 10),
        });
      }
      continue;
    }

    // String literal "..."
    if (cp === 34) {
      advance(); // opening "
      let value = '';
      let terminated = false;
      while (pos < source.length) {
        const ch = peekCodePoint();
        if (ch === undefined) break;
        if (ch === 34) {
          advance();
          terminated = true;
          break;
        }
        if (ch === 92) {
          advance();
          const esc = advance();
          if (esc === 110) value += '\n';
          else if (esc === 116) value += '\t';
          else if (esc === 114) value += '\r';
          else if (esc === 48) value += '\0';
          else if (esc === 34) value += '"';
          else if (esc === 92) value += '\\';
          else if (esc !== undefined) value += String.fromCodePoint(esc);
        } else {
          advance();
          value += String.fromCodePoint(ch);
        }
      }
      if (!terminated) {
        diagnostics.push({
          severity: 'error',
          stage: 'lexer',
          line: startLine,
          column: startCol,
          message: 'ያልተዘጋ ጽሑፍ (Unterminated string literal)',
        });
      }
      tokens.push({
        type: TokenType.STRING,
        lexeme: source.slice(startPos, pos),
        line: startLine,
        column: startCol,
        position: startPos,
        stringValue: value,
      });
      continue;
    }

    // Char literal '...'
    if (cp === 39) {
      advance(); // opening '
      let charVal = '';
      if (pos < source.length) {
        const ch = peekCodePoint();
        if (ch === 92) {
          advance();
          const esc = advance();
          if (esc === 110) charVal = '\n';
          else if (esc === 116) charVal = '\t';
          else if (esc === 114) charVal = '\r';
          else if (esc === 39) charVal = "'";
          else if (esc === 92) charVal = '\\';
          else if (esc !== undefined) charVal = String.fromCodePoint(esc);
        } else if (ch !== undefined && ch !== 39) {
          advance();
          charVal = String.fromCodePoint(ch);
        }
      }
      if (peekCodePoint() === 39) {
        advance();
      } else {
        diagnostics.push({
          severity: 'error',
          stage: 'lexer',
          line: startLine,
          column: startCol,
          message: "ያልተዘጋ ቁምፊ (Unterminated char literal)",
        });
      }
      tokens.push({
        type: TokenType.CHAR,
        lexeme: source.slice(startPos, pos),
        line: startLine,
        column: startCol,
        position: startPos,
        charValue: charVal,
      });
      continue;
    }

    // Multi-character operators
    const multiOps: Array<[string, TokenType]> = [
      ['..=', TokenType.DOT_DOT_EQUAL],
      ['..', TokenType.DOT_DOT],
      ['->', TokenType.ARROW],
      ['+=', TokenType.PLUS_EQUAL],
      ['-=', TokenType.MINUS_EQUAL],
      ['*=', TokenType.STAR_EQUAL],
      ['/=', TokenType.SLASH_EQUAL],
      ['%=', TokenType.PERCENT_EQUAL],
      ['<<', TokenType.LESS_LESS],
      ['>>', TokenType.GREATER_GREATER],
      ['<=', TokenType.LESS_EQUAL],
      ['>=', TokenType.GREATER_EQUAL],
      ['==', TokenType.EQUAL_EQUAL],
      ['!=', TokenType.BANG_EQUAL],
      ['&&', TokenType.LOGICAL_AND],
      ['||', TokenType.LOGICAL_OR],
    ];

    let matchedMulti = false;
    for (const [op, type] of multiOps) {
      if (matchStr(op)) {
        tokens.push({
          type,
          lexeme: op,
          line: startLine,
          column: startCol,
          position: startPos,
        });
        matchedMulti = true;
        break;
      }
    }
    if (matchedMulti) continue;

    // Single-character operators & punctuation (including Ge'ez punctuation ። ፣ ፤ ፥)
    advance();
    const ch = String.fromCodePoint(cp);
    const singleMap: Record<string, TokenType> = {
      '+': TokenType.PLUS,
      '-': TokenType.MINUS,
      '*': TokenType.STAR,
      '/': TokenType.SLASH,
      '%': TokenType.PERCENT,
      '&': TokenType.AMPERSAND,
      '|': TokenType.PIPE,
      '^': TokenType.CARET,
      '~': TokenType.TILDE,
      '<': TokenType.LESS,
      '>': TokenType.GREATER,
      '=': TokenType.EQUAL,
      '!': TokenType.BANG,
      '.': TokenType.DOT,
      ':': TokenType.COLON,
      ';': TokenType.SEMICOLON,
      ',': TokenType.COMMA,
      '(': TokenType.LPAREN,
      ')': TokenType.RPAREN,
      '{': TokenType.LBRACE,
      '}': TokenType.RBRACE,
      '[': TokenType.LBRACKET,
      ']': TokenType.RBRACKET,
      '።': TokenType.SEMICOLON,
      '፤': TokenType.SEMICOLON,
      '፣': TokenType.COMMA,
      '፥': TokenType.COLON,
    };

    const singleType = singleMap[ch];
    if (singleType) {
      tokens.push({
        type: singleType,
        lexeme: ch,
        line: startLine,
        column: startCol,
        position: startPos,
      });
    } else {
      diagnostics.push({
        severity: 'error',
        stage: 'lexer',
        line: startLine,
        column: startCol,
        message: `ያልታወቀ ምልክት '${ch}' (Unknown token)`,
      });
      tokens.push({
        type: TokenType.ERROR,
        lexeme: ch,
        line: startLine,
        column: startCol,
        position: startPos,
      });
    }
  }

  tokens.push({
    type: TokenType.EOF,
    lexeme: '',
    line,
    column,
    position: pos,
  });

  return { tokens, diagnostics };
}
