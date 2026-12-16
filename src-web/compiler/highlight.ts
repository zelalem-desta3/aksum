import React from 'react';
import {
  isDigit,
  isEthiopicNumeral,
  isHexDigit,
  isIdentifierContinue,
  isIdentifierStart,
} from './lexer';

const GEEZ_CONTROL_KW = new Set([
  'ከሆነ',
  'ሌላ',
  'እስከ',
  'ለ',
  'ውስጥ',
  'ተመለስ',
  'ተግባር',
  'መዋቅር',
  'ለውጥ',
  'ቋሚ',
  'አይነት',
  'መረጃ',
  'ጥምረት',
  'ሰብስብ',
  'ቀጥል',
  'ወደ',
  'ጉዳይ',
  'ነባሪ',
  'ባዶ',
  'አስተናግድ',
  'ጨምር',
  'ውሂብ',
  'ተለዋዋጭ',
  'እንደ',
  'ጋር',
  'ውጭ',
  'ጠብቅ',
]);

const ENGLISH_CONTROL_KW = new Set([
  'func',
  'fn',
  'var',
  'let',
  'const',
  'if',
  'else',
  'while',
  'for',
  'in',
  'struct',
  'import',
  'return',
  'enum',
  'union',
  'type',
  'break',
  'continue',
  'switch',
  'case',
  'default',
  'void',
  'defer',
  'data',
  'mut',
  'as',
  'with',
  'out',
  'trait',
  'impl',
  'match',
  'unsafe',
  'async',
  'await',
  'pub',
  'extern',
]);

const BOOL_KW = new Set(['true', 'false', 'እውነት', 'ሐሰት']);
const BUILTIN_KW = new Set([
  'main',
  'ዋና',
  'print',
  'println',
  'አትም',
  'len',
  'ርዝመት',
  'abs',
  'ፍጹም',
  'min',
  'max',
  'to_geez_num',
  'ወደ_ግዕዝ_ቁጥር',
]);
const TYPE_KW = new Set([
  'int',
  'i8',
  'i16',
  'i32',
  'i64',
  'u8',
  'u16',
  'u32',
  'u64',
  'f32',
  'f64',
  'float',
  'bool',
  'string',
  'str',
  'char',
  'Future',
  'Option',
  'Result',
  'ኢ32',
  'ኢ64',
  'ቃል',
  'እውነታ',
  'ተስፋ',
]);

export function highlightAksumSource(source: string): React.ReactNode[] {
  const nodes: React.ReactNode[] = [];
  let pos = 0;
  let plainStart = 0;
  let keyIdx = 0;

  const flushPlain = (end: number) => {
    if (end > plainStart) {
      nodes.push(source.slice(plainStart, end));
      plainStart = end;
    }
  };

  const pushSpan = (start: number, end: number, cls: string) => {
    flushPlain(start);
    nodes.push(
      React.createElement('span', { key: keyIdx++, className: cls }, source.slice(start, end)),
    );
    plainStart = end;
  };

  while (pos < source.length) {
    // Line comment
    if (source.startsWith('//', pos)) {
      const start = pos;
      pos += 2;
      while (pos < source.length && source[pos] !== '\n') pos++;
      pushSpan(start, pos, 'text-slate-500 italic');
      continue;
    }

    // Block comment
    if (source.startsWith('/*', pos)) {
      const start = pos;
      const close = source.indexOf('*/', pos + 2);
      pos = close === -1 ? source.length : close + 2;
      pushSpan(start, pos, 'text-slate-500 italic');
      continue;
    }

    const ch = source[pos];
    // String literal
    if (ch === '"') {
      const start = pos++;
      while (pos < source.length) {
        if (source[pos] === '\\') {
          pos += 2;
          continue;
        }
        if (source[pos] === '"') {
          pos++;
          break;
        }
        if (source[pos] === '\n') break;
        pos++;
      }
      pushSpan(start, pos, 'text-emerald-300');
      continue;
    }

    // Char literal
    if (ch === "'") {
      const start = pos++;
      while (pos < source.length) {
        if (source[pos] === '\\') {
          pos += 2;
          continue;
        }
        if (source[pos] === "'") {
          pos++;
          break;
        }
        if (source[pos] === '\n') break;
        pos++;
      }
      pushSpan(start, pos, 'text-emerald-300');
      continue;
    }

    const cp = source.codePointAt(pos);
    if (cp === undefined) break;
    const step = cp > 0xffff ? 2 : 1;

    // Ethiopic numerals
    if (isEthiopicNumeral(cp)) {
      const start = pos;
      while (pos < source.length) {
        const ncp = source.codePointAt(pos);
        if (ncp !== undefined && isEthiopicNumeral(ncp)) {
          pos += ncp > 0xffff ? 2 : 1;
        } else {
          break;
        }
      }
      pushSpan(start, pos, 'text-orange-300 font-semibold');
      continue;
    }

    // Arabic numbers
    if (isDigit(cp)) {
      const start = pos;
      if (cp === 48 && (source[pos + 1] === 'x' || source[pos + 1] === 'X')) {
        pos += 2;
        while (pos < source.length) {
          const ncp = source.codePointAt(pos);
          if (ncp !== undefined && isHexDigit(ncp)) pos += 1;
          else break;
        }
      } else {
        while (pos < source.length) {
          const ncp = source.codePointAt(pos);
          if (ncp !== undefined && (isDigit(ncp) || ncp === 95)) pos += 1;
          else break;
        }
        if (source[pos] === '.' && source[pos + 1] !== '.' && pos + 1 < source.length) {
          const dcp = source.codePointAt(pos + 1);
          if (dcp !== undefined && isDigit(dcp)) {
            pos++;
            while (pos < source.length) {
              const ncp = source.codePointAt(pos);
              if (ncp !== undefined && (isDigit(ncp) || ncp === 95)) pos += 1;
              else break;
            }
          }
        }
      }
      pushSpan(start, pos, 'text-amber-300');
      continue;
    }

    // Identifiers and keywords
    if (isIdentifierStart(cp)) {
      const start = pos;
      pos += step;
      while (pos < source.length) {
        const ncp = source.codePointAt(pos);
        if (ncp !== undefined && isIdentifierContinue(ncp)) {
          pos += ncp > 0xffff ? 2 : 1;
        } else {
          break;
        }
      }
      const word = source.slice(start, pos);
      if (GEEZ_CONTROL_KW.has(word)) {
        pushSpan(start, pos, 'text-amber-400 font-medium');
      } else if (ENGLISH_CONTROL_KW.has(word)) {
        pushSpan(start, pos, 'text-violet-300 font-medium');
      } else if (BOOL_KW.has(word)) {
        pushSpan(start, pos, 'text-rose-300');
      } else if (BUILTIN_KW.has(word)) {
        pushSpan(start, pos, 'text-cyan-300');
      } else if (TYPE_KW.has(word)) {
        pushSpan(start, pos, 'text-sky-300');
      }
      continue;
    }

    pos += step;
  }

  flushPlain(source.length);
  return nodes;
}
